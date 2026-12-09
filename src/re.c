// SPDX-License-Identifier: Apache-2.0
// webc/re.c — the parser and the matcher behind webc/re.h.
//
// Two halves, both small on purpose. The parser is recursive descent over the
// pattern, building a tree of RENode in the caller's arena; it refuses the four
// features this shelf does not own (lookahead, lookbehind, backreferences, named
// groups) by name. The matcher is a backtracker: it tries a sequence item by item,
// a quantifier by count, an alternation by branch, and backtracks when a branch or a
// count does not lead to a match. It is greedy, and it is not POSIX-complete — a
// pattern that needs the full POSIX algorithm is a pattern this shelf does not want.
#include <webc/re.h>

#include <string.h>

// ---------------------------------------------------------------------------
// the error, and the tree
// ---------------------------------------------------------------------------

// The last compile failure, for re_error(). A message is a string literal, so it
// outlives the call; the empty one is what a success leaves behind.
static str g_re_error = { "", 0 };

str re_error(void) { return g_re_error; }

enum {
  RE_CHAR,   // one literal byte
  RE_ANY,    // .
  RE_CLASS,  // [a-z], with ranges and an optional negation
  RE_GROUP,  // ( ... ) and (?: ... ) — alt is the branch tree inside
  RE_START,  // ^
  RE_END,    // $
  RE_BOUND,  // \b
  RE_STAR,   // atom*
  RE_PLUS,   // atom+
  RE_QUEST,  // atom?
  RE_ALT,    // a|b|c — kids are the branches, each a RE_SEQ
  RE_SEQ,    // a run of terms, matched left to right
};

typedef struct RENode RENode;

typedef struct RENode {
  int type;
  unsigned char c;  // RE_CHAR
  bool negate;      // RE_CLASS
  struct {
    unsigned char lo, hi;
  } *ranges;  // RE_CLASS
  int nranges;
  RENode *alt;   // RE_GROUP
  RENode *atom;  // RE_STAR / RE_PLUS / RE_QUEST
  RENode **kids;
  int nkids;
} RENode;

struct WRegex {
  RENode *top;  // the whole pattern, an RE_ALT (or a single RE_SEQ)
  str pattern;
};

static RENode *node(Arena *a, int type) {
  RENode *n = arena_alloc(a, sizeof(RENode));
  memset(n, 0, sizeof *n);
  n->type = type;
  return n;
}

// ---------------------------------------------------------------------------
// the parser
// ---------------------------------------------------------------------------

typedef struct {
  const unsigned char *p;
  size_t n, i;
  Arena *a;
  bool err;
  str why;
} Parser;

static void fail(Parser *ps, const char *why) {
  ps->err = true;
  ps->why = str_lit(why);
}

// A growable list of children, in the arena. The arena cannot grow a block in place,
// so a full list is copied into a bigger one; the old block is waste a one-time
// compile can afford.
typedef struct {
  RENode **items;
  int n, cap;
  Arena *a;
} Kids;

static void kids_init(Kids *k, Arena *a) {
  k->items = nullptr;
  k->n = 0;
  k->cap = 0;
  k->a = a;
}

static void kids_push(Kids *k, RENode *item) {
  if (k->n >= k->cap) {
    int cap = k->cap ? k->cap * 2 : 8;
    RENode **np = arena_alloc(k->a, sizeof(RENode *) * (size_t)cap);
    if (k->n) memcpy(np, k->items, sizeof(RENode *) * (size_t)k->n);
    k->items = np;
    k->cap = cap;
  }
  k->items[k->n++] = item;
}

static RENode *kids_seal(Kids *k, int type) {
  RENode *n = node(k->a, type);
  n->kids = k->items;
  n->nkids = k->n;
  return n;
}

static RENode *p_alt(Parser *ps);
static RENode *p_seq(Parser *ps);
static RENode *p_atom(Parser *ps);

// \d \w \s and friends, as ranges. The negated forms reuse the positive ones and
// flip the class, so there is one table.
static int shorthand_ranges(char e, unsigned char *lo, unsigned char *hi) {
  switch (e) {
    case 'd':
      lo[0] = '0';
      hi[0] = '9';
      return 1;
    case 'w':
      lo[0] = 'A'; hi[0] = 'Z';
      lo[1] = 'a'; hi[1] = 'z';
      lo[2] = '0'; hi[2] = '9';
      lo[3] = '_'; hi[3] = '_';
      return 4;
    case 's':
      lo[0] = ' ';  hi[0] = ' ';
      lo[1] = '\t'; hi[1] = '\t';
      lo[2] = '\n'; hi[2] = '\n';
      lo[3] = '\r'; hi[3] = '\r';
      lo[4] = '\f'; hi[4] = '\f';
      lo[5] = '\v'; hi[5] = '\v';
      return 6;
    default:
      return 0;
  }
}

static RENode *class_from_ranges(Parser *ps, const unsigned char *lo,
                                 const unsigned char *hi, int nr, bool negate) {
  RENode *cls = node(ps->a, RE_CLASS);
  cls->negate = negate;
  cls->nranges = nr;
  if (nr) {
    cls->ranges = arena_alloc(ps->a, sizeof(*cls->ranges) * (size_t)nr);
    for (int k = 0; k < nr; k++) {
      cls->ranges[k].lo = lo[k];
      cls->ranges[k].hi = hi[k];
    }
  }
  return cls;
}

static RENode *p_escape(Parser *ps) {
  ps->i++;  // the backslash
  if (ps->i >= ps->n) {
    fail(ps, "a pattern cannot end with a backslash");
    return nullptr;
  }
  unsigned char c = ps->p[ps->i];
  ps->i++;
  switch (c) {
    case 'b':
      return node(ps->a, RE_BOUND);
    case 'd': case 'D': case 'w': case 'W': case 's': case 'S': {
      unsigned char lo[6], hi[6];
      bool neg = (c == 'D' || c == 'W' || c == 'S');
      char base = (char)(neg ? c + 32 : c);  // 'D' -> 'd'; the positive form shares the table
      int nr = shorthand_ranges(base, lo, hi);
      return class_from_ranges(ps, lo, hi, nr, neg);
    }
    case '1': case '2': case '3': case '4': case '5':
    case '6': case '7': case '8': case '9':
      fail(ps, "backreferences are not supported — match the same text twice by "
               "naming it once, or split the pattern");
      return nullptr;
    default:
      // A metacharacter escaped to a literal (\.), or any other character.
      {
        RENode *n = node(ps->a, RE_CHAR);
        n->c = c;
        return n;
      }
  }
}

static RENode *p_class(Parser *ps) {
  ps->i++;  // '['
  bool negate = false;
  if (ps->i < ps->n && ps->p[ps->i] == '^') {
    negate = true;
    ps->i++;
  }
  unsigned char lo[256], hi[256];
  int nr = 0;
  bool first = true, closed = false;
  while (ps->i < ps->n) {
    unsigned char c = ps->p[ps->i];
    if (c == ']' && !first) {
      ps->i++;
      closed = true;
      break;
    }
    first = false;
    unsigned char low = 0;
    bool shorthand = false;
    if (c == '\\') {
      ps->i++;
      if (ps->i >= ps->n) break;  // unterminated, caught below
      unsigned char e = ps->p[ps->i];
      ps->i++;
      if (e == 'd' || e == 'w' || e == 's') {
        if (nr + 6 > 256) {  // 's' is the widest shorthand; leave room before writing
          fail(ps, "a character class is too complex");
          return nullptr;
        }
        nr += shorthand_ranges(e, lo + nr, hi + nr);
        shorthand = true;
      } else if (e == 'D' || e == 'W' || e == 'S') {
        fail(ps, "a negated shorthand inside a character class is not supported — "
                 "negate the whole class with [^...]");
        return nullptr;
      } else {
        low = e;
      }
    } else {
      low = c;
      ps->i++;
    }
    if (shorthand) continue;
    if (nr >= 256) {
      fail(ps, "a character class is too complex");
      return nullptr;
    }
    // A range, when a '-' follows and does not close the class.
    if (ps->i + 1 < ps->n && ps->p[ps->i] == '-' && ps->p[ps->i + 1] != ']') {
      ps->i++;  // '-'
      unsigned char high;
      if (ps->p[ps->i] == '\\') {
        ps->i++;
        if (ps->i >= ps->n) break;
        high = ps->p[ps->i];
        ps->i++;
      } else {
        high = ps->p[ps->i];
        ps->i++;
      }
      if (high < low) {
        fail(ps, "a character class range runs backwards");
        return nullptr;
      }
      lo[nr] = low;
      hi[nr] = high;
      nr++;
    } else {
      lo[nr] = low;
      hi[nr] = low;
      nr++;
    }
  }
  if (!closed) {
    fail(ps, "a character class is missing its ]");
    return nullptr;
  }
  return class_from_ranges(ps, lo, hi, nr, negate);
}

static RENode *p_group(Parser *ps) {
  ps->i++;  // '('
  if (ps->i < ps->n && ps->p[ps->i] == '?') {
    ps->i++;  // '?'
    if (ps->i >= ps->n) {
      fail(ps, "a group is missing its )");
      return nullptr;
    }
    unsigned char c = ps->p[ps->i];
    if (c == '=' || c == '!') {
      fail(ps, "lookahead is not supported — rewrite the convention as a plain "
               "alternation");
      return nullptr;
    }
    if (c == '<') {
      if (ps->i + 1 < ps->n && (ps->p[ps->i + 1] == '=' || ps->p[ps->i + 1] == '!')) {
        fail(ps, "lookbehind is not supported — rewrite the convention as a plain "
                 "alternation");
      } else {
        fail(ps, "named groups are not supported — the matcher keeps no capture "
                 "numbers to refer back to");
      }
      return nullptr;
    }
    if (c == ':') {
      ps->i++;  // a non-capturing group; the matcher keeps no captures, so it is a group
    } else {
      fail(ps, "this group extension is not supported — only (?: is");
      return nullptr;
    }
  }
  RENode *alt = p_alt(ps);
  if (ps->err) return nullptr;
  if (ps->i >= ps->n || ps->p[ps->i] != ')') {
    fail(ps, "a group is missing its )");
    return nullptr;
  }
  ps->i++;  // ')'
  RENode *g = node(ps->a, RE_GROUP);
  g->alt = alt;
  return g;
}

static RENode *p_atom(Parser *ps) {
  if (ps->i >= ps->n) {
    fail(ps, "a pattern cannot end in the middle of a term");
    return nullptr;
  }
  unsigned char c = ps->p[ps->i];
  switch (c) {
    case '.':
      ps->i++;
      return node(ps->a, RE_ANY);
    case '^':
      ps->i++;
      return node(ps->a, RE_START);
    case '$':
      ps->i++;
      return node(ps->a, RE_END);
    case '*': case '+': case '?':
      fail(ps, "a quantifier (*, +, ?) must follow something to repeat — lazy "
               "quantifiers like *? are not supported");
      return nullptr;
    case '[':
      return p_class(ps);
    case '(':
      return p_group(ps);
    case '\\':
      return p_escape(ps);
    case ')':
      fail(ps, "an unmatched )");
      return nullptr;
    default:
      ps->i++;
      {
        RENode *n = node(ps->a, RE_CHAR);
        n->c = c;
        return n;
      }
  }
}

static RENode *p_term(Parser *ps) {
  RENode *atom = p_atom(ps);
  if (ps->err) return nullptr;
  if (ps->i < ps->n) {
    unsigned char c = ps->p[ps->i];
    if (c == '*' || c == '+' || c == '?') {
      ps->i++;
      RENode *q = node(ps->a, c == '*' ? RE_STAR : c == '+' ? RE_PLUS : RE_QUEST);
      q->atom = atom;
      return q;
    }
  }
  return atom;
}

static RENode *p_seq(Parser *ps) {
  Kids k;
  kids_init(&k, ps->a);
  while (ps->i < ps->n) {
    unsigned char c = ps->p[ps->i];
    if (c == '|' || c == ')') break;
    RENode *t = p_term(ps);
    if (ps->err) return nullptr;
    kids_push(&k, t);
  }
  return kids_seal(&k, RE_SEQ);
}

static RENode *p_alt(Parser *ps) {
  Kids k;
  kids_init(&k, ps->a);
  for (;;) {
    RENode *seq = p_seq(ps);
    if (ps->err) return nullptr;
    kids_push(&k, seq);
    if (ps->i < ps->n && ps->p[ps->i] == '|') {
      ps->i++;
      continue;
    }
    break;
  }
  if (k.n == 1) return k.items[0];  // no alternation: the one branch is the whole thing
  return kids_seal(&k, RE_ALT);
}
// ---------------------------------------------------------------------------
// the matcher
// ---------------------------------------------------------------------------

// A backtracker over the tree. Every "match" function takes the position to try and,
// on success, writes the position just past what it consumed. Greedy quantifiers try
// the longest run first and fall back; alternation tries branches left to right.

static bool class_hit(const RENode *cls, unsigned char c) {
  bool hit = false;
  for (int i = 0; i < cls->nranges; i++)
    if (c >= cls->ranges[i].lo && c <= cls->ranges[i].hi) {
      hit = true;
      break;
    }
  return cls->negate ? !hit : hit;
}

static bool is_word_byte(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_';
}

static bool word_boundary_at(str s, size_t pos) {
  bool before = pos > 0 && is_word_byte((unsigned char)s.p[pos - 1]);
  bool after = pos < s.n && is_word_byte((unsigned char)s.p[pos]);
  return before != after;
}

static bool m_atom(const RENode *n, str s, size_t tpos, size_t *end);
static bool m_seq(const RENode *seq, int ci, str s, size_t tpos, size_t *end);
static bool m_star_rec(const RENode *atom, const RENode *seq, int ci, str s,
                       size_t tpos, size_t *end);
static bool m_alt(const RENode *alt, str s, size_t tpos, size_t *end);

// One atom, not a quantifier. A group tries its branches and keeps the first that
// matches — so a quantified group commits to one branch length, the documented limit.
static bool m_atom(const RENode *n, str s, size_t tpos, size_t *end) {
  switch (n->type) {
    case RE_CHAR:
      if (tpos < s.n && (unsigned char)s.p[tpos] == n->c) {
        *end = tpos + 1;
        return true;
      }
      return false;
    case RE_ANY:
      if (tpos < s.n) {
        *end = tpos + 1;
        return true;
      }
      return false;
    case RE_CLASS:
      if (tpos < s.n && class_hit(n, (unsigned char)s.p[tpos])) {
        *end = tpos + 1;
        return true;
      }
      return false;
    case RE_START:
      if (tpos == 0) {
        *end = tpos;
        return true;
      }
      return false;
    case RE_END:
      if (tpos == s.n) {
        *end = tpos;
        return true;
      }
      return false;
    case RE_BOUND:
      if (word_boundary_at(s, tpos)) {
        *end = tpos;
        return true;
      }
      return false;
    case RE_GROUP: {
      const RENode *alt = n->alt;
      if (alt->type == RE_SEQ) return m_seq(alt, 0, s, tpos, end);
      for (int b = 0; b < alt->nkids; b++)
        if (m_seq(alt->kids[b], 0, s, tpos, end)) return true;
      return false;
    }
    default:
      return false;
  }
}

// The items of a sequence from ci on. An empty sequence matches, consuming nothing —
// that is what makes `()` and an empty alternation branch work.
static bool m_seq(const RENode *seq, int ci, str s, size_t tpos, size_t *end) {
  if (ci >= seq->nkids) {
    *end = tpos;
    return true;
  }
  const RENode *it = seq->kids[ci];
  switch (it->type) {
    case RE_CHAR:
      return tpos < s.n && (unsigned char)s.p[tpos] == it->c &&
             m_seq(seq, ci + 1, s, tpos + 1, end);
    case RE_ANY:
      return tpos < s.n && m_seq(seq, ci + 1, s, tpos + 1, end);
    case RE_CLASS:
      return tpos < s.n && class_hit(it, (unsigned char)s.p[tpos]) &&
             m_seq(seq, ci + 1, s, tpos + 1, end);
    case RE_START:
      return tpos == 0 && m_seq(seq, ci + 1, s, tpos, end);
    case RE_END:
      return tpos == s.n && m_seq(seq, ci + 1, s, tpos, end);
    case RE_BOUND:
      return word_boundary_at(s, tpos) && m_seq(seq, ci + 1, s, tpos, end);
    case RE_GROUP: {
      const RENode *alt = it->alt;
      if (alt->type == RE_SEQ) {
        size_t e;
        return m_seq(alt, 0, s, tpos, &e) && m_seq(seq, ci + 1, s, e, end);
      }
      for (int b = 0; b < alt->nkids; b++) {
        size_t e;
        if (m_seq(alt->kids[b], 0, s, tpos, &e) && m_seq(seq, ci + 1, s, e, end))
          return true;
      }
      return false;
    }
    case RE_QUEST: {
      size_t e;
      if (m_atom(it->atom, s, tpos, &e) && m_seq(seq, ci + 1, s, e, end))
        return true;
      return m_seq(seq, ci + 1, s, tpos, end);
    }
    case RE_STAR:
      return m_star_rec(it->atom, seq, ci + 1, s, tpos, end);
    case RE_PLUS: {
      size_t e;
      if (m_atom(it->atom, s, tpos, &e) && e > tpos)
        return m_star_rec(it->atom, seq, ci + 1, s, e, end);
      return false;
    }
    default:
      return false;
  }
}

// Greedy zero-or-more. Consume as much as the atom allows, then try the continuation;
// when that fails, give one atom back and try again. An atom that matches empty stops
// the run, so `(a?)*` cannot spin.
static bool m_star_rec(const RENode *atom, const RENode *seq, int ci, str s,
                       size_t tpos, size_t *end) {
  size_t e;
  if (m_atom(atom, s, tpos, &e) && e > tpos)
    if (m_star_rec(atom, seq, ci, s, e, end)) return true;
  return m_seq(seq, ci, s, tpos, end);
}

static bool m_alt(const RENode *alt, str s, size_t tpos, size_t *end) {
  if (alt->type == RE_SEQ) return m_seq(alt, 0, s, tpos, end);
  for (int b = 0; b < alt->nkids; b++)
    if (m_seq(alt->kids[b], 0, s, tpos, end)) return true;
  return false;
}

// ---------------------------------------------------------------------------
// the public face
// ---------------------------------------------------------------------------

const WRegex *re_compile(Arena *a, str pattern) {
  Parser ps = {(const unsigned char *)pattern.p, pattern.n, 0, a, false, {nullptr, 0}};
  RENode *top = p_alt(&ps);
  if (ps.err || !top) {
    g_re_error = ps.err ? ps.why : str_lit("the pattern could not be compiled");
    return nullptr;
  }
  if (ps.i < ps.n) {  // p_alt stopped at a ')' no group claimed
    g_re_error = str_lit("an unmatched )");
    return nullptr;
  }
  g_re_error = (str){"", 0};
  WRegex *re = arena_alloc(a, sizeof(WRegex));
  re->top = top;
  re->pattern = pattern;
  return re;
}

bool re_match(const WRegex *re, str s) {
  if (!re || !re->top) return false;
  for (size_t pos = 0; pos <= s.n; pos++) {
    size_t end;
    if (m_alt(re->top, s, pos, &end)) return true;
  }
  return false;
}

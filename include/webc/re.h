// SPDX-License-Identifier: Apache-2.0
// webc/re.h — a small regular expression: the matcher, and what it refuses.
//
// Every app grows a list it matches against — a moderation blocklist, a search
// refinement, an admin filter — and hand-rolls the matching until it reaches for a
// regex. This is the regex the shelf can own: a backtracking matcher over the syntax
// an app actually writes, with no engine to learn and no dependency to carry.
//
//   const WRegex *bad = re_compile(app_arena(), str_lit("^(nsfw|spam)$"));
//   if (bad && re_match(bad, str_lit("spam"))) hide(post);
//
// **Supports:** literals, `.` (any byte), `*` `+` `?` (greedy), character classes
// `[a-z]` (ranges, the negated `[^a-z]`, a `]` or `-` placed first is itself),
// alternation `|`, groups `()` and `(?:)`, the anchors `^` and `$`, the word
// boundary `\b`, and backslash escapes (`\.` is a literal dot). `\d` `\w` `\s` and
// their negations are the shorthand classes everyone reaches for, so they are here.
//
// **Refuses — by design, not by oversight:** lookahead `(?=…)` `(?!…)`, lookbehind
// `(?<=…)` `(?<!…)`, backreferences `\1`…`\9`, and named groups `(?<name>…)`.
// `re_compile` returns null and `re_error()` names the feature. A list that needed a
// lookahead is a list of alternations wearing a trench coat; rewrite it as one.
//
// `re_match` answers "does the pattern match *anywhere* in `s`" — a search, not a
// full-string test. Anchor with `^` and `$` for an exact test. The matcher is greedy
// and backtracks over quantifier counts and alternation branches; it is not
// POSIX-complete, and a pattern that needs it is a pattern this shelf does not want.
#pragma once

#include <webc/core.h>

typedef struct WRegex WRegex;

// Compile `pattern` into `a`; the result lives in `a` and dies with it. Null on bad
// syntax — `re_error()` then says why, naming the feature if it is one this module
// refuses.
const WRegex *re_compile(Arena *a, str pattern);

// Does `re` match anywhere in `s`? Null `re` matches nothing.
bool re_match(const WRegex *re, str s);

// The last `re_compile` failure, or "" when the last one succeeded. The same shape as
// `js_error()`: a compile that failed has nowhere else to put the reason.
str re_error(void);
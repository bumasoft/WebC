// webc/re.h — the matcher, the syntax it owns, and the four features it refuses.
//
// Every case here is a shape an app's blocklist or filter actually writes, plus the
// refusals the module must make by name (dx spec 2.1). The refusals are the point: a
// pattern that silently half-worked would be worse than one that says no.
#include <webc/re.h>

#include <webc/test.h>

// Compile and match in one breath; the arena outlives the call so the regex does too.
static bool matches(Arena *a, const char *pat, const char *subject) {
  const WRegex *re = re_compile(a, str_lit(pat));
  ASSERT_NOT_NULL(re);
  return re_match(re, str_lit(subject));
}

TEST(literals_and_dot) {
  Arena *a = arena_new(65536);
  ASSERT_TRUE(matches(a, "abc", "xxabcxx"));   // a search, not a full-string test
  ASSERT_FALSE(matches(a, "abc", "abd"));
  ASSERT_TRUE(matches(a, "a.c", "abc"));
  ASSERT_TRUE(matches(a, "a.c", "a c"));
  ASSERT_FALSE(matches(a, "a.c", "ac"));       // . is exactly one character
  arena_destroy(a);
}

TEST(quantifiers_are_greedy_and_backtrack) {
  Arena *a = arena_new(65536);
  ASSERT_TRUE(matches(a, "ab*c", "ac"));       // * is zero or more
  ASSERT_TRUE(matches(a, "ab*c", "abbbc"));
  ASSERT_TRUE(matches(a, "ab+c", "abc"));      // + is one or more
  ASSERT_FALSE(matches(a, "ab+c", "ac"));
  ASSERT_TRUE(matches(a, "ab?c", "ac"));       // ? is zero or one
  ASSERT_TRUE(matches(a, "ab?c", "abc"));
  ASSERT_FALSE(matches(a, "ab?c", "abbc"));
  // the greedy trap: a* takes both a's, then the literal a has none — so it gives one back
  ASSERT_TRUE(matches(a, "a*ab", "aab"));
  arena_destroy(a);
}

TEST(character_classes) {
  Arena *a = arena_new(65536);
  ASSERT_TRUE(matches(a, "[abc]+", "xxaxx"));
  ASSERT_FALSE(matches(a, "[abc]+", "xyz"));
  ASSERT_TRUE(matches(a, "[a-z]+", "Hello"));  // matches the "ello"
  ASSERT_TRUE(matches(a, "[^0-9]+", "abc"));
  ASSERT_FALSE(matches(a, "^[0-9]+$", "abc"));
  ASSERT_TRUE(matches(a, "^[0-9]+$", "42"));
  // a ] or - placed first is itself
  ASSERT_TRUE(matches(a, "[]-]", "]"));
  ASSERT_TRUE(matches(a, "[]-]", "-"));
  arena_destroy(a);
}

TEST(alternation_and_groups) {
  Arena *a = arena_new(65536);
  ASSERT_TRUE(matches(a, "cat|dog", "my cat"));
  ASSERT_TRUE(matches(a, "cat|dog", "a dog"));
  ASSERT_FALSE(matches(a, "cat|dog", "a cow"));
  ASSERT_TRUE(matches(a, "(ab)+", "ababab"));  // a group quantified as a unit
  ASSERT_FALSE(matches(a, "^(ab)+$", "aab"));
  ASSERT_TRUE(matches(a, "^(ab)+$", "abab"));
  ASSERT_TRUE(matches(a, "(?:ab)+", "abab"));  // the non-capturing form is a group too
  arena_destroy(a);
}

TEST(anchors_and_word_boundary) {
  Arena *a = arena_new(65536);
  ASSERT_TRUE(matches(a, "^abc$", "abc"));
  ASSERT_FALSE(matches(a, "^abc$", "xabcx"));
  ASSERT_TRUE(matches(a, "^abc", "abcx"));
  ASSERT_FALSE(matches(a, "^abc", "xabc"));
  ASSERT_TRUE(matches(a, "\\bcat\\b", "the cat"));
  ASSERT_TRUE(matches(a, "\\bcat\\b", "cat!"));
  ASSERT_FALSE(matches(a, "\\bcat\\b", "concatenate"));  // no boundary before the c
  ASSERT_FALSE(matches(a, "\\bcat\\b", "category"));     // no boundary after the t
  arena_destroy(a);
}

TEST(escapes_and_shorthand_classes) {
  Arena *a = arena_new(65536);
  ASSERT_TRUE(matches(a, "a\\.b", "a.b"));     // an escaped metacharacter is a literal
  ASSERT_FALSE(matches(a, "a\\.b", "axb"));
  ASSERT_TRUE(matches(a, "\\d+", "abc123"));
  ASSERT_FALSE(matches(a, "^\\d+$", "abc"));
  ASSERT_TRUE(matches(a, "\\w+", "hi_there"));
  ASSERT_TRUE(matches(a, "\\s", "a b"));
  ASSERT_FALSE(matches(a, "^\\s$", "a"));
  ASSERT_TRUE(matches(a, "\\D", "a"));         // the negated shorthands, too
  ASSERT_FALSE(matches(a, "^\\D$", "5"));
  arena_destroy(a);
}

TEST(an_empty_pattern_matches_everywhere) {
  Arena *a = arena_new(65536);
  ASSERT_TRUE(matches(a, "", ""));
  ASSERT_TRUE(matches(a, "", "anything"));
  arena_destroy(a);
}

TEST(a_null_regex_matches_nothing) {
  ASSERT_FALSE(re_match(nullptr, str_lit("x")));
}

TEST(lookahead_is_refused_by_name) {
  Arena *a = arena_new(65536);
  ASSERT_NULL(re_compile(a, str_lit("(?=x)")));
  ASSERT_STR_CONTAINS(re_error(), "lookahead");
  ASSERT_NULL(re_compile(a, str_lit("(?!x)")));
  ASSERT_STR_CONTAINS(re_error(), "lookahead");
  arena_destroy(a);
}

TEST(lookbehind_is_refused_by_name) {
  Arena *a = arena_new(65536);
  ASSERT_NULL(re_compile(a, str_lit("(?<=x)")));
  ASSERT_STR_CONTAINS(re_error(), "lookbehind");
  ASSERT_NULL(re_compile(a, str_lit("(?<!x)")));
  ASSERT_STR_CONTAINS(re_error(), "lookbehind");
  arena_destroy(a);
}

TEST(backreferences_are_refused_by_name) {
  Arena *a = arena_new(65536);
  ASSERT_NULL(re_compile(a, str_lit("(a)\\1")));
  ASSERT_STR_CONTAINS(re_error(), "backreference");
  arena_destroy(a);
}

TEST(named_groups_are_refused_by_name) {
  Arena *a = arena_new(65536);
  ASSERT_NULL(re_compile(a, str_lit("(?<name>x)")));
  ASSERT_STR_CONTAINS(re_error(), "named group");
  arena_destroy(a);
}

TEST(bad_syntax_is_refused) {
  Arena *a = arena_new(65536);
  ASSERT_NULL(re_compile(a, str_lit("[abc")));     // unterminated class
  ASSERT_NULL(re_compile(a, str_lit("a)")));       // unmatched )
  ASSERT_NULL(re_compile(a, str_lit("(abc")));     // unterminated group
  ASSERT_NULL(re_compile(a, str_lit("*a")));       // a quantifier with nothing to repeat
  ASSERT_NULL(re_compile(a, str_lit("a\\")));      // a trailing backslash
  // a success clears the error
  ASSERT_NOT_NULL(re_compile(a, str_lit("abc")));
  ASSERT_STR_EQ(re_error(), "");
  arena_destroy(a);
}

TEST_MAIN()
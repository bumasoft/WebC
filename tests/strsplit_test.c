// str_split / str_join: the hand-rolled forms these replace underflowed.
//
// The repro the helpers exist for: `rest.n -= at + 1` with `at == rest.n` — an input
// ending in the separator — wraps to SIZE_MAX and the next read SIGBUSes. Every case
// below is a shape that broke a real app's hand-rolled splitter (dx spec 2.3), so the
// behaviour cannot quietly change. str_split appends: each scenario below starts from
// a fresh vector, except where the appending itself is the behaviour under test.
#include <webc/test.h>

TEST(str_split_empty_input_yields_an_empty_vector) {
  Arena *a = arena_new(4096);
  VecStr parts = vec_str_new();
  str_split(a, str_lit(""), str_lit(","), &parts);
  ASSERT_EQ(len(parts), 0);
  str_split(a, str_lit(""), str_lit(""), &parts);
  ASSERT_EQ(len(parts), 0);
  arena_destroy(a);
}

TEST(str_split_keeps_empty_parts_and_the_final_one) {
  Arena *a = arena_new(4096);
  VecStr parts = vec_str_new();
  // the underflow repro: an input ending in the separator
  str_split(a, str_lit("a,"), str_lit(","), &parts);
  ASSERT_EQ(len(parts), 2);
  ASSERT_STR_EQ(*at(parts, 0), "a");
  ASSERT_STR_EQ(*at(parts, 1), "");
  // consecutive separators keep the empties between them — and the split appends:
  // "a,,b" lands at indices 2..4 as "a", "", "b"
  str_split(a, str_lit("a,,b"), str_lit(","), &parts);
  ASSERT_EQ(len(parts), 5);
  ASSERT_STR_EQ(*at(parts, 3), "");
  ASSERT_STR_EQ(*at(parts, 4), "b");
  // a lone separator is two empty parts, not one
  VecStr lone = vec_str_with(a);
  str_split(a, str_lit(","), str_lit(","), &lone);
  ASSERT_EQ(len(lone), 2);
  ASSERT_STR_EQ(*at(lone, 0), "");
  ASSERT_STR_EQ(*at(lone, 1), "");
  arena_destroy(a);
}

TEST(str_split_without_the_separator_is_one_part) {
  Arena *a = arena_new(4096);
  VecStr parts = vec_str_new();
  str_split(a, str_lit("abc"), str_lit(","), &parts);
  ASSERT_EQ(len(parts), 1);
  ASSERT_STR_EQ(*at(parts, 0), "abc");
  // a separator longer than the input matches nowhere: still one part
  VecStr longsep = vec_str_with(a);
  str_split(a, str_lit("ab"), str_lit("abcdef"), &longsep);
  ASSERT_EQ(len(longsep), 1);
  ASSERT_STR_EQ(*at(longsep, 0), "ab");
  // an empty separator matches nowhere either (documented): the whole string is one part
  VecStr emptysep = vec_str_with(a);
  str_split(a, str_lit("abc"), str_lit(""), &emptysep);
  ASSERT_EQ(len(emptysep), 1);
  ASSERT_STR_EQ(*at(emptysep, 0), "abc");
  arena_destroy(a);
}

TEST(str_split_on_a_multi_byte_separator) {
  Arena *a = arena_new(4096);
  // "→" is E2 86 92: the split lands on codepoint boundaries, and joining restores
  // the input byte for byte.
  str arrow = str_lit("a\xe2\x86\x92" "b\xe2\x86\x92" "c");
  VecStr parts = vec_str_with(a);
  str_split(a, arrow, str_lit("\xe2\x86\x92"), &parts);
  ASSERT_EQ(len(parts), 3);
  ASSERT_STR_EQ(*at(parts, 0), "a");
  ASSERT_STR_EQ(*at(parts, 1), "b");
  ASSERT_STR_EQ(*at(parts, 2), "c");
  ASSERT_STR_EQ(str_join(a, &parts, str_lit("\xe2\x86\x92")), "a\xe2\x86\x92" "b\xe2\x86\x92" "c");
  // an ASCII separator cannot match inside a multi-byte character: no ASCII byte
  // occurs inside a UTF-8 sequence, so "a→b" split on "," is one part.
  VecStr ascii = vec_str_with(a);
  str_split(a, str_lit("a\xe2\x86\x92" "b"), str_lit(","), &ascii);
  ASSERT_EQ(len(ascii), 1);
  ASSERT_STR_EQ(*at(ascii, 0), "a\xe2\x86\x92" "b");
  arena_destroy(a);
}

TEST(str_join_is_the_exact_inverse_of_str_split) {
  Arena *a = arena_new(4096);
  VecStr parts = vec_str_new();
  // empty vector: the empty string, not a crash and not a separator
  ASSERT_STR_EQ(str_join(a, &parts, str_lit(",")), "");
  str_split(a, str_lit("one,two,three"), str_lit(","), &parts);
  ASSERT_STR_EQ(str_join(a, &parts, str_lit(",")), "one,two,three");
  // a different separator joins the same parts
  ASSERT_STR_EQ(str_join(a, &parts, str_lit(" | ")), "one | two | three");
  // an empty separator concatenates
  ASSERT_STR_EQ(str_join(a, &parts, str_lit("")), "onetwothree");
  // one part: no separator at all, even when the source had a trailing one
  VecStr one = vec_str_with(a);
  str_split(a, str_lit("solo,"), str_lit(","), &one);
  ASSERT_EQ(len(one), 2);
  VecStr first = vec_str_with(a);
  push(first, *at(one, 0));
  ASSERT_STR_EQ(str_join(a, &first, str_lit(",")), "solo");
  arena_destroy(a);
}

TEST_MAIN()

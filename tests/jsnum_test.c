// js-num: the two spellings of a number a view and the browser half have to agree on
// (dx 3.35). The table is generated from Node — `tests/fixtures/js-num.jsonl`, one
// `String(n)` / `toFixed(d)` per line with the double's exact bits — so the expectation is
// the language's own answer rather than this side's opinion of it.
//
// The bits, not a decimal literal: JSON has one spelling for -0 and none for NaN, and a
// value that cannot be written back exactly would make the fixture a lossy copy of the thing
// under test.
#include <string.h>

#include <webc/test.h>

// The fixture, embedded: a test that reads a file has a path dependency, and a fixture that
// is compiled in cannot go missing.
static const char js_num_jsonl[] = {
#embed "fixtures/js-num.jsonl"
    , 0 };

static double bits_to_double(const char *hex) {
  u64 bits = 0;
  for (const char *p = hex; *p && *p != '"'; p++) {
    u64 d;
    if (*p >= '0' && *p <= '9') d = (u64)(*p - '0');
    else if (*p >= 'a' && *p <= 'f') d = (u64)(*p - 'a' + 10);
    else continue;
    bits = (bits << 4) | d;
  }
  double v;
  memcpy(&v, &bits, sizeof v);
  return v;
}

// Pull `"key":` out of one fixture line: the value, still quoted for a string. Returns the
// length written to `out`, and 0 when the key is not there.
static size_t field(const char *line, const char *key, char *out, size_t cap) {
  size_t kl = strlen(key);
  const char *p = line;
  while ((p = strstr(p, key))) {
    if (p != line && p[-1] == '"' && p[kl] == '"' && p[kl + 1] == ':') break;
    p += kl;
  }
  if (!p) return 0;
  p += kl + 2;
  bool quoted = *p == '"';
  if (quoted) p++;
  size_t n = 0;
  while (*p && n + 1 < cap && *p != (quoted ? '"' : ',') && *p != '\n' && *p != '}')
    out[n++] = *p++;
  out[n] = 0;
  return n;
}

TEST(the_number_table_is_the_language_s_own_answers) {
  i32 num_n = 0, fixed_n = 0;
  const char *line = js_num_jsonl;
  while (*line) {
    const char *eol = strchr(line, '\n');
    size_t len = eol ? (size_t)(eol - line) : strlen(line);
    char buf[256];
    if (len && len < sizeof buf) {
      memcpy(buf, line, len);
      buf[len] = 0;
      char bits[32], want[64], dfield[8];
      if (field(buf, "bits", bits, sizeof bits)) {
        double v = bits_to_double(bits);
        field(buf, "s", want, sizeof want);
        if (field(buf, "k", dfield, sizeof dfield) && strcmp(dfield, "num") == 0) {
          // String(n): the shortest digits that round-trip, in ECMAScript's own shape
          ASSERT_STR_EQ(fmt_js_num(v), want);
          num_n++;
        }
        char dbuf[8];
        if (field(buf, "d", dbuf, sizeof dbuf)) {
          ASSERT_STR_EQ(fmt_js_fixed(v, atoi(dbuf)), want);
          fixed_n++;
        }
      }
    }
    if (!eol) break;
    line = eol + 1;
  }
  ASSERT_TRUE(num_n >= 20);   // the fixture is the point: a shrunk table is a weakened test
  ASSERT_TRUE(fixed_n >= 15);
}

TEST(the_specials_are_the_language_s_words) {
  // A view that prints `nan` and a browser that prints `NaN` is a diff nobody can explain.
  ASSERT_STR_EQ(fmt_js_num(0.0 / 0.0), "NaN");
  ASSERT_STR_EQ(fmt_js_num(1.0 / 0.0), "Infinity");
  ASSERT_STR_EQ(fmt_js_num(-1.0 / 0.0), "-Infinity");
  ASSERT_STR_EQ(fmt_js_num(-0.0), "0");
  ASSERT_STR_EQ(fmt_js_fixed(-0.0, 2), "0.00");
}

TEST(an_integer_is_never_written_as_a_float) {
  // The friction the item is about: `%.17g` would answer 1.0000000000000000e+00 here, and a
  // `%g` answers 1e+06 for a million.
  ASSERT_STR_EQ(fmt_js_num(1.0), "1");
  ASSERT_STR_EQ(fmt_js_num(1000000.0), "1000000");
  ASSERT_STR_EQ(fmt_js_num(1e20), "100000000000000000000");
  ASSERT_STR_EQ(fmt_js_num(-42.0), "-42");
  ASSERT_STR_EQ(fmt_js_fixed(9.995, 2), "9.99"); // the double is 9.9949999…, as in JS
}

TEST(the_thresholds_are_the_language_s_thresholds) {
  ASSERT_STR_EQ(fmt_js_num(1e21), "1e+21");
  ASSERT_STR_EQ(fmt_js_num(1e-7), "1e-7");
  ASSERT_STR_EQ(fmt_js_num(1e-6), "0.000001");
  ASSERT_STR_EQ(fmt_js_num(1.5e-7), "1.5e-7");
  ASSERT_STR_EQ(fmt_js_num(-1.25e21), "-1.25e+21");
}

TEST(fixed_rounds_halves_away_from_zero_and_keeps_every_digit) {
  ASSERT_STR_EQ(fmt_js_fixed(0.25, 1), "0.3");  // printf("%.1f", 0.25) says 0.2
  ASSERT_STR_EQ(fmt_js_fixed(-0.25, 1), "-0.3");
  ASSERT_STR_EQ(fmt_js_fixed(2.5, 0), "3");
  ASSERT_STR_EQ(fmt_js_fixed(-2.5, 0), "-3");
  ASSERT_STR_EQ(fmt_js_fixed(1, 3), "1.000");
  ASSERT_STR_EQ(fmt_js_fixed(0.004, 2), "0.00");
  ASSERT_STR_EQ(fmt_js_fixed(0.004, 4), "0.0040");
}
TEST_MAIN()

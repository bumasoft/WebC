// dx9: the silent failures only a rendered page could catch.
//
// Every case here is a bug from a real port that passed the build, the lint, the
// consistency walk and the unit tests, and only showed up in a browser:
//
//   - a checkbox that arrived unchecked and then would not toggle                (3.10, 3.11)
//   - an option written `selected="0"` that won the select anyway                (3.12)
//   - a placeholder `<div class="empty">` that a card was patched into           (3.14)
//   - `js_str` returning a slice, so `== "RETIRE"` never matched                 (3.1)
// unistd.h first: webc/test.h pulls in task.h, whose `select` macro would otherwise
// rewrite the select() declaration in the unistd.h include that follows.
#include <sys/socket.h> // before the framework headers: dom.h's `bind` macro collides with bind(2)
#include <unistd.h>

#include <webc/host.h> // self_path / query_param_in: the address, read without a browser
#include <webc/test.h>

// ---------------------------------------------------------------- properties (3.10, 3.11)

state(bool, on, false);
static void checkbox_view(WBuild *b) {
  (void)b;
  el("input") {
    type_("checkbox");
    checked(get(on));
  }
}

// The same control with the property gone: what a view that stops writing `checked` renders.
static void bare_checkbox_view(WBuild *b) {
  (void)b;
  el("input") { type_("checkbox"); }
}

TEST(a_checkbox_is_a_property_and_travels_in_both_directions) {
  set(on, true);
  WComponent c;
  wcomp_init(&c, nullptr);
  wcomp_render(&c, checkbox_view);
  // The first paint is an op like any other, and it is `prop`, not `attr`: an attribute
  // cannot move `el.checked` once the browser has seen a script write, which is why the
  // attribute spelling toggled once and then stopped.
  ASSERT_STR_CONTAINS(buf_str(&c.cmds.b), "prop 1 checked true");
  ASSERT_TRUE(!str_contains(buf_str(&c.cmds.b), str_lit("attr 1 checked")));

  buf_reset(&c.cmds.b);
  set(on, false);
  wcomp_render(&c, checkbox_view);
  // …and false is a value, not an absence: `checked(false)` used to write nothing at all,
  // so the box kept whatever the last render had put there.
  ASSERT_STR_CONTAINS(buf_str(&c.cmds.b), "prop 1 checked false");
  wcomp_destroy(&c);
}

TEST(a_property_the_render_stopped_writing_falls_back_in_the_applier) {
  set(on, true);
  WComponent c;
  wcomp_init(&c, nullptr);
  wcomp_render(&c, checkbox_view);
  buf_reset(&c.cmds.b);
  wcomp_render(&c, bare_checkbox_view);
  str patch = buf_str(&c.cmds.b);
  ASSERT_STR_CONTAINS(patch, "attrs-clear 1");
  // Without the `!` op the box keeps the previous run's state: the attribute it was cleared
  // with is not where checkedness lives.
  ASSERT_STR_CONTAINS(patch, "prop 1 checked !");
  wcomp_destroy(&c);
  set(on, false);
}

TEST(the_ssr_half_still_writes_the_attribute_that_makes_a_checkbox_checked) {
  set(on, true);
  WComponent c;
  wcomp_init(&c, nullptr);
  str html = wcomp_html(&c, checkbox_view);
  // A page that never hydrates still has to show a checked box, and the '#' prefix that
  // carries the property must not reach the document.
  ASSERT_STR_CONTAINS(html, " checked");
  ASSERT_TRUE(!str_contains(html, str_lit("#checked")));
  wcomp_destroy(&c);
  set(on, false);
}

// ---------------------------------------------------------------- attr_b (3.12)

static void option_view(WBuild *b) {
  (void)b;
  el("select") {
    el("option") {
      value_("a");
      attr_b("selected", false);
      text("a");
    }
    el("option") {
      value_("b");
      attr_b("selected", true);
      text("b");
    }
  }
}

TEST(attr_b_is_absent_when_false_and_present_when_true) {
  WComponent c;
  wcomp_init(&c, nullptr);
  str html = wcomp_html(&c, option_view);
  // `selected="0"` is a *present* attribute, and a present `selected` is a selected option:
  // the first option won the select whatever the view meant.
  ASSERT_TRUE(!str_contains(html, str_lit("selected=\"0\"")));
  ASSERT_TRUE(!str_contains(html, str_lit("selected=\"false\"")));
  ASSERT_STR_CONTAINS(html, "selected");
  wcomp_destroy(&c);
}

// ---------------------------------------------------------------- the shape report (3.14)

state(i32, mode, 0);
static void shape_view(WBuild *b) {
  (void)b;
  el("ul") {
    id_("grid");
    if (get(mode) == 0) {
      el("div") {
        class_("empty");
        text("nothing yet");
      }
    } else {
      el("div") {
        class_("card");
        el("h2") { text("a"); }
        el("p") { text("b"); }
      }
    }
  }
}

// The diagnostic is the observable. The tree it came from looks fine from outside — the
// card keeps the placeholder's node, gets its children, and every gate stays green — which
// is exactly why it has to be said on stderr.
static int cap_saved = -1, cap_read = -1;
static void capture_begin(void) {
  int pfd[2];
  cap_saved = dup(2);
  if (pipe(pfd) != 0 || dup2(pfd[1], 2) < 0) return;
  close(pfd[1]);
  cap_read = pfd[0];
}
static str capture_end(void) {
  static char buf[8192];
  fflush(stderr);
  if (cap_saved >= 0) {
    dup2(cap_saved, 2);
    close(cap_saved);
    cap_saved = -1;
  }
  if (cap_read < 0) return (str){buf, 0};
  size_t n = 0;
  ssize_t r;
  while ((r = read(cap_read, buf + n, sizeof(buf) - 1 - n)) > 0) n += (size_t)r;
  close(cap_read);
  cap_read = -1;
  return (str){buf, n};
}

TEST(a_placeholder_patched_into_content_is_reported) {
  set(mode, 0);
  WComponent c;
  wcomp_init(&c, nullptr);
  wcomp_render(&c, shape_view);
  set(mode, 1);
  capture_begin();
  wcomp_render(&c, shape_view);
  str said = capture_end();
  ASSERT_STR_CONTAINS(said, "div.empty");
  ASSERT_STR_CONTAINS(said, "div.card");
  ASSERT_STR_CONTAINS(said, "for_each");
  wcomp_destroy(&c);
  set(mode, 0);
}

// The quiet case matters more than the loud one: an ordinary class change on the same kind
// of element (`.chip.ok` -> `.chip.bad`) must say nothing, or the diagnostic becomes noise
// and gets turned off in a week.
state(bool, bad, false);
static void chip_view(WBuild *b) {
  (void)b;
  el("span") {
    class_(get(bad) ? "chip bad" : "chip ok");
    el("b") { text("s"); }
    text("x");
  }
}

TEST(a_modifier_on_the_same_kind_of_element_says_nothing) {
  WComponent c;
  wcomp_init(&c, nullptr);
  wcomp_render(&c, chip_view);
  set(bad, true);
  capture_begin();
  wcomp_render(&c, chip_view);
  str said = capture_end();
  ASSERT_EQ((int)said.n, 0);
  wcomp_destroy(&c);
  set(bad, false);
}

// ---------------------------------------------------------------- js_str (3.1)

TEST(js_str_is_terminated_so_equality_is_the_next_thing_that_works) {
  WJs r = wc_js_decode(wc_arena_get(), str_lit("\"RETIRE\""));
  str w = js_str(r, "");
  ASSERT_EQ((int)w.n, 6);
  // The byte after the value is the closing quote in the decode buffer; a `str` that points
  // there compares unequal to "RETIRE" and prints as `RETIRE"`, and nothing about the type
  // says which one you have.
  ASSERT_EQ((int)(unsigned char)w.p[w.n], 0);
  ASSERT_TRUE(str_eq_c(w, "RETIRE"));
  ASSERT_TRUE(strcmp(w.p, "RETIRE") == 0); // the C-string comparison now agrees
}

TEST(js_str_of_a_number_is_still_numeric_text) {
  WJs r = wc_js_decode(wc_arena_get(), str_lit("42"));
  str w = js_str(r, "");
  ASSERT_TRUE(str_eq_c(w, "42"));
  ASSERT_EQ((int)w.p[w.n], 0);
}
TEST_MAIN()

// ---------------------------------------------------------------- the two coercion macros (3.2)

TEST(both_coercions_take_both_types) {
  str s = str_lit("bytes");
  // WC_STR: anything → the byte view. WC_TEXT: anything → the C string. Named after the
  // types, not after the direction: the old single macro errors in one direction only, and
  // the error names neither the fix nor the other door.
  Text t = WC_TEXT(s);
  ASSERT_TRUE(strcmp(t, "bytes") == 0);
  str back = WC_STR(t);
  ASSERT_TRUE(str_eq(back, s));
  ASSERT_TRUE(str_eq_c(WC_STR("literal"), "literal"));
  // …and the older spelling keeps working (D10's shim policy).
  ASSERT_TRUE(str_eq(WC_AS_STR("literal"), str_lit("literal")));
}

// ---------------------------------------------------------------- static string tables (3.3)

WC_STRLIST(FRAMES, "m5", "m15", "h1", "d1");
static const str ONE[2] = {WC_SLIT("mid"), WC_SLIT("opposite")};

TEST(a_static_table_of_str_literals_is_one_line) {
  ASSERT_EQ(FRAMES.n, 4);
  ASSERT_TRUE(str_eq_c(FRAMES.at[1], "m15"));
  ASSERT_EQ((int)FRAMES.at[1].n, 3);
  // the same literal in a hand-written array: `{"mid", "opposite"}` reads as four fields
  // and fails with "incompatible pointer to integer conversion initializing 'size_t'"
  ASSERT_TRUE(str_eq_c(ONE[0], "mid"));
  ASSERT_TRUE(str_eq_c(ONE[1], "opposite"));
}

// ---------------------------------------------------------------- buffer views (3.6)

static size_t codec_reads(Bytes b) {
  size_t sum = 0;
  for (size_t i = 0; i < b.n; i++) sum += (unsigned char)b.p[i];
  return sum;
}

TEST(a_buffer_reads_as_bytes_without_a_cast) {
  Buf b;
  buf_init(&b, nullptr, 16);
  buf_puts(&b, "AB");
  ASSERT_EQ((int)buf_view(&b).n, 2);
  ASSERT_TRUE(str_eq_c(buf_view(&b), "AB"));
  // the codec shape: a function that takes Bytes gets one, with -Wpointer-sign on
  ASSERT_EQ((int)codec_reads(buf_bytes(&b)), 'A' + 'B');
  buf_free(&b);
}

// ---------------------------------------------------------------- allocation lifetime (3.7)

TEST(wc_alloc_owned_survives_the_arena_it_was_made_in) {
  Arena *a = arena_new(4096);
  Arena *prev = wc_arena_swap(a);
  void *held = wc_alloc_owned_zero(sizeof(i64));
  *(i64 *)held = 42;
  void *scoped = wc_alloc_zero(sizeof(i64));
  ASSERT_NOT_NULL(scoped);
  wc_arena_swap(prev);
  arena_destroy(a);
  // the owned block is still there after the arena is gone, which is the whole point:
  // the request-lifetime allocation next to it is not.
  ASSERT_EQ((int)*(i64 *)held, 42);
  wm_free(held);
}

// ---------------------------------------------------------------- text() arity (3.13)

static void wide_text_view(WBuild *b) {
  (void)b;
  el("p") {
    // thirteen arguments: the shape that used to say `WC_TEXT_8 undeclared`
    text("%s %s %s %s %s %s %s %s %s %s %s %s %s", "a", "b", "c", "d", "e", "f", "g", "h", "i", "j",
         "k", "l", "m");
  }
}

TEST(text_takes_more_than_seven_arguments) {
  WComponent c;
  wcomp_init(&c, nullptr);
  str html = wcomp_html(&c, wide_text_view);
  ASSERT_STR_CONTAINS(html, "a b c d e f g h i j k l m");
  wcomp_destroy(&c);
}

// ---------------------------------------------------------------- reading the address (3.18)

TEST(query_param_matches_a_whole_name_and_decodes) {
  // `?token=` must not match `?csrf_token=` — the bug every hand-rolled version has
  str q = str_lit("?csrf_token=zzz&token=aw%2Dlocal&x=1");
  ASSERT_TRUE(str_eq_c(query_param_in(q, "token", str_lit("")), "aw-local"));
  ASSERT_TRUE(str_eq_c(query_param_in(q, "x", str_lit("")), "1"));
  ASSERT_TRUE(str_eq_c(query_param_in(q, "missing", str_lit("dflt")), "dflt"));
  // a bare flag, and a query with no leading '?'
  ASSERT_TRUE(str_eq_c(query_param_in(str_lit("?a&token=t"), "a", str_lit("x")), ""));
  ASSERT_TRUE(str_eq_c(query_param_in(str_lit("token=t"), "token", str_lit("")), "t"));
  // `+` is a space in a query, which is what every hand-written parser forgets
  ASSERT_TRUE(str_eq_c(query_param_in(str_lit("?q=two+words"), "q", str_lit("")), "two words"));
}

// ---------------------------------------------------------------- stream writes (3.20)

TEST(a_stream_write_ends_when_the_peer_never_reads) {
  // The abandoned tab: its socket is open, nothing drains it, and every keepalive used to park
  // a worker for the 30 s an ordinary response allows. Five of them took a real engine down to
  // `server stalled served=122 inflight=1` (dx spec 3.20).
  int fds[2];
  ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
  wfd_nonblock(fds[0]);
  wc_stream_write_ms_set(50);
  static char big[1 << 20];
  memset(big, 'x', sizeof big);
  Response r = {0};
  r.sock = fds[0];
  i64 before = wc_stream_stalls();
  i64 t0 = (i64)wc_time_ms();
  bool ok = true;
  // A megabyte per frame over a socket nobody reads fills the kernel buffer in a few frames.
  for (i32 i = 0; i < 64 && ok; i++) ok = webc_stream_write(&r, (str){big, sizeof big});
  i64 took = (i64)wc_time_ms() - t0;
  ASSERT_TRUE(!ok);                       // the write gave up
  ASSERT_TRUE(took < 2000);               // in its own deadline, not the 30 s park
  ASSERT_TRUE(wc_stream_stalls() > before);
  close(fds[0]);
  close(fds[1]);
  wc_stream_write_ms_set(2000);
}

TEST(cookie_text_is_the_terminated_door_and_cookie_is_the_slice) {
  // `cookie()` returns a str — the header's own bytes, which end where the cookie does, not
  // where a NUL happens to be. `Text t = cookie("aw_token")` therefore did not compile, and
  // the name reads as if it would. Both doors, one copy between them.
  WHeader h[1] = {{.name = str_lit("cookie"), .value = str_lit("theme=dark; aw_token=abc123; x=1")}};
  Request r = {0};
  r.headers = h;
  r.nheaders = 1;
  str hv = req_header(&r, "cookie");
  ASSERT_TRUE(hv.n > 0);                                       // the header is found
  str ck = req_cookie(&r, "aw_token");
  ASSERT_TRUE(ck.n > 0);                                       // and the cookie inside it
  webc_req_bind(&r);                                           // cookie_text() is a handler macro
  ASSERT_STR_EQ(cookie_text("aw_token"), "abc123");            // terminated, a C string
  ASSERT_TRUE(str_eq(req_cookie(&r, "theme"), str_lit("dark"))); // the slice, no copy
  ASSERT_STR_EQ(cookie_text("missing"), "");                   // absent is empty, never null
  webc_req_unbind();
  ASSERT_TRUE(req_cookie(&r, "missing").p != nullptr);         // and the slice is printable too
}

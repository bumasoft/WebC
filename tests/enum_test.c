// WEBC_ENUM: a closed set as a model field — an int in the struct, its name in
// JSON, forms and SQL text, and a request that sends a stranger is a 422 naming
// the field (written while turning Flowdeck's hand-rolled lanes into a field).
//
// The second half of this file is dx spec 1.2: the collision diagnostic and
// WEBC_ENUM_PREFIXED. The registry has no query hook — the diagnostic *is* the
// observable — so the collision test captures what wc_enum_register writes to
// stderr, which is the same path the boot constructor rides.
// unistd.h first: webc/test.h pulls in task.h, whose `select` macro would otherwise
// rewrite the select() declaration in the unistd.h include that follows.
#include <unistd.h>

#include <webc/test.h>

WEBC_ENUM(Lane, backlog, todo, doing, done)
WEBC_MODEL(Card, (id, i64, .pk = true),
                  (lane, Lane, .required = true),
                  (title, Text, .required = true, .max = 40))
WEBC_MODEL_INTERNAL(Card)

TEST(the_generated_helpers) {
  ASSERT_EQ(Lane_index(str_lit("doing")), 2);
  ASSERT_EQ(Lane_index(str_lit("limbo")), -1);
  ASSERT_TRUE(Lane_ok(str_lit("backlog")));
  ASSERT_STR_EQ(Lane_name(3), "done");
  ASSERT_STR_EQ(Lane_name(99), "");
}

TEST(json_round_trips_by_name) {
  Card c = {.id = 1, .lane = 2, .title = "a"};
  str json = model_to_json(nullptr, Card_modelof(), &c);
  ASSERT_STR_CONTAINS(json, "\"lane\":\"doing\"");

  Card back;
  Arena *a = arena_new(4096);
  ASSERT_TRUE(model_read_json_val(a, Card_modelof(),
                                  json_parse(a, json).v, &back));
  ASSERT_EQ(back.lane, 2); // Lane_doing
  arena_destroy(a);
}

TEST(a_stranger_is_a_422_naming_the_field) {
  Arena *a = arena_new(4096);
  Card bad = {0};
  JParse p = json_parse(a, str_lit("{\"lane\":\"limbo\",\"title\":\"x\"}"));
  WModelParse r = model_from_json_val(a, Card_modelof(), p.v, &bad);
  ASSERT_FALSE(r.ok);                       // the parse itself refuses the stranger
  ASSERT_TRUE(r.errs.n >= 1);
  ASSERT_STR_EQ(r.errs.items[0].field, "lane");
  arena_destroy(a);
}

TEST(forms_speak_the_name_too) {
  Arena *a = arena_new(4096);
  Card c;
  WModelParse r = model_from_form(a, Card_modelof(), str_lit("lane=done&title=x"), &c);
  ASSERT_TRUE(r.ok);
  ASSERT_EQ(c.lane, 3);
  arena_destroy(a);
}

// ---------------------------------------------------------------- collisions (dx 1.2)

// What wc_enum_register writes to stderr while it runs. The registry is a static
// table with no accessor, and the boot constructor calls the same function, so
// stderr around a direct registration is the observable the diagnostic exists to
// produce — capturing it asserts the registration path detects the collision, not
// a copy of the check.
static str capture_register(const WEnumDesc *e) {
  int saved = dup(2);
  int pfd[2];
  if (pipe(pfd) != 0 || dup2(pfd[1], 2) < 0) return str_lit("");
  close(pfd[1]);
  wc_enum_register(e);
  fflush(stderr);
  dup2(saved, 2);
  close(saved);
  static char buf[4096];
  size_t n = 0;
  ssize_t r;
  while ((r = read(pfd[0], buf + n, sizeof(buf) - 1 - n)) > 0) n += (size_t)r;
  close(pfd[0]);
  return (str){ buf, n };
}

TEST(enum_member_collisions_warn_at_registration) {
  static const char *const names[] = { "dupmember", "alone" };
  static const WEnumDesc dup_a = { .name = "DupA", .n = 2, .names = names };
  static const WEnumDesc dup_b = { .name = "DupB", .n = 2, .names = names };

  // the same enum seen twice is the same enum (a header expands once per TU):
  // registering it again is silent
  ASSERT_EQ(capture_register(&dup_a).n, 0);

  // a second enum sharing the member name: the warning names both enums and the
  // member — a warning, not an error, because existing apps must keep building
  str warn = capture_register(&dup_b);
  ASSERT_STR_CONTAINS(warn, "dupmember");
  ASSERT_STR_CONTAINS(warn, "DupA");
  ASSERT_STR_CONTAINS(warn, "DupB");
}

// ---------------------------------------------------------------- WEBC_ENUM_PREFIXED (dx 1.2)
//
// Two enums whose C names would collide as bare identifiers (both want a
// `system`-shaped vocabulary) share one translation unit here: the prefix is what
// lets them. The wire names stay bare — the stored and JSON value is the bare
// name, so adopting the prefix changes no stored value.
WEBC_ENUM_PREFIXED(Status, Status, system, open, closed)
WEBC_ENUM_PREFIXED(Window, Window, running, idle)

WEBC_MODEL(PrefCard, (id, i64, .pk = true),
                  (state, Status, .required = true))
WEBC_MODEL_INTERNAL(PrefCard)

TEST(prefixed_enums_namespace_the_c_names) {
  // the C names are prefixed: both enums compile in one TU, and the helpers are
  // generated under the prefix
  ASSERT_EQ(Status_system, 0);
  ASSERT_EQ(Status_closed, 2);
  ASSERT_EQ(Window_running, 0);
  ASSERT_EQ(Window_idle, 1);
  ASSERT_STR_EQ(Status_name(Status_open), "open");
  ASSERT_STR_EQ(Window_name(Window_running), "running");
}

TEST(prefixed_enums_keep_the_wire_names_bare) {
  // the wire name is the bare member: lookup, storage and JSON all speak it
  ASSERT_EQ(Status_index(str_lit("system")), 0);
  ASSERT_EQ(Status_index(str_lit("Status_system")), -1);
  ASSERT_TRUE(Status_ok(str_lit("closed")));

  PrefCard c = { .id = 1, .state = Status_system };
  str json = model_to_json(nullptr, PrefCard_modelof(), &c);
  ASSERT_STR_CONTAINS(json, "\"state\":\"system\"");

  PrefCard back;
  Arena *a = arena_new(4096);
  ASSERT_TRUE(model_read_json_val(a, PrefCard_modelof(),
                                  json_parse(a, json).v, &back));
  ASSERT_EQ(back.state, Status_system);
  // and a bare wire name parses into the prefixed enum
  JParse p = json_parse(a, str_lit("{\"state\":\"closed\"}"));
  ASSERT_TRUE(model_from_json_val(a, PrefCard_modelof(), p.v, &back).ok);
  ASSERT_EQ(back.state, Status_closed);
  arena_destroy(a);
}

TEST_MAIN()

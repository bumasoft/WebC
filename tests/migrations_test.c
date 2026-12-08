// Migrations run outside any request, and the runner must leave the pool the way it
// found it. Finding #11: `db_begin` pins a session and `tx_end` leaves it pinned by
// design — for a request, which reuses it. Outside a request nothing ever released it,
// so the pool's one token stayed taken for the life of the process, and a suite that
// read the database directly after a request starved on a connection the migrations
// were only borrowing. The workaround this retires: `db_session_release()` in
// `TEST_SETUP` after `db_default()`.
#include <webc/test.h>

WEBC_MODEL(Widget, (id, i64, .pk = true), (name, Text, .required = true))

static const WMig WIDGET_MIGS[] = {
    {"0001_widgets.sql",
     "create table widgets (id integer primary key autoincrement, name text not null)"},
};

static WDB *g_db;

static void boot(void);
TEST_SETUP(boot);
static void boot(void) {
  g_db = db_open("sqlite::memory:");
  db_set_default(g_db);
  // The app's boot runs its migrations exactly the way an app does — and there is no
  // db_session_release() below, or anywhere in this suite: that is the point.
  ASSERT_TRUE(migrations_apply_embedded(g_db, WIDGET_MIGS, 1));
}

POST("/mig/widgets") {
  Widget w = {.name = "from a request"};
  if (!db_save(Widget, &w)) return res_empty(500);
  return res_text(201, str_lit("saved"));
}

TEST(the_migration_runner_leaves_no_session_pinned) {
  // The friction log's own confirmation: `db_session_current()` was non-null at the
  // first line of the first test — the runner's session held the pool's only token.
  ASSERT_NULL(db_session_current());
}

TEST(a_direct_read_after_a_request_needs_no_release_in_setup) {
  Response r = webc_test_request_ex("POST", "/mig/widgets", nullptr, nullptr, 0);
  ASSERT_EQ(r.status, 201);
  // The direct read, with no session of this task's and no release anywhere: the pool
  // must hand the connection over.
  ASSERT_DB_COUNT(Widget, 1);
  ASSERT_DB_ONE(Widget, name, str_lit("from a request"));
}

// ---------------------------------------------------------------- select_wait tells the truth
//
// With no running task there is nothing to park, and `select_wait` used to answer
// SELECT_TIMEOUT instantly — so a taskless DB read reported "no free connection after
// 5000 ms" for a wait of 0.00 s. It now polls until the deadline, the way wchan_send
// and wchan_recv already do for the taskless case.

static atomic(bool) g_holds;

static void hold_the_connection(void *arg) {
  (void)arg;
  ASSERT_TRUE(db_begin(g_db));       // takes the pool's only token
  atomic_store(&g_holds, true);
  wg_sleep_ms(1500);                 // long enough that a read starting now must wait
  db_session_release();              // ...and gives it back
  atomic_store(&g_holds, false);
}

TEST(a_taskless_read_waits_for_the_connection_instead_of_lying) {
  i64 before = db_count(Widget);
  task_async(hold_the_connection, nullptr);
  for (int i = 0; i < 1000 && !atomic_load(&g_holds); i++) time_sleep_ms(5);
  ASSERT_TRUE(atomic_load(&g_holds)); // the token is taken; the channel is empty
  // The main thread has no task of its own: this read must poll until the deadline and
  // pick the connection up when the holder lets go. On the old shape it failed here,
  // instantly, with a timeout message about a wait that never happened.
  ASSERT_EQ(db_count(Widget), before);
}

TEST_MAIN()
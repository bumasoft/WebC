// The worker is a task, and the task is the documented entry point: `job_worker(n)` in
// main(), after boot, with no socket and no request. This suite exists in its own file
// because a worker task never ends — sharing a binary with tests that drive `wc_job_tick()`
// by hand would let it steal their jobs.
#include <webc/test.h>
#include <webc/jobs.h>

// The run counter is read by the test thread while the worker task increments it.
static atomic(int) g_runs;

WEBC_JOB(worker_counts) {
  atomic_fetch_add(&g_runs, 1);
}

static void boot(void);
TEST_SETUP(boot);
static void boot(void) {
  db_set_default(db_open("sqlite::memory:"));
  wc_job_install();
}

TEST(a_worker_task_runs_a_queued_job_without_a_socket) {
  wc_job_worker(1); // the old shape spawned a NULL function pointer: SIGSEGV at boot
  ASSERT_TRUE(worker_counts_do());
  // The worker polls every 500 ms; give it a few seconds. The queue empties only once
  // the row is claimed, run *and* marked done, so polling on it is the race-free wait.
  for (int i = 0; i < 300 && wc_job_pending() > 0; i++) time_sleep_ms(10);
  ASSERT_EQ(atomic_load(&g_runs), 1);
  ASSERT_EQ(wc_job_pending(), 0);
}

TEST_MAIN()
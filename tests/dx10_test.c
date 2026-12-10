// dx10: round 4 — the shapes a port kept writing by hand, and the ones it got wrong
// because the framework did not say.
//
// Every case here is a friction from a real 6k-line port, turned into the thing that fails
// if it comes back: a loop over a `Vec` that reads through a pointer nobody set, a queue
// that drops a frame without a word, a task arena that grows with the uptime, a declaration
// that only has one spelling.
#include <webc/test.h>

// ---------------------------------------------------------------- VEC_FOREACH (4.13)

WEBC_MODEL(Dx10Num, (id, i64, .pk = true))
Vec(Dx10Num);
typedef VecDx10Num Nums;

TEST(vec_foreach_walks_a_value_in_order) {
  Nums v = VecDx10Num_with(nullptr);
  for (i64 i = 1; i <= 3; i++) push(v, ((Dx10Num){.id = i}));
  i64 sum = 0;
  i32 seen = 0;
  VEC_FOREACH(&v, Dx10Num, it) {
    sum += it->id;
    seen++;
  }
  ASSERT_EQ(seen, 3);
  ASSERT_EQ((int)sum, 6);
  VEC_FOREACH_I(&v, Dx10Num, it, idx) {
    ASSERT_EQ((int)it->id, idx + 1);
  }
}

TEST(vec_foreach_over_an_empty_vector_does_nothing) {
  // An empty Vec has no storage at all: `.at` is null, and a loop that dereferences it
  // first would segfault on the one case every caller has on the first frame.
  Nums empty = {0};
  i32 runs = 0;
  VEC_FOREACH(&empty, Dx10Num, it) {
    (void)it;
    runs++;
  }
  VEC_FOREACH_I(&empty, Dx10Num, it, idx) {
    (void)it;
    (void)idx;
    runs++;
  }
  ASSERT_EQ(runs, 0);
}

// ---------------------------------------------------------------- WRing (4.14)

TEST(ring_keeps_order_and_counts_what_did_not_fit) {
  WRing q;
  wring_init(&q, 4, 16);
  ASSERT_EQ(wring_len(&q), 0);
  for (i32 i = 0; i < 4; i++) {
    char msg[8];
    i32 n = snprintf(msg, sizeof msg, "f%lld", (long long)i);
    ASSERT_TRUE(wring_push(&q, msg, n)); // four slots, four frames
  }
  ASSERT_EQ(wring_len(&q), 4);
  // A fifth frame does not fit, and the failure is visible instead of silent. The old
  // hand-written ring in the port dropped nine of them and said nothing.
  char extra[] = "f4";
  ASSERT_TRUE(!wring_push(&q, extra, 2));
  ASSERT_EQ(wring_dropped(&q), 1);
  ASSERT_EQ(wring_len(&q), 4);

  char buf[16];
  i32 n = wring_pop(&q, buf, sizeof buf);
  ASSERT_EQ(n, 2);
  ASSERT_TRUE(memcmp(buf, "f0", 2) == 0); // FIFO: the first in is the first out
  ASSERT_EQ(wring_dropped(&q), 1);        // and the counter is not cleared by a pop
  wring_free(&q);
}

TEST(ring_refuses_a_frame_bigger_than_a_slot) {
  WRing q;
  wring_init(&q, 2, 8);
  char big[32] = {0};
  // n > cap - 4 cannot be stored, and it is counted rather than truncated: a truncated
  // frame is a protocol error the peer reports instead of this one.
  ASSERT_TRUE(!wring_push(&q, big, 8));
  ASSERT_EQ(wring_dropped(&q), 1);
  ASSERT_EQ(wring_len(&q), 0);
  wring_free(&q);
}

// ---------------------------------------------------------------- task_arena (4.6)

static _Atomic i32 g_task_saw_null_arena;
static _Atomic size_t g_task_peak;
static _Atomic i32 g_task_done;

static void arena_task(void *arg) {
  (void)arg;
  for (i32 i = 0; i < 64; i++) {
    task_arena_reset(); // the loop step is the scope
    Arena *a = task_arena();
    if (!a) {
      atomic_store(&g_task_saw_null_arena, 1);
      return;
    }
    // Allocate inside the step, as a frame parser does. Without the reset this is 64 ×
    // 8 × 512 bytes and climbing — a 250 ms loop did exactly that over one night.
    for (i32 k = 0; k < 8; k++) (void)arena_alloc(a, 512);
    size_t bytes = arena_bytes(a);
    if (bytes > atomic_load(&g_task_peak)) atomic_store(&g_task_peak, bytes);
  }
  atomic_store(&g_task_done, 1);
}

TEST(a_task_body_has_an_arena_and_one_line_resets_it) {
  // Outside a task there is no task arena: null, and a reset is a no-op rather than a
  // crash in a handler that happens to call it.
  ASSERT_TRUE(task_arena() == nullptr);
  task_arena_reset();
  task_async(arena_task, nullptr);
  for (i32 i = 0; i < 4000 && !atomic_load(&g_task_done); i++) wc_sleep_ms(1);
  ASSERT_TRUE(atomic_load(&g_task_done));           // the task ran to the end
  ASSERT_TRUE(!atomic_load(&g_task_saw_null_arena)); // and it always had an arena
  // 64 steps of 4 KB fit in about one step's worth of arena, not 64 steps' worth.
  ASSERT_TRUE(atomic_load(&g_task_peak) < 32 * 1024);
}

TEST_MAIN()
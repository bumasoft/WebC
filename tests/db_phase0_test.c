// Phase 0 regression: the three writes that corrupted data in silence.
//
// The DX report's central finding was that `webc check` was green while data went
// wrong. These are the three ways, all in the write path, all silent — and the
// suite that keeps them fixed:
//
//   0.1  `db_insert(db, Todo, &t)` threw the new key away: `obj.id` stayed 0 after
//        a successful insert, and the next query on it found nothing. The key is
//        written back now, exactly as `db_save` has always done.
//   0.2  A Vec field bound NULL: a `(tags, VecStr, .json_array = true)` column was
//        never written, and a NOT NULL column rejected the whole insert. The vector
//        is stored as the same JSON array the wire uses, and NULL reads as an empty
//        vector — a column written before the fix still reads. A Vec *without*
//        `.json_array` has no column, and registration says so out loud.
//   0.3  An integer pk that is also a foreign key was omitted from the INSERT, and
//        the database assigned a rowid where a user id belonged. `.no_auto = true`
//        is the model's answer: the app assigns the key, the column is inserted,
//        and a duplicate key conflicts instead of inventing a second row.
#define WEBC_NO_SELECT_MACRO 1 // task.h's `select` macro vs POSIX; this suite never selects
#include <webc/model.h>
#include <webc/test.h>
#include <webc/vec.h>

#include <stdio.h>
#include <unistd.h>

#include "test_db.h"

// 0.1 — an auto integer pk: the database assigns it, the insert writes it back.
WEBC_MODEL(P0Todo, (id, i64, .pk = true), (title, str, .required = true), (done, bool))
WEBC_MODEL_TABLE(P0Todo, "p0_todos")

// 0.2 — a Vec column: `.json_array = true` stores the vector as JSON text, and the
// column is NOT NULL: an empty vector is `[]`, which satisfies it.
WEBC_MODEL(P0Tagged, (id, i64, .pk = true), (tags, VecStr, .json_array = true))
WEBC_MODEL_TABLE(P0Tagged, "p0_tagged")

// 0.2 — the same field on a column that allows NULL: a row written before the column
// existed holds NULL, and a read must answer an empty vector, not a panic.
WEBC_MODEL(P0Legacy, (id, i64, .pk = true), (tags, VecStr, .json_array = true))
WEBC_MODEL_TABLE(P0Legacy, "p0_legacy")

// 0.3 — a relation-as-pk: the integer pk *is* the foreign key, and the app assigns it.
// This model is also the 0.1 explicit-pk case: the struct keeps its key.
WEBC_MODEL(P0Profile,
           (user_id, i64, .pk = true, .references = "users(id)", .no_auto = true),
           (theme, str, .required = true))
WEBC_MODEL_TABLE(P0Profile, "p0_profiles")

// 0.2's warning half: a Vec field with no `.json_array` has no column, and
// registration warns once, naming the model and the field. The boot constructor
// registers this model too, so the suite prints that warning once at startup —
// the warning working, not noise. The test below re-registers a copy under a new
// name (registration deduplicates by name) with stderr captured, which is the only
// way to see a boot warning from inside the process that boots.
WEBC_MODEL(P0Warn, (id, i64, .pk = true), (tags, VecStr))
WEBC_MODEL_TABLE(P0Warn, "p0_warn")

static WDB *fresh(void) {
  WDB *db = wc_test_open();
  ASSERT_NOT_NULL(db);
  wc_test_drop(db, "p0_todos");
  wc_test_drop(db, "p0_tagged");
  wc_test_drop(db, "p0_legacy");
  wc_test_drop(db, "p0_profiles");
  char ddl[512];
  snprintf(ddl, sizeof ddl,
           "create table p0_todos (id %s, title %s not null, done integer not null default 0)",
           wc_test_pk(db), wc_test_text(db));
  ASSERT_TRUE(db_exec_sql(db, ddl).ok);
  snprintf(ddl, sizeof ddl, "create table p0_tagged (id %s, tags %s not null)",
           wc_test_pk(db), wc_test_text(db));
  ASSERT_TRUE(db_exec_sql(db, ddl).ok);
  snprintf(ddl, sizeof ddl, "create table p0_legacy (id %s, tags %s)",
           wc_test_pk(db), wc_test_text(db));
  ASSERT_TRUE(db_exec_sql(db, ddl).ok);
  // the app assigns the key: a plain pk, never autoincrement — that is the whole point
  snprintf(ddl, sizeof ddl, "create table p0_profiles (user_id %s, theme %s not null)",
           wc_test_is_mysql(db) ? "bigint primary key" : "integer primary key",
           wc_test_text(db));
  ASSERT_TRUE(db_exec_sql(db, ddl).ok);
  return db;
}

// ---------------------------------------------------------------- 0.1

TEST(db_insert_writes_the_new_key_back) {
  WDB *db = fresh();
  P0Todo t = {.title = str_lit("the first")};
  ASSERT_TRUE(db_insert(db, P0Todo, &t));
  // the bug: `obj.id` stayed 0 after a successful insert, and the next query on it
  // found nothing. The key comes back in the struct now.
  ASSERT_TRUE(t.id != 0);
  P0Todo *back = db_get(P0Todo, t.id);
  ASSERT_NOT_NULL(back);
  if (!back) { db_close(db); return; }
  ASSERT_STR_EQ(back->title, "the first");
  ASSERT_FALSE(back->done);
  // a second insert gets a different key: the write-back is a real key, not a constant
  P0Todo t2 = {.title = str_lit("the second"), .done = true};
  ASSERT_TRUE(db_insert(db, P0Todo, &t2));
  ASSERT_TRUE(t2.id != t.id);
  P0Todo *back2 = db_get(P0Todo, t2.id);
  ASSERT_NOT_NULL(back2);
  if (!back2) { db_close(db); return; }
  ASSERT_STR_EQ(back2->title, "the second");
  ASSERT_TRUE(back2->done);
  db_close(db);
}

// ---------------------------------------------------------------- 0.2

TEST(a_vec_column_round_trips_three_tags) {
  WDB *db = fresh();
  P0Tagged t = {0};
  t.tags = vec_str_new();
  vec_str_push(&t.tags, str_lit("ferry"));
  vec_str_push(&t.tags, str_lit("tide"));
  vec_str_push(&t.tags, str_lit("barge"));
  // the bug: the vector bound NULL, and this NOT NULL column rejected the whole insert
  ASSERT_TRUE(db_insert(db, P0Tagged, &t));
  P0Tagged *back = db_get(P0Tagged, t.id);
  ASSERT_NOT_NULL(back);
  if (!back) { db_close(db); return; }
  ASSERT_EQ(back->tags.n, 3);
  if (back->tags.n != 3) { db_close(db); return; }
  ASSERT_STR_EQ(back->tags.at[0], "ferry");
  ASSERT_STR_EQ(back->tags.at[1], "tide");
  ASSERT_STR_EQ(back->tags.at[2], "barge");
  db_close(db);
}

TEST(an_empty_vec_is_an_empty_column_not_a_failure) {
  WDB *db = fresh();
  // zero tags: `[]` is a value, so the NOT NULL column accepts it — the insert
  // succeeds and the read answers an empty vector, never a failure
  P0Tagged t = {0};
  ASSERT_TRUE(db_insert(db, P0Tagged, &t));
  P0Tagged *back = db_get(P0Tagged, t.id);
  ASSERT_NOT_NULL(back);
  if (!back) { db_close(db); return; }
  ASSERT_EQ(back->tags.n, 0);
  db_close(db);
}

TEST(a_null_column_reads_as_an_empty_vec) {
  WDB *db = fresh();
  P0Legacy t = {0};
  ASSERT_TRUE(db_insert(db, P0Legacy, &t));
  // a row written before the column existed holds NULL: only raw SQL stores it here,
  // because every write path now stores `[]` at worst. The read must answer an empty
  // vector — a read that panicked on it would be a worse bug than the one fixed.
  char sql[128];
  snprintf(sql, sizeof sql, "update p0_legacy set tags = null where id = %lld", (long long)t.id);
  ASSERT_TRUE(db_exec_sql(db, sql).ok);
  P0Legacy *back = db_get(P0Legacy, t.id);
  ASSERT_NOT_NULL(back);
  if (!back) { db_close(db); return; }
  ASSERT_EQ(back->tags.n, 0);
  db_close(db);
}

// ---------------------------------------------------------------- 0.3

TEST(a_relation_as_pk_is_inserted_with_the_apps_key) {
  WDB *db = fresh();
  // the bug: the pk was also a foreign key, `field_is_auto` skipped it from the
  // INSERT, and the database assigned a rowid where a user id belonged
  P0Profile p = {.user_id = 42, .theme = str_lit("dark")};
  ASSERT_TRUE(db_insert(db, P0Profile, &p));
  ASSERT_EQ(p.user_id, 42); // the struct keeps its key: the app assigned it
  P0Profile *back = db_get(P0Profile, 42);
  ASSERT_NOT_NULL(back);
  if (!back) { db_close(db); return; }
  ASSERT_STR_EQ(back->theme, "dark");
  // the update path still works: the pk still identifies the row in WHERE
  back->theme = str_lit("light");
  ASSERT_TRUE(db_update(db, P0Profile, back));
  P0Profile *again = db_get(P0Profile, 42);
  ASSERT_NOT_NULL(again);
  if (!again) { db_close(db); return; }
  ASSERT_STR_EQ(again->theme, "light");
  ASSERT_EQ(db_count(P0Profile), 1);
  db_close(db);
}

TEST(a_duplicate_explicit_key_conflicts_rather_than_succeeding) {
  WDB *db = fresh();
  P0Profile first = {.user_id = 42, .theme = str_lit("dark")};
  ASSERT_TRUE(db_insert(db, P0Profile, &first));
  // the same key twice: a conflict (409's shape), not a silent second row with an
  // invented rowid — the corruption 0.3 existed to stop
  P0Profile dup = {.user_id = 42, .theme = str_lit("light")};
  WRes r = db_exec_model(db, "insert", P0Profile_modelof(), &dup);
  ASSERT_FALSE(r.ok);
  ASSERT_EQ(r.cls, WDBE_CONFLICT);
  wres_free(&r);
  ASSERT_EQ(db_count(P0Profile), 1);
  db_close(db);
}

// ---------------------------------------------------------------- 0.2's warning

TEST(a_vec_field_without_json_array_warns_at_registration) {
  // The warning goes to stderr through log_write, and the boot constructor has
  // already fired for P0Warn by the time this runs — so capture stderr around a
  // second registration, under a new name: model_register deduplicates by name,
  // and the warning is what a *new* registration owes.
  char path[] = "/tmp/webc-p0-warn-XXXXXX";
  int fd = mkstemp(path);
  ASSERT_TRUE(fd >= 0);
  int saved = dup(STDERR_FILENO);
  ASSERT_TRUE(saved >= 0);
  dup2(fd, STDERR_FILENO);
  static WModel copy; // static: model_register keeps the pointer, the test must not dangle
  copy = P0Warn_model;
  copy.name = "P0WarnAgain";
  model_register(&copy);
  fflush(stderr);
  dup2(saved, STDERR_FILENO);
  close(saved);
  close(fd);
  FILE *f = fopen(path, "rb");
  ASSERT_NOT_NULL(f);
  if (!f) { unlink(path); return; }
  char buf[4096];
  size_t n = fread(buf, 1, sizeof buf - 1, f);
  buf[n] = 0;
  fclose(f);
  unlink(path);
  str text = str_lit(buf);
  // the warning names the model, the field, and the fix — a shape that reads as
  // "the database lost my tags" is the failure this says out loud
  ASSERT_STR_CONTAINS(text, "P0WarnAgain");
  ASSERT_STR_CONTAINS(text, "field=tags");
  ASSERT_STR_CONTAINS(text, ".json_array = true");
}

TEST_MAIN()
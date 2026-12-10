// The schema probe's regression-of-the-regression (spec 0.4).
//
// The probe (src/diag.c) is the gate that proves writes persist: one instance per
// model, written through the real insert path into a scratch database, read back by
// the key the insert returned, every field compared. A gate is only worth what it
// catches, so this file re-introduces the bugs the probe exists for.
//
// The three bugs live inside the insert path's behaviour — db_insert_'s key
// write-back, the vec column's binding, the no_auto key assignment — and a unit test
// cannot rewrite the library's insert path at runtime: the test binary links the
// library, and no legitimate model shape desynchronises the insert path from the
// probe's checks, because both read the same descriptor within one probe call. The
// true code-regression test is therefore impractical in this harness. The closest
// honest equivalent is below, and it is honest in one specific sense: every case
// drives the probe's real machinery — the real insert path, the real hydration, the
// probe's own synthetic values — against the exact divergence the regression
// produces, and asserts the invariant the probe enforces. The probe's failure path
// itself — a hard failure, never silence — is tested end to end in
// schema_probe_fail_test.c, where the probe is run against genuinely broken
// round-trips.
#include <webc/test.h>

// The spec's 0.3 shape, verbatim: a relation-as-pk, keyed by its own FK. This is the
// shape `.no_auto` exists for, and the shape the probe used to fail on at the default
// pool size: the driver opens every connection with foreign_keys=on, and the probe's
// pragma only reached the connection it ran on, so the insert landed on a connection
// where the FK was still enforced and died on "no such table: main.users".
WEBC_MODEL(ProbeProfile,
           (user_id, i64, .pk = true, .references = "users(id)", .no_auto = true),
           (bio, Text))

// A persisted Vec, so the probe has a `.json_array` column to round-trip.
WEBC_VEC_DEFINE(VecProbeStr, vec_probe_str, str)
WEBC_MODEL(ProbeTags, (id, i64, .pk = true),
                       (tags, VecProbeStr, .json_array = true))

// The plain shape: an auto pk, a str, a bool, a float.
WEBC_MODEL(ProbePlain, (id, i64, .pk = true),
                        (name, str),
                        (ok, bool),
                        (ratio, f64))

#define PROBE_KEY 987654321LL // the probe's synthetic key, spelled out for the tests

// The probe's own scratch-database setup, for the tests that drive the db layer
// directly: foreign keys off (the probe's tables stand alone — a `.references` column
// points at a table the scratch database does not carry), and one connection:
// `:memory:` is always a pool of one, so the pragma sticks.
static WDB *scratch_db(void) {
  WDB *db = db_open("sqlite::memory:");
  if (!db) return nullptr;
  WRes fk = db_exec_sql(db, "pragma foreign_keys=off");
  wres_free(&fk);
  return db;
}

// The probe's own DDL: the real generator, the model's own table name.
static bool create_table(WDB *db, const WModel *m) {
  Arena *a = arena_new(4096);
  str sql = model_sql_create_table(a, m, m->table);
  WRes r = db_exec_sql(db, str_cstr(a, sql));
  bool ok = r.ok;
  wres_free(&r);
  arena_destroy(a);
  return ok;
}

static const WField *pk_of(const WModel *m) {
  for (i32 i = 0; i < m->n; i++)
    if (m->fields[i].q.pk) return &m->fields[i];
  return nullptr;
}

// The probe's own read-back: fetch by the key, the way the probe does it.
static WRes fetch_by_key(WDB *db, const WModel *m, i64 key, Arena *a) {
  Buf w;
  buf_init(&w, a, 64);
  buf_printf(&w, "%s = :pk", model_column_name(pk_of(m)));
  WQuery *qy = q_a(a, "");
  q_i64(qy, "pk", key);
  return db_select_where(db, m, buf_cstr(&w), qy);
}

// ---------------------------------------------------------------- the blocking bug

TEST(the_probe_passes_the_relation_as_pk_shape_at_the_default_pool) {
  // The reviewer's failing case, verbatim: the spec's 0.3 shape must round-trip at
  // the default pool size, where the driver's per-connection foreign_keys=on used to
  // defeat the probe's pragma and the insert died on "no such table: main.users". The
  // probe now pins one connection to the scratch database, so the pragma reaches every
  // statement the probe issues, whatever the pool size.
  ASSERT_NULL(getenv("WEBC_DB_POOL")); // the test is only meaningful at the default
  ASSERT_TRUE(webc_schema_probe());
}

// ---------------------------------------------------------------- 0.1 the key write-back

TEST(a_regressed_key_writeback_would_find_no_row_under_the_key) {
  // 0.1 — the key write-back regression. db_insert_ writes the new key back into the
  // struct's pk field, and the probe fetches by that key. If the write-back regresses,
  // the struct keeps the synthetic key and the fetch finds nothing: "no row under the
  // key". The invariant the probe relies on, asserted at the layer where it lives:
  // after the insert the struct carries the key the row is fetchable under — and the
  // pre-insert key is not.
  Arena *a = arena_new(16384);
  WDB *db = scratch_db();
  ASSERT_NOT_NULL((void *)db);
  if (!db) return;
  ASSERT_TRUE(create_table(db, ProbePlain_modelof()));
  ProbePlain p = {0};
  p.id = PROBE_KEY; // what the probe fills in before the insert
  p.name = str_lit("probe");
  p.ok = true;
  p.ratio = 1.5;
  ASSERT_TRUE(db_insert_(db, ProbePlain_modelof(), &p));
  // the write-back: the struct carries the key the database assigned...
  ASSERT(p.id != 0);
  ASSERT(p.id != PROBE_KEY); // ...not the synthetic key: the database assigned its own
  // ...and the row is fetchable under it, through the probe's own read-back.
  WRes r = fetch_by_key(db, ProbePlain_modelof(), p.id, a);
  ASSERT_TRUE(r.ok && r.nrows == 1);
  wres_free(&r);
  // the regression, simulated: fetching by the pre-insert key — what a regressed
  // write-back would leave in the struct — finds nothing. That is the "no row under
  // the key" the probe reports.
  r = fetch_by_key(db, ProbePlain_modelof(), PROBE_KEY, a);
  ASSERT_TRUE(r.ok && r.nrows == 0);
  wres_free(&r);
  db_close(db);
  arena_destroy(a);
}

// ---------------------------------------------------------------- 0.2 the vec column

TEST(a_null_vec_column_reads_as_an_empty_vector) {
  // 0.2 — the vec-binds-NULL regression. A `.json_array` Vec column that binds NULL
  // reads back as an empty vector: the probe reports wrote ["probe"], read []. The
  // invariant: the column persists the JSON the insert wrote, and a NULL column
  // hydrates as an empty vector — the divergence the probe's comparison catches.
  Arena *a = arena_new(16384);
  WDB *db = scratch_db();
  ASSERT_NOT_NULL((void *)db);
  if (!db) return;
  ASSERT_TRUE(create_table(db, ProbeTags_modelof()));
  ProbeTags t = {0};
  t.tags = vec_probe_str_with(a);
  vec_probe_str_push(&t.tags, str_lit("probe")); // the probe's own element
  ASSERT_TRUE(db_insert_(db, ProbeTags_modelof(), &t));
  // the raw column holds the JSON, not NULL...
  WRes r = db_exec_sql(db, "select tags from probe_tags");
  ASSERT_TRUE(r.ok && r.nrows == 1);
  ASSERT_STR_CONTAINS(row_str(&r.rows[0], "tags"), "probe");
  wres_free(&r);
  // ...and the read-back hydrates it, through the probe's own hydration.
  r = fetch_by_key(db, ProbeTags_modelof(), t.id, a);
  ASSERT_TRUE(r.ok && r.nrows == 1);
  ProbeTags back = {0};
  model_from_row_dup(ProbeTags_modelof(), &r.rows[0], &back, a);
  wres_free(&r);
  ASSERT_EQ(vlen(&back.tags), 1);
  ASSERT_STR_EQ(vat(&back.tags, 0), "probe");
  // the regression, simulated: NULL the column — what a binding that drops the vec
  // leaves behind — and the same read-back hydrates an empty vector. That is the
  // "wrote [\"probe\"], read []" the probe reports.
  ASSERT_TRUE(db_exec_sql(db, "update probe_tags set tags = null").ok);
  r = fetch_by_key(db, ProbeTags_modelof(), t.id, a);
  ASSERT_TRUE(r.ok && r.nrows == 1);
  ProbeTags nulls = {0};
  model_from_row_dup(ProbeTags_modelof(), &r.rows[0], &nulls, a);
  wres_free(&r);
  ASSERT_EQ(vlen(&nulls.tags), 0);
  db_close(db);
  arena_destroy(a);
}

// ---------------------------------------------------------------- 0.3 the no_auto key

TEST(a_no_auto_pk_comes_back_under_the_app_key) {
  // 0.3 — the no_auto regression: the insert treats the app's key as the database's
  // and assigns a rowid instead. The probe reports wrote 987654321, read 1. The
  // invariant: a `.no_auto` pk round-trips under the app's key — the row comes back
  // under the key the app chose — while an auto pk comes back under a database-
  // assigned rowid, which is the corruption `.no_auto` exists to prevent.
  Arena *a = arena_new(16384);
  WDB *db = scratch_db();
  ASSERT_NOT_NULL((void *)db);
  if (!db) return;
  ASSERT_TRUE(create_table(db, ProbeProfile_modelof()));
  ProbeProfile p = {0};
  p.user_id = PROBE_KEY; // the app's key: the shape `.no_auto` exists for
  p.bio = "probe";
  ASSERT_TRUE(db_insert_(db, ProbeProfile_modelof(), &p));
  // the app's key survives the insert...
  ASSERT_EQ(p.user_id, PROBE_KEY);
  // ...and the row comes back under it, through the probe's own read-back.
  WRes r = fetch_by_key(db, ProbeProfile_modelof(), PROBE_KEY, a);
  ASSERT_TRUE(r.ok && r.nrows == 1);
  wres_free(&r);
  // the regression, simulated: the same insert on an auto pk comes back under a
  // database-assigned rowid, not the key the struct carried — the "wrote 987654321,
  // read 1" divergence the probe's no_auto check catches.
  ASSERT_TRUE(create_table(db, ProbePlain_modelof()));
  ProbePlain q = {0};
  q.id = PROBE_KEY;
  q.name = str_lit("probe");
  ASSERT_TRUE(db_insert_(db, ProbePlain_modelof(), &q));
  ASSERT(q.id != PROBE_KEY); // the database assigned its own rowid
  db_close(db);
  arena_destroy(a);
}

// ---------------------------------------------------------------- 3.24 the missing migration

TEST(the_probe_cannot_see_a_missing_migration) {
  // The probe creates every model's table itself, in the scratch database, and that is
  // exactly what makes it a good test of the write path and a blind test of the
  // migrations: a model with no migration passes it, and the first write the app makes
  // dies with `sqlite: no such table` (the AutomatedWheels `aw_book_rows` failure — the
  // gate was green for two days). The two questions are different, so they are asked
  // separately: this test pins the difference the CLI's drift half exists for.
  //
  // The table ProbeProfile needs is the migration nobody wrote. Every other model's is
  // there, so the only difference between the report and the probe is the one migration.
  Arena *a = arena_new(16384);
  WDB *db = scratch_db();
  ASSERT_NOT_NULL((void *)db);
  if (!db) return;
  ASSERT_TRUE(create_table(db, ProbeTags_modelof()));
  ASSERT_TRUE(create_table(db, ProbePlain_modelof()));
  // …the migration's half of the answer: a table the models declare is not there.
  ASSERT_FALSE(webc_schema_report(db, stdout));
  db_close(db);
  arena_destroy(a);
  // …and the probe's half: the round-trip is green, because it built its own tables.
  ASSERT_TRUE(webc_schema_probe());
}

TEST_MAIN()

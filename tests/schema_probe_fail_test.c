// The probe's failure path, end to end: a round-trip that is broken must fail the
// probe, not pass it in silence.
//
// The probe (src/diag.c) catches its three bugs by construction — a row that cannot
// be found by the key its insert returned, a Vec that binds NULL, a primary key the
// insert left to the database. The bugs themselves live inside the insert path's
// behaviour and cannot be re-introduced at runtime from a test binary (see
// schema_probe_test.c for why, and for the honest equivalents of each). What this
// file asserts is the other half of the contract: when a round-trip genuinely is
// broken, the probe says so — a hard failure, never a silent pass.
//
// Both broken round-trips below are genuine: the probe's real machinery, against a
// registry whose models cannot round-trip.
#include <webc/test.h>

// A model whose table the migrations wrote without one of its columns: 3.24's second shape.
// It is the only model here that round-trips, so it does not disturb the failure below —
// and it is declared first on purpose: the report walks the registry by index, and a model
// at the end of it is the one that half of the gate has been known to skip.
WEBC_MODEL(ProbeStale, (id, i64, .pk = true), (keep, Text), (added_later, Text))

// Two models, one table, the same app-assigned key: the second insert collides with
// the first on the shared table's primary key. The probe must report the failure.
WEBC_MODEL(ProbeClashA, (user_id, i64, .pk = true, .no_auto = true),
                         (note, Text))
WEBC_MODEL_TABLE(ProbeClashA, "probe_clash")
WEBC_MODEL(ProbeClashB, (user_id, i64, .pk = true, .no_auto = true),
                         (note, Text))
WEBC_MODEL_TABLE(ProbeClashB, "probe_clash")

// The 0.1 bug — a regressed key write-back — simulated through the probe's own
// inputs. ProbeKeyedB's pk column ("note") is not the key the insert returns: the
// insert writes the row's rowid into the struct's pk field, and the rowid lives in
// the table's other column ("id"), so the fetch by the returned key finds no row.
// That is exactly the divergence a regressed write-back produces — the struct
// carrying a key the row is not under — and the arm the probe must report as "no row
// under the key". (Standalone, a model's pk column is always the rowid, so the
// divergence needs the shared table to exist; the point is the probe's reaction, not
// the shape.)
WEBC_MODEL(ProbeKeyedA, (id, i64, .pk = true),
                         (note, Text))
WEBC_MODEL_TABLE(ProbeKeyedA, "probe_keyed")
WEBC_MODEL(ProbeKeyedB, (id, i64, .pk = true, .sql = "note"),
                         (x, i64, .sql = "id"))
WEBC_MODEL_TABLE(ProbeKeyedB, "probe_keyed")

TEST(the_probe_fails_hard_when_a_round_trip_is_broken) {
  // The four models are in the registry by their constructors — the probe's input.
  ASSERT_NOT_NULL((void *)ProbeClashA_modelof());
  ASSERT_NOT_NULL((void *)ProbeClashB_modelof());
  ASSERT_NOT_NULL((void *)ProbeKeyedA_modelof());
  ASSERT_NOT_NULL((void *)ProbeKeyedB_modelof());
  // The registry above carries two genuinely broken round-trips:
  //   - ProbeClashB: its insert collides with ProbeClashA's on the shared table's
  //     primary key — the insert arm.
  //   - ProbeKeyedB: its fetch finds no row under the key the insert returned — the
  //     0.1 arm, "no row under the key".
  // The probe must fail. (The 0.2 and 0.3 arms need the insert path itself to
  // misbehave; schema_probe_test.c carries their honest equivalents.)
  ASSERT_FALSE(webc_schema_probe());
}

TEST(a_table_that_exists_with_a_column_missing_is_not_green) {
  // 3.24's second shape: the table is there but a model field has no column. This is the
  // `aw_trades: missing column `stopSource`` half of the gate, and it is what a database
  // that predates a migration looks like — the probe cannot see it either, because it
  // creates the table from the model, and the model always has every field.
  Arena *a = arena_new(16384);
  WDB *db = db_open("sqlite::memory:");
  ASSERT_NOT_NULL((void *)db);
  if (!db) return;
  // every other model's table, exactly as a migration would have written it, so the only
  // thing wrong with this database is the one column
  ASSERT_TRUE(db_exec_sql(db, "create table probe_clash (user_id integer primary key, note text)").ok);
  ASSERT_TRUE(db_exec_sql(db, "create table probe_keyed (id integer primary key, note text)").ok);
  // the table a migration wrote before the model gained a column
  ASSERT_TRUE(db_exec_sql(db, "create table probe_stales (id integer primary key, keep text)").ok);
  // the predicate the drift gate asks, against tables the migrations — not the models —
  // built: `added_later` is in the model and not in the table
  ASSERT_FALSE(webc_schema_report(db, stdout));
  // …and with the column added the same handle answers yes, so the failure above was the
  // column and not the database
  ASSERT_TRUE(db_exec_sql(db, "alter table probe_stales add column added_later text").ok);
  ASSERT_TRUE(webc_schema_report(db, stdout));
  db_close(db);
  arena_destroy(a);
}
TEST_MAIN()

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
TEST_MAIN()

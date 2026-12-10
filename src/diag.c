// SPDX-License-Identifier: Apache-2.0
// WebC — the things a framework can check for you, and the fixtures that let a
// project start with data instead of an empty table.
//
// Three jobs, one file, because they share the same fact: the models are declared
// in the *application* binary, so anything that wants to reason about them —
// `webc check`, `webc seed`, a schema diff — has to run inside the app, not in a
// tool that never links it.
//
//   model registry     every WEBC_MODEL registers itself at load time
//   webc_schema_report models vs. the tables that actually exist
//   webc_schema_probe  one instance per model, written and read back: the gate that
//                      proves writes persist (WEBC_SCHEMA_PROBE, beside WEBC_SCHEMA_CHECK)
//   seed_from_json     a JSON array of objects into a model's table
//
// `webc check` and `webc seed` re-execute the built binary with WEBC_SCHEMA_CHECK /
// WEBC_SEED set; webc_boot_diagnostics() answers and exits. The app keeps its own
// main() and its own boot hook, and the framework gets to see the real models.
// The system headers first: the framework's `select` macro (task.h) is function-like,
// and <unistd.h> declares POSIX's `select` — in this order the declaration wins.
#include <sys/stat.h>
#include <unistd.h>

#include <webc/server.h>
#include <webc/web.h>

// The model registry itself lives in model.c: a wasm build links model.c and not
// this file, and every WEBC_MODEL calls model_register() wherever it runs.

// ---------------------------------------------------------------- schema drift

// `select * from t where 1 = 0` is the one question both drivers answer the same
// way: the column names of a table, without a row. No pragma, no information_schema.
static WRes table_columns(WDB *db, const char *table) {
  char sql[256];
  snprintf(sql, sizeof sql, "select * from \"%s\" where 1 = 0", table);
  return db_exec_sql(db, sql);
}

// A table the model expects, compared with the table that exists. Prints what is
// wrong in the terms of the fix: the column, and the ALTER that would add it. With
// `plan` the same walk writes the statements instead of prose — one diff, two readers.
static bool check_model(WDB *db, const WModel *m, i32 *missing_cols, i32 *missing_tables,
                        Buf *plan) {
  if (m->internal) return true; // a framework row type has no table of its own
  const char *table = m->table ? m->table : "?";
  WRes r = table_columns(db, table);
  if (!r.ok) {
    // A model with no primary key that is also missing its table is almost never a forgotten
    // migration: it is a request body (the shape `body(T)` validates), which owns no table at
    // all. The fix is one macro away, and the message never named it.
    bool no_pk = true;
    for (i32 i = 0; i < m->n; i++)
      if (m->fields[i].q.pk) no_pk = false;
    if (no_pk) {
      printf("  %-16s has no primary key, so it may be a request body, not a row. If it is a\n",
             m->name);
      printf("  %-16s body validated by body(%s), say so and the schema check skips it:\n", "",
             m->name);
      printf("  %-16s   WEBC_MODEL_INTERNAL(%s)\n", "", m->name);
      printf("  %-16s otherwise it is a table that was never migrated:\n", "");
    }
    if (plan) {
      buf_printf(plan, "%s;\n",
                 str_cstr(wc_arena_get(), model_sql_create_table(wc_arena_get(), m, table)));
    } else {
      printf("  %-16s table \"%s\" does not exist  → run `webc migrate diff --write`, or\n",
             m->name, table);
      printf("  %-16s   name the table yourself: WEBC_MODEL_TABLE(%s, \"<table>\")\n", "",
             m->name);
      printf("  %-16s   create table %s (\n", "", table);
      for (i32 i = 0; i < m->n; i++)
        printf("  %-16s     %s %.*s%s\n", "", model_column_name(&m->fields[i]),
               (int)model_sql_column_type(&m->fields[i]).n,
               model_sql_column_type(&m->fields[i]).p,
               m->fields[i].q.pk ? " primary key" : "");
      printf("  %-16s   );\n", "");
    }
    (*missing_tables)++;
    wres_free(&r);
    return false;
  }
  bool ok = true;
  for (i32 i = 0; i < m->n; i++) {
    const char *col = model_column_name(&m->fields[i]);
    bool found = false;
    for (i32 k = 0; k < r.ncols && r.keys; k++)
      if (r.keys[k].p && strcmp(r.keys[k].p, col) == 0) {
        found = true;
        break;
      }
    if (found) continue;
    (*missing_cols)++;
    ok = false;
    const WField *f = &m->fields[i];
    if (plan) {
      // Additive on purpose. A NOT NULL with no default cannot be added to a table that has
      // rows, so it is written with the default it needs; a nullable column needs nothing.
      buf_printf(plan, "alter table %s add column %s %.*s", table, col,
                 (int)model_sql_column_type(f).n, model_sql_column_type(f).p);
      if (f->q.references) buf_printf(plan, " references %s", f->q.references);
      if (f->q.not_null && f->q.def) buf_printf(plan, " not null default %s", f->q.def);
      buf_puts(plan, ";\n");
      if (f->q.not_null && !f->q.def)
        buf_printf(plan, "-- TODO %s.%s is not null and has no default: backfill the table and\n"
                         "--   add the constraint by hand, or give the field `.def`\n", table, col);
      continue;
    }
    printf("  %-16s .%-16s missing from \"%s\"   → alter table %s add column %s %.*s;\n", m->name, col,
           table, table, col, (int)model_sql_column_type(&m->fields[i]).n,
           model_sql_column_type(&m->fields[i]).p);
  }
  // Extra columns are reported once, quietly: a dropped field that is still in the
  // table is not a bug, but it is worth knowing.
  for (i32 k = 0; k < r.ncols && r.keys; k++) {
    if (!r.keys[k].p) continue;
    bool known = false;
    for (i32 i = 0; i < m->n && !known; i++)
      if (strcmp(model_column_name(&m->fields[i]), r.keys[k].p) == 0) known = true;
    if (known) continue;
    if (plan) // a leftover column is not a statement: the tool never drops one on its own
      buf_printf(plan, "-- note: %s.%s is in the table and not in the model (leftover)\n", table,
                 r.keys[k].p);
    else
      printf("  %-16s .%-16s in \"%s\", not in the model (leftover)\n", m->name, r.keys[k].p,
             table);
  }
  wres_free(&r);
  return ok;
}

bool webc_schema_report(WDB *db, FILE *out) {
  (void)out;
  if (!db) db = db_default();
  if (!db) {
    printf("  schema         no database (DATABASE_URL is not set)\n");
    return true;
  }
  i32 n = 0;
  for (i32 i = 0; i < model_registry_count(); i++)
    if (!model_registry_at(i)->internal) n++;
  if (n == 0) {
    printf("  schema         no models declared\n");
    return true;
  }
  i32 missing_cols = 0, missing_tables = 0;
  i32 internal = model_registry_count() - n;
  printf("  schema         %s, %d model%s", db_driver_name(db).p, n, n == 1 ? "" : "s");
  if (internal > 0) printf(" (%d internal, no table)", (int)internal);
  printf("\n");
  // The registry's own count, with the internal rows skipped inside the loop — `n` is how many
  // models *have* a table, not where they are. Indexing by `n` stopped the walk at the last
  // internal model, so in an app with one framework row type the app's final model was never
  // compared and `schema ok` stood next to a table that did not exist (dx spec 3.24's finding).
  for (i32 i = 0; i < model_registry_count(); i++)
    check_model(db, model_registry_at(i), &missing_cols, &missing_tables, nullptr);
  if (missing_tables || missing_cols) {
    printf("  schema         DRIFT: %d table(s), %d column(s) missing\n", missing_tables,
           missing_cols);
    return false;
  }
  printf("  schema         models and tables agree\n");
  return true;
}

// The same comparison, as the migration that would fix it:
//
//   webc migrate diff --write     →  migrations/0004_schema.sql
//
// Additive only. It adds a column, adds a table, and — deliberately — never drops or narrows
// one: sqlite cannot drop a constraint without copying the table, and a tool that guesses at
// a data migration is a tool that loses rows. What it cannot infer it writes as a `-- TODO`,
// which is a line a person has to answer before the file is applied.
i32 webc_schema_plan(WDB *db, Buf *plan) {
  if (!db) db = db_default();
  if (!db || !plan) return 0;
  i32 missing_cols = 0, missing_tables = 0, before = (i32)plan->n;
  for (i32 i = 0; i < model_registry_count(); i++) {
    const WModel *m = model_registry_at(i);
    if (m->internal) continue;
    check_model(db, m, &missing_cols, &missing_tables, plan);
  }
  (void)before;
  return missing_cols + missing_tables;
}

// `WEBC_SCHEMA_DIFF=1`: the statements on stdout and nothing else, because the caller is
// `webc migrate diff` and it is going to write them into a file. Comments and notes are
// written as SQL comments so the file is still readable after it is generated.
bool webc_schema_diff(WDB *db, FILE *out) {
  Arena *a = wc_arena_get();
  Buf plan;
  buf_init(&plan, a, 1024);
  i32 n = webc_schema_plan(db, &plan);
  if (n == 0) {
    printf("-- no drift: the models and the tables agree\n");
    return true;
  }
  (void)out;
  printf("%s", buf_cstr(&plan));
  return false;
}

// ---------------------------------------------------------------- round-trip probe
//
// `WEBC_SCHEMA_PROBE=1`, set by `webc check` beside WEBC_SCHEMA_CHECK: the schema report
// compares fields to columns, and a shape check is green while a write silently does not
// persist. The probe is the semantic half — one minimal valid instance per model, written
// through the real insert path into a scratch database (data/probe.db, fresh per check,
// never the app's dev database), read back by the key the insert returned, every field
// compared, then rolled back so nothing is left behind even if the probe crashes.
//
// A mismatch is a hard failure naming the model, the field and both values. This is the
// gate that proves writes persist: a Vec that binds NULL, a row that cannot be found by
// the key its insert returned, a primary key the insert left to the database — all fail
// here by construction, where the field/column comparison cannot see any of them.

#define PROBE_KEY 987654321LL // synthetic: far from any rowid a fresh table hands out
#define PROBE_STR "probe"

// One machine-readable verdict per model, for `webc check --json`: the tool parses these
// lines out of the schema stage's output, so the shape is a contract.
static void probe_emit(const char *model, const char *status, i32 fields, const char *field,
                       str wrote, str read) {
  JsonWriter w;
  jw_init(&w, wc_arena_get(), 256);
  jw_obj_begin(&w);
  jw_key(&w, "model");
  jw_cstr(&w, model);
  jw_key(&w, "status");
  jw_cstr(&w, status);
  if (fields > 0) {
    jw_key(&w, "fields");
    jw_i32(&w, fields);
  }
  if (field) {
    jw_key(&w, "field");
    jw_cstr(&w, field);
  }
  if (wrote.p) {
    jw_key(&w, "wrote");
    jw_str(&w, wrote);
  }
  if (read.p) {
    jw_key(&w, "read");
    jw_str(&w, read);
  }
  jw_obj_end(&w);
  str s = jw_finish(&w);
  printf("WEBC_PROBE %.*s\n", (int)s.n, s.p);
}

// One element of a `.json_array` Vec: the probe writes one, so the read-back has something
// to lose if the column binds NULL.
static void probe_vec_one(const WField *f, void *obj, Arena *a) {
  const WVecDesc *d = f->vec;
  char *vs = (char *)obj + f->off;
  char **at = (char **)(vs + d->off_at);
  i32 *n = (i32 *)(vs + d->off_n);
  i32 *cap = (i32 *)(vs + d->off_cap);
  Arena **ap = (Arena **)(vs + d->off_arena);
  if (!*ap) *ap = a;
  char elem[64] = {0};
  switch (d->elem_kind) {
  case WK_STR: {
    str s = str_lit(PROBE_STR);
    memcpy(elem, &s, sizeof s);
    break;
  }
  case WK_TEXT: {
    const char *t = PROBE_STR;
    memcpy(elem, &t, sizeof t);
    break;
  }
  case WK_BOOL: {
    bool b = true;
    memcpy(elem, &b, sizeof b);
    break;
  }
  case WK_F32: {
    f32 v = 1.5f;
    memcpy(elem, &v, sizeof v);
    break;
  }
  case WK_F64: {
    f64 v = 1.5;
    memcpy(elem, &v, sizeof v);
    break;
  }
  default: {
    i64 v = 7;
    size_t cn = sizeof v < d->elem_size ? sizeof v : d->elem_size;
    memcpy(elem, &v, cn);
    break;
  }
  }
  wvec_push_impl(at, n, cap, d->elem_size, *ap, elem);
}

// The minimal valid instance: required fields get synthetic values, every persisted Vec
// field gets one element, an integer pk gets a synthetic key, enums member 0.
static void probe_fill(Arena *a, const WModel *m, void *obj) {
  for (i32 i = 0; i < m->n; i++) {
    const WField *f = &m->fields[i];
    switch (f->kind) {
    case WK_I8: case WK_I16: case WK_I32: case WK_I64:
    case WK_U8: case WK_U16: case WK_U32: case WK_U64:
      wfield_set_i64(f, obj, f->q.pk ? PROBE_KEY : 7);
      break;
    case WK_F32: case WK_F64:
      wfield_set_f64(f, obj, 1.5); // exact in binary: a float round-trip has no tolerance
      break;
    case WK_BOOL:
      wfield_set_bool(f, obj, true);
      break;
    case WK_STR:
      wfield_set_str(a, f, obj, str_lit(PROBE_STR));
      break;
    case WK_TEXT: {
      const char **t = (const char **)((char *)obj + f->off);
      *t = PROBE_STR;
      break;
    }
    case WK_ENUM:
      wfield_set_i64(f, obj, 0); // member 0: the set's first name, on the wire and back
      break;
    case WK_BYTES: {
      static const char pb[] = PROBE_STR;
      Bytes *b = (Bytes *)((char *)obj + f->off);
      *b = (Bytes){(char *)pb, sizeof pb - 1};
      break;
    }
    case WK_VEC:
      // one element, but only where the column persists it: a Vec without `.json_array`
      // is wire-only and binds NULL by design, and a Vec of models is not a scalar column
      if (f->q.json_array && f->vec && f->vec->elem_kind != WK_MODEL && f->vec->elem_size <= 64)
        probe_vec_one(f, obj, a);
      break;
    default:
      break; // WK_MODEL: not a column, stays zero
    }
  }
}

// A field's value as text, for the failure message: what was written against what came
// back, in the terms the model itself uses (an enum by its name, a Vec as its JSON).
static str probe_val(const WField *f, const void *obj) {
  switch (f->kind) {
  case WK_I8: case WK_I16: case WK_I32: case WK_I64:
  case WK_U8: case WK_U16: case WK_U32: case WK_U64:
    return fmt_s("%lld", (long long)wfield_get_i64(f, obj));
  case WK_F32: case WK_F64:
    return fmt_s("%g", wfield_get_f64(f, obj));
  case WK_BOOL:
    return fmt_s("%s", wfield_get_bool(f, obj) ? "true" : "false");
  case WK_STR: case WK_TEXT: {
    str s = wfield_get_str(f, obj);
    return fmt_s("\"%.*s\"", (int)s.n, s.p ? s.p : "");
  }
  case WK_ENUM:
    return fmt_s("\"%s\"", wc_enum_name(f->en, (i32)wfield_get_i64(f, obj)));
  case WK_BYTES:
    return fmt_s("<%d bytes>", (int)wfield_get_bytes(f, obj).n);
  case WK_VEC: {
    const WVecDesc *d = f->vec;
    if (!d) return str_lit("[]");
    char *vs = (char *)obj + f->off;
    char **at = (char **)(vs + d->off_at);
    i32 n = *(i32 *)(vs + d->off_n);
    Buf b;
    buf_init(&b, wc_arena_get(), 64);
    buf_puts(&b, "[");
    for (i32 i = 0; i < n; i++) {
      if (i) buf_puts(&b, ",");
      char *e = *at + (size_t)i * d->elem_size;
      if (d->elem_kind == WK_STR) {
        str s;
        memcpy(&s, e, sizeof s);
        buf_printf(&b, "\"%.*s\"", (int)s.n, s.p ? s.p : "");
      } else if (d->elem_kind == WK_BOOL) {
        bool v;
        memcpy(&v, e, sizeof v);
        buf_puts(&b, v ? "true" : "false");
      } else if (WC_KIND_IS_INT(d->elem_kind)) {
        i64 v = 0;
        memcpy(&v, e, sizeof v < d->elem_size ? sizeof v : d->elem_size);
        buf_printf(&b, "%lld", (long long)v);
      } else {
        buf_puts(&b, "?");
      }
    }
    buf_puts(&b, "]");
    return wc_as_str_ptr(buf_cstr(&b));
  }
  default:
    return str_lit("?");
  }
}

static bool probe_vec_ok(const WField *f, const void *w, const void *r) {
  const WVecDesc *d = f->vec;
  char *aw = (char *)w + f->off, *ar = (char *)r + f->off;
  i32 nw = *(i32 *)(aw + d->off_n), nr = *(i32 *)(ar + d->off_n);
  if (nw != nr) return false;
  char **pw = (char **)(aw + d->off_at), **pr = (char **)(ar + d->off_at);
  for (i32 i = 0; i < nw; i++) {
    char *ew = *pw + (size_t)i * d->elem_size, *er = *pr + (size_t)i * d->elem_size;
    if (d->elem_kind == WK_STR) {
      str sw, sr;
      memcpy(&sw, ew, sizeof sw);
      memcpy(&sr, er, sizeof sr);
      if (sw.n != sr.n || (sw.n && memcmp(sw.p, sr.p, sw.n))) return false;
    } else if (d->elem_kind == WK_TEXT) {
      const char *tw, *tr;
      memcpy(&tw, ew, sizeof tw);
      memcpy(&tr, er, sizeof tr);
      if (!tw || !tr) {
        if (tw != tr) return false;
      } else if (strcmp(tw, tr)) return false;
    } else if (memcmp(ew, er, d->elem_size)) {
      return false;
    }
  }
  return true;
}

// One field, written against read-back. `*skipped` says the field is not a persisted
// column (a nested model, a wire-only Vec); on a difference `*field`, `*wrote` and
// `*read` name it. The pk is compared against the key the insert returned: that is the
// row the probe fetched, and for an explicit key the returned key is the written one.
static bool probe_field_ok(const WField *f, const void *w, const void *r, i64 id, bool *skipped,
                           const char **field, str *wrote, str *read) {
  *skipped = false;
  *field = f->name;
  if (f->kind == WK_MODEL) {
    *skipped = true;
    return true;
  }
  if (f->kind == WK_VEC) {
    if (!f->q.json_array || !f->vec) {
      *skipped = true; // wire-only: binds NULL by design
      return true;
    }
    if (!probe_vec_ok(f, w, r)) {
      *wrote = probe_val(f, w);
      *read = probe_val(f, r);
      return false;
    }
    return true;
  }
  if (f->q.pk && WC_KIND_IS_INT(f->kind)) {
    i64 got = wfield_get_i64(f, r);
    if (got != id) {
      *wrote = fmt_s("%lld", (long long)id);
      *read = fmt_s("%lld", (long long)got);
      return false;
    }
    // `.no_auto = true`: the app assigned this key, so the row must come back under the
    // key the app chose — a row under a database-assigned rowid is the corruption
    // `.no_auto` exists to prevent.
    if (f->q.no_auto && id != PROBE_KEY) {
      *wrote = fmt_s("%lld", (long long)PROBE_KEY);
      *read = fmt_s("%lld", (long long)id);
      return false;
    }
    return true;
  }
  if (WC_KIND_IS_INT(f->kind)) {
    i64 a = wfield_get_i64(f, w), b = wfield_get_i64(f, r);
    if (a != b) {
      *wrote = fmt_s("%lld", (long long)a);
      *read = fmt_s("%lld", (long long)b);
      return false;
    }
    return true;
  }
  if (f->kind == WK_F32 || f->kind == WK_F64) {
    f64 a = wfield_get_f64(f, w), b = wfield_get_f64(f, r);
    if (a != b) {
      *wrote = fmt_s("%g", a);
      *read = fmt_s("%g", b);
      return false;
    }
    return true;
  }
  if (f->kind == WK_BOOL) {
    bool a = wfield_get_bool(f, w), b = wfield_get_bool(f, r);
    if (a != b) {
      *wrote = fmt_s("%s", a ? "true" : "false");
      *read = fmt_s("%s", b ? "true" : "false");
      return false;
    }
    return true;
  }
  if (WC_KIND_IS_TEXT(f->kind)) {
    str a = wfield_get_str(f, w), b = wfield_get_str(f, r);
    if (a.n != b.n || (a.n && memcmp(a.p, b.p, a.n))) {
      *wrote = probe_val(f, w);
      *read = probe_val(f, r);
      return false;
    }
    return true;
  }
  if (f->kind == WK_ENUM) {
    i64 a = wfield_get_i64(f, w), b = wfield_get_i64(f, r);
    if (a != b) {
      *wrote = probe_val(f, w);
      *read = probe_val(f, r);
      return false;
    }
    return true;
  }
  if (f->kind == WK_BYTES) {
    Bytes a = wfield_get_bytes(f, w), b = wfield_get_bytes(f, r);
    if (a.n != b.n || (a.n && memcmp(a.p, b.p, a.n))) {
      *wrote = probe_val(f, w);
      *read = probe_val(f, r);
      return false;
    }
    return true;
  }
  return true;
}

bool webc_schema_probe(void) {
  i32 n = 0;
  for (i32 i = 0; i < model_registry_count(); i++)
    if (!model_registry_at(i)->internal) n++;
  if (n == 0) {
    printf("  probe          no models declared\n");
    return true;
  }
  // The scratch database: fresh per check, and never the app's dev database — the probe
  // rolls back, but a gate that writes to the developer's data is a gate that gets turned off.
  mkdir("data", 0777);
  unlink("data/probe.db");
  unlink("data/probe.db-wal");
  unlink("data/probe.db-shm");
  WDB *db = db_open("sqlite:data/probe.db");
  if (!db) {
    printf("  probe          cannot open the scratch database (data/probe.db)\n");
    return false;
  }
  // Pin this task's connection to the scratch database for the length of the probe. A
  // session is the framework's own "one connection, one task" mechanism, and every
  // statement the probe issues then rides it: the pragma below, the DDL, the inserts and
  // the read-backs all land on the same connection, whatever the pool size. Without the
  // pin the pool hands each statement a different connection — the pragma sticks to the
  // one it ran on, the inserts land on another, and a `.references` model fails with
  // "no such table" on a connection where foreign keys are still enforced.
  WDB *prev_default = db_default();
  db_set_default(db);
  WDbSession *session = db_session(nullptr);
  db_set_default(prev_default);
  if (!session) {
    printf("  probe          cannot pin a connection to the scratch database\n");
    db_close(db);
    return false;
  }
  // Foreign keys are on by default — the driver opens every connection with them on —
  // and the probe's tables stand alone: a `.references` column points at a table the
  // scratch database does not carry. The probe tests that writes persist, not that the
  // schema enforces referential integrity, so enforcement goes off. The pin above is
  // what makes that stick: the pragma reaches only the connection it runs on, and the
  // pin is what makes that connection the one every probe statement uses.
  WRes fk = db_exec_sql(db, "pragma foreign_keys=off");
  wres_free(&fk);
  Arena *a = arena_new_labeled(256 * 1024, "probe");
  Arena *prev = wc_arena_swap(a);
  bool schema_ok = true;
  for (i32 i = 0; i < model_registry_count(); i++) {
    const WModel *m = model_registry_at(i);
    if (m->internal) continue;
    str sql = model_sql_create_table(a, m, m->table ? m->table : wc_snake_plural(m->name));
    WRes r = db_exec_sql(db, str_cstr(a, sql));
    if (!r.ok) {
      printf("  probe          %s: cannot create its table: %.*s\n", m->name, WERR_FMT(r.e));
      wres_free(&r);
      schema_ok = false;
      continue;
    }
    wres_free(&r);
  }
  i32 nok = 0, nfail = 0, nskip = 0;
  if (schema_ok && db_begin(db)) {
    for (i32 i = 0; i < model_registry_count(); i++) {
      const WModel *m = model_registry_at(i);
      if (m->internal) continue;
      const WField *pk = nullptr;
      for (i32 k = 0; k < m->n; k++)
        if (m->fields[k].q.pk) pk = &m->fields[k];
      if (!pk || !WC_KIND_IS_INT(pk->kind)) {
        printf("  probe          %-16s skipped: no integer primary key to fetch by\n", m->name);
        probe_emit(m->name, "skip", 0, nullptr, (str){0}, (str){0});
        nskip++;
        continue;
      }
      void *obj = arena_zalloc(a, m->size);
      probe_fill(a, m, obj);
      // The macro's own path: db_insert_ writes the new key back into the struct's pk
      // field, and the key the probe fetches by is the one the struct carries after the
      // insert. If the write-back ever regresses, the struct keeps the synthetic key and
      // the fetch below finds nothing — which is exactly the bug this gate exists for.
      if (!db_insert_(db, m, obj)) {
        str err = db_error(db);
        printf("  probe          %-16s FAILED to insert: %.*s\n", m->name, (int)err.n, err.p);
        probe_emit(m->name, "fail", 0, "insert", str_lit("the instance"),
                   (str){err.p, err.n});
        nfail++;
        continue;
      }
      i64 id = wfield_get_i64(pk, obj);
      if (id == 0) {
        printf("  probe          %-16s FAILED: the insert wrote no key back\n", m->name);
        probe_emit(m->name, "fail", 0, "insert", str_lit("the instance"), str_lit("no key"));
        nfail++;
        continue;
      }
      // Read back through the same hydration db_fetch uses: the row under the key the
      // insert returned, into a second struct, field by field.
      Buf w;
      buf_init(&w, a, 64);
      buf_printf(&w, "%s = :pk", model_column_name(pk));
      WQuery *qy = q_a(a, "");
      q_i64(qy, "pk", id);
      WRes r = db_select_where(db, m, buf_cstr(&w), qy);
      if (!r.ok || r.nrows == 0) {
        printf("  probe          %-16s FAILED: no row under the key %lld the insert returned\n",
               m->name, (long long)id);
        probe_emit(m->name, "fail", 0, "id", fmt_s("%lld", (long long)id),
                   str_lit("nothing"));
        wres_free(&r);
        nfail++;
        continue;
      }
      void *back = arena_zalloc(a, m->size);
      model_from_row_dup(m, &r.rows[0], back, a);
      wres_free(&r);
      const char *bad = nullptr;
      str wrote = {0}, read = {0};
      i32 nfields = 0;
      // `bad` is the failure flag; the field name is a separate local, because
      // probe_field_ok names the field it is looking at on every call, whether or not
      // that call failed.
      for (i32 k = 0; k < m->n; k++) {
        bool skipped;
        const char *fld = nullptr;
        if (!probe_field_ok(&m->fields[k], obj, back, id, &skipped, &fld, &wrote, &read)) {
          bad = fld;
          break;
        }
        if (!skipped) nfields++;
      }
      if (bad) {
        printf("  probe          %-16s FAILED .%s: wrote %.*s, read %.*s\n", m->name, bad,
               (int)wrote.n, wrote.p ? wrote.p : "", (int)read.n, read.p ? read.p : "");
        probe_emit(m->name, "fail", nfields, bad, wrote, read);
        nfail++;
      } else {
        printf("  probe          %-16s ok (%d field%s round-tripped)\n", m->name, nfields,
               nfields == 1 ? "" : "s");
        probe_emit(m->name, "ok", nfields, nullptr, (str){0}, (str){0});
        nok++;
      }
    }
  }
  db_rollback(db);
  db_session_release(); // the pinned connection goes back before the handle is freed
  db_close(db);
  wc_arena_swap(prev);
  arena_destroy(a);
  printf("  probe          %d model%s round-tripped, %d skipped, %d failed\n", nok,
         nok == 1 ? "" : "s", nskip, nfail);
  return nfail == 0;
}

// `WEBC_MODEL_DUMP=Post`: one model as JSON, for `webc scaffold`. The descriptor is the only
// place the truth lives, and it lives in the app's process — so the command that generates
// code from a model runs the app, the same way the schema check does.
bool webc_model_dump(const char *name, FILE *out) {
  const WModel *m = nullptr;
  for (i32 i = 0; i < model_registry_count(); i++)
    if (strcmp(model_registry_at(i)->name, name) == 0) m = model_registry_at(i);
  if (!m) {
    printf("-- no model named %s\n", name);
    return false;
  }
  printf("{\"name\":\"%s\",\"table\":\"%s\",\"size\":%d,\"fields\":[", m->name,
         m->table ? m->table : wc_snake_plural(m->name), (int)m->n);
  for (i32 i = 0; i < m->n; i++) {
    const WField *f = &m->fields[i];
    char kind[32];
    size_t kn = model_sql_column_type(f).n;
    snprintf(kind, sizeof kind, "%.*s", (int)(kn < sizeof kind - 1 ? kn : sizeof kind - 1),
             model_sql_column_type(f).p);
    printf("%s{\"name\":\"%s\",\"type\":\"%s\",\"kind\":%d,\"text\":%s,\"num\":%s,"
           "\"bool\":%s,\"enum\":%s,\"vec\":%s,\"pk\":%s,\"required\":%s,"
           "\"unique\":%s,\"max\":%d,\"nullable\":%s}",
           i ? "," : "", f->name, kind, (int)f->kind,
           WC_KIND_IS_TEXT(f->kind) ? "true" : "false",
           (f->kind == WK_F32 || f->kind == WK_F64 || WC_KIND_IS_INT(f->kind)) ? "true" : "false",
           f->kind == WK_BOOL ? "true" : "false", f->en ? "true" : "false",
           f->vec ? "true" : "false", f->q.pk ? "true" : "false",
           f->q.required ? "true" : "false", f->q.unique ? "true" : "false", (int)f->q.max,
           f->q.null ? "true" : "false");
  }
  printf("]}\n");
  (void)out;
  return true;
}

// ---------------------------------------------------------------- seeding

static str slurp(Arena *a, const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) return (str){nullptr, 0};
  str out = {nullptr, 0};
  if (fseek(f, 0, SEEK_END) == 0) {
    long n = ftell(f);
    if (n >= 0) {
      rewind(f);
      char *buf = arena_alloc(a, (size_t)n + 1);
      size_t got = fread(buf, 1, (size_t)n, f);
      buf[got] = 0;
      out = (str){buf, got};
    }
  }
  fclose(f);
  return out;
}

// The rows a model already has, without loading them: a seed that runs on every
// boot must not insert a second copy of the site.
static bool table_has_rows(WDB *db, const WModel *m) {
  char sql[256];
  snprintf(sql, sizeof sql, "select count(*) as n from \"%s\"", m->table ? m->table : "?");
  WRes r = db_exec_sql(db, sql);
  bool any = r.ok && r.nrows > 0 && row_i64(&r.rows[0], "n") > 0;
  wres_free(&r);
  return any;
}

static i32 seed_one(const WModel *m, const char *path, bool reset, bool quiet) {
  if (!m || !path) return 0;
  WDB *db = db_default();
  if (!db) {
    if (!quiet) fprintf(stderr, "webc seed: no database (DATABASE_URL is not set)\n");
    return 0;
  }
  if (reset) {
    char sql[256];
    snprintf(sql, sizeof sql, "delete from \"%s\"", m->table ? m->table : "?");
    WRes d = db_exec_sql(db, sql);
    wres_free(&d);
  } else if (table_has_rows(db, m)) {
    return 0;
  }
  Arena *a = arena_new_labeled(256 * 1024, "seed");
  Arena *prev = wc_arena_swap(a);
  str text = slurp(a, path);
  i32 inserted = 0;
  if (text.n == 0) {
    if (!quiet) fprintf(stderr, "webc seed: cannot read %s\n", path);
    goto done;
  }
  JParse jp = json_parse(a, text);
  if (!jp.ok) {
    if (!quiet) fprintf(stderr, "webc seed: %s is not JSON: %.*s\n", path, WERR_FMT(jp.e));
    goto done;
  }
  JVal *root = jp.v;
  if (root->kind != J_ARR) {
    if (!quiet) fprintf(stderr, "webc seed: %s must hold an array of objects\n", path);
    goto done;
  }
  for (i32 i = 0; i < root->n; i++) {
    JVal *item = root->items[i];
    if (item->kind != J_OBJ) {
      if (!quiet) fprintf(stderr, "webc seed: %s[%d] is not an object\n", path, i);
      continue;
    }
    void *row = arena_zalloc(a, m->size);
    WModelParse p = model_from_json_val(a, m, item, row);
    if (!p.ok) {
      if (!quiet)
        fprintf(stderr, "webc seed: %s[%d] rejected: %.*s\n", path, i, WERR_FMT(p.e));
      continue;
    }
    i64 id = 0;
    if (!db_insert_into(db, m, row, &id)) {
      if (!quiet) fprintf(stderr, "webc seed: %s[%d] not inserted: %s\n", path, i, db_error(db).p);
      continue;
    }
    inserted++;
  }
  if (!quiet && inserted)
    printf("  seed           %-16s %d row%s from %s\n", m->name, inserted,
           inserted == 1 ? "" : "s", path);
done:
  wc_arena_swap(prev);
  arena_destroy(a);
  return inserted;
}

i32 seed_from_json(const WModel *m, const char *path) { return seed_one(m, path, false, false); }

i32 seed_from_json_reset(const WModel *m, const char *path) {
  return seed_one(m, path, true, false);
}

// `<dir>/<table>.json` for every registered model, in registration order. A model
// with no file is skipped: fixtures are per table, and a project usually has one.
i32 seed_all(const char *dir, bool reset) {
  i32 total = 0;
  for (i32 i = 0; i < model_registry_count(); i++) {
    const WModel *m = model_registry_at(i);
    if (m->internal) continue;
    char path[512];
    snprintf(path, sizeof path, "%s/%s.json", dir ? dir : "content", m->table ? m->table : "");
    FILE *f = fopen(path, "rb");
    if (!f) continue;
    fclose(f);
    total += seed_one(m, path, reset, false);
  }
  return total;
}

// ---------------------------------------------------------------- boot hooks
//
// One place where `webc check` and `webc seed` meet the application: both re-run
// the built binary with an environment variable, because that is the only process
// that has the models.
//
//   WEBC_SCHEMA_CHECK=1  compare models with tables, exit 0/1
//   WEBC_SCHEMA_PROBE=1  with WEBC_SCHEMA_CHECK: the round-trip probe, per model
//   WEBC_SCHEMA_DIFF=1   the same comparison as additive SQL (`webc migrate diff`)
//   WEBC_MODEL_DUMP=T    one model as JSON (`webc scaffold`)
//   WEBC_SEED=1          seed from WEBC_CONTENT (default: content), exit 0
//   WEBC_BOOT_ONLY=1     boot and exit: a fast "does the app start?" check
int webc_boot_diagnostics(void) {
  const char *schema = getenv("WEBC_SCHEMA_CHECK");
  const char *seed = getenv("WEBC_SEED");
  const char *only = getenv("WEBC_BOOT_ONLY");
  if (!schema && !seed && !only && !getenv("WEBC_SCHEMA_DIFF") && !getenv("WEBC_MODEL_DUMP"))
    return -1;
  if (seed) {
    const char *dir = getenv("WEBC_CONTENT");
    bool reset = getenv("WEBC_SEED_RESET") != nullptr;
    i32 n = seed_all(dir ? dir : "content", reset);
    printf("  seed           %d row%s\n", n, n == 1 ? "" : "s");
  }
  if (schema) {
    bool ok = webc_schema_report(db_default(), stdout);
    // The probe is the semantic half of the schema stage: the report compares fields to
    // columns, the probe writes one instance per model and reads it back. Both answer,
    // and the stage fails if either does.
    if (getenv("WEBC_SCHEMA_PROBE")) ok = webc_schema_probe() && ok;
    return ok ? 0 : 1;
  }
  if (getenv("WEBC_SCHEMA_DIFF")) {
    webc_schema_diff(db_default(), stdout);
    return 0;
  }
  if (getenv("WEBC_MODEL_DUMP")) {
    webc_model_dump(getenv("WEBC_MODEL_DUMP"), stdout);
    return 0;
  }
  if (only) printf("  boot           ok\n");
  return 0;
}
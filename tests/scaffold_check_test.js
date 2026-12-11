// The scaffolds `webc new` emits must pass the command the docs tell a developer to run.
//
// Nothing in the framework's own suite built a scaffold's *tests*, so the `web` template
// shipped a test file that did not compile — its helper was called `render`, and
// <webc/http.h> owns that word for a server response, so a fresh project failed `webc check`
// in its first minute with an error pointing at the framework instead of at the name. The
// same hole hid a second one: `doctor` called a browser-only app (a `client` set and no
// `server` set) a project with a missing entry, and `webc check` then tried to exec a binary
// that shape never links.
//
// So: scaffold each template into a temp dir and run the real CLI on it.
const { execFileSync } = require('child_process');
const fs = require('fs');
const os = require('os');
const path = require('path');

const CLI = path.resolve(__dirname, '..', 'build', 'webc');

function fail(msg) {
  console.log('  FAIL ' + msg);
  process.exitCode = 1;
}

function run(args, cwd) {
  try {
    return { ok: true, out: execFileSync(CLI, args, { cwd, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] }) };
  } catch (e) {
    return { ok: false, out: (e.stdout || '') + (e.stderr || '') };
  }
}

// wasi-sdk is an optional toolchain (README, "Requirements"): a `web` scaffold has only a
// browser half, so `webc check` on it compiles wasm and cannot pass without it. CI installs
// wasi-sdk, so the assertion runs there; a contributor without it gets a SKIP that says why
// instead of two red lines in a suite the README promised would pass.
function hasWasi() {
  const d = run(['doctor'], os.tmpdir());
  const row = d.out.split('\n').find((l) => l.includes('wasi-sdk')) || '';
  return row.length > 0 && !/missing|not installed|run `webc doctor`/i.test(row) && row.trim().split(/\s+/).length > 1;
}

(function main() {
  console.log('check: the three scaffolds pass the command the docs promise');
  if (!fs.existsSync(CLI)) { console.log('  SKIP: no build/webc (run make cli)'); return; }
  const wasi = hasWasi();
  if (!wasi) console.log('  SKIP web: no wasi-sdk, and a browser-only scaffold cannot be checked without it');

  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'webc-scaffold-'));
  try {
    for (const template of ['web', 'server', 'fullstack']) {
      if (template === 'web' && !wasi) continue;
      const dir = path.join(root, template);
      const made = run(['new', dir, '--template=' + template], root);
      if (!made.ok) { fail(template + ': webc new failed\n' + made.out.slice(0, 400)); continue; }

      // the scaffold must carry the project's own name. It shipped `__NAME__` in the
      // `<h1>` and the header comment instead: the templates are printf formats, and the
      // placeholder was never a `%s`, so the argument was silently ignored.
      const walk = (d) => fs.readdirSync(d, { withFileTypes: true })
        .flatMap((e) => (e.isDirectory() ? walk(path.join(d, e.name)) : [path.join(d, e.name)]));
      let named = false;
      for (const f of walk(dir)) {
        const text = fs.readFileSync(f, 'utf8');
        if (text.includes('__NAME__')) fail(template + ': ' + path.basename(f) + ' still says __NAME__');
        if (text.includes(template)) named = true;
      }
      if (!named) fail(template + ': the scaffold never names the project');

      // The documentation has to be *in the app*. An agent working in a scaffold reported
      // the auth API as undocumented and started hunting the framework checkout for the
      // header; `webc new` now writes the skill into `.webc/docs/`, and this is the test
      // that says so. A router with a dead end is the failure: auth is the leaf that was
      // missing, so it is the one asserted by name.
      const skill = path.join(dir, '.webc', 'docs', 'SKILL.md');
      const auth = path.join(dir, '.webc', 'docs', 'references', 'auth.md');
      if (!fs.existsSync(skill)) fail(template + ': no .webc/docs/SKILL.md — the app carries no documentation');
      else if (!fs.statSync(path.join(dir, '.webc', 'docs', 'references')).isDirectory())
        fail(template + ': .webc/docs has no references/');
      if (!fs.existsSync(auth)) fail(template + ': .webc/docs has no auth leaf');
      else if (!fs.readFileSync(auth, 'utf8').includes('auth_verify'))
        fail(template + ': the auth leaf does not document auth_verify');
      if (!fs.readFileSync(path.join(dir, 'AGENTS.md'), 'utf8').includes('.webc/docs/SKILL.md'))
        fail(template + ': AGENTS.md does not name the documentation');

      const check = run(['check'], dir);
      if (!check.ok) fail(template + ': a fresh scaffold does not pass webc check\n' +
        check.out.split('\n').filter((l) => /error|FAILED|problem/.test(l)).slice(0, 8).join('\n'));
      else if (!check.out.includes('all clear')) fail(template + ': webc check did not say all clear');

      const doctor = run(['doctor'], dir);
      if (!doctor.ok) fail(template + ': webc doctor found a problem in a fresh scaffold\n' + doctor.out);
      else if (!doctor.out.includes('no problems found')) fail(template + ': doctor is not quiet');

      // a browser-only app has no server half, so nothing may try to exec one — and its
      // entry is the client set, not a missing src/main.c
      if (template === 'web') {
        if (!check.out.includes('skipped (browser-only')) fail('web: webc check ran a boot hook a browser-only app has no binary for');
        if (doctor.out.includes('(missing)')) fail('web: doctor calls a client-only project a missing entry');
        if (!doctor.out.includes('12 client') && !doctor.out.includes('1 client'))
          fail('web: doctor does not report the client set as the entry');
      }

      // W12: a filter that matches no suite file is not a green run — "0 suites, 0 failing"
      // reads as success, and the suite that was meant to run never did. (The positive
      // half — a filter that matches a suite still runs it — is what `webc check` above
      // exercises unfiltered, and was checked by hand for the filtered form.)
      if (template === 'fullstack') {
        const filtered = run(['test', '--filter=zzz_no_such_suite'], dir);
        if (filtered.ok) fail('fullstack: webc test --filter=<nothing> exited 0');
        else if (!filtered.out.includes('no suite file matched --filter=zzz_no_such_suite'))
          fail('fullstack: the unmatched filter did not say so: ' + filtered.out.slice(0, 300));

        // 3.27: `webc test <name>` is the same request as `webc test --filter=<name>`. The
        // docs and the skill taught the positional form and the parser refused it, so the
        // two spellings of one request answered differently — the second said "unknown
        // test flag".
        const byFlag = run(['test', '--filter=app'], dir);
        const byName = run(['test', 'app'], dir);
        if (!byFlag.ok)
          fail('fullstack: webc test --filter=app exited non-zero: ' + byFlag.out.slice(0, 300));
        if (!byName.ok)
          fail('fullstack: webc test app exited non-zero — the positional form is not --filter=\n' +
            byName.out.slice(0, 300));
        else if (!/1 suite, 0 failing/.test(byName.out))
          fail('fullstack: webc test app did not run the one suite it names: ' + byName.out.slice(0, 300));
        // …and a positional name that matches nothing gets the same W12 answer.
        const none = run(['test', 'zzz_no_such_suite'], dir);
        if (none.ok) fail('fullstack: webc test <nothing> exited 0');
        else if (!none.out.includes('no suite file matched --filter=zzz_no_such_suite'))
          fail('fullstack: an unmatched positional name did not say so: ' + none.out.slice(0, 300));

        // `webc scaffold` writes code the app owns, from the app's own model — and it was
        // broken on the output of `webc new` itself: the generated file re-declared the
        // header's `Vec(Note)` (an enumerator redefinition), formatted its edit link with the
        // deprecated `fmt()`, and spelled `WEBC_MODEL(Note)` at the start of its first line,
        // which the reserved-name lint reads as a definition. All three cost the command the
        // one thing it promises: a tree that passes `webc check`.
        const admin = run(['scaffold', 'Note'], dir);
        if (!admin.ok) fail('fullstack: webc scaffold Note failed\n' + admin.out.slice(0, 400));
        const adminFile = path.join(dir, 'src', 'admin_note.c');
        if (!fs.existsSync(adminFile)) fail('fullstack: webc scaffold Note wrote no src/admin_note.c');
        else if (!fs.readFileSync(adminFile, 'utf8').includes('#include "app.h"'))
          fail('fullstack: the scaffolded admin file does not include the header it found');
        const afterAdmin = run(['check'], dir);
        if (!afterAdmin.ok)
          fail('fullstack: the app does not pass webc check after `webc scaffold Note`\n' +
            afterAdmin.out.split('\n').filter((l) => /error|FAILED|problem/.test(l)).slice(0, 8).join('\n'));
      }

      // 3.26: the app's sources are compiled once, for every suite, and a source that does
      // not compile used to abort the run before any suite was built — one work-in-progress
      // file took every suite with it and nothing reported. Now the objects are cached on
      // the source's content and a broken file blocks only the suites that needed it.
      if (template === 'server') {
        const objdir = path.join(dir, '.webc', 'tests', 'obj');
        const objs = () => {
          if (!fs.existsSync(objdir)) return '';
          return fs.readdirSync(objdir).filter((f) => f.endsWith('.o'))
            .map((f) => f + ':' + fs.statSync(path.join(objdir, f)).mtimeMs).sort().join(',');
        };
        // the app's own source, warmed by `webc check` above, is not recompiled: the cache
        // key is the content hash, and the test object's name came from its *index* in the
        // source set, so a run re-paid the whole app and a file inserted before another
        // renamed every object behind it.
        const warm = objs();
        const again = run(['test', '--filter=app'], dir);
        if (!again.ok) fail('server: webc test --filter=app exited non-zero\n' + again.out.slice(0, 300));
        else if (!warm) fail('server: webc test cached no objects in .webc/tests/obj');
        else if (objs() !== warm) fail('server: an unchanged tree recompiled its test objects');

        // …and an edit does invalidate them: a cache that never recompiles is worse than
        // no cache, because the failure reads as "my change did nothing".
        fs.appendFileSync(path.join(dir, 'src', 'main.c'), '\n// touched\n');
        const edited = run(['test', '--filter=app'], dir);
        if (!edited.ok) fail('server: webc test after an edit exited non-zero\n' + edited.out.slice(0, 300));
        else if (objs() === warm) fail('server: an edited source did not invalidate its test object');

        // One broken source and two suites: the one that needs the file is blocked by
        // name, the other still runs and reports, and the exit code is still non-zero.
        fs.writeFileSync(path.join(dir, 'src', 'wip.c'),
          '#include <webc/server.h>\nint wip_thing(void) { return 1\n');
        fs.writeFileSync(path.join(dir, 'tests', 'needs_wip_test.c'),
          '#include <webc/test.h>\n' +
          'int wip_thing(void);\n' +
          'TEST(needs_the_unfinished_file) { ASSERT_TRUE(wip_thing() == 1); }\n' +
          'TEST_MAIN()\n');
        const cfgp = path.join(dir, 'webc.json');
        const cfg = JSON.parse(fs.readFileSync(cfgp, 'utf8'));
        cfg.server = (cfg.server || ['src/main.c']).concat(['src/wip.c']);
        fs.writeFileSync(cfgp, JSON.stringify(cfg, null, 2) + '\n');
        const soft = run(['test'], dir);
        if (soft.ok) fail('server: webc test exited 0 with a source that does not compile');
        else if (!soft.out.includes('blocked by src/wip.c (does not compile)'))
          fail('server: the blocked suite did not name the file that blocked it: ' +
            soft.out.slice(0, 600));
        else if (!soft.out.includes('== app_test.c') || !/--- PASS:/.test(soft.out))
          fail('server: the suite that did not need the broken file never ran: ' + soft.out.slice(0, 600));
      }
    }

    // 3.24: the schema gate's second half. A model with no migration used to pass `webc
    // check` — the round-trip probe creates every model's table in a scratch database, so
    // it always answers — and the first write died with `sqlite: no such table`. The check
    // now compares the models with the tables the app will actually have: its own database
    // read-only, or the migrations replayed into a scratch one on a fresh clone.
    const drift = path.join(root, 'drift');
    const made = run(['new', drift, '--template=server'], root);
    if (!made.ok) fail('drift: webc new failed\n' + made.out.slice(0, 400));
    else {
      fs.appendFileSync(path.join(drift, 'src', 'main.c'),
        '\n// a model nothing creates a table for: the shape that passed the gate and died\n' +
        '// on the first write with `sqlite: no such table: book_rows`.\n' +
        'WEBC_MODEL(BookRow, (id, i64, .pk = true), (title, Text))\n' +
        '// …and one whose table exists with a column missing, named the way an app names it.\n' +
        'WEBC_MODEL(Trade, (id, i64, .pk = true), (stopSource, Text))\n' +
        'WEBC_MODEL_TABLE(Trade, "aw_trades")\n');
      fs.appendFileSync(path.join(drift, 'migrations', '0001_init.sql'),
        'create table if not exists aw_trades (id integer primary key autoincrement);\n' +
        'alter table aw_trades add column legacy_note text;\n');
      const bad = run(['check'], drift);
      if (bad.ok) fail('drift: webc check passed with a model no migration creates');
      else {
        for (const want of [
          'book_rows: no such table — run `webc migrate diff --write`',
          'aw_trades: missing column `stopSource` — run `webc migrate diff --write`',
          'schema drift: off',
        ])
          if (!bad.out.includes(want)) fail('drift: the check never said "' + want + '"\n' + bad.out.slice(0, 900));
        // a column the database has and the model does not is a note, not a third problem
        if (!bad.out.includes('`legacy_note` is in the database and not in the model'))
          fail('drift: the leftover column was not reported as a note: ' + bad.out.slice(0, 900));
        if (!bad.out.includes('2 table problems'))
          fail('drift: the leftover column was counted as a failure: ' + bad.out.slice(0, 900));
      }
      // the escape hatch: off by default, and it says which mode it ran in
      const dcfg = path.join(drift, 'webc.json');
      const djson = JSON.parse(fs.readFileSync(dcfg, 'utf8'));
      djson.allow_schema_drift = true;
      fs.writeFileSync(dcfg, JSON.stringify(djson, null, 2) + '\n');
      const allowed = run(['check', '--verbose'], drift);
      if (!allowed.ok)
        fail('drift: "allow_schema_drift": true did not let the check pass\n' + allowed.out.slice(0, 900));
      else if (!allowed.out.includes('schema drift: allowed'))
        fail('drift: the check did not say which mode it ran in: ' + allowed.out.slice(0, 600));
    }
    console.log(wasi ? '  ok   web, server and fullstack scaffold clean'
                     : '  ok   server and fullstack scaffold clean (web skipped: no wasi-sdk)');
  } catch (e) {
    fail('the CLI run itself failed: ' + (e.message || e).slice(0, 400));
  } finally {
    fs.rmSync(root, { recursive: true, force: true });
  }
})();
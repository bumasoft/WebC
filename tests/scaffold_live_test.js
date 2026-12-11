// `webc scaffold live <Model>` — the live page in one command, and the claim that
// matters: a fresh app that runs it passes the whole gate, because the generated
// routes broadcast what the generated test proves the room holds.
const { execFileSync } = require('child_process');
const fs = require('fs');
const os = require('os');
const path = require('path');
const CLI = path.resolve(__dirname, '..', 'build', 'webc');
function fail(m) { console.log('  FAIL ' + m); process.exitCode = 1; }
function run(args, cwd) {
  try { return { ok: true, out: execFileSync(CLI, args, { cwd, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] }) }; }
  catch (e) { return { ok: false, out: (e.stdout || '') + (e.stderr || '') }; }
}
(function main() {
  console.log('scaffold live: the live page passes the whole gate');
  if (!fs.existsSync(CLI)) { console.log('  SKIP: no build/webc (run make cli)'); return; }
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'webc-slive-'));
  try {
    const dir = path.join(root, 'app');
    if (!run(['new', dir, '--template=fullstack'], root).ok) { fail('webc new failed'); return; }
    const s = run(['scaffold', 'live', 'Note'], dir);
    if (!s.ok) { fail('scaffold live failed\n' + s.out.slice(0, 400)); return; }
    const src = path.join(dir, 'src', 'live_note.c');
    const tst = path.join(dir, 'tests', 'live_note_test.c');
    if (!fs.existsSync(src) || !fs.existsSync(tst)) { fail('the files were not written'); return; }
    const body = fs.readFileSync(src, 'utf8');
    if (!body.includes('live_join("notes", "all", live_json(db_all(Note)))'))
      fail('the SSE route does not seed the whole table');
    if (!body.includes('live_broadcast("notes", "all"'))
      fail('the mutations do not broadcast the room');
    // the generated test must carry a real format specifier, not a substituted value:
    // the generator once ate %lld and wrote pointer bits where the id belonged
    if (!/snprintf\(body, sizeof body, "id=%lld"/.test(fs.readFileSync(tst, 'utf8')))
      fail('the generated test lost its %lld — the generator substituted it');
    // the whole gate, on the app the scaffold just touched
    const check = run(['check', '--json'], dir);
    let ok = false;
    try { ok = JSON.parse(check.out).ok === true; } catch (e) { ok = false; }
    if (!ok) fail('the scaffolded app does not pass webc check:\n' + check.out.slice(0, 500));
    // refuses to overwrite without --force
    if (run(['scaffold', 'live', 'Note'], dir).ok) fail('re-scaffolding should say the file exists');

    // A model in a feature folder is the layout AGENTS.md teaches. Every other tool read a
    // `webc.json` path at any depth, and this one read `src/` one level deep — so it missed
    // `src/notes/notes.h` and the two generated files included a name that did not exist.
    const nested = path.join(root, 'nested');
    if (!run(['new', nested, '--template=fullstack'], root).ok) { fail('webc new failed (nested)'); return; }
    fs.mkdirSync(path.join(nested, 'src', 'notes'));
    fs.renameSync(path.join(nested, 'src', 'app.h'), path.join(nested, 'src', 'notes', 'notes.h'));
    fs.writeFileSync(path.join(nested, 'src', 'app.h'), '#pragma once\n#include "notes/notes.h"\n');
    const ns = run(['scaffold', 'live', 'Note'], nested);
    if (!ns.ok) fail('scaffold live in a feature folder failed\n' + ns.out.slice(0, 400));
    else {
      const nbody = fs.readFileSync(path.join(nested, 'src', 'live_note.c'), 'utf8');
      if (!nbody.includes('#include "notes/notes.h"'))
        fail('the nested header was not the one included');
      if (!fs.readFileSync(path.join(nested, 'tests', 'live_note_test.c'), 'utf8')
        .includes('#include "notes/notes.h"'))
        fail('the generated test does not include the nested header');
      const c = run(['check', '--json'], nested);
      let nok = false;
      try { nok = JSON.parse(c.out).ok === true; } catch (e) { nok = false; }
      if (!nok) fail('the nested app does not pass webc check:\n' + c.out.slice(0, 500));
    }

    // The server template declares its model in main.c and has no header at all: the command
    // used to write `#include "app.h"`, a name that template never had, and the compile error
    // pointed at the missing header rather than at the command that invented it. It says the
    // fix instead, and writes nothing.
    const plain = path.join(root, 'plain');
    if (!run(['new', plain, '--template=server'], root).ok) { fail('webc new failed (server)'); return; }
    const nope = run(['scaffold', 'live', 'Todo'], plain);
    if (nope.ok) fail('scaffold live wrote files with no header to include');
    else if (!nope.out.includes('no header under src/ declares'))
      fail('scaffold live did not say why it refused: ' + nope.out.slice(0, 300));
    else if (fs.existsSync(path.join(plain, 'src', 'live_todo.c')))
      fail('scaffold live refused and wrote the file anyway');
  } finally { fs.rmSync(root, { recursive: true, force: true }); }
})();

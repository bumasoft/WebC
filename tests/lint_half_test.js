// `webc lint`'s wrong-half pass must read webc.json, not guess.
//
// Finding #5: the pass accused every .c under src/ of being "in the client set", so a
// server file legitimately including <webc/upload.h> failed the gate with advice it
// could not follow ("move the call into a `server` source" — it *is* one). The fix: only
// files in the client/shared sets (or containing `client_main`) are checked for
// browser-half includes. This fixture proves both directions.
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

function write(p, text) {
  fs.mkdirSync(path.dirname(p), { recursive: true });
  fs.writeFileSync(p, text);
}

// A project with the three sets named, and one file in no set at all.
function scaffold(dir) {
  write(path.join(dir, 'webc.json'), JSON.stringify({
    name: 'half',
    server: ['src/server.c'],
    shared: ['src/view.c'],
    client: ['src/client.c'],
  }, null, 2) + '\n');
  // the server half: <webc/upload.h> is exactly what a server file includes
  write(path.join(dir, 'src', 'server.c'),
    '// the server half: uploads are its business\n#include <webc/upload.h>\n\nGET("/up") { return res_text(200, "ok"); }\n');
  // the shared middle: no browser-half module in sight
  write(path.join(dir, 'src', 'view.c'),
    '// the shared view: markup only\nview(Home) { el("main") { text("home"); } }\n');
  // the client half: clean, for now
  write(path.join(dir, 'src', 'client.c'),
    '// the client half\nclient_main { mount(Home, "#root"); return 0; }\n');
  // a file in no set: the walk still sees it, and client_main is the browser half
  write(path.join(dir, 'src', 'extra.c'),
    '// in no set, but it names client_main: the browser half whatever webc.json says\nclient_main { return 0; }\n');
}

(function main() {
  console.log('lint wrong-half: the sets in webc.json decide, not the directory');
  if (!fs.existsSync(CLI)) { console.log('  SKIP: no build/webc (run make cli)'); return; }

  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'webc-lint-half-'));
  try {
    const dir = path.join(root, 'app');
    scaffold(dir);

    // 1. the server file's include is legitimate: the pass must not accuse it.
    //    The client file's include is not: it must be accused, by name.
    write(path.join(dir, 'src', 'client.c'),
      '// the client half, reaching for a server module\n#include <webc/upload.h>\nclient_main { mount(Home, "#root"); return 0; }\n');
    let r = run(['lint'], dir);
    if (r.ok) { fail('the client file including <webc/upload.h> linted clean — it must fail'); return; }
    if (!r.out.includes('client.c')) { fail('the wrong-half hit does not name client.c:\n' + r.out.slice(0, 600)); return; }
    if (r.out.includes('server.c includes')) { fail('the server file was accused of being in the client set:\n' + r.out.slice(0, 600)); return; }
    console.log('  ok   a client-set file including <webc/upload.h> fails, by name');

    // 2. the same project with a clean client half: the server file's include alone
    //    must lint clean — finding #5 was a gate failing on correct code.
    write(path.join(dir, 'src', 'client.c'),
      '// the client half\nclient_main { mount(Home, "#root"); return 0; }\n');
    r = run(['lint'], dir);
    if (!r.ok) { fail('a server-set file including <webc/upload.h> still fails the lint:\n' + r.out.slice(0, 800)); return; }
    if (r.out.includes('wrong half')) { fail('the clean project still reports a wrong-half hit:\n' + r.out.slice(0, 600)); return; }
    console.log('  ok   a server-set file including <webc/upload.h> lints clean');

    // 3. a file in no set that names client_main is still the browser half: its
    //    browser-half include must be caught (the client_main signal survives).
    write(path.join(dir, 'src', 'extra.c'),
      '// in no set, but it names client_main: the browser half whatever webc.json says\n#include <webc/mail.h>\nclient_main { return 0; }\n');
    r = run(['lint'], dir);
    if (r.ok) { fail('a client_main file including <webc/mail.h> linted clean — it must fail'); return; }
    if (!r.out.includes('extra.c')) { fail('the client_main hit does not name extra.c:\n' + r.out.slice(0, 600)); return; }
    console.log('  ok   a file naming client_main is still checked, whatever the sets say');
  } finally {
    fs.rmSync(root, { recursive: true, force: true });
  }
})();
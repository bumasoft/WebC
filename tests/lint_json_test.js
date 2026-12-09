// `webc lint --json` must emit JSON that parses (spec 1.4).
//
// Finding #12: the hits buffer is seeded with `{"hits":[` (n = 10), and the comma logic
// tested `n > 1` — so the first hit got a leading comma: `{"hits":[,{"file":…`. The
// document failed every parser. This fixture proves both directions: a file with hits
// produces a parseable document whose hits are all there, and a clean file produces a
// parseable empty one.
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

const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'webc-lint-json-'));

// A project with one retired spelling in its server half: `str_fmt(` is a LINT_CODE row.
write(path.join(dir, 'webc.json'), JSON.stringify({
  name: 'lintjson',
  server: ['src/server.c'],
}, null, 2) + '\n');
write(path.join(dir, 'src', 'server.c'),
  '// the retired spelling, on purpose\n' +
  'GET("/a") { return res_text(200, str_fmt("a=%s", "b")); }\n' +
  'GET("/b") { return res_text(200, str_fmt("c=%s", "d")); }\n');

const r = run(['lint', '--json'], dir);
let doc;
try {
  doc = JSON.parse(r.out);
} catch (e) {
  fail('webc lint --json did not parse: ' + e.message + '\n--- output ---\n' + r.out);
  process.exit(1);
}
if (!Array.isArray(doc.hits)) fail('no hits array in the document');
else if (doc.hits.length < 2) fail('expected at least 2 hits, got ' + doc.hits.length);
else {
  for (const h of doc.hits) {
    if (!h.file || !h.line || !h.token || !h.what || !h.instead)
      fail('a hit is missing a field: ' + JSON.stringify(h));
  }
  if (doc.hits[0].token !== 'str_fmt(') fail('the first hit is not the retired token: ' + JSON.stringify(doc.hits[0]));
}
if (doc.fail !== true) fail('a lint with hits must report fail:true');
if (!r.ok) { /* lint exits non-zero on hits: expected */ }

// The clean direction: a project that names nothing retired parses, with zero hits.
const dir2 = fs.mkdtempSync(path.join(os.tmpdir(), 'webc-lint-json2-'));
write(path.join(dir2, 'webc.json'), JSON.stringify({
  name: 'lintjson2',
  server: ['src/server.c'],
}, null, 2) + '\n');
write(path.join(dir2, 'src', 'server.c'),
  'GET("/a") { return res_text(200, "ok"); }\n');
const r2 = run(['lint', '--json'], dir2);
let doc2;
try {
  doc2 = JSON.parse(r2.out);
} catch (e) {
  fail('clean webc lint --json did not parse: ' + e.message + '\n--- output ---\n' + r2.out);
  process.exit(1);
}
if (!Array.isArray(doc2.hits) || doc2.hits.length !== 0) fail('a clean project must have zero hits');
if (doc2.fail !== false) fail('a clean project must report fail:false');

fs.rmSync(dir, { recursive: true, force: true });
fs.rmSync(dir2, { recursive: true, force: true });
if (!process.exitCode) console.log('  ok   webc lint --json parses, with and without hits');
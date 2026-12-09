// The str-initialiser trap (spec 1.1, lint layer): a designated initialiser that assigns
// a bare identifier or string literal to a `str` field of a model leaves `.n = 0`, and
// every consumer of the field fails validation as if it were empty. The rule must fire on
// the trap and stay quiet on the fixes — and it may only speak for fields whose type the
// project index knows (a model's `str` fields), never for a plain struct's fields.
//
// It also pins the one-file-one-pass contract: webc.json's `server` list and the src/ walk
// name the same file twice, and a hit must be reported once, not under both spellings.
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

const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'webc-lint-strinit-'));
write(path.join(dir, 'webc.json'), JSON.stringify({
  name: 'strinit',
  server: ['src/server.c'],
}, null, 2) + '\n');
write(path.join(dir, 'src', 'server.c'),
  '#include <webc/server.h>\n' +
  '\n' +
  '#define LEDGER_CRYPTO_IN "crypto_in"\n' +
  '\n' +
  'WEBC_MODEL(Line, (id, i64, .pk = true),\n' +
  '            (account_id, str, .required = true),\n' +
  '            (amount, i64))\n' +
  '\n' +
  'GET("/trap") {\n' +
  '  // the trap: a model str field assigned a bare macro, no .n\n' +
  '  Line a = (Line){.account_id = LEDGER_CRYPTO_IN};\n' +
  '  // the trap, declaration form\n' +
  '  Line b = {.account_id = LEDGER_CRYPTO_IN};\n' +
  '  // the fix: str_lit\n' +
  '  Line c = (Line){.account_id = str_lit("crypto_in")};\n' +
  '  // the fix: a sibling .n in the same list\n' +
  '  Line d = (Line){.account_id = LEDGER_CRYPTO_IN, .n = 10};\n' +
  '  // not the trap: a whole-str copy\n' +
  '  Line e = (Line){.account_id = a.account_id};\n' +
  '  return json(200, &a, &b, &c, &d, &e);\n' +
  '}\n' +
  '\n' +
  'GET("/plain") {\n' +
  '  // a plain struct is not a model: its `.name = "x"` is correct C, and the rule\n' +
  '  // must not speak for a field whose type the index does not know\n' +
  '  struct { const char *name; } p = {.name = "x"};\n' +
  '  return json(200, &p);\n' +
  '}\n');

const r = run(['lint', '--json'], dir);
let doc;
try {
  doc = JSON.parse(r.out);
} catch (e) {
  fail('webc lint --json did not parse: ' + e.message + '\n--- output ---\n' + r.out);
  process.exit(1);
}
if (!Array.isArray(doc.hits)) {
  fail('no hits array in the document');
  process.exit(1);
}
const strHits = doc.hits.filter(h => h.token === 'account_id');
if (strHits.length !== 2)
  fail('expected exactly 2 str-init hits (the two traps), got ' + strHits.length +
       ': ' + JSON.stringify(doc.hits));
else {
  const lines = strHits.map(h => h.line).sort((a, b) => a - b);
  if (lines[0] !== 11 || lines[1] !== 13)
    fail('the hits are not on the two trap lines (11, 13): ' + JSON.stringify(lines));
}
// one file, one pass: the same file is named by webc.json and by the src/ walk
const files = new Set(doc.hits.map(h => h.file.replace(/^\.\//, '')));
if (files.size !== 1 || !files.has('src/server.c'))
  fail('the file was linted under more than one spelling: ' + JSON.stringify([...files]));
if (doc.fail !== true) fail('a lint with hits must report fail:true');

fs.rmSync(dir, { recursive: true, force: true });
if (!process.exitCode) console.log('  ok   webc lint flags the str-initialiser trap, and only the trap');
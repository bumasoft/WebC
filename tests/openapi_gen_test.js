// The three generation defects of finding #9, each asserted against a real scaffold
// whose sources are rewritten to carry the defect:
//   (a) a `.no_json` field must not be advertised in openapi.json or webc.client.ts —
//       it is the fifth tuple item, past dsl_split's four-part cap, so the index used
//       to drop the qualifier and the shape gained a field the wire never carries;
//   (b) a route with two `json(200, …)` branches must emit one "200" key, not two —
//       duplicate keys are legal-ish JSON at best and a validator flags them;
//   (c) `json_list`/`json` over a paged read (`db_page`) must keep the element's $ref —
//       the old "last identifier" rule read the page handle as the element type.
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

(function main() {
  console.log('openapi generation: the three defects of finding #9 stay fixed');
  if (!fs.existsSync(CLI)) { console.log('  SKIP: no build/webc (run make cli)'); return; }

  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'webc-gen-'));
  try {
    const dir = path.join(root, 'app');
    const made = run(['new', dir, '--template=fullstack'], root);
    if (!made.ok) { fail('webc new failed\n' + made.out.slice(0, 400)); return; }

    // a model whose secret field carries three qualifiers — `.no_json` is the fifth
    // tuple item, the one dsl_split's four-part cap used to cut off
    fs.writeFileSync(path.join(dir, 'src', 'app.h'),
      '#ifndef APP_H\n#define APP_H\n#include <webc/webc.h>\n' +
      'WEBC_MODEL(Note,\n' +
      '  (id,     i64,  .pk = true),\n' +
      '  (body,   Text, .required = true, .max = 500),\n' +
      '  (secret, Text, .required = true, .max = 100, .no_json = true))\n' +
      '#endif\n');

    // three routes: a plain list, a route answering 200 from two branches, and a
    // paged read whose element type the last-identifier rule used to lose
    fs.writeFileSync(path.join(dir, 'src', 'server.c'),
      '#include "app.h"\n' +
      'GET("/api/notes") { return json(200, db_all(Note)); }\n' +
      'GET("/api/both") {\n' +
      '  if (path_i64("x") > 0) return json(200, db_all(Note));\n' +
      '  return json(200, db_all(Note));\n' +
      '}\n' +
      'GET("/api/paged") {\n' +
      '  Where w = {0};\n' +
      '  Page pg = {0};\n' +
      '  return json(200, db_page(db, Note, &w, &pg));\n' +
      '}\n');

    const gen = run(['openapi'], dir);
    if (!gen.ok) { fail('webc openapi failed\n' + gen.out.slice(0, 600)); return; }
    const file = path.join(dir, 'openapi.json');
    if (!fs.existsSync(file)) { fail('no openapi.json was written'); return; }
    const raw = fs.readFileSync(file, 'utf8');

    let d = null;
    try { d = JSON.parse(raw); }
    catch (e) { fail('openapi.json is not valid JSON: ' + e.message); return; }

    // (a) the .no_json field is absent from the schema and from the TS client
    const note = d.components && d.components.schemas && d.components.schemas.Note;
    if (!note) { fail('the Note schema is missing'); return; }
    if (note.properties.secret) fail('(a) .no_json: secret must not be advertised in openapi.json');
    if (!note.properties.body || note.properties.body.maxLength !== 500)
      fail('(a) the quals span must still carry .max past the cap (body.maxLength)');
    if (!note.required || !note.required.includes('body'))
      fail('(a) the quals span must still carry .required past the cap');

    const ts = run(['client', '--ts'], dir);
    if (!ts.ok) { fail('webc client --ts failed\n' + ts.out.slice(0, 400)); return; }
    const tsFile = path.join(dir, 'webc.client.ts');
    if (!fs.existsSync(tsFile)) { fail('no webc.client.ts was written'); return; }
    const tsRaw = fs.readFileSync(tsFile, 'utf8');
    if (/secret/.test(tsRaw)) fail('(a) .no_json: secret must not be advertised in webc.client.ts');
    if (!/interface Note/.test(tsRaw)) fail('(a) the Note interface is missing from webc.client.ts');

    // (b) one "200" key per route: the fixture has exactly three routes, each answering
    //     200 once — a duplicated key in /api/both would make the count four
    const n200 = (raw.match(/"200":/g) || []).length;
    if (n200 !== 3)
      fail('(b) expected one "200" per route (3 total), found ' + n200 +
           ' — a route with two json(200) branches emitted a duplicate key');

    // (c) the paged read keeps the element's $ref, and the merged 200 is the union
    const paged = d.paths['/api/paged'] && d.paths['/api/paged'].get;
    if (!paged) { fail('(c) /api/paged is missing'); return; }
    const pagedSchema = paged.responses['200'] &&
      paged.responses['200'].content['application/json'].schema;
    if (!pagedSchema || pagedSchema.type !== 'array' ||
        !pagedSchema.items || !pagedSchema.items.$ref ||
        !pagedSchema.items.$ref.endsWith('/Note'))
      fail('(c) json over db_page must keep the element $ref, got ' +
           JSON.stringify(pagedSchema));

    const both = d.paths['/api/both'] && d.paths['/api/both'].get;
    const bothSchema = both && both.responses['200'] &&
      both.responses['200'].content['application/json'].schema;
    if (!bothSchema || bothSchema.type !== 'array' ||
        !bothSchema.items || !bothSchema.items.$ref)
      fail('(b) the merged 200 must be the union of the branches (a list of Note), got ' +
           JSON.stringify(bothSchema));

    if (!process.exitCode) console.log('  ok');
  } finally {
    fs.rmSync(root, { recursive: true, force: true });
  }
})();
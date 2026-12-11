// `webc proto` — the generator, and the drift gate that keeps a table honest (dx spec 4.15).
//
// The reader is proved against real bytes in tests/proto_test.c. This suite is about the two
// things only the CLI can do: emit valid C from a real `.proto`, and refuse a tree whose
// generated table no longer matches the file it came from.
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

// protobuf's own addressbook example, trimmed: the shape an API definition has — a nested
// enum, required/optional/repeated, one message naming another.
const PROTO = `syntax = "proto2";
package tutorial;

message Person {
  required string name = 1;
  required int32 id = 2;
  optional string email = 3;   // "an entry is a person plus what we know about them"

  enum PhoneType {
    MOBILE = 0;
    HOME = 1;
    WORK = 2;
  }

  optional double score = 5;
  repeated int32 lucky = 6;
}

message AddressBook {
  repeated Person people = 1;
  optional string owner = 2;
}
`;

(function main() {
  console.log('proto: a .proto becomes tables, and a stale table is caught');
  if (!fs.existsSync(CLI)) { console.log('  SKIP: no build/webc (run make cli)'); return; }

  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'webc-proto-'));
  try {
    fs.writeFileSync(path.join(dir, 'addressbook.proto'), PROTO);
    const gen = run(['proto', '--in', 'addressbook.proto', '--out', 'tables.c'], dir);
    if (!gen.ok) { fail('webc proto failed:\n' + gen.out.slice(0, 600)); return; }
    const tables = fs.readFileSync(path.join(dir, 'tables.c'), 'utf8');
    // the numbers, the kinds and the presence — the three things a hand copy gets wrong
    const wants = [
      ['.num = 1, .wire = WC_PB_LEN, .kind = WC_PB_KIND_TEXT, .presence = WC_PB_REQUIRED', 'the required name'],
      ['.num = 2, .wire = WC_PB_VARINT, .kind = WC_PB_KIND_I32, .presence = WC_PB_REQUIRED', 'the required id'],
      ['.num = 3, .wire = WC_PB_LEN, .kind = WC_PB_KIND_TEXT, .presence = WC_PB_OPTIONAL', 'the optional email'],
      ['.num = 5, .wire = WC_PB_64, .kind = WC_PB_KIND_F64', 'the double'],
      ['.presence = WC_PB_REPEATED, .name = "lucky"', 'the repeated int32'],
      ['.kind = WC_PB_KIND_MSG, .presence = WC_PB_REPEATED, .name = "people"', 'the repeated message'],
    ];
    for (const [needle, why] of wants)
      if (!tables.includes(needle)) fail('the generated table lost ' + why + ': wanted ' + needle);
    // the enum, with every value
    for (const v of ['{"MOBILE", 0}', '{"HOME", 1}', '{"WORK", 2}'])
      if (!tables.includes(v)) fail('the generated enum lost ' + v);
    // the provenance line the drift gate reads
    if (!/webc:proto addressbook\.proto sha256:[0-9a-f]{64}/.test(tables))
      fail('the generated file carries no source hash:\n' + tables.slice(0, 200));

    // The generated C has to compile and link: a table that does not build is worse than no
    // table, because it looks like an answer.
    // The framework is C23; a `cc` that predates it (gcc 12 on Debian is one) refuses the
    // flag, and that is a fact about the machine, not about the tables. Try the compilers the
    // toolchain itself would pick, and skip only for the *flag*.
    const inc = path.resolve(__dirname, '..', 'include');
    let compiled = false, saidNoStandard = false, firstErr = '';
    for (const cc of [process.env.CC, 'clang', 'cc'].filter(Boolean)) {
      try {
        execFileSync(cc, ['-std=c23', '-fsyntax-only', '-I', inc, 'tables.c'],
                     { cwd: dir, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] });
        compiled = true;
        break;
      } catch (e) {
        const out = (e.stdout || '') + (e.stderr || '');
        if (!firstErr) firstErr = out;
        if (/unrecognized command.line option '-std=c23'|-std=c2x/.test(out)) saidNoStandard = true;
      }
    }
    if (!compiled && saidNoStandard) console.log('  SKIP: no C23 compiler here, so the generated C was not compiled');
    else if (!compiled) fail('the generated tables do not compile:\n' + firstErr.slice(0, 600));

    // --check agrees now…
    const fresh = run(['proto', '--in', 'addressbook.proto', '--out', 'tables.c', '--check'], dir);
    if (!fresh.ok) fail('--check disagrees with a table it just wrote:\n' + fresh.out.slice(0, 400));

    // …and disagrees after one field number moves, which is the whole point: a decoder with a
    // stale table compiles, runs, and silently drops a field.
    fs.writeFileSync(path.join(dir, 'addressbook.proto'),
                     PROTO.replace('optional double score = 5;', 'optional double score = 9;'));
    const stale = run(['proto', '--in', 'addressbook.proto', '--out', 'tables.c', '--check'], dir);
    if (stale.ok) fail('--check passed a table whose .proto moved a field number');
    if (!stale.out.includes('older than')) fail('the drift message does not say what is wrong:\n' + stale.out);

    // the same check inside `webc check`, from the marker the generated file carries
    fs.writeFileSync(path.join(dir, 'webc.json'), JSON.stringify({
      name: 'protoapp', server: ['src/main.c'],
    }, null, 2) + '\n');
    fs.mkdirSync(path.join(dir, 'src'), { recursive: true });
    fs.copyFileSync(path.join(dir, 'tables.c'), path.join(dir, 'src', 'tables.c'));
    fs.writeFileSync(path.join(dir, 'src', 'main.c'),
                     '#include <webc/server.h>\nint main(void) { return 0; }\n');
    // the marker names the .proto relative to the project root, as `webc proto --in` wrote it
    const chk = run(['check', '--verbose'], dir);
    if (!chk.out.includes('older than the .proto')) {
      fail('`webc check` did not catch the drifted table in the tree:\n' + chk.out.slice(0, 800));
    }
    // regenerate through the CLI so the header is the one the check expects, then it is quiet
    const regen = run(['proto', '--in', 'addressbook.proto', '--out', 'src/tables.c'], dir);
    if (!regen.ok) fail('regenerating into src/ failed:\n' + regen.out.slice(0, 400));
    const chk2 = run(['check', '--verbose'], dir);
    if (chk2.out.includes('older than the .proto'))
      fail('`webc check` still reports drift after regenerating:\n' + chk2.out.slice(0, 800));
    console.log('  ok   the tables carry the numbers, the kinds and the presence, they compile,');
    console.log('       and a .proto that moved a field number is caught — by --check and by');
    console.log('       `webc check` from the generated file\'s own marker');
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
})();
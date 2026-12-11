// A failed build must say what the line says, not only where the line is.
//
// Finding #3: `webc build` failures printed `./src/server.c:108:68` plus the diagnostic,
// but not the offending line's text — the reader had to run `sed -n '108p'` themselves.
// The fix renders the source line (and one line of context) with a caret under the
// column, clang-style. This test is the snapshot: a deliberately broken fixture, and the
// rendered output must contain the source line, the caret, and the sentence.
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
  console.log('build errors: the line the error points at is printed under it');
  if (!fs.existsSync(CLI)) { console.log('  SKIP: no build/webc (run make cli)'); return; }

  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'webc-builderr-'));
  try {
    const dir = path.join(root, 'app');
    const made = run(['new', dir, '--template=server'], root);
    if (!made.ok) { fail('webc new failed\n' + made.out.slice(0, 400)); return; }

    // Break a known line: the todo list hides `t->id` in its toggle form, and `idd` is
    // not a member. The line before it is distinctive, so the context check below is real.
    const src = path.join(dir, 'src', 'main.c');
    let text = fs.readFileSync(src, 'utf8');
    const before = 'hidden_i("id", t->id);';
    const after = 'hidden_i("id", t->idd);';
    if (!text.includes(before)) { fail('the scaffold no longer contains the line this test breaks: ' + before); return; }
    text = text.replace(before, after);
    fs.writeFileSync(src, text);
    const lines = text.split('\n');
    const broken_line = lines.findIndex(l => l.includes('t->idd')) + 1;
    const context_line = lines[broken_line - 2].trim(); // the line the rendering must show above

    const built = run(['build'], dir);
    if (built.ok) { fail('the broken fixture built — the test needs a real error'); return; }
    const out = built.out;

    // The location, as before.
    if (!out.includes(`main.c:${broken_line}:`)) {
      fail('the error does not name the broken line (expected main.c:' + broken_line + '):\n' + out.slice(0, 600));
      return;
    }
    // The source line itself — the half finding #3 said was missing.
    if (!out.includes(after)) {
      fail('the rendered error does not contain the offending source line:\n' + out.slice(0, 600));
      return;
    }
    // One line of context above it, numbered.
    if (!out.includes(`${broken_line - 1} |`) || !out.includes(context_line)) {
      fail('the rendered error does not contain the line of context above the error:\n' + out.slice(0, 600));
      return;
    }
    // The caret under the column.
    if (!/\^/.test(out)) {
      fail('the rendered error has no caret under the column:\n' + out.slice(0, 600));
      return;
    }
    // And the sentence, in WebC's words or the compiler's.
    if (!out.includes('idd')) {
      fail('the rendered error does not carry the diagnostic message:\n' + out.slice(0, 600));
      return;
    }
    console.log('  ok   the source line, its context and the caret are printed under the error');

    // dx spec 4.7: a header that says an out-parameter is required is a promise the compiler
    // keeps at the call site. A hand-written scanner dereferenced its `u64 *out` and took a
    // whole server down (`SIGSEGV at 0`) because one caller passed nullptr by design; now the
    // call does not build, and the sentence names the parameter.
    const nullable = path.join(dir, 'src', 'main.c');
    let withNull = fs.readFileSync(nullable, 'utf8').replace('t->idd', 't->id'); // undoing the break above
    // `str_to_i64` is annotated `wc_nonnull(2)`; nothing else in this app has to change.
    withNull +=
      '\nvoid wc_null_out_probe(void) { i64 v = 0; (void)str_to_i64(str_lit("12"), nullptr); (void)v; }\n';
    fs.writeFileSync(nullable, withNull);
    const nullbuild = run(['build'], dir);
    const nullout = nullbuild.out;
    if (nullbuild.ok) {
      fail('a null out-parameter built — the annotation is not reaching the app');
    } else if (!nullout.includes('non-null')) {
      fail('the null out-parameter failed without naming the requirement:\n' + nullout.slice(0, 800));
    } else if (!nullout.includes('str_to_i64')) {
      fail('the null out-parameter error does not name the callee:\n' + nullout.slice(0, 800));
    } else {
      console.log('  ok   a null out-parameter is a build error, and names the callee');
    }
  } finally {
    fs.rmSync(root, { recursive: true, force: true });
  }
})();
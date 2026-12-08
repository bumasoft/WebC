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
  } finally {
    fs.rmSync(root, { recursive: true, force: true });
  }
})();
// A log level called as a function has to be told what it is.
//
// Finding #2: `LOG_INFO("…", …)` in a job body. `log.h` declares
// `typedef enum LogLevel : u8 { LOG_DEBUG, LOG_INFO, … }` and separately
// `#define log_info(msg_, ...)`. The compiler's answer was
//   called object type 'u8' (aka 'unsigned char') is not a function or function pointer
// accurate, and nowhere near helpful: it does not say "the macro is log_info()". The build
// translator now reads the line the caret points at and says so.
//
// This is the snapshot: a deliberately misspelled fixture, and the rendered output must name
// the macro that was meant.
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
  console.log('log spelling: LOG_INFO(...) is told that the macro is log_info()');
  if (!fs.existsSync(CLI)) { console.log('  SKIP: no build/webc (run make cli)'); return; }

  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'webc-logspell-'));
  try {
    const dir = path.join(root, 'app');
    const made = run(['new', dir, '--template=server'], root);
    if (!made.ok) { fail('webc new failed\n' + made.out.slice(0, 400)); return; }

    // The misspelling, at file scope: a level is a value, so calling it is an error whatever
    // the surrounding code does.
    const src = path.join(dir, 'src', 'main.c');
    const probe = '\nstatic void webc_log_spelling_probe(void) { LOG_INFO("the ferry is late"); }\n';
    fs.appendFileSync(src, probe);
    const line = fs.readFileSync(src, 'utf8').split('\n').findIndex(l => l.includes('LOG_INFO(')) + 1;

    const built = run(['build'], dir);
    if (built.ok) { fail('the misspelled fixture built — the test needs a real error'); return; }
    const out = built.out;

    if (!out.includes(`main.c:${line}:`)) {
      fail('the error does not name the misspelled line (expected main.c:' + line + '):\n' + out.slice(0, 600));
      return;
    }
    // The half finding #2 said was missing: the name of the thing that was meant.
    if (!out.includes('log_info()')) {
      fail('the rendered error does not name the macro that was meant:\n' + out.slice(0, 600));
      return;
    }
    if (!out.includes('LogLevel')) {
      fail('the rendered error does not say what LOG_INFO is:\n' + out.slice(0, 600));
      return;
    }
    console.log('  ok   LOG_INFO(...) is answered with the macro it meant, log_info()');
  } finally {
    fs.rmSync(root, { recursive: true, force: true });
  }
})();
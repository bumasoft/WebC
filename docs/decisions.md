# Decisions

One entry per decision that changed the shape of the project, in the order they were taken. The
site's `decisions` page is generated from this file, one card per `## D<n>` heading.

## D1 — Licence: Apache-2.0

Taken before the repository was published, and before the first outside patch arrived.

Apache-2.0 over MIT for the explicit patent grant and the NOTICE obligation: a framework that ships
an HTTP server, an auth layer, a template engine and a database driver is the kind of thing a
company's legal review reads before adopting, and the patent clause is what makes that review short.
The cost is a slightly longer licence; the benefit is that the answer to "can we ship this?" is one
word.

The licence text in `LICENSE` is the canonical Apache License 2.0 from
`https://www.apache.org/licenses/LICENSE-2.0.txt`, with only the copyright line in the appendix
filled in. `NOTICE` carries the attribution and the list of libraries that are linked but never
vendored. Every C source file carries `// SPDX-License-Identifier: Apache-2.0` on line 1, so the
licence survives a file being copied out of the tree; `sh scripts/spdx.sh --check` fails when a file
is missing it.

## D2 — The name stays WebC, and there is no npm package

"WebC" is also the name of 11ty's deprecated single-file web-component format and of Motion Canvas's
compiler. The name is kept anyway: this is a C framework, not a web-component format, and one
sentence of README answers the collision better than a rename would.

npm and Node packaging are explicitly **out of scope**. WebC ships one static binary and a framework
tree; there is no package to install into `node_modules` and no intention to make one. `node` appears
in the requirements only as an optional local dependency of the JS-bridge and `check` test suites.
## D3 — Linux is a supported platform, and the epoll backend is the default there

The scheduler had two backends from the beginning — kqueue and epoll — but only kqueue was ever
built, so the epoll one was dead code that had never met a compiler. Shipping a framework whose
README says "Linux is experimental" is a promise to fix it later at a worse price, and the price
turned out to be small: the split was three `#include`s, the `WC_UCTX_*` register fields for
`aarch64` and `x86_64`, and the link flags.

`WC_EPOLL_NETPOLL` is now defined automatically on `__linux__` (`WC_NO_EPOLL_NETPOLL` opts out), so
an app built with the documented house-rule command — `cc -std=c23 -I include app.c
build/libwebc.a` — links on Linux without knowing that the flag exists. `-lsqlite3`, `-lz` and
`-lpthread` are link flags on every platform, and TLS is found through `pkg-config` instead of the
Homebrew prefix. The suite runs green on `ubuntu:24.04` (aarch64 and x86_64, clang 21) and the CI
matrix leg is required, not `continue-on-error`: a red row that nobody reads is worse than no row.

What Linux does *not* get yet is proof that the artefact works: `release.yml` has built linux
`x86_64` and `aarch64` rows since before the port, but nothing ever unpacked the tarball and ran
it. That smoke test is the next piece of release work; until it exists, a Linux user's supported
path is the checkout.

## D4 — The compiler floor is clang 21, because the suite uses `#embed`

`#embed` is C23 and it is the only sane way to put the JS bridge and the wasi module into the CLI
binary without a code generator step. Clang has had it since 19, GCC 15 shipped it, but the test
suite is the binding constraint: `tests/dx3_test.c` embeds a file, so a compiler without `#embed`
cannot run `make test` at all. The floor is therefore stated as **clang 21**, which is what the
tree is developed and measured on and what CI pins. Saying "18" and then failing on the first test
would be worse than asking for a newer compiler.

## D5 — LeakSanitizer is off by default on Linux, and the leaks became a debt gate

The suite builds with `-fsanitize=address,undefined`. On Linux that includes LeakSanitizer, which
macOS's ASan does not have, so two lesson suites that had always passed on Darwin reported leaks
the moment they ran on glibc — 25 KB in 9 allocations, all of them in `db_exec` and the migration
path. They are real leaks, they are pre-existing, and they are not a port regression.

Turning them into a red gate on day one would have blocked the entire Linux leg on work that has
nothing to do with Linux. `cmd_test()` therefore sets `ASAN_OPTIONS=detect_leaks=0` on Linux unless
the caller set it, and `make test-leaks` runs the same suite with `WEBC_TEST_LEAKS=1` to reproduce
the report on demand. The debt is written down here rather than hidden: the goal is `make test-leaks`
green and `make test` without the override.

## D6 — One number, in `VERSION`, and `webc new` writes a different one

The tree said `0.1.0` in eleven places: the CLI's `--version`, the LSP and MCP `serverInfo`
handshakes, the site's header and footer, the editor extension's `package.json`, the scaffold
templates, and a Homebrew formula. Any release would have updated eight of them.

The number now lives in `VERSION` at the repository root and reaches the CLI as
`-DWEBC_VERSION` (with a `0.0.0-dev` fallback in `<webc/core.h>` so a hand-written `cc` line still
compiles), the site through `website/build.py`, and the extension through
`tools/check-version.py`, which is a gate rather than a convention: it fails when the file, the
built binary, the committed pages, `editors/vscode/package.json` or an exact tag disagree, and it
also refuses a *literal* equal to the current version inside any C source, because that is a
number that looks right today and wrong on release day.

`APP_VERSION_DEFAULT` stays a literal and stays `0.1.0`: it is the version `webc new` writes into a
fresh app's `webc.json`, which is a different question from the framework's own number. Collapsing
the two would have every generated project claim to be the toolchain.

`Formula/webc.rb` is gone. It pointed at `webc-darwin-arm64.tar.gz` (the artefacts are
`darwin-aarch64`), at a `FILL_ME_IN` tag and at sixty-four zeroes, and a half-filled formula in a
public repository is worse than no formula: `brew` users get the same `curl | sh` line. A tap is
worth doing on the day there is a tap, generated from the published digest.

## D7 — The installer refuses a tarball nobody vouched for

`install.sh` fetched a tarball and unpacked it into `~/.local` without ever looking at the
`.sha256` the release publishes beside it. The digest names the *platform* file
(`webc-darwin-aarch64.tar.gz`) while the download lands as `webc.tar.gz`, so `shasum -c` cannot be
used directly — the digests are compared instead (`sha256sum` where it exists, `shasum -a 256` on
the macOS boxes that only have that), and a missing `.sha256` is a refusal rather than a warning:
`set -eu` turns a digest it failed to compute into an abort, not an empty string that matches.

That check is now tested, because a comparison nobody has seen fail is a comparison that does not
work: `scripts/test-install.sh` builds a fake release in a temp directory, serves it over
`file://` (through `WEBC_BASE_URL`, which also makes mirrors and air-gapped installs possible) and
drives three cases — matching digest installs and the installed CLI reports the version, one
changed byte is refused with exit 1 and nothing unpacked, and an unpublished digest is refused
too. `make install-test`, in CI.

## D8 — Pages publishes `website/` from a workflow, because branch publishing cannot

The plan was "Settings → Pages → `main` / `website`". GitHub does not offer that: branch publishing
accepts exactly two paths, `/` and `/docs`, and the API answers `422 /source/path: "/website" is not
a possible value` for anything else. The two ways out were to rename the generated site to `docs/` —
where the Markdown it is built from already lives, so the two would have to be separated first — or
to deploy with GitHub Actions, where the directory is ours to choose, and fail *before* anyone gets
a 404 that looks like a broken repository.

`.github/workflows/pages.yml` uploads the committed `website/` and deploys it. It builds nothing: the
site is generated and committed, and the `docs` job in `ci.yml` fails when `website/` and its sources
disagree — so a published page cannot differ from the reviewed one, because the bytes served are the
bytes in the commit. The workflow checks that what it is about to publish is a site (`index.html`,
`404.html`, `.nojekyll`, and the `.release` marker that makes the footer's version line reproducible)
and prints the version it documents before deploying.

The cost is one more workflow and the fact that the deployed site is a Pages artifact rather than a
branch checkout. The benefit is that `website/` keeps its name and CI keeps its hold on it.

## D9 — `fmt()` returns `str` in the next major

`fmt()` returns `const char *` while the APIs around it take `str`, so the common mistake — assigning a
`fmt()` result into a `str` field — compiles with `.n = 0` and fails at runtime instead of at the call
site. The fix is staged rather than silent: `fmt` is now marked
`__attribute__((deprecated("use fmt_s: it returns str")))`, so the mistake is loud where it is made,
and in the next major `fmt()` returns `str` — the same arena lifetime, the same semantics as `fmt_s` —
with `fmt_s` becoming the alias. Existing apps get one minor of warnings before the return type moves;
nothing breaks without having been told.

## D10 — `str` is the canonical string type for every public API

The public headers disagree with themselves: `for_each` yields pointers while `push`/`str_eq` expect
values, `live_connect` takes `const char *` while `webc_post` takes `str`. Each mismatch costs a
compile-fix cycle, and the inventory of them is the argument for a rule rather than a patch list.

The rule: **`str` is the canonical string type for every public API.** Containers yield what their
iteration needs, but every value-taking helper has a pointer-friendly sibling — a `*_p` suffix —
where the mismatch actually occurs. The inventoried signatures are unified behind deprecation shims
(`__attribute__((deprecated))` wrappers keeping the old spelling) in the next minor, and the shims are
removed in the next major. The cost is a generation of dual spellings; the benefit is that the next
mismatch has a rule to be measured against.

## D11 — `shared.h` includes `http.h`: the include weight does not demand a split

The view half (`shared.h`) could not see `cookie()` and the other request accessors, because it
did not include `http.h` — and a compile error is not a hint. There is no include cycle:
`http.h` does not include `shared.h`. Two options were on the table, and the choice was deferred
until build time was measured across `examples/`:

1. include `<webc/http.h>` from `include/webc/shared.h` — the smallest change, at the cost of the
   include weight every view half pays;
2. split the request accessors — `req_cookie`, `webc_req_current`, the `cookie()` macro — into a
   small `webc/req.h` that both headers include, keeping the view half's include list honest.

**Option 1 landed.** Measured, not assumed: a view TU compiles ~5% slower with `http.h` in it
(accounts 0.076s → 0.080s, todo 0.067s → 0.071s, median of 15 runs), and a view TU is a small
fraction of an example build — the full-build delta is inside run-to-run noise. Option 2 would
save a few percent but costs a new header, surgery on `http.h`, and an api.txt header bump; the
include weight does not demand it, so the simpler include stands. `http.h` is already wasm-safe —
`fe.c` and `dom.c`, both in the wasm source set, include it today.

`shared.h`'s header comment now states what the view half can see, with the one caveat that
matters: the accessors read the *current* request, and the browser half has none —
`webc_req_current()` lives in `http.c`, which is not in the wasm source set — so a view that
calls `cookie()` and also compiles for the browser guards the call with an `#ifndef` on the
wasm target, the guard the framework's own `fe.c` puts around the same call.

## D12 — `db_group_sum` is deferred, with a trigger

The ORM has no `group by`, and the documented workaround — a filtered read plus a sum in C — is
acceptable at MVP scale; the report that raised it agreed. A `db_group_sum(db, T, group_field,
sum_field)` helper is therefore **deferred, not refused**, with the trigger written down: an app that
needs it twice. Until then the workaround is the answer, and the worked example (spend per model,
revenue per day) lives in the ORM guide.

## D13 — `-Wmissing-field-initializers` ships for app sources; the lint rule names the trap

A `const char *` assigned into a `str` field compiles with `.n = 0` and no diagnostic — the silent
half of the friction that made every posting fail validation as `WC_POST_INVALID`. The plan was two
layers: a lint rule that flags the shape (a designated initialiser assigning a bare identifier or
string-literal macro to a `str` field without a sibling `.n`), and `webc build` adding
`-Wmissing-field-initializers` for first-party app sources only, with framework headers compiled
`-isystem` so their partial designated initialisers stay quiet. The compiler layer ships only if
the noise across `examples/` is acceptable.

**Both layers landed.** The compiler layer ships: `webc build` adds `-Wmissing-field-initializers`
for app sources and compiles the framework headers with `-isystem`, so their partial initialisers
(`WC_QUAL` and friends) stay quiet — the warning is for first-party code, and only first-party
code. Measured: 0 warnings across all examples in a real build; the one warning seen anywhere came
from compiling the stdlib's browser-only source directly, outside the build's flag set. The lint
layer speaks only for fields whose type the index knows: a plain struct's `.name = "x"` is correct
C, `in.email` is a whole-str copy, and `str_lit(...)` is the fix — none of them are the trap.

**It is an error now (DX spec D20).** A warning that a scaffolded app never reads is a warning the
compiler paid for and nobody collected: of the seventy-one diagnostics a port of a 16k-line app
carried, this was the only class that failed at runtime rather than at compile time, and it failed
hours later as a validation message about a field that looked populated. `-Werror=missing-field-
initializers` is on for first-party sources, relaxable the usual way (`-w`, `-Wno-error=…` in the
project's `cflags`), and `webc doctor` prints which policy is in force, so "the initialiser warning
is on in this project" is a row rather than a belief.

## D14 — The patch stream carries properties, not only attributes

A checkbox rendered with `checked(f->on)` compiled, rendered `checked=""` for `true`, and came back
unticked in the browser. The cause is not the renderer: `checked` is a DOM **property**, the
browser's dirty flag pins `.checked` after any script writes it, and `setAttribute("checked", "")`
is a no-op on a node the user (or the applier) has already touched. `setAttribute` is a value
assignment for the attribute table and an *event* for the property: it runs the same update steps
the user's click runs, which is why writing it twice re-fires the change.

So the patch stream carries properties next to attributes, distinguished by a leading `#` in the
same list (`#checked`, `#indeterminate`, `#value`, `#selectedIndex`) — not a new op in the snapshot,
the diff and the sweep, but a second kind of entry in the list they already carry. The server half
translates `#checked` back to a real attribute for the first paint, so a page with no JavaScript is
still correct, and a render that stops writing a property writes it back (`false`), because "the app
stopped setting it" and "the app wants it off" are the same request.

The four are the ones a form needs and the ones the DOM defines as properties with a dirty flag.
`disabled`, `selected` and `required` stay attributes: the browser reads them from the markup on
every access, so an attribute write is the whole story and a property write would be a second
spelling of the same thing.

## D15 — A hooked click no longer cancels the default on native controls

`bind("x", "click", …)` used to call `preventDefault()` on every event it saw. That is right for an
`<a>` (the app navigates) and for a `<button>` in a form (the app posts), and wrong for a `<label>`,
a `<summary>`, an `<option>` or a `<select>`: the browser's default there *is* the behaviour the app
wants, and cancelling it makes a checkbox unreachable by its label and a `<details>` unopenable.

The decision is per event target, made in the browser half: `label`, `summary`, `option` and
`select` keep their default; an `input` keeps it for `checkbox`/`radio` and yields it otherwise; `a`
and `button` do not. It is a behaviour change, and it is in the changelog under `Changed` rather than
`Fixed`, because the old behaviour was a decision too — it is just difficult to remember making it.

## D16 — The schema gate fails on a missing table or column

`webc check` compared the models with the database it found, and reported `schema ok` when it found
none — or, worse, compared `n` models against a registry of `count` and skipped the last model in
any app that had an internal row type. Both halves are fixed: the walk runs over the registry, and
when there is no database the migrations are replayed into a scratch one, so the comparison is with
the schema the app *will* have rather than the one a previous run happened to create.

A missing table or column is a failure, not a note: it is the difference between a 500 in production
and a green gate. A column the database has and the model does not is a note, because it is what a
rollback looks like. And the first line names the comparison that ran (`models compared with
migrations/`), so "the schema is fine" is never a guess. An app whose database is deliberately ahead
of the migrations sets `"allow_schema_drift": true` and reads the lines without failing.

## D17 — `js_str` guarantees termination

`js_str(r)` returned the slice the bridge holds (`js_value(r)->s`), which is not NUL-terminated: the
first thing every caller wrote was `str_eq(js_str(r), "done")`, which reads past the value into
whatever the arena has next. It returns a copy now, terminated, and `js_value(r)->s` remains the
slice for a caller that wants the exact bytes without an allocation. The cost is one arena copy per
call; the benefit is that the obvious line is the correct one.

## D18 — Stream writes get a deadline

A stream write had the ordinary 30-second socket timeout. A slow reader needs that window; a
browser tab that navigated away mid-stream does not, and cannot be told apart from one that is
slowly reading until the write fails. Five abandoned tabs parked five workers and left a real
instance logged at `server stalled served=122 inflight=1` — an engine that was fine, serving
nothing, with a heartbeat retrying the same park every fifteen seconds.

A stream frame now has two seconds (`WEBC_STREAM_WRITE_MS` to change it) and a write that misses it
ends the stream: the pump returns, the room loses a subscriber, the worker comes back.
`wc_stream_stalls()` counts the streams that window closed, and the first one logs with its own
message so "the stream is where it hung" is in the log. The 256-stream cap that was proposed beside
it is not implemented: it needs a lifecycle counter to be honest about what it refuses, and the
deadline is what actually fixed the stall.

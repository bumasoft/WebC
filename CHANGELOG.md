# Changelog

All notable changes to WebC are recorded here. The format is [Keep a
Changelog](https://keepachangelog.com/en/1.1.0/), the version numbers are
[Semantic Versioning](https://semver.org/spec/v2.0.0.html), and the project is pre-1.0: a minor
version may change the surface, and `api.txt` is the diff to read when it does.

## [Unreleased]

### Added

- **Every scaffold's `AGENTS.md` says where code goes**, because the second feature is the
  question every agent answers alone and then keeps for the life of the app. One folder per
  feature, with the half in the file suffix (`notes.h` and `notes.c` shared,
  `notes_routes.c` server, `notes_actions.c` client and its `notes_wire()`), the pages'
  parts in `src/parts/`, and the two things that stay flat named so nobody nests them:
  `tests/*_test.c` (the runner reads one directory) and `migrations/` — while `partials/`
  mirrors the folders and resolves by name, and `public/` is the web root, where a folder is
  a URL. Not MVC, and the file says why: a
  model and a view are both `shared`, and MVC's controller is a route here on the server and
  an action in the browser, so the feature is the one axis the compiler leaves open. The
  mechanics an agent otherwise learns by breaking the build are stated with it: a `.c`
  compiles only when `webc.json` lists it, at any depth; bare includes resolve from `src/`
  and the file's own folder; and `shared` bytes ship to the browser, so a server-only model
  stays in its route file.
- **The DX round-3 additions** (measured against a 16k-line port; eighteen friction items, a
  spec each). The ones an app reaches for: `WC_STR`/`WC_TEXT` (the two coercions, named after
  what they return — `WC_TEXT` is what `text_of` could not do), `WC_SLIT`/`WC_STRLIST` (a
  constant-expression string literal and a table of them, so `static const str O[2] =
  {WC_SLIT("mid"), WC_SLIT("opposite")}` compiles), `buf_view`/`buf_bytes`,
  `wc_alloc_owned`/`wc_alloc_owned_zero` (the one allocation whose lifetime is the caller's),
  `attr_b("aria-expanded", on)` (absent when false), `after_patch()` (a `js()` call that lands
  *after* the render it belongs to), `self_search`/`self_hash`/`set_search`/`query_param`
  (read the module's own address), `json_encode_val` (a `JVal` tree back to text, key order
  and number spelling preserved), `fmt_js_num`/`fmt_js_fixed` (ECMAScript `Number::toString`
  and `toFixed`, checked against a table generated from Node), `ws_recv` (the websocket
  *receive* half: unmask, fin bit, control frames, reassembly, bounded at 1 MiB) and
  `wfd_write_deadline`. `text()` also takes twelve arguments now instead of eight.
- **A form control's state is a property, and the patch stream carries it.** `checked(on)`,
  `indeterminate(on)`, form `value` and `selectedIndex` are written as DOM properties (`prop`
  op), because `setAttribute` cannot set them: the browser's dirty flag pins `.checked` after a
  script write, and `checked=""` reads as *off*. SSR still emits the real `checked` attribute,
  so the first paint is right, and a render that stops writing a property writes it back.
- **`classes()` dispatches each argument's type.** It is a C vararg, so a `str` used to
  compile and reach the attribute as the struct's own bytes — `class="chip \uFFFD\x15\x01"`,
  a wrong page and no error anywhere.
- **The stream write has a deadline** (`wc_stream_write_ms`, `WEBC_STREAM_WRITE_MS`, default
  2000 ms) and `wc_stream_stalls()` counts what it saved. A stream write that cannot land is a
  peer that is gone, not a peer that is slow: the 30 s park an ordinary response allows is what
  let five abandoned tabs stall a real engine at `inflight=1`.
- **A positional patch that swaps shapes says so.** A child of a different shape in the same
  slot is patched in place — `.empty` becoming `.card` renders empty — so a dev build names the
  element, once per (was, now) shape pair, and points at `for_each(p, vec, key)`.
- **`webc check` names a live link that is declared but never opened** (W4).
  `live_connect()` declares, `live_open()` subscribes — omit the second and the stream never
  starts, with no console error, no server request and no diagnostic. The consistency walk now
  notes a client file that calls `live_connect(` without `live_open(` (a note, not an error:
  the board's synchronous pattern is legal), and the wasm glue says so once at runtime when the
  open is hidden behind a branch the walk cannot follow — by the first user event, so the
  canonical patterns are already open and stay quiet.
- **`.no_form` keeps a server-managed field out of a model-drawn form** (W5). `form_fields()`
  never draws a `.no_form` field and its errors never announce themselves on a form the reader
  cannot fix — and the field is still validated, still in JSON and still in SQL. A field the
  server sets (`created_at`, `owner_id`) is `.no_form`, not a second model kept in sync by hand.
- **`webc test --filter=X` that matches no suite file fails** (W12). It used to print "0 suites,
  0 failing" and exit 0 — a summary that reads as success while the suite that was meant to run
  never did. It now says `webc: no suite file matched --filter=X` and exits 1; the filter also
  narrows the JS suites the way it always narrowed the C ones.
- **A new example: `examples/refs`** (finding #6). A library of sections and stories, and the
  example that exists to prove the relation pattern links: a shared view reads its links with
  `ref()`/`refs()` on both halves, no query in the view, and the wasm module resolves — the
  framework's own `refs.c` warns through `log.c` when a relation is read without a prefetch, so
  this is the app that makes that path real.

- **The DX round-4 additions** (a fourth spec, this one against a 6k-line port that speaks
  TLS to a broker and keeps a 250 ms engine loop in a background task). The names an app
  reaches for: `VEC_FOREACH`/`VEC_FOREACH_I` (a `Vec` is a value, so every accessor takes its
  address — the hand-written loop read through a pointer nobody set, and the loop macro now
  binds both names where they live), `task_arena()`/`task_arena_reset()` (a task body already
  runs in an arena; the reset is the line that makes a loop step its scope, instead of the
  arena growing with the uptime), `WRing` (`wring_init/push/pop/free/len/dropped` — a bounded
  queue of fixed slots that counts what it drops and prints the first drop once, because the
  hand-written ring in the port lost nine frames and said nothing) and `declare_action(x)`
  (the action's half of `declare_view`; `ACTION(x)` stays as the alias).
- **`webc check` opens by naming the framework it compiled against** — `framework 0.1.0 at
  <prefix> (installed|beside the binary)` — and a project can pin it: `"webc": "0.1.0"` in
  `webc.json` is exact, `">=0.1.0"` a floor, and an unsatisfied pin fails with the three ways
  to fix it. `webc which <name>` answers the other half: which header declares a symbol, and
  which tree that header is in. A checkout and an install differing is invisible from an app,
  and every symptom of it looks like a bug in the app.
- **`WebC.diagnostics()` carries `seeded`** — whether the seed document ever reached the
  module. An empty first render looks identical whether the seed was never sent, arrived
  empty, or arrived and failed to parse; this is the field that separates them.
- **`webc dev` says what survives a rebuild**: a server restart keeps the tab, its DOM, its
  signals and its scroll and reconnects the streams; a client edit swaps the module under the
  page; a `webc.json` edit is the one that reloads the page.

### Added (round 4, second half)

- **`WEBC_JSON(T, (ok, bool), (message, Text), …)`** — the small struct a *route* answers with,
  generating `T_write(JsonWriter*, …)` and `T_read(JParse*, …)`. Until now every reply was a
  hand-written `jw_obj_begin`/`jw_kv_str`/`jw_obj_end` chain: the boilerplate the framework
  exists to remove, and the place a field gets forgotten. A member whose type has no JSON
  spelling stops the build and names itself. `doc_json_write`/`doc_read_val` are the same two
  doors for a document nested inside a body that says more around it.
- **`wc_nonnull(k)` / `wc_opt_out(k)`** — an out-parameter now says whether it is required, and
  `webc build` compiles app sources with `-Werror=nonnull`, so `json_as_i64(v, nullptr)` is a
  build error naming the parameter instead of a `SIGSEGV at 0` at run time. Every public
  out-parameter is annotated; the ones that legitimately accept null (`str_split`, `ws_recv`,
  `wtask_stats`, `wc_json_path`) say so with `wc_opt_out`.
- **`include/webc/net.h`: an outbound connection in one call.** `WNet`, `wc_dial`,
  `wc_dial_tls`, `wc_read`, `wc_write`, `wc_write_all`, `wc_net_close`. The composition
  (dial → handshake → framed IO) was `static` inside `src/client.c`; every app that spoke its
  own protocol re-derived it, and got the waits wrong the same way.
- **TLS is a project feature**: `"tls": "openssl"` in `webc.json` links the TLS library and
  compiles with the feature defined; `webc doctor` prints `tls: openssl` or `tls: off (…)`;
  `webc check` fails a project whose code calls `tls_*`/`wc_dial_tls` without the key, naming
  the key and the install command. `examples/tlsclient` is the 60-line recipe, and `make
  tls-test` now runs it against its own throwaway certificate.
- **`webc proto --in api.proto --out src/proto_tables.c`** — one table per message and per
  enum, with each field's number, wire type, C kind and presence, generated from the `.proto`
  instead of copied by hand. `include/webc/proto.h` is a bounded reader over it
  (`wc_pb_reader`/`wc_pb_next`/`wc_pb_field`/`wc_pb_f32`/`wc_pb_f64`/`wc_pb_text`): half a
  length from a peer is a `false`, not a walk into the next allocation. The generated file
  carries its source's hash and `webc check` re-derives it, so a `.proto` that moved a field
  number fails the check instead of silently dropping a field.
- **`webc lint --reserved`** — every function-like macro the headers own (name, header,
  expansion), and a lint rule that fails on a *definition* that takes one of those names
  (`static void render(void)`), pointing at the line rather than at the header. Generated into
  `skills/webc/references/reserved.md` from the same table, so the page cannot rot.

### Changed

- **`webc check` names a live event the two halves spell differently.** The server publishes a
  name (`live_join` → `"doc"`, `live_join_as` → its fourth argument), the client listens for
  one (`live_connect`'s second), and no compiler sees both: a mismatch was a page that
  connected, streamed and never drew. The wiring pass now compares them and prints both
  spellings; `assets/webc.js` adds a one-per-process console warning for a stream that is open
  and has drawn nothing for three seconds.

- **A hooked `click` no longer cancels the browser's default on a native control** (D15).
  `label`, `summary`, `option`, `select` and a self-driven `input` (`checkbox`, `radio`) keep
  their activation; `a`, `button` and everything else is still the app's. Before this, a
  hooked checkbox could not be ticked by clicking its label.
- **`js_str()` returns a NUL-terminated copy** in the current arena; the slice form is
  `js_value(r)->s`. It used to hand back a pointer with no terminator, so `str_eq` on it read
  past the value.
- **`fail()` is `[[noreturn]]`**, so `return fail(404, "not_found", "…")` is the early exit
  every other framework teaches and still compiles on every path.

- **`webc check` reports a second `mount()` on the same selector as what it is** — a view
  runs once per action and once per deliverable frame, so `mount()` belongs in `client_main`,
  once — and names the selector, instead of blaming `WC_MAX_VIEWS`. It warns and still mounts,
  so an app that really does re-mount keeps the behaviour it had.
- **The hydration contract is stated where a reader looks for it**: `hydrate: true` adopts the
  server's nodes, a `raw()`/`markup()` subtree is adopted whole and never diffed, and the seed
  document arrives with or without hydration. The three sentences were true before and
  unstated, which is how a careful reader concluded the opposite and turned hydration off.
- **One table for where a value lives** — `state` (the app's own), a ctx field (the client
  half's own), a frame callback's write (a signal, never a ctx field: it draws nothing), and a
  value the server owns (the seed document).

### Fixed

- **`webc scaffold` works in a folder, and works on the scaffold it ships with.** Three
  defects, one shape: the command that generates code you own did not survive being run on
  `webc new`'s own output. Its model search read `src/` one level deep, so a model in
  `src/notes/notes.h` — a path every other tool accepts — was found by `webc model from-db`,
  the linter and the language server, and missed by the scaffold, which then wrote a copy of
  the declaration instead of the include it needed. The generated admin file re-declared
  `Vec(Note)` (`redefinition of enumerator WC_KIND_VecNote`) and formatted its edit link with
  the deprecated `fmt()`, and its header comment spelled `WEBC_MODEL(Note)` at the start of
  a line, which the reserved-name lint reads as a definition. The search walks the tree in
  name order now and returns a path relative to `src/` (the spelling `-I src` resolves); the
  `Vec` line is emitted only when the header it includes does not declare it; the link uses
  `fmt_s()`; and `scaffold live` refuses, with a sentence, when no header under `src/`
  declares the model — it used to write two files including `app.h`, a name the `server`
  template does not have, and the compile error named the missing header rather than the
  command that invented it.
- **`webc check --wiring` segfaulted on Linux** (found by this round's own gate, on the machine
  that ran it). `findingf()` took a single argument, and the finding that names a bind with no
  view passed two names to it: the second `%s` read whatever was in the register. On macOS
  that happened to be a pointer-shaped leftover, so the note printed the name twice and
  nobody noticed; on glibc it was a SIGSEGV, and the whole check died after printing its stage
  name. `findingf()` is variadic now with `__attribute__((format(printf, 6, 7)))`, so the
  compiler counts the conversions at every call site.
- **A project's `cflags`/`ldflags` reach its tests.** `webc test` compiled against its own flag
  list, so a project that needs `-D`/`-I`/`-l` for a shared library could not have a test that
  includes one of its own headers — `webc: could not compile ./src/link.c for the tests`, with
  nothing saying why. The test compile and the suite link now append the project's own flags,
  the object cache keys on them, and a failed test build prints the flags it applied.
- **`src/re.c` is formatted** — it was the one source outside the fmt baseline that
  `clang-format` disagreed with, so the formatting ratchet had been red since it landed.

 (W1). The documented inline form
  `ASSERT_REDIRECT(tc_post_form_at(c, "/notes", Note, &n), "/notes")` ran the POST twice —
  the macro read `(res_)` once for the status and again for the `Location`. The response is
  now stored in a local before it is read. The same audit found and fixed the shape in
  `ASSERT_HEADER_COUNT`, `ASSERT_DB_COUNT`, `ASSERT_DB_ONE`, `ASSERT_DB_ONE_I64`,
  `ASSERT_HTML_NUMBER`, `ASSERT_HTML_NUMBER_AT` and `ASSERT_PTR_EQ`; the rule is now written
  down: *assertion macros evaluate their arguments at most once*.
- **The random session secret lived in the arena the test runner resets** (W2). With
  `WEBC_SECRET` unset, the fallback secret was allocated from the app arena, which
  `wc_test_run` resets between tests — a cookie signed in one test era failed verification
  in the next. The secret (file-backed, dev-generated and production-random alike) now lives
  in a dedicated arena that is never reset.
- **`ASSERT_DB_ONE` could not be written without a warning or an error** (W3). It formatted
  the value with `%s` while the filter needs a `str`; a bare literal did not compile and
  `str_lit("…")` warned. The message now goes through `wc_test_str`, and the testing guide's
  table shows the `str_lit` form.
- **A client action on an expired session failed silently and looked like success** (W8, the
  corrected finding that replaces report #8). `webc_post()` goes through the bridge's
  `fetchSlot`, which uses default `fetch` semantics: a 303 from an auth-guarded route is
  followed, the login page comes back `200 text/html`, `r.ok` is true, and the slot settles
  with the login HTML as the "result" — the app's decoder fails, keeps the old state, and the
  click appears to do nothing. `fetchSlot` now reports a followed redirect as the error it is:
  the slot settles with `redirected to /login (session expired?)`, the shape every app already
  handles.
- **The job-worker entry point segfaulted at boot** (finding #4). `wc_job_worker(n)` spawned its
  workers with a NULL function pointer — the documented entry point crashed the process, and the
  suite never saw it because it drove `wc_job_tick()` by hand. `wc_job_worker` now spawns a real
  worker loop: tick, and when the queue is empty, sleep 500 ms.
- **Migrations pinned the one test connection, and `select_wait` reported a timeout it never
  waited** (finding #11). `migrations_apply` left the session pinned, so a test suite reading the
  database after a request starved on a connection the migrations were only borrowing; and
  `select_wait` returned `SELECT_TIMEOUT` instantly when there was no free connection and no
  scheduler to wait with, while the caller's "after 5000 ms" message claimed a wait that never
  happened. The runner now gives back what it took outside a request, and the taskless wait polls
  until the deadline — the same wait `wchan_send`/`wchan_recv` already make.
- **Build errors printed the location but not the line** (finding #3). A failed build said
  `./src/server.c:108:68` and left you to `sed -n '108p'` it before you could even read the
  sentence. The diagnostic now prints one line of context, the offending line, and a caret under
  the column, clang-style.
- **`webc lint` accused server files of being in the client set** (finding #5). The wrong-half
  walk checked every `.c` under `src/` against the browser-half includes, hardcoded, without
  consulting the `server`/`shared`/`client` sets in webc.json — a server file including
  `<webc/upload.h>` was told to "move the call into a `server` source", which it already was.
  The walk now reads the sets: only client- or shared-set files are checked.
- **A shared view calling `ref()`/`refs()` broke the wasm link** (finding #6). The framework's
  `refs.c` warns through `log.c` when a relation is read without a prefetch, but `log.c` was not
  in the frontend source set: `undefined symbol: log_write`, with the message blaming the shared
  source that was fine. `log.c` joined the frontend set and the message now names the framework's
  file. `examples/refs` is the app that proves it.
- **`webc openapi` / `webc client --ts` leaked `.no_json` fields, emitted duplicate status keys,
  and lost `json_list` element types** (finding #9). A `.no_json` field (`password_hash`) appeared
  in the generated schema and the TS client; `/api/me` emitted `"200"` twice; `json_list` over a
  paged read generated `items: {type: object}` where an ordered read generated the `$ref`. The
  generators now skip `.no_json`, merge same-status keys, and keep the element type from the
  collection descriptor.
- **A form post that failed validation answered JSON to a browser** (findings #12/#13). `body(T)`
  ended in a JSON 422 even for `application/x-www-form-urlencoded` posts, and the documented
  `!body_try(...) || !form_submit(...)` guard short-circuited: `body_try` returned false first,
  `form_submit` never filled the errors, and the 422 page showed the submitted values with no
  error messages. `body_try` now fills the form's errors itself, so the guard works as written;
  the sanctioned form path is `form_init` → `body_try` → `page_with(422, …)`, and the forms guide
  teaches it.
- **A password field rendered `type="text"`** (finding #14). The input type came from the field's
  `.format`, which nothing told you to set — a typed password sat in the served HTML in plain
  text. A text-kind field whose name contains `password` now renders `type="password"` by
  default; an explicit `.format` still wins.
- **Calling `LOG_INFO` as a function said "called object type 'u8'"** (finding #2). `LOG_INFO` is
  a `LogLevel` enum constant; the logging macro is `log_info`. The language server now says so:
  the `log-level-called` diagnostic names the lower-case macro that was meant.

### Security

- **The upload allow-list degenerated to a length comparison** (finding #7). A ternary in
  `wc_upload_type_matches` had `allow` on both arms, so the check reduced to
  `strlen(allow) == bare.n`: a six-byte `text/plain` was accepted against an `image/jpeg`
  allow-list. The broken line is gone — the exact match next to it was already correct. The
  allow-list now refuses a same-length stranger type per entry, and a real PNG still passes.

### Documentation

- The live guide states the pair at the top of the client section ("`live_connect` declares,
  `live_open` subscribes; both, or neither"), keeps `on_ready` as the canonical pattern, and
  documents the bridge's redirect-as-error behaviour (W4, W8).
- A new "Several pages, one module" section in the signals guide: the `self_path()` mount
  switch, what hydration covers per page, the boot `data` fetch on every page, and the `bind`
  vs `bind_soft` rule (W6). Cross-linked from the live and forms guides.
- `req`, `path*`, `query` and `body` are documented as the *handler's* names: a helper uses
  `webc_req_current()`, and `#define req` is not the fix (W7).
- The core/strings section says `WC_AS_STR` converts at the call, not inside an expression —
  keep one string vocabulary per expression (W9).
- The collections section and the ORM guide name the five `Vec(T)` fields: a hand-built vector
  in a test uses `.at` (W10).
- The components guide says a non-`.required` string field can arrive NULL from the database
  and `text()` prints nothing for it — pinned by a dom test (W11, correction C2: `wc_text_str`
  was already NULL-safe).
- `data/.webc-secret` is documented as dev-only state (C1): the dev loop writes it on first
  boot and restarts reuse it, so a session survives a dev restart; it never ships, and
  deleting it mid-project rotates every dev session. (Report finding #8 — "dev restart
  invalidates sessions" — was re-tested and withdrawn: the secret was always stable.)
- The testing guide says what to do about sessions in `TEST_SETUP` (W2), and the reference's
  testing section carries the at-most-once rule (W1).
- The auth guide's and the reference's `now()` snippets assign `time_ms()`, not `now()` — `now()`
  returns an RFC3339 `Text` and does not compile into an `i64` column (finding #1, docs-only).
- The views guide states the rule finding #8 earned: a view guards **every** context pointer it
  dereferences (`c->task && c->cform`, not just `c->task`), and the crash reporter's output is the
  debugging path (finding #8, docs-only).

## [0.1.0] — 2026-11-18

The first release: a C23 framework for full-stack web work, compiled to a static binary, with one
model declaration shared by the server and the browser half.

### Added

- **One language, two halves.** `view()` markup is compiled for both targets from the same file;
  `src/` builds an SSR server, a wasm module for the browser, or both, and the client hydrates the
  server's HTML rather than re-rendering it.
- **The core runtime.** Arenas instead of a collector, `str` slices, typed errors with `must`/`?`,
  generics (`Vec(T)`, `Map(K, V)`), and a task scheduler — Go's ergonomics with C's ownership story.
- **Models.** `WEBC_MODEL` gives a table, a struct and a wire shape from one declaration, with
  validation, JSON, form decoding and SQL generated from it; migrations with a twin per dialect.
- **The ORM.** Typed filters, relations read with no query (batched or joined), aggregates, pages,
  trees, and a query cache keyed by generation.
- **Signals, DOM and patching.** `state`, memos and effects; SSR, hydration, keyed lists and
  two-way binding driven by the same renderer as the server.
- **The HTTP server.** A router table, typed handlers, keep-alive and pipelining, chunked bodies,
  `Range` on `res_file()`, gzip, CSP, multipart parsing with limits.
- **Auth.** PBKDF2-SHA256 (210 000 iterations) passwords, a signed `HttpOnly; SameSite=Lax` session
  cookie with no session table, and a guard that is one call.
- **Four storage backends, no hiredis and no libpq.** SQLite, PostgreSQL, MySQL/MariaDB and Redis,
  each one the wire protocol implemented here, each with its own gate.
- **The CLI.** `webc new`, `build`, `run`, `serve --watch`, `test`, `check`, `fmt`, `lint`,
  `openapi`, `client --ts`, `doctor`, `version`, `docs`, `explain`.
- **Tooling that is part of the framework.** A language server (diagnostics, completion, hover,
  quick fixes) and an MCP server, both from the same binary, plus a VS Code extension and an agent
  skill with generated reference leaves.
- **The documentation.** 4 230 lines of reference with `SPEC §n` citations from the source, a
  getting-started guide, seventeen guides, eight runnable examples, and a static site generated from
  all of it — no runtime, no CDN, no bundler.
- **Eight examples**, each one a different shape of the framework: hello, todo, accounts (auth),
  web (client-only), js (the seam), stdlib (the opt-in shelf), board (live rooms and a database),
  minimal (the bundle floor).
- **Linux support**: the epoll backend is the default there, and CI runs the suite on macOS and
  Linux with AddressSanitizer and UndefinedBehaviorSanitizer, plus fuzzers over the parsers.
- **Install**: a prebuilt tarball per platform, or `make install` into `~/.local`. The installer
  refuses a tarball whose digest does not match the published `.sha256`.

### Notes

- **Licence: Apache-2.0**, with a patent grant and a `NOTICE` that lists what is linked but not
  vendored. Every source file carries an SPDX header; `sh scripts/spdx.sh --check` enforces it.
- **No npm package, and no plans for one** — `docs/decisions.md` D2 says why.
- **The compiler floor is clang 21**: the suite uses `#embed`.
- **Gates that ship with the repository**, all green on `main`: the suite (104), the developer
  surface and the `api.txt` ratchet, the language server, the MCP server, the budgets, the installer
  test, the site's links and snippets, the not-stale checks for the skill, the formatter ratchet and
  the licence headers. `docs/decisions.md` and `AGENTS.md` say what each one is for.

[Unreleased]: https://github.com/bumasoft/WebC/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/bumasoft/WebC/releases/tag/v0.1.0
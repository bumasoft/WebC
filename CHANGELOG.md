# Changelog

All notable changes to WebC are recorded here. The format is [Keep a
Changelog](https://keepachangelog.com/en/1.1.0/), the version numbers are
[Semantic Versioning](https://semver.org/spec/v2.0.0.html), and the project is pre-1.0: a minor
version may change the surface, and `api.txt` is the diff to read when it does.

## [Unreleased]

### Added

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

### Fixed

- **`ASSERT_REDIRECT` evaluated its argument twice** (W1). The documented inline form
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
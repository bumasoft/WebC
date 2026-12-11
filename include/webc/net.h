// SPDX-License-Identifier: Apache-2.0
// webc/net.h — an outbound connection, in one call (SPEC §11, dx spec 4.3).
//
// The framework had `wfd_open_connect` and it had `tls_connect`, and the *composition* —
// dial, handshake, and the choice between the two read paths — lived as `static` inside
// `src/client.c`. Every app that speaks its own protocol (a broker socket, an SMTP relay, a
// line protocol on a port) wrote those hundred lines again, and got the waits wrong in the
// same place: a green thread that blocks the scheduler on a plain `read` stalls every other
// request in the process.
//
//   char err[256];
//   WNet s = wc_dial("example.com", 443, err, sizeof err);
//   if (!net_ok(s)) return 1;                       // err says why
//   if (!wc_dial_tls(&s, "example.com", nullptr, err, sizeof err)) return 1;
//   wc_write_all(&s, "GET / HTTP/1.1\r\nHost: example.com\r\n\r\n", 40);
//   char buf[4096];
//   while (wc_read(&s, buf, sizeof buf) > 0) fwrite(buf, 1, (size_t)n, stdout);
//   wc_net_close(&s);
//
// A project that uses this needs `"tls": "openssl"` in webc.json; without it the plain socket
// still works, and `wc_dial_tls` answers in one sentence instead of a linker error.
#ifndef WEBC_NET_H
#define WEBC_NET_H

#include <webc/core.h>
// task.h is deliberately *not* included: it defines a `select` statement macro, and a file
// that includes this header before <sys/select.h> would then read the socket API's own
// declaration as a call to it (friction #24). net.c asks for what it needs, there.

// One outbound connection: a socket, and the TLS object on top of it when there is one.
typedef struct WNet {
  i32 fd;
  void *tls;
  i64 timeout_ms; // per read/write wait; 0 = the default (10 s)
} WNet;

#define net_ok(n_) ((n_).fd >= 0)

// A plain TCP connection. A failure is a struct with `fd < 0` and a sentence in `err`.
WNet wc_dial(const char *host, i32 port, char *err, size_t cap) wc_nonnull(1, 3);
// The handshake, on a connection `wc_dial` already made: verifies the peer against `ca_file`
// (null = the system store) *and* that the certificate names `host`. False when the handshake
// or the check fails, with the reason in `err` — a silently accepted certificate is worse than
// no TLS.
bool wc_dial_tls(WNet *s, const char *host, const char *ca_file, char *err, size_t cap)
    wc_nonnull(1, 2, 4);
// Read and write through whichever layer the connection has: -1 on error, 0 on EOF, else the
// byte count. The want-read/want-write retries live in `tls_read`/`tls_write`, and a plain
// socket parks the green thread in `wfd_read` — nothing to get wrong at the call site.
i64 wc_read(WNet *s, void *buf, size_t n) wc_nonnull(1, 2);
i64 wc_write(WNet *s, const void *buf, size_t n) wc_nonnull(1, 2);
// Every byte or -1: a short `wc_write` is a full send buffer, not a protocol event, and the
// loop belongs here rather than at every call site.
i64 wc_write_all(WNet *s, const void *buf, size_t n) wc_nonnull(1, 2);
void wc_net_close(WNet *s) wc_nonnull(1);

#endif // WEBC_NET_H
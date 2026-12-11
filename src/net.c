// SPDX-License-Identifier: Apache-2.0
// webc/net.c — the outbound connection: dial, handshake, and the read/write choice (dx spec 4.3).
//
// The dial used to be `static` in src/client.c and the handshake was the caller's problem, so
// the one piece of TLS that is easy to get wrong lived wherever an app happened to re-derive
// it. One implementation, here, and `http_do` uses it too.
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

#include <webc/net.h>
#include <webc/tls.h>

// The system headers are already in, so the framework's `select` statement macro is safe here
// — but there is nothing in this file that wants it, and saying so keeps the two apart.
#define WEBC_NO_SELECT_MACRO 1
#include <webc/task.h>
WNet wc_dial(const char *host, i32 port, char *err, size_t cap) {
  WNet s = {.fd = -1, .tls = nullptr, .timeout_ms = 0};
  char service[16];
  snprintf(service, sizeof service, "%d", port);
  struct addrinfo hints = {0}, *res = nullptr;
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  i32 rc = getaddrinfo(host, service, &hints, &res);
  if (rc != 0 || !res) {
    snprintf(err, cap, "cannot resolve %s: %s", host, gai_strerror(rc));
    return s;
  }
  for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
    i32 fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0) continue;
    wfd_nonblock(fd);
    i32 one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    i32 c = connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (c == 0) {
      s.fd = fd;
      break;
    }
    if (!wfd_wait(fd, true, 10000)) {
      wfd_close(fd);
      continue;
    }
    i32 soerr = 0;
    socklen_t len = sizeof soerr;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &len) == 0 && soerr == 0) {
      s.fd = fd;
      break;
    }
    wfd_close(fd);
  }
  freeaddrinfo(res);
  if (s.fd < 0) snprintf(err, cap, "cannot connect to %s:%d", host, port);
  return s;
}

bool wc_dial_tls(WNet *s, const char *host, const char *ca_file, char *err, size_t cap) {
  if (s->fd < 0) {
    snprintf(err, cap, "no connection to hand a TLS session to");
    return false;
  }
  if (!tls_available()) {
    snprintf(err, cap,
             "this build has no TLS — put \"tls\": \"openssl\" in webc.json and install a TLS "
             "build (make WEBC_TLS=openssl install)");
    return false;
  }
  s->tls = tls_connect(s->fd, host, ca_file, false, err, cap);
  return s->tls != nullptr;
}

// `tls_read`/`tls_write` already park the task across WANT_READ/WANT_WRITE (that is what
// src/tls.c is for), and `wfd_read` parks on a plain socket — so the two names below are the
// *choice*, not a second loop. One composition, no second copy of the retry logic.
i64 wc_read(WNet *s, void *buf, size_t n) {
  if (s->fd < 0) return -1;
  return s->tls ? tls_read(s->tls, buf, n) : wfd_read(s->fd, buf, n);
}

i64 wc_write(WNet *s, const void *buf, size_t n) {
  if (s->fd < 0) return -1;
  return s->tls ? tls_write(s->tls, buf, n) : wfd_write(s->fd, buf, n);
}

i64 wc_write_all(WNet *s, const void *buf, size_t n) {
  const char *p = buf;
  size_t sent = 0;
  while (sent < n) {
    i64 w = wc_write(s, p + sent, n - sent);
    if (w <= 0) return -1;
    sent += (size_t)w;
  }
  return (i64)sent;
}

void wc_net_close(WNet *s) {
  if (s->tls) tls_close(s->tls);
  if (s->fd >= 0) wfd_close(s->fd);
  s->tls = nullptr;
  s->fd = -1;
}
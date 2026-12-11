// SPDX-License-Identifier: Apache-2.0
// tlsclient — the outbound recipe: dial, handshake, one request, print the answer.
//
// The framework's HTTP client covers a request to a URL; this is the shape an app needs when
// the protocol is its own (a broker socket, an SMTP relay, a line protocol on a port). It is
// also `make tls-test`'s peer: the same build feature, from the other side of the socket.
//
//   webc run examples/tlsclient -- example.com 443
//   webc run examples/tlsclient -- localhost 8443 ./cert.pem    // a CA the system does not know
//
// The project asks for TLS in webc.json (`"tls": "openssl"`) and that is the whole build
// story: `webc build` links the TLS library, and `webc doctor` prints `tls: openssl`.
#include <webc/net.h>
#include <webc/server.h>

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
  const char *host = argc > 1 ? argv[1] : "example.com";
  i32 port = argc > 2 ? atoi(argv[2]) : 443;
  const char *ca = argc > 3 ? argv[3] : nullptr; // a private CA, for `make tls-test`
  char err[256] = {0};

  WNet s = wc_dial(host, port, err, sizeof err);
  if (!net_ok(s)) {
    fprintf(stderr, "dial: %s\n", err);
    return 1;
  }
  // verify_peer: the certificate must be trusted *and* name the host. A client that accepts
  // anything is worse than no TLS at all, so there is no "skip" here to reach for.
  if (!wc_dial_tls(&s, host, ca, err, sizeof err)) {
    fprintf(stderr, "tls: %s\n", err);
    wc_net_close(&s);
    return 1;
  }

  char req[512];
  int n = snprintf(req, sizeof req,
                   "GET / HTTP/1.1\r\nHost: %s\r\nConnection: close\r\nUser-Agent: webc-tlsclient\r\n\r\n",
                   host);
  if (wc_write_all(&s, req, (size_t)n) < 0) {
    fprintf(stderr, "write failed\n");
    wc_net_close(&s);
    return 1;
  }
  char buf[4096];
  i64 got;
  while ((got = wc_read(&s, buf, sizeof buf)) > 0) fwrite(buf, 1, (size_t)got, stdout);
  wc_net_close(&s);
  return got < 0 ? 1 : 0;
}

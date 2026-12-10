// SPDX-License-Identifier: Apache-2.0
// WebC — the websocket receive half: one message in, unmasked, bounded, reassembled.
//
// The send half is three lines and lives in server.c beside the handshake. This half is
// the one with the attack surface, so every decision in it is made before a byte is read
// or an allocation happens, and the reader's contract is written down in http.h next to
// the declaration rather than here.
#define WEBC_NO_SELECT_MACRO 1
#include <errno.h>
#include <unistd.h>

#include <webc/http.h>
#include <webc/task.h>

#define WC_WS_OP_CONT 0x0
#define WC_WS_OP_TEXT 0x1
#define WC_WS_OP_BIN 0x2
#define WC_WS_OP_CLOSE 0x8
#define WC_WS_OP_PING 0x9
#define WC_WS_OP_PONG 0xA

#define WC_WS_CLOSE_PROTOCOL 1002 // RFC 6455 §7.4.1: framing was not what it said it was
#define WC_WS_CLOSE_TOO_BIG 1009  // ditto: a message this side will not hold
#define WC_WS_CLOSE_NORMAL 1000   // the reply to a close that carried no code

// Longest a single read parks before re-checking: the same shape, and the same reason, as
// WC_FD_PARK_MAX_MS in task.c — a wakeup can be lost when the peer's fd is torn down, and a
// caller that asked for no deadline still wants the loop to be able to see that.
#define WC_WS_PARK_MS 30000

// Fill `n` bytes, or fail. `deadline` < 0 means none. `wfd_wait` is the park: a websocket
// read costs a parked task, not a worker thread, and the test harness gets select(2) from
// the same call.
static bool ws_read_exact(i32 fd, void *buf, size_t n, i64 deadline) {
  u8 *p = buf;
  while (n) {
    ssize_t r = read(fd, p, n);
    if (r > 0) {
      p += (size_t)r;
      n -= (size_t)r;
      continue;
    }
    if (r == 0) return false; // the peer is gone
    if (errno == EINTR) continue;
    if (errno != EAGAIN && errno != EWOULDBLOCK) return false;
    i64 wait = WC_WS_PARK_MS;
    if (deadline >= 0) {
      i64 left = deadline - (i64)wc_time_ms();
      if (left <= 0) return false;
      if (left < wait) wait = left;
    }
    if (!wfd_wait(fd, false, wait)) {
      // A wait that ended without readiness is a timeout when there is a deadline, and a
      // re-check when there is not: the second case is a park that woke for a timer or a
      // teardown, not an answer from the peer.
      if (deadline >= 0) return false;
      continue;
    }
  }
  return true;
}

static void ws_send_close(i32 fd, u16 code) {
  u8 payload[2] = {(u8)(code >> 8), (u8)code};
  (void)ws_send_frame(fd, WC_WS_OP_CLOSE, (str){(const char *)payload, sizeof payload});
}

// The one exit for a frame that cannot be read as written. Saying so on the wire is the
// RFC's demand (§5.5.1) and it also keeps a well-behaved peer from waiting on a socket this
// side is about to drop. The write is best-effort: a peer that has already gone is exactly
// the case where a close frame is refused.
static bool ws_refuse(i32 fd, u16 code) {
  ws_send_close(fd, code);
  return false;
}

bool ws_recv(i32 fd, WsFrame *out, i32 timeout_ms) {
  if (!out) return false;
  *out = (WsFrame){0};
  if (fd < 0) return false;
  i64 deadline = timeout_ms > 0 ? (i64)wc_time_ms() + (i64)timeout_ms : -1;

  u8 *acc = nullptr; // the reassembly buffer, an arena allocation that doubles
  size_t cap = 0, total = 0;
  u8 msg_op = 0;
  bool started = false;

  for (;;) {
    u8 head[2];
    if (!ws_read_exact(fd, head, sizeof head, deadline)) return false;
    bool fin = (head[0] & 0x80) != 0;
    u8 op = head[0] & 0x0f;
    bool masked = (head[1] & 0x80) != 0;
    u64 len = head[1] & 0x7f;
    bool control = (op & 0x08) != 0;

    // RSV1..3: `ws_handshake` negotiates no extension, so a set bit is a peer talking a
    // different protocol. Reading its payload anyway would put this side's framing out of
    // step with the peer's, which is worse than refusing.
    if (head[0] & 0x70) return ws_refuse(fd, WC_WS_CLOSE_PROTOCOL);
    // §5.1: a client frame is always masked, and unmasking is what keeps a cache or a proxy
    // from confusing two clients' frames. An unmasked frame is not a browser.
    if (!masked) return ws_refuse(fd, WC_WS_CLOSE_PROTOCOL);
    if (control && (!fin || len > 125)) {
      // Fragmented, or longer than 125 bytes — which also rules out the 126/127 extended
      // length forms, so this is the right place to refuse: before those are even read.
      return ws_refuse(fd, WC_WS_CLOSE_PROTOCOL);
    }

    if (len == 126) {
      u8 ext[2];
      if (!ws_read_exact(fd, ext, sizeof ext, deadline)) return false;
      len = ((u64)ext[0] << 8) | (u64)ext[1];
    } else if (len == 127) {
      u8 ext[8];
      if (!ws_read_exact(fd, ext, sizeof ext, deadline)) return false;
      // "The most significant bit MUST be 0": a set bit is a length that does not fit, and
      // shifting it in would wrap to a small number and read somebody else's bytes.
      if (ext[0] & 0x80) return ws_refuse(fd, WC_WS_CLOSE_PROTOCOL);
      len = 0;
      for (i32 i = 0; i < 8; i++)
        len = (len << 8) | (u64)ext[i];
    }

    // Both bounds are checked here, before the mask key and before any allocation: the
    // length is the one number in a frame the peer chooses outright. The second bound is
    // about the message, so a control frame between fragments is not counted against it —
    // a 125-byte ping at the end of a full-size message is legal and refuseable would be a
    // bug of this side's making.
    if (len > WC_WS_MAX_FRAME) return ws_refuse(fd, WC_WS_CLOSE_TOO_BIG);
    if (!control && total + (size_t)len > WC_WS_MAX_FRAME)
      return ws_refuse(fd, WC_WS_CLOSE_TOO_BIG);

    if (!started && (op == WC_WS_OP_TEXT || op == WC_WS_OP_BIN)) {
      msg_op = op;
      started = true;
    } else if (op == WC_WS_OP_CONT && !started) {
      return ws_refuse(fd, WC_WS_CLOSE_PROTOCOL); // a continuation with nothing to continue
    } else if (!control && op != WC_WS_OP_CONT) {
      return ws_refuse(fd, WC_WS_CLOSE_PROTOCOL); // a new message before the last one ended
    } else if (control && op != WC_WS_OP_CLOSE && op != WC_WS_OP_PING && op != WC_WS_OP_PONG) {
      return ws_refuse(fd, WC_WS_CLOSE_PROTOCOL); // a reserved opcode
    }

    u8 key[4];
    if (!ws_read_exact(fd, key, sizeof key, deadline)) return false;
    u8 *payload = len ? wc_alloc((size_t)len) : nullptr;
    if (len) {
      if (!ws_read_exact(fd, payload, (size_t)len, deadline)) return false;
      // Byte at a time, deliberately: the mask is a sequence of four bytes and `payload`
      // carries no alignment this side may assume, so a u32 xor would be a misaligned read
      // on the first fragment whose arena offset happened to be odd.
      for (size_t i = 0; i < (size_t)len; i++)
        payload[i] ^= key[i & 3u];
    }

    switch (op) {
    case WC_WS_OP_PING:
      (void)ws_send_frame(fd, WC_WS_OP_PONG, (str){(const char *)payload, (size_t)len});
      if (started) continue; // a ping between fragments is answered, and the message goes on
      out->opcode = WC_WS_OP_PING;
      out->payload = (str){(const char *)payload, (size_t)len};
      out->fin = fin;
      return false;
    case WC_WS_OP_PONG:
      if (started) continue;
      out->opcode = WC_WS_OP_PONG;
      out->payload = (str){(const char *)payload, (size_t)len};
      out->fin = fin;
      return false;
    case WC_WS_OP_CLOSE: {
      // Echo the peer's code when it sent one: a proxy or a browser logs the reply, and a
      // 1000 invented for a close that had a reason loses that reason.
      u16 code = WC_WS_CLOSE_NORMAL;
      if (len >= 2) code = (u16)(((u32)payload[0] << 8) | (u32)payload[1]);
      ws_send_close(fd, code);
      out->opcode = WC_WS_OP_CLOSE;
      out->payload = (str){(const char *)payload, (size_t)len};
      out->fin = true;
      return false;
    }
    case WC_WS_OP_CONT: {
      size_t need = total + (size_t)len;
      if (need > cap) {
        size_t want = cap ? cap : 256;
        while (want < need)
          want *= 2;
        if (want > WC_WS_MAX_FRAME) want = WC_WS_MAX_FRAME;
        u8 *grown = wc_alloc(want);
        if (total) memcpy(grown, acc, total);
        acc = grown;
        cap = want;
      }
      if (len) memcpy(acc + total, payload, (size_t)len);
      total = need;
      if (!fin) continue;
      out->opcode = msg_op;
      out->payload = (str){(const char *)acc, total};
      out->fin = true;
      return true;
    }
    default: { // WC_WS_OP_TEXT / WC_WS_OP_BIN
      if (fin) {
        out->opcode = msg_op;
        out->payload = (str){(const char *)payload, (size_t)len};
        out->fin = true;
        return true;
      }
      acc = payload;
      cap = (size_t)len;
      total = (size_t)len;
      continue;
    }
    }
  }
}
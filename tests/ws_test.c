// ws: the receive half — one message in, unmasked, bounded, reassembled (dx 3.22).
//
// The send half writes frames; this suite reads them back through the real `ws_recv` over a
// socketpair. A pairing of two test helpers would prove the helpers agree with each other
// and nothing about the framework, so every client frame here is written the way a browser
// writes it (masked, with a mask that is not a run of zeros) and every server frame is read
// off the wire and checked byte for byte.
#define WEBC_NO_SELECT_MACRO 1
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <webc/test.h>

// Zero would pass a reader that never unmasked, and a repeated byte would pass one that
// xored with the wrong stride; four different bytes catch both.
static const u8 MASK[4] = {0xA5, 0x5A, 0x11, 0xC3};

static size_t put_head(u8 *b, bool fin, u8 op, bool masked, size_t len) {
  size_t hn = 0;
  b[hn++] = (u8)((fin ? 0x80 : 0) | (op & 0x0f));
  u8 m = masked ? 0x80 : 0;
  if (len < 126) {
    b[hn++] = (u8)(m | len);
  } else if (len < 65536) {
    b[hn++] = (u8)(m | 126);
    b[hn++] = (u8)(len >> 8);
    b[hn++] = (u8)len;
  } else {
    b[hn++] = (u8)(m | 127);
    for (i32 i = 7; i >= 0; i--)
      b[hn++] = (u8)((u64)len >> (8 * i));
  }
  return hn;
}

// One client frame, masked exactly as RFC 6455 §5.3 asks a browser to mask it.
static size_t put_frame(u8 *b, bool fin, u8 op, const void *payload, size_t n) {
  size_t hn = put_head(b, fin, op, true, n);
  memcpy(b + hn, MASK, sizeof MASK);
  hn += sizeof MASK;
  const u8 *p = payload;
  for (size_t i = 0; i < n; i++)
    b[hn + i] = p[i] ^ MASK[i & 3u];
  return hn + n;
}

// The same frame with the mask bit clear: what this side must refuse.
static size_t put_raw_frame(u8 *b, bool fin, u8 op, const void *payload, size_t n) {
  size_t hn = put_head(b, fin, op, false, n);
  if (n) memcpy(b + hn, payload, n);
  return hn + n;
}

static bool read_exact(i32 fd, void *buf, size_t n) {
  u8 *p = buf;
  while (n) {
    i64 r = wfd_read(fd, p, n);
    if (r <= 0) return false;
    p += r;
    n -= (size_t)r;
  }
  return true;
}

// One frame from the server side. A server frame is never masked (§5.1), so the payload is
// the payload and this reader is the strict counterpart of the writer above.
static bool read_server(i32 fd, u8 *op, u8 *payload, size_t cap, size_t *n) {
  u8 head[2];
  if (!read_exact(fd, head, 2)) return false;
  if (head[1] & 0x80) return false;
  *op = head[0] & 0x0f;
  size_t len = head[1] & 0x7f;
  if (len == 126) {
    u8 ext[2];
    if (!read_exact(fd, ext, sizeof ext)) return false;
    len = ((size_t)ext[0] << 8) | (size_t)ext[1];
  } else if (len == 127) {
    u8 ext[8];
    if (!read_exact(fd, ext, sizeof ext)) return false;
    len = 0;
    for (i32 i = 0; i < 8; i++)
      len = (len << 8) | (size_t)ext[i];
  }
  if (len > cap) return false;
  if (len && !read_exact(fd, payload, len)) return false;
  *n = len;
  return true;
}

// The close frame ws_recv promised to send back, and the status code in it.
static u16 close_code(i32 fd) {
  u8 op = 0, pl[8];
  size_t n = 0;
  if (!read_server(fd, &op, pl, sizeof pl, &n)) return 0;
  if (op != 0x8 || n < 2) return 0;
  return (u16)(((u32)pl[0] << 8) | (u32)pl[1]);
}

typedef struct Pair {
  i32 c; // the peer: writes masked frames, reads the server's replies
  i32 s; // the socket a handler would own
  Arena *arena, *prev;
} Pair;

// The payload belongs to the caller's arena, so the test binds one: it keeps the reads off
// the heap (LeakSanitizer runs this suite on Linux) and proves the ownership the header
// promises rather than assuming it.
static Pair pair_open(void) {
  Pair p = {.c = -1, .s = -1};
  i32 sv[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) {
    wc_test_failf(__FILE__, __LINE__, "socketpair: %s", strerror(errno));
    return p;
  }
  wfd_nonblock(sv[0]);
  wfd_nonblock(sv[1]);
  p.c = sv[0];
  p.s = sv[1];
  p.arena = arena_new(4096);
  p.prev = wc_arena_swap(p.arena);
  return p;
}

static void pair_close(Pair *p) {
  if (p->arena) {
    wc_arena_swap(p->prev);
    arena_destroy(p->arena);
    p->arena = nullptr;
  }
  if (p->c >= 0) close(p->c);
  if (p->s >= 0) close(p->s);
  p->c = p->s = -1;
}

TEST(a_masked_text_frame_arrives_unmasked) {
  Pair p = pair_open();
  u8 buf[64];
  size_t n = put_frame(buf, true, 0x1, "hello", 5);
  ASSERT_EQ(wfd_write(p.c, buf, n), (i64)n);
  WsFrame f;
  ASSERT_TRUE(ws_recv(p.s, &f, 1000));
  ASSERT_EQ(f.opcode, 0x1);
  ASSERT_TRUE(f.fin);
  ASSERT_STR_EQ(f.payload, "hello");
  pair_close(&p);
}

TEST(a_16_bit_length_is_read_as_one_payload) {
  Pair p = pair_open();
  u8 buf[512], got[512];
  for (size_t i = 0; i < 300; i++)
    got[i] = (u8)('a' + (i % 26));
  size_t n = put_frame(buf, true, 0x2, got, 300); // 126 form: the length is in the next two bytes
  ASSERT_EQ(wfd_write(p.c, buf, n), (i64)n);
  WsFrame f;
  ASSERT_TRUE(ws_recv(p.s, &f, 1000));
  ASSERT_EQ(f.opcode, 0x2);
  ASSERT_EQ(f.payload.n, 300);
  ASSERT_MEM_EQ(f.payload.p, got, 300);
  pair_close(&p);
}

TEST(a_fragmented_message_is_reassembled_into_one_payload) {
  Pair p = pair_open();
  u8 buf[64];
  size_t n = put_frame(buf, false, 0x1, "hel", 3);
  n += put_frame(buf + n, true, 0x0, "lo!", 3); // 0x0: continuation, the last fragment
  ASSERT_EQ(wfd_write(p.c, buf, n), (i64)n);
  WsFrame f;
  ASSERT_TRUE(ws_recv(p.s, &f, 1000));
  ASSERT_EQ(f.opcode, 0x1); // the message's opcode, not the continuation's
  ASSERT_TRUE(f.fin);
  ASSERT_STR_EQ(f.payload, "hello!");
  pair_close(&p);
}

TEST(a_ping_between_fragments_is_answered_and_the_message_continues) {
  Pair p = pair_open();
  u8 buf[64];
  size_t n = put_frame(buf, false, 0x1, "hel", 3);
  n += put_frame(buf + n, true, 0x9, "?", 1);
  n += put_frame(buf + n, true, 0x0, "lo", 2);
  ASSERT_EQ(wfd_write(p.c, buf, n), (i64)n);
  WsFrame f;
  ASSERT_TRUE(ws_recv(p.s, &f, 1000));
  ASSERT_STR_EQ(f.payload, "hello");
  u8 op = 0, pl[8];
  size_t pn = 0;
  ASSERT_TRUE(read_server(p.c, &op, pl, sizeof pl, &pn));
  ASSERT_EQ(op, 0xA);
  ASSERT_MEM_EQ(pl, "?", 1);
  pair_close(&p);
}

TEST(a_ping_is_answered_and_reported_by_opcode) {
  Pair p = pair_open();
  u8 buf[64];
  size_t n = put_frame(buf, true, 0x9, "hi", 2);
  ASSERT_EQ(wfd_write(p.c, buf, n), (i64)n);
  WsFrame f;
  ASSERT_FALSE(ws_recv(p.s, &f, 1000)); // a ping is not a message: the caller loops
  ASSERT_EQ(f.opcode, 0x9);
  u8 op = 0, pl[8];
  size_t pn = 0;
  ASSERT_TRUE(read_server(p.c, &op, pl, sizeof pl, &pn));
  ASSERT_EQ(op, 0xA);
  ASSERT_MEM_EQ(pl, "hi", 2);
  pair_close(&p);
}

TEST(a_close_is_answered_and_ends_the_read) {
  Pair p = pair_open();
  u8 buf[64];
  const u8 code[2] = {0x03, 0xE8}; // 1000, normal closure
  size_t n = put_frame(buf, true, 0x8, code, sizeof code);
  ASSERT_EQ(wfd_write(p.c, buf, n), (i64)n);
  WsFrame f;
  ASSERT_FALSE(ws_recv(p.s, &f, 1000));
  ASSERT_EQ(f.opcode, 0x8);
  ASSERT_EQ(close_code(p.c), 1000); // the peer's code, echoed, not a 1000 of this side's making
  pair_close(&p);
}

TEST(an_unmasked_client_frame_is_refused) {
  Pair p = pair_open();
  u8 buf[64];
  size_t n = put_raw_frame(buf, true, 0x1, "hello", 5);
  ASSERT_EQ(wfd_write(p.c, buf, n), (i64)n);
  WsFrame f;
  ASSERT_FALSE(ws_recv(p.s, &f, 1000));
  ASSERT_EQ(f.opcode, 0x0); // 0 is "no message, nothing to report": a protocol error
  ASSERT_EQ(close_code(p.c), 1002);
  pair_close(&p);
}

TEST(a_payload_past_the_bound_is_refused_before_a_byte_is_read) {
  Pair p = pair_open();
  u8 head[16];
  size_t hn = put_head(head, true, 0x2, true, WC_WS_MAX_FRAME + 1);
  ASSERT_EQ(wfd_write(p.c, head, hn), (i64)hn); // the header alone: the payload is never sent
  WsFrame f;
  ASSERT_FALSE(ws_recv(p.s, &f, 1000));
  ASSERT_EQ(f.opcode, 0x0);
  ASSERT_EQ(close_code(p.c), 1009);
  pair_close(&p);
}

TEST(a_control_frame_over_125_bytes_is_refused) {
  Pair p = pair_open();
  u8 head[16];
  size_t hn = put_head(head, true, 0x9, true, 126);
  ASSERT_EQ(wfd_write(p.c, head, hn), (i64)hn);
  WsFrame f;
  ASSERT_FALSE(ws_recv(p.s, &f, 1000));
  ASSERT_EQ(close_code(p.c), 1002);
  pair_close(&p);
}

TEST(a_fragmented_control_frame_is_refused) {
  Pair p = pair_open();
  u8 head[16];
  size_t hn = put_head(head, false, 0x9, true, 1);
  ASSERT_EQ(wfd_write(p.c, head, hn), (i64)hn);
  WsFrame f;
  ASSERT_FALSE(ws_recv(p.s, &f, 1000));
  ASSERT_EQ(close_code(p.c), 1002);
  pair_close(&p);
}

TEST(a_continuation_with_nothing_to_continue_is_refused) {
  Pair p = pair_open();
  u8 buf[64];
  size_t n = put_frame(buf, true, 0x0, "lo", 2);
  ASSERT_EQ(wfd_write(p.c, buf, n), (i64)n);
  WsFrame f;
  ASSERT_FALSE(ws_recv(p.s, &f, 1000));
  ASSERT_EQ(close_code(p.c), 1002);
  pair_close(&p);
}

TEST(a_reserved_opcode_is_refused) {
  Pair p = pair_open();
  u8 buf[64];
  size_t n = put_frame(buf, true, 0x3, "x", 1); // 0x3-0x7 are reserved for extensions
  ASSERT_EQ(wfd_write(p.c, buf, n), (i64)n);
  WsFrame f;
  ASSERT_FALSE(ws_recv(p.s, &f, 1000));
  ASSERT_EQ(close_code(p.c), 1002);
  pair_close(&p);
}

TEST(a_silent_socket_returns_at_the_deadline) {
  Pair p = pair_open();
  WsFrame f;
  u64 started = wc_time_ms();
  ASSERT_FALSE(ws_recv(p.s, &f, 60));
  ASSERT_EQ(f.opcode, 0x0);
  // The deadline is the caller's, not the park's: a read that borrowed WC_FD_PARK_MAX_MS
  // would sit here for thirty seconds.
  ASSERT_TRUE(wc_time_ms() - started < 2000);
  pair_close(&p);
}

TEST(a_closed_socket_returns_false_rather_than_a_frame) {
  Pair p = pair_open();
  close(p.c);
  p.c = -1;
  WsFrame f;
  ASSERT_FALSE(ws_recv(p.s, &f, 1000));
  ASSERT_EQ(f.opcode, 0x0);
  pair_close(&p);
}

TEST_MAIN();
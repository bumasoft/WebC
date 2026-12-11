// SPDX-License-Identifier: Apache-2.0
// webc/proto.c — the bounded reader behind webc/proto.h (dx spec 4.15).
//
// Every function here answers false rather than walking past the end: a decoder that trusts a
// length it never read is how a socket peer gets to choose what the process reads next.
#include <webc/proto.h>

static bool pb_varint(WPReader *r, u64 *out) {
  u64 v = 0;
  for (i32 shift = 0; shift < 70; shift += 7) {
    if (r->p >= r->end) return false;
    u8 b = *r->p++;
    v |= (u64)(b & 0x7f) << shift;
    if (!(b & 0x80)) {
      *out = v;
      return true;
    }
  }
  return false; // more than ten bytes is not a varint
}

static bool pb_le(const u8 *p, i32 bytes, u64 *out) {
  u64 v = 0;
  for (i32 i = bytes - 1; i >= 0; i--)
    v = (v << 8) | p[i]; // protobuf fixed* is little-endian
  *out = v;
  return true;
}

bool wc_pb_next(WPReader *r, WProtoFieldValue *out) {
  if (!r || r->p >= r->end) return false;
  u64 tag;
  if (!pb_varint(r, &tag)) return false;
  u32 num = (u32)(tag >> 3);
  u32 wire = (u32)(tag & 7);
  u64 raw = 0;
  const u8 *val = nullptr;
  size_t vlen = 0;
  switch (wire) {
  case WC_PB_VARINT:
    if (!pb_varint(r, &raw)) return false;
    break;
  case WC_PB_64:
    if ((size_t)(r->end - r->p) < 8) return false;
    pb_le(r->p, 8, &raw);
    r->p += 8;
    break;
  case WC_PB_32:
    if ((size_t)(r->end - r->p) < 4) return false;
    pb_le(r->p, 4, &raw);
    r->p += 4;
    break;
  case WC_PB_LEN: {
    u64 len;
    if (!pb_varint(r, &len)) return false;
    if (len > (u64)(r->end - r->p)) return false;
    val = r->p;
    vlen = (size_t)len;
    r->p += vlen;
    break;
  }
  default:
    return false; // 3 and 4 are groups, which proto3 removed and this reader refuses
  }
  if (out) {
    out->num = num;
    out->wire = wire;
    out->raw = raw;
    out->val = val;
    out->vlen = vlen;
  }
  return true;
}

const WProtoField *wc_pb_field(const WProtoMsg *m, u32 num) {
  if (!m) return nullptr;
  for (i32 i = 0; i < m->n; i++)
    if (m->fields[i].num == num) return &m->fields[i];
  return nullptr;
}

// The float kinds arrive as their bit pattern in the fixed32/64 slot; memcpy is the only
// conversion C23 still blesses (a cast through a union is UB, and a pointer cast is worse).
f32 wc_pb_f32(u64 raw) {
  u32 bits = (u32)raw;
  f32 v;
  memcpy(&v, &bits, sizeof v);
  return v;
}

f64 wc_pb_f64(u64 raw) {
  f64 v;
  memcpy(&v, &raw, sizeof v);
  return v;
}

bool wc_pb_text(Arena *a, const WProtoFieldValue *fv, str *out) {
  if (!fv || !out) return false;
  if (!fv->val && fv->vlen) return false;
  str s = {(char *)fv->val, fv->vlen};
  *out = a ? str_dup(a, s) : s;
  return true;
}
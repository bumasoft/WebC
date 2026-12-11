// SPDX-License-Identifier: Apache-2.0
// webc/proto.h — protobuf by table, not by hand-copied field number (dx spec 4.15).
//
// A broker's `.proto` is 1,500 lines of message and enum, and the numbers in it (a spot
// event's field 4, a trendbar's `deltaOpen` 6, an execution type's enum value) are what a
// hand-written decoder gets wrong. A wrong number is not a crash: it is an empty struct that
// round-trips and a symbol that never trades.
//
//   webc proto --in api.proto --out src/proto_tables.c
//
// generates one table per message and per enum, and this header walks it:
//
//   WPReader r = wc_pb_reader(buf, len);
//   WProtoFieldValue fv;
//   while (wc_pb_next(&r, &fv)) {
//     const WProtoField *f = wc_pb_field(&ProtoOASpotEvent_msg, fv.num);
//     if (!f) continue;                    // an unknown field is skipped, never guessed
//     if (f->kind == WC_PB_KIND_I64) trendbar = (i64)fv.raw;
//     if (f->kind == WC_PB_KIND_TEXT) wc_pb_text(a, &fv, &name);
//   }
//
// `presence` is carried because it changes what a zero means: an absent optional int64 and one
// sent as 0 are different messages, and a decoder that substitutes a default for the first will
// accept a request the server rejects (finding 22).
//
// Not here, on purpose: a wasm codec generator, `Any`, services, and JSON mapping.
#ifndef WEBC_PROTO_H
#define WEBC_PROTO_H

#include <webc/core.h>

typedef enum WProtoWire {
  WC_PB_VARINT = 0,
  WC_PB_64 = 1,
  WC_PB_LEN = 2,
  WC_PB_32 = 5,
} WProtoWire;

// What the field *is*, not how it is encoded: the wire type is recoverable, the C type is the
// thing a decoder has to get right.
typedef enum WProtoKind {
  WC_PB_KIND_I32,
  WC_PB_KIND_I64,
  WC_PB_KIND_U32,
  WC_PB_KIND_U64,
  WC_PB_KIND_BOOL,
  WC_PB_KIND_F32,
  WC_PB_KIND_F64,
  WC_PB_KIND_TEXT,
  WC_PB_KIND_BYTES,
  WC_PB_KIND_MSG,
  WC_PB_KIND_ENUM,
} WProtoKind;

typedef enum WProtoPresence {
  WC_PB_SINGULAR, // proto3 without `optional`: absent reads as the default
  WC_PB_OPTIONAL, // `optional X`: absent and zero are different
  WC_PB_REQUIRED, // proto2 `required`
  WC_PB_REPEATED,
} WProtoPresence;

typedef struct WProtoField {
  u32 num;
  u8 wire;     // WProtoWire
  u8 kind;     // WProtoKind
  u8 presence; // WProtoPresence
  const char *name;
  const char *type; // the .proto spelling: "int64", "ProtoOASymbol", "ProtoOAExecutionType"
} WProtoField;

typedef struct WProtoMsg {
  const char *name;
  const WProtoField *fields;
  i32 n;
} WProtoMsg;

typedef struct WProtoEnumVal {
  const char *name;
  i32 value;
} WProtoEnumVal;

typedef struct WProtoEnum {
  const char *name;
  const WProtoEnumVal *values;
  i32 n;
} WProtoEnum;

// A cursor over one message's bytes. Bounded: every step checks the end before reading one.
typedef struct WPReader {
  const u8 *p;
  const u8 *end;
} WPReader;

// One field, as it arrived. `raw` is the value for the scalar wires (a varint, or a fixed32/64
// read little-endian — the float kinds reinterpret it with wc_pb_f32/wc_pb_f64); `val`/`vlen`
// is the payload for WC_PB_LEN (a string, bytes, or a nested message to parse with its own
// reader).
typedef struct WProtoFieldValue {
  u32 num;
  u32 wire;
  u64 raw;
  const u8 *val;
  size_t vlen;
} WProtoFieldValue;

static inline WPReader wc_pb_reader(const void *buf, size_t len) {
  WPReader r = {(const u8 *)buf, (const u8 *)buf + len};
  return r;
}

// The next field. False at the end, on a truncated message, or on a wire type proto3 removed:
// a reader that guesses is how a peer gets to choose what the process reads next.
bool wc_pb_next(WPReader *r, WProtoFieldValue *out);
const WProtoField *wc_pb_field(const WProtoMsg *m, u32 num);
f32 wc_pb_f32(u64 raw);
f64 wc_pb_f64(u64 raw);
bool wc_pb_text(Arena *a, const WProtoFieldValue *fv, str *out);

#endif // WEBC_PROTO_H
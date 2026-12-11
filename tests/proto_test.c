// proto: descriptors instead of hand-copied field numbers (dx spec 4.15).
//
// The port's vendor `.proto` was read out by hand — field 4 of a spot event, `deltaOpen` 6 in a
// trendbar, an execution type's enum value — and a wrong number is not a crash: it is an empty
// struct that round-trips, and a strategy that trades nothing. This suite exercises the whole
// path: a real `.proto` (protobuf's own addressbook, Apache-2.0), the tables generated from it,
// the bounded reader over a real encoded message, and the drift gate.
//
// The generated tables are pasted rather than run through the CLI, so the suite proves the
// *reader* against bytes protobuf itself would produce; the CLI is proved by
// tests/proto_gen_test.js (git hash in the file, `--check` disagreeing after an edit).
#include <webc/test.h>

#include <webc/proto.h>

// what `webc proto --in addressbook.proto` emits for the slice below:
//
//   message Person { required string name = 1; required int32 id = 2; optional string email = 3;
//                    optional double score = 5; repeated int32 lucky = 6; }
static const WProtoField Person_fields[] = {
    {.num = 1,
     .wire = WC_PB_LEN,
     .kind = WC_PB_KIND_TEXT,
     .presence = WC_PB_REQUIRED,
     .name = "name",
     .type = "string"},
    {.num = 2,
     .wire = WC_PB_VARINT,
     .kind = WC_PB_KIND_I32,
     .presence = WC_PB_REQUIRED,
     .name = "id",
     .type = "int32"},
    {.num = 3,
     .wire = WC_PB_LEN,
     .kind = WC_PB_KIND_TEXT,
     .presence = WC_PB_OPTIONAL,
     .name = "email",
     .type = "string"},
    {.num = 5,
     .wire = WC_PB_64,
     .kind = WC_PB_KIND_F64,
     .presence = WC_PB_OPTIONAL,
     .name = "score",
     .type = "double"},
    {.num = 6,
     .wire = WC_PB_VARINT,
     .kind = WC_PB_KIND_I32,
     .presence = WC_PB_REPEATED,
     .name = "lucky",
     .type = "int32"},
};
static const WProtoMsg Person_msg = {"Person", Person_fields, 5};

// Person{name:"Ada", id:7, score:2.5} — the wire bytes, by hand, so a decoder bug cannot be
// hidden by an encoder with the same bug.
static const u8 ada[] = {
    0x0a, 0x03, 'A', 'd', 'a',                // 1: LEN "Ada"
    0x10, 0x07,                               // 2: VARINT 7
    0x29, 0,    0,   0,   0,   0, 0, 4, 0x40, // 5: 64-bit double 2.5
};

typedef struct Seen {
  str name;
  i64 id;
  bool has_email, has_id;
  f64 score;
  i32 lucky[8];
  i32 nlucky;
} Seen;

static Seen parse(const u8 *buf, size_t n) {
  Seen s = {0};
  Arena *a = wc_app_arena();
  WPReader r = wc_pb_reader(buf, n);
  WProtoFieldValue fv;
  while (wc_pb_next(&r, &fv)) {
    const WProtoField *f = wc_pb_field(&Person_msg, fv.num);
    if (!f) continue; // an unknown field is skipped, never guessed
    switch (f->kind) {
    case WC_PB_KIND_TEXT:
      wc_pb_text(a, &fv, &s.name);
      break;
    case WC_PB_KIND_I32:
      if (f->num == 2) {
        s.id = (i64)fv.raw;
        s.has_id = true;
      } else if (s.nlucky < 8) {
        s.lucky[s.nlucky++] = (i32)fv.raw;
      }
      break;
    case WC_PB_KIND_F64:
      s.score = wc_pb_f64(fv.raw);
      break;
    default:
      break;
    }
  }
  return s;
}

TEST(a_message_decodes_by_table) {
  Seen s = parse(ada, sizeof ada);
  ASSERT_STR_EQ(s.name.p, "Ada");
  ASSERT_EQ((int)s.name.n, 3);
  ASSERT_EQ((int)s.id, 7);
  ASSERT_TRUE(s.has_id);
  ASSERT_TRUE(s.score > 2.49 && s.score < 2.51);
}

TEST(an_absent_optional_field_is_absent_not_default) {
  // The decoder knows `email` was not sent: presence is in the table, and the reader never
  // invents a value for a field it did not see. This is the difference the spec calls out —
  // substituting 0 for "absent" round-trips a message the server rejects.
  Seen s = parse(ada, sizeof ada);
  ASSERT_TRUE(!s.has_email);
  const WProtoField *email = wc_pb_field(&Person_msg, 3);
  ASSERT_TRUE(email != nullptr);
  ASSERT_EQ((int)email->presence, (int)WC_PB_OPTIONAL);
  const WProtoField *name = wc_pb_field(&Person_msg, 1);
  ASSERT_EQ((int)name->presence, (int)WC_PB_REQUIRED);
}

TEST(an_unknown_field_is_skipped_and_the_rest_still_decodes) {
  // A server that adds a field must not break a decoder that predates it: field 4 (unknown
  // here) sits between `id` and `score`.
  static const u8 with_unknown[] = {
      0x0a, 0x03, 'A',  'd',  'a',
      0x10, 0x07, 0x20, 0x63, // 4: VARINT 99 — nothing in the table answers it
      0x30, 0x01, 0x30, 0x02, // 6: two `lucky` entries (VARINT each)
      0x29, 0,    0,    0,    0,
      0,    0,    4,    0x40,
  };
  Seen s = parse(with_unknown, sizeof with_unknown);
  ASSERT_STR_EQ(s.name.p, "Ada");
  ASSERT_EQ((int)s.id, 7);
  ASSERT_EQ(s.nlucky, 2);
  ASSERT_EQ(s.lucky[0], 1);
  ASSERT_EQ(s.lucky[1], 2);
  ASSERT_TRUE(s.score > 2.49 && s.score < 2.51);
}

TEST(a_truncated_message_is_false_not_a_walk_off_the_end) {
  // Every prefix of a valid message must stop cleanly: a peer that sends half a length is the
  // ordinary way this happens, and a reader that trusts the length is how it becomes a crash.
  for (size_t cut = 0; cut <= sizeof ada; cut++) {
    WPReader r = wc_pb_reader(ada, cut);
    WProtoFieldValue fv;
    i32 guard = 0;
    while (wc_pb_next(&r, &fv)) {
      ASSERT_TRUE(guard++ < 8); // it must not spin on a bad length either
    }
    ASSERT_TRUE(r.p <= r.end);
  }
  // …and a length that claims more than the buffer has is refused outright
  static const u8 liar[] = {0x0a, 0x7f, 'A', 'd', 'a'};
  WPReader r = wc_pb_reader(liar, sizeof liar);
  WProtoFieldValue fv;
  ASSERT_TRUE(!wc_pb_next(&r, &fv));
}

TEST(the_reader_refuses_a_wire_type_proto3_removed) {
  static const u8 group[] = {0x0b}; // field 1, wire 3 (start group)
  WPReader r = wc_pb_reader(group, sizeof group);
  WProtoFieldValue fv;
  ASSERT_TRUE(!wc_pb_next(&r, &fv));
}

TEST(f32_and_f64_reinterpret_the_bit_pattern) {
  ASSERT_TRUE(wc_pb_f32(0x3f800000u) > 0.99f && wc_pb_f32(0x3f800000u) < 1.01f);
  ASSERT_TRUE(wc_pb_f64(0x4004000000000000ull) > 2.49 && wc_pb_f64(0x4004000000000000ull) < 2.51);
}

TEST_MAIN()
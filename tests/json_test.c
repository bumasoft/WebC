// json: writer structure, parser kinds, depth limit, unknown keys, tree round trip.
#include <webc/test.h>

TEST(writer_builds_structure) {
  Arena *a = arena_new(8192);
  JsonWriter w;
  jw_init(&w, a, 64);
  jw_obj_begin(&w);
  jw_key(&w, "n");
  jw_i64(&w, 7);
  jw_key(&w, "s");
  jw_cstr(&w, "hi");
  jw_key(&w, "arr");
  jw_arr_begin(&w);
  jw_bool(&w, true);
  jw_null(&w);
  jw_f64(&w, 1.5);
  jw_arr_end(&w);
  jw_obj_end(&w);
  ASSERT_STR_EQ(jw_finish(&w), "{\"n\":7,\"s\":\"hi\",\"arr\":[true,null,1.5]}");
  arena_destroy(a);
}

TEST(parser_kinds) {
  Arena *a = arena_new(8192);
  JParse p = json_parse(a, str_lit("{\"a\":1,\"b\":[1,2,{\"c\":\"x\"}],\"d\":null}"));
  ASSERT_TRUE(p.ok);
  JVal *b = json_get(p.v, "b");
  ASSERT_NOT_NULL(b);
  ASSERT_EQ(b->kind, J_ARR);
  ASSERT_EQ(b->n, 3);
  JVal *c = json_get(json_at(b, 2), "c");
  ASSERT_NOT_NULL(c);
  ASSERT_EQ(c->kind, J_STR);
  ASSERT_STR_EQ(c->s, "x");
  ASSERT_EQ(json_get(p.v, "d")->kind, J_NULL);
  arena_destroy(a);
}

TEST(depth_is_bounded) {
  Arena *a = arena_new(8192);
  // 200 deep is fine, 2000 is refused (never a stack blowup)
  Buf deep;
  buf_init(&deep, a, 256);
  for (int i = 0; i < 200; i++) buf_putc(&deep, '[');
  for (int i = 0; i < 200; i++) buf_putc(&deep, ']');
  ASSERT(json_parse(a, buf_str(&deep)).ok);

  Buf deeper;
  buf_init(&deeper, a, 4096);
  for (int i = 0; i < 2000; i++) buf_putc(&deeper, '[');
  for (int i = 0; i < 2000; i++) buf_putc(&deeper, ']');
  ASSERT_FALSE(json_parse(a, buf_str(&deeper)).ok);
  arena_destroy(a);
}

TEST(malformed_is_an_error_not_a_crash) {
  Arena *a = arena_new(8192);
  JParse bad = json_parse(a, str_lit("{\"a\":}"));
  ASSERT_FALSE(bad.ok);
  ASSERT_GT(bad.e.len, 0);
  arena_destroy(a);
}

TEST(a_tree_encodes_back_to_the_text_it_came_from) {
  Arena *a = arena_new(16384);
  // One document that would catch each way an encoder loses information: order (both
  // kinds), the escapes the parser decodes, an integer a double cannot hold, a float, an
  // empty container on each side, and a key whose value is null rather than absent.
  str text = str_lit("{\"z\":1,\"a\":{\"b\":[true,false,null,[],{}],\"c\":\"q\\\"q\\\\q\\nq\\tq\\u0001q\"},"
                     "\"big\":9007199254740993,\"f\":1.5,\"e\":[],\"o\":{},\"nothing\":null,"
                     "\"utf\":\"caf\xc3\xa9 \xe2\x80\xa8\"}");

  JParse first = json_parse(a, text);
  ASSERT_TRUE(first.ok);
  str once = json_encode_val(a, first.v);

  JParse second = json_parse(a, once);
  ASSERT_TRUE(second.ok);
  str twice = json_encode_val(a, second.v);
  ASSERT_STR(twice, once); // stable: the encoder writes what the parser will read back

  // order is the document's, not the writer's
  ASSERT_STR_CONTAINS(once, "{\"z\":1,\"a\":{\"b\":[true,false,null,[],{}]");
  // an integer beyond f64's 2^53 keeps its digits
  ASSERT_STR_CONTAINS(once, "\"big\":9007199254740993,");
  ASSERT_STR_CONTAINS(once, "\"f\":1.5,");
  ASSERT_STR_CONTAINS(once, "\"nothing\":null");
  // control bytes come back escaped, and UTF-8 passes through as bytes rather than \u
  ASSERT_STR_CONTAINS(once, "\\u0001");
  ASSERT_STR_CONTAINS(once, "caf\xc3\xa9");

  // the re-parsed tree is the same tree
  JVal *big = json_get(second.v, "big");
  ASSERT_NOT_NULL(big);
  i64 iv = 0;
  ASSERT_TRUE(json_as_i64(big, &iv));
  ASSERT_EQ(iv, 9007199254740993LL);
  f64 fv = 0;
  ASSERT_TRUE(json_as_f64(json_get(second.v, "f"), &fv));
  ASSERT_FEQ(fv, 1.5);
  ASSERT_EQ(json_get(second.v, "nothing")->kind, J_NULL); // present, and null
  ASSERT_EQ(json_get(second.v, "o")->kind, J_OBJ);
  ASSERT_EQ(json_get(second.v, "e")->kind, J_ARR);
  ASSERT_EQ(json_get(second.v, "e")->n, 0);
  JVal *inner = json_get(json_get(second.v, "a"), "b");
  ASSERT_NOT_NULL(inner);
  ASSERT_EQ(inner->n, 5);
  ASSERT_EQ(json_at(inner, 2)->kind, J_NULL);
  ASSERT_EQ(json_at(inner, 3)->kind, J_ARR);
  ASSERT_EQ(json_at(inner, 4)->kind, J_OBJ);
  ASSERT_STR_EQ(json_get(json_get(second.v, "a"), "c")->s, "q\"q\\q\nq\tq\001q");
  arena_destroy(a);
}

TEST(a_null_tree_is_an_empty_str_not_the_word_null) {
  Arena *a = arena_new(1024);
  str s = json_encode_val(a, nullptr);
  ASSERT_EQ(s.n, 0);
  arena_destroy(a);
}

// ---------------------------------------------------------------- a list, two spellings

WEBC_MODEL(JPost, (id, i64, .pk = true), (slug, str, .unique = true), (title, str))
Vec(JPost);

GET("/probe/posts") {
  VecJPost *v = vec_new(JPost);
  JPost a = {.id = 1, .slug = str_lit("a"), .title = str_lit("first")};
  JPost b = {.id = 2, .slug = str_lit("b"), .title = str_lit("second")};
  push(*v, a);
  push(*v, b);
  return json(200, v);
}

GET("/probe/posts-wrong") {
  VecJPost *v = vec_new(JPost);
  JPost a = {.id = 1, .slug = str_lit("a"), .title = str_lit("first")};
  push(*v, a);
  // One `&` too many. It compiles (a `Vec **` is a `void *`) and reads the front of the
  // pointer as a descriptor list, which segfaults inside the writer, unnamed.
  return json(200, &v);
}

GET("/probe/posts-typed") {
  VecJPost *v = vec_new(JPost);
  JPost a = {.id = 1, .slug = str_lit("a"), .title = str_lit("first")};
  push(*v, a);
  return json_list(200, v);
}

TEST(a_collection_is_encoded_from_its_own_descriptor) {
  Response r = webc_test_request("GET", "/probe/posts");
  ASSERT_EQ(r.status, 200);
  ASSERT_TRUE(str_contains((str){r.body.p, r.body.n}, str_lit("\"title\":\"second\"")));

  Response typed = webc_test_request("GET", "/probe/posts-typed");
  ASSERT_EQ(typed.status, 200);
  ASSERT_TRUE(str_eq((str){typed.body.p, typed.body.n},
                     str_lit("[{\"id\":1,\"slug\":\"a\",\"title\":\"first\"}]")));
}

TEST(a_pointer_one_level_too_deep_is_a_500_not_a_crash) {
  // The magic word is what turns the worst failure in the framework into a message: no
  // handler name, no line, just a dead process — found while porting, in a route that
  // looked exactly like the one above.
  Response r = webc_test_request("GET", "/probe/posts-wrong");
  ASSERT_EQ(r.status, 500);
  str body = (str){r.body.p, r.body.n};
  ASSERT_STR_CONTAINS(body, "json_list");
}

// ---------------------------------------------------------------- a reply, not a document

// WEBC_JSON is the small struct a *route* answers with. Before it, every reply in a real app
// was a hand-written jw_obj_begin/jw_kv_str/jw_obj_end chain — the boilerplate the framework
// exists to remove, and the place a field gets forgotten (dx spec 4.12).
WEBC_JSON(JReply, (ok, bool), (message, Text), (rev, i64), (ratio, f64), (tag, str))

TEST(a_json_reply_reaches_a_writer_and_comes_back) {
  JReply r = {.ok = true, .message = "done", .rev = 7, .ratio = 0.5, .tag = {.p = "t", .n = 1}};
  JsonWriter w;
  jw_init(&w, wc_app_arena(), 128);
  JReply_write(&w, &r);
  str j = jw_finish(&w);
  // the declaration's order, the codec's spelling, and every member present
  ASSERT_TRUE(str_find(j, str_lit("{\"ok\":true,\"message\":\"done\",\"rev\":7"), 0) == 0);
  JParse p = json_parse(wc_app_arena(), j);
  ASSERT_TRUE(p.ok);
  JReply back = {0};
  ASSERT_TRUE(JReply_read(&p, &back));
  ASSERT_TRUE(back.ok);
  ASSERT_STR_EQ(back.message, "done");
  ASSERT_EQ((int)back.rev, 7);
  ASSERT_TRUE(back.ratio > 0.49 && back.ratio < 0.51);
  ASSERT_STR_EQ(back.tag.p, "t");
}

TEST(a_json_reply_reads_a_tree_that_is_already_parsed) {
  // The shape a command reply arrives in: one object inside the request body, so the tree is
  // already there and re-texting it to read it would be a copy plus a second parse.
  JParse p = json_parse(wc_app_arena(), str_lit("{\"ok\":false,\"message\":\"nope\",\"rev\":2}"));
  ASSERT_TRUE(p.ok);
  JReply back = {0};
  ASSERT_TRUE(JReply_read(&p, &back));
  ASSERT_TRUE(!back.ok);
  ASSERT_STR_EQ(back.message, "nope");
  ASSERT_EQ((int)back.rev, 2);
  ASSERT_STR_EQ(back.tag.p ? back.tag.p : "", ""); // absent leaves the zero the app chose
}

TEST_MAIN()
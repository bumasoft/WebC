// A form post that fails has to say why, on the page it re-renders.
//
// Findings #12 and #13, one test. `body(T)` in a form handler answers a browser with a JSON
// 422 — right for an API, wrong for a form — and the shape the forms reference prints,
// `if (!body_try(T, &in)) return page_with(422, …)`, short-circuits before `form_submit()`
// (the only filler of the form's error list) ever runs, so the page comes back showing the
// submitted values with no error beside a single input.
//
// The sanctioned form path is therefore `body_try()` plus the form kit, and this is the test
// that it works verbatim: errors on a failure, a redirect on a success, and the JSON path
// left exactly as it was.
#include <webc/test.h>
#include <webc/form.h>

WEBC_MODEL(Signup,
           (id, i64, .pk = true),
           (email, Text, .required = true, .format = "email"),
           (password, Text, .required = true, .min = 8))

typedef struct SignupCtx {
  WPage page; // first field: this is what makes the context a page
  WForm *f;
} SignupCtx;
declare_view(SignupPage, SignupCtx);

view(SignupPage, SignupCtx *c) {
  el("form") {
    post_to("/signup");
    form_errors(c->f);
    form_fields(c->f);
    el("button") { type_("submit"); text("Sign up"); }
  }
}

// The shape the forms reference prints: parse, then validate, then answer. Both steps have to
// run for the page to have anything to say, which is the whole of finding #13.
POST("/signup") {
  Signup draft = {0};
  WForm f;
  form_init(&f, Signup_modelof(), &draft);
  SignupCtx ctx = {.f = &f};
  if (!body_try(Signup, &draft)) return page_with(422, SignupPage, &ctx);
  if (!form_submit(&f)) return page_with(422, SignupPage, &ctx);
  return redirect("/welcome");
}

POST("/signup-or") {
  Signup draft = {0};
  WForm f;
  form_init(&f, Signup_modelof(), &draft);
  SignupCtx ctx = {.f = &f};
  // finding #13's guard, verbatim: `body_try` has already run the validators, so when it
  // fails the `||` short-circuits and `form_submit` — the only filler of `f->errs` — never runs.
  if (!body_try(Signup, &draft) || !form_submit(&f)) return page_with(422, SignupPage, &ctx);
  return redirect("/welcome");
}

// `body(T)` stays the API's extractor: a JSON post that does not validate is a JSON 422, and
// nothing above changes that.
POST("/api/signup") {
  Signup draft = body(Signup);
  return json(201, Signup, &draft);
}

static Response post_form(const char *path, const char *fields) {
  return webc_test_request_ex("POST", path,
                              "content-type: application/x-www-form-urlencoded\r\n", fields,
                              strlen(fields));
}

TEST(a_refused_form_post_re_renders_the_page_with_the_reason_on_it) {
  Response r = post_form("/signup", "email=ada@example.com&password=short");
  ASSERT_EQ(r.status, 422);
  str page = (str){r.body.p, r.body.n};
  // the summary, and the sentence beside the field that failed — not merely the values
  ASSERT_STR_CONTAINS(page, "form-errors");
  ASSERT_STR_CONTAINS(page, "must be at least 8 characters");
  ASSERT_STR_CONTAINS(page, "href=\"#f-password\"");
  ASSERT_STR_CONTAINS(page, "aria-invalid=\"true\"");
  ASSERT_STR_CONTAINS(page, "aria-describedby=\"f-password-err\"");
  // …and the field is a password field: finding #14's signup form rendered it `type="text"`
  // with no `.format` on the model, and the typed password went out in the page source.
  ASSERT_STR_CONTAINS(page, "type=\"password\" name=\"password\"");
  // …and the email that was fine is not accused
  ASSERT_FALSE(str_contains(page, str_lit("#f-email\">Email</a>: ")));
}

TEST(the_guard_that_short_circuits_still_renders_the_reason) {
  // finding #13's exact shape, and the one that used to render a page with no errors at all.
  Response r = post_form("/signup-or", "email=&password=horse-battery");
  ASSERT_EQ(r.status, 422);
  str page = (str){r.body.p, r.body.n};
  ASSERT_STR_CONTAINS(page, "form-errors");
  ASSERT_STR_CONTAINS(page, "href=\"#f-email\">Email</a>: required");
}

TEST(a_form_post_that_passes_still_redirects) {
  Response r = post_form("/signup", "email=ada@example.com&password=horse-battery");
  ASSERT_EQ(r.status, 303);
  ASSERT_STR_EQ(wc_test_res_header(r, "location"), "/welcome");
}

TEST(the_json_path_is_untouched_by_any_of_it) {
  const char *json = "{\"email\":\"nope\"}";
  Response r = webc_test_request_ex("POST", "/api/signup", "content-type: application/json\r\n",
                                    json, strlen(json));
  ASSERT_EQ(r.status, 422);
  str body = (str){r.body.p, r.body.n};
  ASSERT_STR_CONTAINS(body, "\"error\":\"invalid_body\"");
  ASSERT_STR_CONTAINS(body, "email");
  ASSERT_FALSE(str_contains(body, str_lit("form-errors")));
}

TEST_MAIN()
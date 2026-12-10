A form in WebC is a form first: it submits, it validates on the server, it redirects or re-renders.
The browser half then makes the same form faster without changing what it does — which is why an app
that never loads its module is still a working app.

Each snippet here is a file you can compile on its own.

## The form that works

```c
// src/view.c — a form, hand-written, no JavaScript required
#include <webc/shared.h>
#include <webc/form.h>

WEBC_MODEL(Note, (id, i64, .pk = true), (body, Text, .required = true))

view(NewNote, WForm *f) {
  el("main") {
    el("h1") { text("Notes"); }
    el("form") { post_to("/notes");
      // the id the error summary links to: the prefix is part of the contract
      el("input") { id_("f-body"); name("body");
                    placeholder("a note"); required(); }
      form_errors(f);      // the sentence on the field, when the post was refused
      el("button") { text("Add"); }
    }
  }
}
```

```c
// src/server.c — the route that receives it
#include <webc/server.h>
#include <webc/form.h>

WEBC_MODEL(Note, (id, i64, .pk = true), (body, Text, .required = true))
declare_view(NewNote, WForm);

POST("/notes") {
  Note draft = {0};
  WForm f;
  form_init(&f, Note_modelof(), &draft);   // ids, labels and bounds, from the model
  if (!body_try(Note, &draft)) return page_with(422, NewNote, &f);
  db_save(Note, &draft);
  return redirect("/");
}
```

The sanctioned shape for a form handler is `form_init` → `body_try` → `page_with(422, …)`, and
each step is there for a reason. `body_try` parses and validates with the rules the model
declared, and **returns false** instead of failing the request, so the handler keeps the page;
and it leaves every field that failed on the request, so the form the handler re-renders says
what was wrong even though the handler returned before `form_submit()` ever ran. A refused post
comes back as the page again, with the sentence beside the field:

```console
$ curl -s -d 'body=' localhost:8080/notes
…<ul class="form-errors" role="alert">
     <li><a href="#f-body">Body</a>: required</li>
   </ul>…
```

## The form drawn from the model

Writing the inputs by hand is fine for two fields. For a model you already declared, `form.h` draws
them — the kind, the bounds, the label and the error all come from one declaration:

```c
// src/view.c — the same form, drawn from the model that validates it
#include <webc/shared.h>
#include <webc/form.h>

WEBC_MODEL(Signup,
           (email, Text, .required = true, .format = "email"),
           (plan,  Text, .required = true))

view(SignupPage, WForm *f) {          // the form is the view's context
  el("form") { post_to("/signup");
    // input, inputmode, min/max, pattern, label, aria-describedby
    form_fields(f);
    form_errors(f);      // one message per field, announced
    el("button") { type_("submit"); text("Sign up"); }
  }
}
```

- `f->prefix = "edit"` gives a second form on the same page its own id space — the thing a
  hand-written field set gets wrong at the second form.
- `form_field_long(f, "bio", 6)` is the one place a `textarea` is chosen, because rows is a
  decision about the page, not about the model.
- Adding a field to the struct adds a field to the form, with its label and its rules.
- A field the server sets (`created_at`, `owner_id`) is `.no_form`, not a second model:
  `form_fields()` never draws it, its errors never announce themselves on a form the reader
  cannot fix — and it is still validated, still in JSON and still in SQL.
- A field named `password` is a password without being told: a text-kind field whose name
  contains `password` renders `type="password"` with no `.format` (an explicit `.format` still
  wins). The default has to be the safe one — guessing wrong here puts a typed password in the
  served HTML in plain text, where the other guess costs a field the wrong keyboard.

The handler that renders it builds the form around the draft it is validating:

```c
// src/server.c — one form, filled from the body, rendered with the errors in place
#include <webc/server.h>
#include <webc/form.h>

WEBC_MODEL(Signup,
           (email, Text, .required = true, .format = "email"),
           (plan,  Text, .required = true))
declare_view(SignupPage, WForm);

POST("/signup") {
  Signup draft = {0};
  WForm f;
  // ids, labels and bounds, from the model
  form_init(&f, Signup_modelof(), &draft);
  // the page again
  if (!body_try(Signup, &draft)) return page_with(422, SignupPage, &f);
  // the sentence on the field
  if (!form_submit(&f)) return page_with(422, SignupPage, &f);
  db_save(Signup, &draft);
  return redirect("/welcome");
}
```

Two notes on this shape, because both are questions the fix left open.

The two `if`s are the *run-both* form, and they are not the only one that works: `body_try` now
leaves every failed field on the request, and the form reads them the first time the view asks —
so the short-circuiting `if (!body_try(Signup, &draft) || !form_submit(&f))` guard renders the
errors too. Run both, or short-circuit; the 422 page says what was wrong either way.

And there is no `body_form(T)` for this path, and there will not be: the name is taken.
`body_form(T)` is the *failing* form extractor — the sibling of `body_json(T)`, which fails the
request with 422 `invalid_form` — and a failing extractor is exactly what a form cannot use.
`body_try(T, &out)` is the form's path, and it needed no new name: it returns false instead of
failing the request.

## The same parse for a JSON API

`body(T)` is the extractor for the API side: it reads JSON or a form post, decides by the content
type, and on a failure answers 422 with the field that failed — a flat JSON body:

```c
// src/api.c — the same model, behind a JSON API
#include <webc/server.h>

WEBC_MODEL(Note, (id, i64, .pk = true), (body, Text, .required = true))

POST("/api/notes") {
  Note n = body(Note);          // parse + validate, or answer 422 here
  db_save(Note, &n);
  return json(201, Note, &n);
}
```

```console
$ curl -s -H 'Content-Type: application/json' -d '{"body":""}' localhost:8080/api/notes
{"error":"invalid_body","message":"body: required","status":422}
```

That is right for an API and **wrong for a form**: a browser that filled in a page gets a JSON
error body where its page should be. The form's path is the one above — `body_try`, never
`body(T)`.

## Validation, three ways

The same rules run in three places, from `model_validate()`:

| Where | How the user learns |
| --- | --- |
| the form post | a 422 and a re-render with `form_errors()` |
| the JSON API | a 422 body naming `field` and `message` |
| the browser half | the same fields, checked before the request goes out |

None of them is the only check. A server never trusts the client's copy of the rules, and a client
never sends a request it already knows will fail.

## Enhancing it

A form needs nothing to become interactive. The client half mounts the same view and the same
`post_to` — the submit becomes a `fetch` and a re-render, and the no-JS path stays as a fallback for
the first paint and for anything that breaks.

This is a whole client-only app in one file: the view, the signal it binds, the action that reads it,
and the mount.

```c
// src/client.c — a draft in a signal, two-way bound to the input
#include <webc/web.h>
// webc_post: the network, from the browser half
#include <webc/host.h>

state(Text, draft, "");                    // one value for the page

action(add_note) {
  // the model's rule, applied early: no round trip
  if (!get(draft)[0]) return;
  webc_post(str_lit("/api/notes"), fmt_s("{\"body\":\"%s\"}", get(draft)), nullptr);
  set(draft, "");                          // a render follows this action
}

view(NoteForm) {
  el("form") {
    // two-way, one line, in the view
    el("input") { name("body"); bind_str(draft); }
    el("button") { named("add"); text("Add"); }
  }
}

client_main {
  mount(NoteForm, "#root");
  bind("add", "click", add_note);          // the name the view marked
  return 0;
}
```

`bind_str` is the whole wiring: the input writes the signal on every keystroke, and a live binding
reading it writes the node back. There is no second line in `client_main` to forget.

## Uploads

`upload.h` is the file case, and it does the four things a hand-rolled upload forgets: it checks the
magic bytes rather than the extension, it makes up the name on the server side (so a client cannot
choose a path), it enforces a size before reading the whole body, and it answers with a URL that is
inside the app's own root.

```c
// src/server.c — the server half: the upload route, and nothing parsed first
#include <webc/server.h>
#include <webc/upload.h>

POST("/apply") {
  // no body(User) call: upload_take() parses the multipart body itself, once
  UploadPolicy pol = upload_policy(".data/cv", 8 * 1024 * 1024);
  pol.allow = (const char *[]){"application/pdf"};
  pol.allow_n = 1;
  Upload up = upload_take(req, "cv", &pol);
  // up.why is a sentence for the person: "the file is larger than it allows"
  if (!up.ok) return res_error(422, "bad_upload", up.why);
  return redirect("/thanks");   // up.name is the name this side made up
}
```

Three arguments and one struct: `up.why` is a sentence for the person who uploaded it, not a code,
because it is going next to the field they just filled in. A body that is not a
`multipart/form-data` upload says so — *"a `<form>` with enctype set sends one"* — which is the
mistake that actually happens.

## The controls whose state is a *property*

A checkbox, a radio, the indeterminate state of a "select all", a `<select>`'s chosen option: those
are DOM **properties**, not attributes, and `setAttribute` cannot set them. The browser's own dirty
flag pins `.checked` once a script writes it, and `checked=""` reads back as *off* — which is why
this is the one place where a form that "looks right" in the first paint can be unclickable
afterwards. The framework writes the property, so the view is the whole story:

```c
// src/view.c — a checkbox, a tri-state box and a select, each in its own spelling
#include <webc/shared.h>

static void controls(bool notify, i64 sel, i64 all, Text tf) {
  el("label") { class_("check");
    el("input") { type_("checkbox"); name("notify"); checked(notify); }
    text(" Email me");
  }
  el("input") { type_("checkbox"); indeterminate(sel > 0 && sel < all); }
  el("option") { attr("value", "m15"); text("M15");
    attr_b("selected", str_eq(WC_STR(tf), str_lit("m15"))); }
}
```

- `checked(on)` / `indeterminate(on)` write the property; the first paint still emits the real
  `checked` attribute, so the no-JavaScript page is correct too, and a render that stops writing one
  writes it back.
- `attr_b("name", on)` is the present-when-true attribute for everything that only means something
  by existing — `selected`, `hidden`, `open`, `aria-expanded`. `attr("selected", false)` writes
  `selected="false"`, which is present, and therefore selected.
- A hooked click no longer cancels the browser's own behaviour on a control the browser activates:
  a `<label>` still toggles its checkbox, `summary` still opens a `details`, an `option` still
  selects. `<a>` and `<button>` remain the app's — that is the half you are taking over on purpose.

## Accessibility is part of the form

`form_fields()` emits a `<label>` bound by `for`, an `aria-describedby` pointing at the error, and
the `inputmode` and `autocomplete` the field's kind implies. `form_errors()` puts each message in a
live region, so a screen reader hears what changed. `overlay.h` and `keys.h` follow the same rule:
the ARIA is in the component, not in each app.

## See also

- Reference [§5 JSON and forms](../reference/json-and-forms.html), and the `form` module in
  [§12 The shelf](../reference/frontend-dom-and-ssr.html).
- [Models](../guides/models.html) — the declaration these inputs come from.
- [Signals: several pages, one module](../guides/signals.html) — which page a form lives on,
  and what the client module mounts there.
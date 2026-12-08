// The library's model, and the one thing both halves need to agree on: what a section
// is, what a story is, and how they are related.
//
// This is the example for the relation pattern the reference teaches (§9a2/§9a3): a story
// belongs to a section, a section has stories, and the view reads both directions with
// `ref()` and `refs()` — no query in the view, on either half. The server half fills the
// links with `prefetch`; the client half fills them with `wc_doc_join` and `wc_many_link`
// over the document the server sends. One view, both halves, one declaration of the link.
#pragma once

#include <webc/shared.h> // core, vec, model, relations, react, dom — what both halves may use

WEBC_MODEL(Section, (id, i64, .pk = true),
                     (name, Text, .required = true, .max = 80))

WEBC_MODEL(Story, (id, i64, .pk = true),
                   (title, Text, .required = true, .max = 200),
                   (section, i64, .not_null = true, .gte = 1))

Vec(Section)
Vec(Story)

// The relation, said once: a story's `section` holds a Section's id, and a section's
// stories are every story whose `section` is this one. `prefetch` and `refs()` both read
// this; the view never repeats it. The Vec declarations above come first: the MANY rule
// names VecStory's descriptor, and C wants an identifier declared before it is used.
WEBC_MODEL_REF(Story, section, Section, id)
WEBC_MODEL_MANY(Section, stories, Story, section)

// The whole library as one document: both collections flat, the links built on arrival.
// This is what /api/library answers and what the client half decodes — the same rows the
// server rendered, so the hydrated page is the page the server drew.
WEBC_DOCUMENT(LibraryDoc, (sections, VecSection), (stories, VecStory))

// The view's context: the rows both halves read. One struct, so the same view renders
// from either half; the client's join is the only difference between them.
typedef struct LibraryCtx {
  VecSection *sections;
  VecStory *stories;
} LibraryCtx;

declare_view(Library, LibraryCtx);
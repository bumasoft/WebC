// The server half: the same view rendered with a context, and the document the client
// half hydrates from.
//
// The relation pattern, end to end: read the rows, `prefetch` the links (one query per
// direction, however long the page), render. The view never queries — it reads the links
// `prefetch` made, with `ref()` and `refs()`.
#include <webc/server.h>

#include "refs.h"

// The whole library, in the order the page shows it. Every reader goes through this, so
// the page, the API and the document cannot disagree.
static VecSection *library_sections(void) {
  return db_all_ordered(db_default(), Section, "name");
}
static VecStory *library_stories(void) { return db_all(Story); }

// The links for one request, both directions: the sections' stories, and the stories'
// section. Two statements, however long the page — that is what prefetch promises.
static void library_link(VecSection *sections, VecStory *stories) {
  prefetch(sections, Section, stories);
  prefetch(stories, Story, section);
}

GET("/") {
  VecSection *sections = library_sections();
  VecStory *stories = library_stories();
  library_link(sections, stories);
  // a named context, not a compound literal: `page()` is a macro, and a comma inside
  // its arguments is a comma between its arguments
  LibraryCtx ctx = {.sections = sections, .stories = stories};
  return page(Library, &ctx);
}

// The document the client half decodes: both collections flat. The client rebuilds the
// same links from them (wc_doc_join for the one direction, wc_many_link for the many),
// so the hydrated page is the page the server drew.
GET("/api/library") {
  VecSection *sections = library_sections();
  VecStory *stories = library_stories();
  LibraryDoc doc = {.sections = *sections, .stories = *stories};
  return json(200, LibraryDoc_write(wc_arena_get(), &doc));
}

GET("/health") { return res_text(200, "ok"); }
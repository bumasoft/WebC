// The client half: the same view the server rendered, mounted over the page's markup,
// hydrated from the document /api/library answers.
//
// The relation pattern's client side: the server's `prefetch` becomes a `wc_doc_join`
// (the one direction — ref() answers from the links) and a `wc_many_link` per section
// (the many direction — refs() answers from the links). After both, the view reads the
// relation exactly as it reads it on the server: no query, one spelling.
//
// This file is also why the example exists: the view calls ref()/refs(), the wasm module
// links the framework's refs.c, and refs.c's warn path needs log.c. Without log.c in
// FRONTEND_SRC the module fails with `undefined symbol: log_write` — the finding this
// example locks shut.
#include "refs.h"

#include <webc/web.h>

// The library the view reads, and the context it reads it through. The descriptors are
// the collections' own, so a render before the first document arrives iterates nothing
// instead of crashing on a null descriptor.
static VecSection g_sections = {.desc = &WC_VECDESC_VecSection};
static VecStory g_stories = {.desc = &WC_VECDESC_VecStory};
static LibraryCtx C = {.sections = &g_sections, .stories = &g_stories};

// The document's home: two generations that take turns, so the rows a render is reading
// outlive the frame that decoded them (fe.h's store, the same one a live board uses).
static WStore g_room;

// The seed door: WebC.start({data}) fetches /api/library and hands the document here,
// before the first render. Decode it, rebuild the links, and the view has its rows.
void wc_app_data(str json) {
  if (!g_room.doc && !store_init(&g_room, LibraryDoc_docof(), sizeof(LibraryDoc))) return;
  LibraryDoc *doc = store_read(&g_room, json);
  if (!doc) return; // a frame nobody can read leaves the library as it was
  // The rows live in the store's generation, and store_read named it the epoch: the
  // joins below and the view's ref()/refs() above all read the same tables.
  Arena *a = store_arena(&g_room);
  // the one direction: a story's `section` holds a Section's id, so ref() can answer
  wc_doc_join(a, Story_modelof(), &WC_VECDESC_VecStory, &doc->stories, "section",
              Section_modelof(), &WC_VECDESC_VecSection, &doc->sections);
  // the many direction, by hand: the document carries both collections flat, and
  // refs() reads the links wc_many_link made — the client twin of prefetch(all, …).
  // Each section's list lives in the same generation as its rows, so the link outlives
  // the call that made it.
  const ManyRule *rule = wc_many_rule("Section", "stories");
  for_each(sec, doc->sections) {
    VecStory *mine = wc_many_vec_new(rule, a);
    for_each(st, doc->stories)
      if (st->section == sec->id) push(*mine, *st);
    wc_many_link("Section", sec->id, "stories", mine, a);
  }
  g_sections = doc->sections;
  g_stories = doc->stories;
}

client_main {
  mount(Library, &C, "#root");
  return 0;
}
// The library page. Markup only: no handlers, no state, no database — and no query,
// either. The links were built for this request (the server half by `prefetch`, the
// client half by the document's join), so the view reads them with `ref()` and `refs()`
// and renders the same markup on both halves.
//
// This file is the reason the example exists: a shared view that calls `ref()`/`refs()`
// compiles into the wasm module, and the module must link. The framework's own refs.c
// warns (through log.c) when a relation is read without a prefetch, so the browser half
// needs log.c in its link — the finding that shipped as "undefined symbol: log_write".
#include "refs.h"

view(Library, LibraryCtx *c) {
  // A view guards every context pointer it dereferences: the client half renders before
  // its first document arrives, and a null there is a segfault, not an empty page.
  el("main") {
    el("h1") { text("The library"); }
    if (c->sections && c->stories) {
      // the sections, each with the stories it holds — refs(), one query for the page
      el("nav") {
        for_each(sec, *c->sections) {
          el("span") { class_("section");
            text("%s", sec->name);
            el("em") { text(" %d", (int)len(*refs(Section, sec, stories))); }
          }
        }
      }
      // every story, with the section it belongs to — ref(), the link prefetch made.
      // The row is null when nobody prefetched it; the page says so instead of crashing.
      el("ul") { class_("stories");
        for_each(st, *c->stories) {
          const Section *sec = ref(Story, st, section);
          el("li") { text("%s", st->title);
            el("span") { class_("in"); text(" — %s", sec ? sec->name : "no section"); }
          }
        }
      }
      el("p") { class_("empty"); show(len(*c->stories) == 0); text("The library is empty."); }
    } else {
      el("p") { text("Loading the library…"); }
    }
  }
}
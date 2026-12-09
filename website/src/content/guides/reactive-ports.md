You are porting a reactive frontend — a Solid app, a React app, a Next app — and the question is
not "how do I spell this" (the [rosetta](../guides/rosetta.md) guide is the dictionary) but "where
does this state live now". The patterns survive; the *location* of the state is what changes. This
page is the mapping table: every reactive pattern you will reach for, the sanctioned WebC shape,
and the paragraph of why.

| Reactive pattern | Sanctioned WebC shape |
| --- | --- |
| signals / local component state | server state + wasm client-half signals (`webc/web.h`) |
| SSE-driven live updates | live room + client-half resync (`live.h`) |
| unread badges / presence | poll, or a live-room event — pick one, document which |
| slide-out drawers, sidebar tabs | query params (server-rendered, shareable URLs) |
| optimistic UI | server-render first; client patch only where the round-trip hurts |
| client-only gates (age gate) | cookie + form POST |
| what stays server-rendered | everything that must survive a reload or be linkable |

## Signals and local component state

In a reactive app, state lives in the component and the component owns its lifetime. Here the state
lives in the model and the route: the handler reads the rows, `render()` fills the view's context by
field name, and the page is a value. When the page genuinely needs client-side interactivity — a
counter, a draft, a toggle — the same view compiles to wasm and the client half gets the same
signal machinery (`state`, `action`, `computed`), so there is one vocabulary on both sides of the
wire instead of a translation layer between them. `examples/web` is that page: one shared file set,
the server rendering the first paint and the wasm module owning the writes.

## SSE-driven live updates

You had an `EventSource` feeding a store of signals; the sanctioned shape is a **live room**. The
server broadcasts the whole document after every write (`live_broadcast`), subscribers join with
`live_join`, and the client half resyncs through the store that already exists — a burst of writes
becomes one frame carrying the newest document, a tab that opens late is seeded first, and a dead
tab costs nothing. `examples/board` is the worked app: one room, one key, the board is the whole
document, and every mutating route answers the same document the broadcast carries.

## Unread badges and presence

Two sanctioned mechanisms, and the rule is to **pick one and document which**. Polling — a `webc_get`
on a timer, or a form post that re-renders — is the honest default: it works with JavaScript off,
it is one statement per badge, and at MVP scale a thirty-second poll is indistinguishable from
push. A live-room event (`live_presence` lands the head count in a signal) is the sharper tool, and
it is the right one when the badge must move the moment something happens. What you must not do is
run both for the same badge: two mechanisms for one number is two bugs that disagree, and the
disagreement ships. `examples/board`'s header count is the live-room spelling.

## Slide-out drawers and sidebar tabs

They are query params. `?tab=done` is server-rendered, shareable, survives a reload, and works with
JavaScript off — the three properties a drawer's open state never had in a reactive app, where it
lived in a component and died on refresh. The handler reads the param, the view draws the tab that
is selected, and a link to the open drawer is a link to the state:

```c
// src/server.c — the open drawer is a query param: shareable, survives reload
#include <webc/server.h>

WEBC_MODEL(Card, (id, i64, .pk = true), (title, Text, .required = true))
Vec(Card)

typedef struct CardsCtx { str tab; VecCard *cards; } CardsCtx;
declare_view(Cards, CardsCtx);
view(Cards, CardsCtx *c) { el("h1") { text("%s", c->tab); } }

GET("/cards") {
  return render(Cards, .tab = query("tab"), .cards = db_all(Card));
}
```

## Optimistic UI

Server-render first; client patch only where the round-trip hurts. The reactive default — mutate
local state, reconcile later — is inverted here on purpose: the post goes to the route, the route
writes the row, and the re-rendered page *is* the truth, so there is no reconciliation code to get
wrong and no failed-optimistic state to unwind. Where the round-trip genuinely hurts — a checkbox
in a long list, a like button — the client half patches the node and lets the next document frame
correct it; the patch is an enhancement, never the source of truth. `examples/todo` is the proof
that the server-render-first half is enough: the list works with no JavaScript at all, and the
enhancement is a layer on top.

## Client-only gates

An age gate, a dismissed banner, a "don't show this again" — behaviour that is genuinely client-only
is a **cookie plus a form POST**. The gate is a cookie the server reads on the next request; the
form that sets it is a form post, so the whole flow works with JavaScript off and there is no
`js()` path-call in the critical path. This is the sanctioned alternative to reaching for
`js()` to write `localStorage`: the state lives where the server can see it, and the server is
where the gate is enforced. `examples/accounts` is the flow in full — every step is a form post,
and the cookie rides the response.

## What stays server-rendered

Everything that must survive a reload or be linkable: the list, the detail page, the form, the
error under a field. If a user can bookmark it, share it, or refresh it, it is server-rendered —
that is the whole rule, and it is why the port gets *smaller* than the app it replaces: the
components that only existed to hold view state dissolve into routes. `examples/todo` and
`examples/refs` are the pages that stay; the reactive app they replace had a component tree for
each, and neither page needs one.

## See also

- [Coming from React, Solid and Next](../guides/rosetta.md) — the dictionary: the name you know,
  the WebC spelling.
- [Real-time: SSE and live rooms](../guides/live.md) — the live-room half of this table.
- [Signals and the DOM](../guides/signals.md) — the client-half signals the wasm half uses.
- [Auth: passwords and sessions](../guides/auth.md) — the cookie the client-only gate is made of.
- Reference [§13 The browser bridge](../reference/the-browser-bridge.html) — `js()`, and the
  boundary around it.
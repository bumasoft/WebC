// SPDX-License-Identifier: Apache-2.0
// WebC — the shared half of an app: everything both sides may use, and nothing
// that only one of them can.
//
//   src/view.c    includes <webc/shared.h>   the view; rendered by the server,
//                                            hydrated by the browser, same markup
//   src/server.c  includes <webc/server.h>   routes, database, auth, HTTP
//   src/client.c  includes <webc/web.h>      signals, events, fetch
//
// What the view half can see: the core strings and arenas, collections, models and
// relations, pages, JSON, the react/dom/fe renderers — and, from http.h, the request
// accessors: cookie(), path(), query(), header() and the req_* behind them. A view
// that renders request-dependent markup reads it here instead of having the handler
// pass it down. A shared file that tries `db_save()` or `webc_use()` still does not
// compile, which is the difference between "do not mix the two halves" as a
// convention and as a fact.
//
// The accessors read the *current* request, and the browser half has none:
// webc_req_current() lives in http.c, which is not in the wasm source set, so a view
// that calls cookie() and also compiles for the browser guards the call with
// #ifndef __wasm__ — the guard the framework's own fe.c puts around the same call.
// `webc/webc.h` still includes everything, for code that predates the split.
#ifndef WEBC_SHARED_H
#define WEBC_SHARED_H

#include <webc/core.h>
#include <webc/vec.h>
#include <webc/map.h>
#include <webc/kinds.h>
#include <webc/url.h>
#include <webc/model.h>
#include <webc/relations.h>
#include <webc/page.h>
#include <webc/json.h>
#include <webc/react.h>
#include <webc/dom.h>
#include <webc/fe.h>
#include <webc/http.h>

#endif // WEBC_SHARED_H
// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/project_page.h - the PROJECT page on the box's screen (pages.h): the project's export to a bundle and a
// bundle's import (bundles.h). Upstream's own page (upstream/core/ui/page_project.cpp, unchanged) over the shims in shim/bundle.
//
// Different from 0.5.3, as the bundles are: only the loaded project is listed, its size is that of the files its lists name, and
// an import goes into it. So the two pictures that say where an import goes are the port's. There are no USB sticks.
#pragma once
#include "bundles.h"
#include "pages.h"
#include "recorder.h"
#include "sidecar_project.h"

namespace project_page {
extern const pages::Page kPage;
void begin(bundle::Bundles* b, recorder::Recorder* r);   // the first step, after lists_page's. b may be null: no such page
bool done(const struct exb_event& e);        // EXB_EV_DONE: false: not its job
void step(uint64_t now, bool playing);       // each step, whichever page shows
bool busy();                                 // step() has work now

// The touchscreen's page (touch.h). What it asks for goes to core::bundle::feed::post (shim/bundle/feed.h)
void touch_shows(bool on);
uint32_t gen();                              // changes with the view
void view(sidecar_project_view_t* v);
}  // namespace project_page

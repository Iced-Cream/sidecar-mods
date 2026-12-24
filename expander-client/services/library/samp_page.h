// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/samp_page.h - the SAMPLE and AUTO pages on the box's screen (pages.h): upstream's (../../upstream/core/ui/
// page_samp.cpp and page_auto.cpp, unchanged) with sampler.h and autosamp.h behind them. Their levels are the REC page's.
//
//   to MULTISAMPLE:  'M' 'P' row, key, velocity     AUTO's YES on a finished instrument: heard on the first track that has the
//                                                   machine, whose own knobs stay (../msamp/msamp_svc.cpp)
#pragma once
#include "autosamp.h"
#include "pages.h"
#include "pools.h"
#include "sampler.h"

namespace samp_page {
extern const pages::Page kSample, kAuto;
void begin(sampler::Sampler* s, autosamp::Auto* a, const pools::Pools* p);   // the instance's first step
}  // namespace samp_page

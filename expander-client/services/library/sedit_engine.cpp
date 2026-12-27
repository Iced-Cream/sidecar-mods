// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/sedit_engine.cpp - upstream's sample editor (../../upstream/core/samp/sedit.h has what it does) over the
// port's card, memory, voices and rows (sedit_live.h).
#include "make_table.h"                       // (upstream's wt_make.h with it, and the port's Maker in place of its own)
#include "sedit_side.h"
#include "text.h"

// Upstream's files
#define CORE_MSAMP 1
#define strcasecmp(a, b) (!txt::same_nocase(a, b))
#define remote_selected_track sedit_selected_track
#define remote_track_machine sedit_track_machine
#define remote_track_voice sedit_track_voice
#include "../../upstream/core/samp/sedit.cpp"
#include "../../upstream/core/samp/sedit_dsp.cpp"

namespace core {
namespace sedit {
uint32_t rest() {
  if (e.back_ms || g_use_on) return 20000;
  if (e.job == kSave && e.spass == kPool) return 20000;
  if (e.job != kNoJob) return card_busy() ? 500000 : 10000;   // (10 ms: the runtime had no room for the job)
  return e.rf || g_nret ? 200000 : ~0u;       // (a voice says when its note is over)
}
}  // namespace sedit
}  // namespace core

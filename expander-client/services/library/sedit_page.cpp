// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/sedit_page.cpp - see sedit_page.h.
#include "sedit_page.h"

#include <string.h>

#include "../common/page_codes.h"
#include "../common/rec_msg.h"
#include "sedit_side.h"
#include "voices.h"

// Upstream's file. (Its tracks are the editor's: sedit_side.h)
#define CORE_MSAMP 1
#define CORE_POLY 1
#define remote_selected_track sedit_selected_track
#define remote_track_machine sedit_track_machine
#define remote_track_voice sedit_track_voice
#include "../../upstream/core/ui/page_sedit.cpp"

namespace sedit_page {
constexpr uint32_t kFrame = 50000;            // (a job's progress, the playhead)
const pages::Page kPage = {&core::ui::kSeditPage, 0, kFrame, nullptr, nullptr, nullptr, core::ui::sedit_page_leaves};
bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who != rows::kFromMod || n < 4 || d[0] != 'P' || d[1] != 'O' || d[2] != page_codes::kSedit) return false;
  if (d[3] < req::kTracks) core::ui::sedit_page_open(d[3], -1);
  return true;
}
}  // namespace sedit_page

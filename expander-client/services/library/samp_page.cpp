// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/samp_page.cpp - see samp_page.h.
#include "samp_page.h"

#include <stdarg.h>

#include "../common/requests.h"
#include "keys.h"
#include "machines.h"
#include "msamp/msamp.h"
#include "rec_page.h"
#include "status_page.h"
#include "ui/widgets.h"
#include "voices.h"

namespace {
constexpr uint32_t kFrame = 70000;           // as the REC page's: the levels move
constexpr int kNobody = -1;

sampler::Sampler* samp_;
autosamp::Auto* auto_;
const pools::Pools* pools_;
char path_[pools::kPath];                    // the .sfz of the row list_path() has found
int row_ = -1;
int heard = kNobody;                         // the voice an instrument is heard on
uint8_t heard_m[6];

// The part of track t that is MULTISAMPLE, by its first knob
int multi_of(int t) {
  int first, count;
  struct exb_param p;
  for (int k = 0; k < voices::kParts; ++k)
    if (exb_part(t, k, &first, &count) == 0 && count > 0 && exb_param_info(first, 0, &p) == 0 && !strncmp(p.name, "INST", sizeof p.name)) return first;
  return kNobody;
}
void end_note() {
  if (heard == kNobody) return;
  heard_m[5] = 0;
  exb_send(heard, EXB_EV_MSG, 0, 0, heard_m, sizeof heard_m, 0);
  heard = kNobody;
}
}  // namespace

namespace core {
void log(const char* fmt, ...) {
  char line[128];
  va_list ap;
  va_start(ap, fmt);
  vsniprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  exb_log(line);
}
namespace keys {
View view() { return {autosamp::Auto::first_device(0, 60) >= 0}; }
}  // namespace keys

namespace samp {
void configure(const Config& c) { samp_->configure(c); }
const Config& config() { return samp_->config(); }
bool arm(char* err, int cap) { return samp_->arm(samp_->config(), err, cap); }
void stop() { samp_->stop(); }
void cancel() { samp_->cancel(); }
void status(Status* s) { samp_->status(s); }

int track_stem(int t) {
  static const uint8_t kStem[kATracks] = {0, 1, 2, 2, 3, 4, 5, 5, 6, 6, 7, 7};
  return kStem[t < 0 ? 0 : t >= kATracks ? kATracks - 1 : t];
}
const Plan& asamp_plan() { return auto_->plan(); }
void asamp_configure(const Plan& p) { auto_->configure(p); }
void asamp_status(AStatus* s) { auto_->status(s); }
bool asamp_start(const Plan& p, char* err, int cap) { return auto_->start(p, err, cap); }
void asamp_cancel() { auto_->cancel(); }
int asamp_entries(ASrc s) { return auto_->entries(s); }
void asamp_names(const Plan& p, char* src, int scap, char* inst, int icap) { auto_->names(p, src, scap, inst, icap); }
}  // namespace samp

namespace msamp {
const char* list_path(int k) {               // (the page goes through all rows from 0 on)
  if (!k) {
    row_ = auto_->row();
    if (row_ >= 0) txt::copy(path_, sizeof path_, pools_->e[pools::kInstr][row_].path);
  }
  return k == row_ ? path_ : "";
}
void report(int vi, int note, int vel, const float* p) {
  const int code = pools::code((int)((p[0] - (float)(int)p[0]) * 8.0f + 0.5f), (int)p[0]), r = voices::row_of(code);
  end_note();
  for (int t = 0; r && heard == kNobody && t < samp::kATracks; ++t)
    if (samp::track_stem(t) == vi) heard = multi_of(t);
  if (heard == kNobody) return;
  const uint8_t m[6] = {'M', 'P', (uint8_t)r, (uint8_t)(r >> 8), (uint8_t)note, (uint8_t)vel};
  memcpy(heard_m, m, sizeof m);
  exb_select(heard);                         // (a track that has played nothing since its machine was chosen)
  exb_send(heard, EXB_EV_MSG, 0, 0, heard_m, sizeof heard_m, 0);
}
void note_off(int) { end_note(); }
}  // namespace msamp

namespace ui {
// Upstream numbers the voices as the Rytm does, BD BT SD LT CH/OH MT/HT CY/CB RS/CP; a channel is the track's output
int tap_channel_of_voice(int vi) {
  static const uint8_t kChannel[8] = {2, 5, 3, 6, 8, 7, 9, 4};
  return kChannel[vi & 7];
}
int remote_track_machine(int t) {            // its low bits: which output, for report()
  const int v = samp::track_stem(t);
  const uint8_t m = status_page::machine_of(v);
  return (m & 0x78) == kMultiMachine ? kMultiMachine | v : -1;   // (the page asks for no other)
}
}  // namespace ui
}  // namespace core

#define CORE_MSAMP 1
#define CORE_POLY 1
#include "../../upstream/core/ui/page_auto.cpp"
#include "../../upstream/core/ui/page_samp.cpp"

namespace samp_page {
const pages::Page kSample = {&core::ui::kSampPage, 11, kFrame, rec_page::opened, nullptr, rec_page::meters};
const pages::Page kAuto = {&core::ui::kAutoPage, 0, kFrame, rec_page::opened, end_note, rec_page::meters};

void begin(sampler::Sampler* s, autosamp::Auto* a, const pools::Pools* p) {
  samp_ = s, auto_ = a, pools_ = p;
  row_ = -1, heard = kNobody;
}
}  // namespace samp_page

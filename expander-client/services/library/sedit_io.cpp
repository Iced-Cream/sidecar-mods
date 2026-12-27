// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/sedit_io.cpp - see shim/samp/sedit_io.h.
#include "shim/samp/sedit_io.h"

#include <string.h>

#include "../../upstream/core/samp/dsp.h"
#include "../../upstream/core/wavetable/wav_read.h"
#include "make_table.h"
#include "pool/pcache.h"
#include "sedit_side.h"
#include "text.h"

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);

namespace core {
namespace sedit {
namespace {
constexpr char kFolder[] = "library/sedit", kNew[] = "library/sedit/new.wav", kShared[] = "/shared";
constexpr uint32_t kPiece = 65536;
constexpr int kPage = 128;                    // of a folder's names

struct {                                      // the one job of the editor, whoever of the three asked for it
  int job, code;
  bool over;
  uint32_t n;
} card_;
alignas(8) uint8_t buf[kPiece + samp::kWavHeaderMax + 1];   // a piece of a file or a page of a folder
static_assert(sizeof(struct exb_file) * kPage <= sizeof buf && wt::make::kTableHeaderMax <= samp::kWavHeaderMax, "it holds them");

// true once the job that `start` starts is over; it is started again if the runtime had no room
template <class F>
bool ran(F start) {
  if (card_.over) return card_.over = false, true;
  if (!card_.job) card_.job = start();
  if (card_.job < 0) card_.job = 0;
  return false;
}
bool begin_job() { return !card_.job && !card_.over; }
int number(const char* s, const char* end) {  // -1: something else is there
  int v = s < end ? 0 : -1;
  for (; s < end && v < 100000; ++s) v = *s >= '0' && *s <= '9' ? v * 10 + (*s - '0') : 1 << 30;
  return v < 100000 ? v : -1;
}
bool begins(const char* s, const char* with, int n) {   // without case
  const auto low = [](char c) { return c >= 'A' && c <= 'Z' ? c + 32 : (int)c; };
  for (int k = 0; k < n; ++k)
    if (low(s[k]) != low(with[k])) return false;
  return true;
}
int shared(char* to, const char* path) {      // -1: too long
  const char* folder = txt::starts(path, "/shared/") ? "" : kShared;
  if (strlen(folder) + strlen(path) >= (size_t)cardq::kPathMax) return -1;
  return sniprintf(to, cardq::kPathMax, "%s%s", folder, path);
}
}  // namespace

void card_begin() { card_ = {}; }
bool card_busy() { return card_.job > 0; }
bool card_done(const struct exb_event& e) {
  if (card_.job <= 0 || e.a != (uint32_t)card_.job) return false;
  return card_ = {0, (int)e.b, true, e.n}, true;
}
const char* err_text(int err) {
  static const char* const t[] = {"CAN'T OPEN", "NOT 16/24/32-BIT PCM WAV", "TOO LONG (MAX 87 S)", "NO RAM", "WRITE FAILED",
                                  "NAME TAKEN", "NAME TOO LONG", "BUSY"};
  return err <= kErrOpen && err >= kErrBusy ? t[-err - 1] : "";
}

// ---- the name

int Namer::begin(const char* path, char* out, int cap, const char* sfx, bool make_dir) {
  if (!begin_job()) return kErrBusy;
  const char* slash = strrchr(path, '/');
  if (!slash) return -2;
  if (shared(src_, path) < 0) return -1;
  txt::copy(sfx_, sizeof sfx_, sfx);
  folder_ = (int)(strrchr(src_, '/') - src_);
  const char *name = src_ + folder_ + 1, *dot = strrchr(name, '.');
  int n = dot ? (int)(dot - name) : (int)strlen(name), i = n;
  const int s = (int)strlen(sfx_);
  while (i > 0 && name[i - 1] >= '0' && name[i - 1] <= '9') --i;
  if (i < n && i >= s && begins(name + i - s, sfx_, s)) n = i - s;   // "kick-ed1": kick
  stem_ = n, best_ = 0, from_ = 0, make_ = make_dir, out_ = out, cap_ = cap;
  return 0;
}
int Namer::step() {
  auto* const list = reinterpret_cast<struct exb_file*>(buf);
  char folder[cardq::kPathMax];
  sniprintf(folder, sizeof folder, "%.*s", folder_, src_);
  if (!ran([&] { return exb_file_list(folder, from_, list, kPage); })) return ++waits, 1;
  if (card_.code && !(card_.code == EXB_DONE_ABSENT && make_)) return -2;
  const int n = card_.code ? 0 : (int)card_.n, s = (int)strlen(sfx_);
  for (int k = 0; k < n; ++k) {
    const char* f = list[k].name;
    const int l = (int)strlen(f);
    if (list[k].dir || l < stem_ + s + 5 || !begins(f, src_ + folder_ + 1, stem_) || !begins(f + stem_, sfx_, s) || !txt::ends_nocase(f, ".wav")) continue;
    const int v = number(f + stem_ + s, f + l - 4);
    if (v > best_) best_ = v;
  }
  if (n == kPage) return from_ = list[n - 1].at + 1, 1;
  const int l = sniprintf(out_, (size_t)cap_, "%.*s%s%d.wav", folder_ + 1 + stem_, src_, sfx_, best_ + 1);
  return l >= cap_ - 1 ? -1 : 0;              // (cut)
}

// ---- a file into memory

namespace {
enum : uint8_t { kHead, kRoom, kRead, kDecode, kEnd };
}
int Loader::begin(const char* path, bool allow_float) {
  if (!begin_job()) return kErrBusy;
  if (shared(path_, path) < 0) return kErrName;
  x = nullptr, frames = rate = frame_ = 0, ch = bits = 0, blk = -1, float_ = allow_float, st_ = kHead;
  return 0;
}
int Loader::over(int err) {
  if (err && blk >= 0) pcache::release(blk), blk = -1, x = nullptr;
  return st_ = kEnd, err;
}
int Loader::step() {
  switch (st_) {
    case kHead: {
      if (!ran([&] { return exb_file_read(path_, 0, buf, kPiece); })) return ++waits, 1;
      if (card_.code || !card_.n) return over(kErrOpen);
      const uint64_t size = card_.n < kPiece ? card_.n : size_of(path_);
      wavread::Info in;
      if (!wavread::parse(buf, card_.n, &in, size && size < ~0u ? (uint32_t)size : ~0u) || in.be ||
          !((in.format == 1 && (in.bits == 16 || in.bits == 24 || in.bits == 32)) || (float_ && in.format == 3 && in.bits == 32)) ||
          in.ch < 1 || in.ch > 2 || !in.frames)
        return over(kErrFormat);
      if (in.frames > pcache::kMaxFrames) return over(kErrLong);
      frames = in.frames, rate = in.rate, ch = (uint8_t)in.ch, bits = (uint8_t)in.bits;
      format_ = in.format, frame_bytes_ = wavread::frame_bytes(in), data_ = in.data_off;
      st_ = kRoom;
      return 1;
    }
    case kRoom: {
      bool none = false;
      if (!memory_ready(&none)) return none ? over(kErrRam) : (++waits, 1);
      void* p = nullptr;
      blk = pcache::alloc_private((uint64_t)frames * ch * 4, &p);
      if (blk < 0) return over(kErrRam);
      x = (float*)p, st_ = kRead;
      return 1;
    }
    case kRead: {                             // whole frames
      const uint32_t left = frames - frame_, most = kPiece / frame_bytes_;
      piece_ = left < most ? left : most, used_ = 0;
      if (!ran([&] { return exb_file_read(path_, (uint64_t)data_ + (uint64_t)frame_ * frame_bytes_, buf, (int)(piece_ * frame_bytes_)); })) return ++waits, 1;
      if (card_.code || card_.n != piece_ * frame_bytes_) return over(kErrOpen);
      st_ = kDecode;
      return 1;
    }
    case kDecode: {
      const uint32_t n = piece_ - used_ < kBite ? piece_ - used_ : kBite;
      wavread::Info in = {};
      in.format = format_, in.ch = ch, in.bits = bits;
      const uint8_t* s = buf + (size_t)used_ * frame_bytes_;
      float* o = x + (size_t)frame_ * ch;
      for (uint32_t i = 0; i < n * ch; ++i, s += bits / 8) o[i] = wavread::sample(in, s);
      used_ += n, frame_ += n;
      if (frame_ == frames) return over(0);
      if (used_ == piece_) st_ = kRead;
      return 1;
    }
    default:
      return kErrOpen;
  }
}

// ---- memory into a file

namespace {
enum : uint8_t { kClear, kEncode, kAppend, kMove };
}
int Saver::begin(const char* target, const float* samples, int c, int b, uint32_t r, uint32_t n, bool table) {
  if (!begin_job()) return kErrBusy;
  if ((c != 1 && c != 2) || (b != 16 && b != 24 && b != 32) || (table && (c != 1 || b != 32))) return kErrFormat;
  if (shared(target_, target) < 0) return kErrName;
  x_ = samples, ch_ = c, bits_ = b, rate_ = r, frames_ = n, table_ = table;
  pos_ = 0, st_ = kClear;
  return 0;
}
int Saver::step() {
  switch (st_) {
    case kClear:                              // what an earlier copy that came to nothing left
      if (!ran([] { return exb_job(EXB_JOB_DELETE, kFolder, nullptr); })) return ++waits, 1;
      if (card_.code && card_.code != EXB_DONE_ABSENT) return kErrWrite;
      filled_ = (uint32_t)(table_ ? wt::make::table_wav_header(buf, rate_, frames_) : samp::wav_header(buf, ch_, bits_, rate_, frames_));
      st_ = kEncode;
      return 1;
    case kEncode: {
      const uint32_t frame = (uint32_t)(ch_ * bits_ / 8), room = ((uint32_t)sizeof buf - 1 - filled_) / frame, left = frames_ - pos_;
      uint32_t n = left < kBite ? left : kBite;
      if (n > room) n = room;
      uint8_t* o = buf + filled_;
      const float* s = x_ + (size_t)pos_ * ch_;
      for (uint32_t i = 0; i < n * ch_; ++i, o += bits_ / 8) {
        if (table_) memcpy(o, &s[i], 4);
        else if (bits_ == 16) samp::put16(o, s[i]);
        else if (bits_ == 24) samp::put24(o, s[i]);
        else samp::put32(o, s[i]);
      }
      pos_ += n, filled_ += n * frame;
      if (pos_ == frames_ && samp::wav_data_bytes(ch_, bits_, frames_) & 1) buf[filled_++] = 0;   // RIFF's pad byte
      if (pos_ == frames_ || room < kBite) st_ = kAppend;
      return 1;
    }
    case kAppend:
      if (!ran([&] { return exb_file_append(kNew, buf, (int)filled_); })) return ++waits, 1;
      if (card_.code) return kErrWrite;
      filled_ = 0, st_ = pos_ == frames_ ? kMove : kEncode;
      return 1;
    default:
      if (!ran([&] { return exb_job(EXB_JOB_MOVE, kNew, target_); })) return ++waits, 1;
      if (card_.code) return card_.code == EXB_DONE_EXISTS ? kErrExists : kErrWrite;
      return file_came(target_), 0;
  }
}
}  // namespace sedit
}  // namespace core

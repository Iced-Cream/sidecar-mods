// SPDX-License-Identifier: GPL-3.0-or-later
// services/recorder/recorder_svc.cpp - RECORDER: the audio half of the multitrack recorder and of the playback of its takes
// (port plan WP5.2). Replaces sidecar-firmware ace19d7 pi/engine/recorder.cpp's producer and pi/engine/rec_play.cpp's mix.
// LIBRARY (../library/recorder.h) opens the files as the runtime's streams, names them and tells this one what to do; the
// bytes are in ../common/rec_msg.h. One instance, request req::kRecorder.
//
//   IN 0..11     the box's channels as they come in: MAIN L, MAIN R, BD, SD, RS/CP, BT, LT, MT/HT, CH/OH, CY/CB, IN L, IN R
//   VOICE 1..8   L and R: what a Sidecar voice sends to its TRACK OUT. By the Rytm's voice they are BD, BT, SD, LT, CH/OH,
//                MT/HT, CY/CB, RS/CP, upstream's order, which the take's files are numbered by
//   FX1, FX2     the send FX returns; PRE, POST the pairs of the voices whose OUT is PRE or POST
//   OUT L/R      the take that plays, for the box's MAIN, beside everything else. A mono file is on both
//
// A take starts with the block that PLAY arrives in and all its files start on one frame: what comes before LIBRARY has the
// streams open is held here (85 ms), and the streams take it over from there. The runtime's rings do the rest: a card that
// falls behind leaves silence in the file, and the files keep their time.
//
// The sampler's take (../library/sampler.h; sidecar-firmware ace19d7 core/samp/sampler.cpp's producer) runs beside all that:
// one source into one stream, by way of a ring that keeps what came before its start. The file has its frames from the first
// kept one on; LIBRARY trims it and writes the sample.
//
// A file that LIBRARY's browser plays (../library/file_preview.h) is in LIBRARY's own pool, whole up to ten seconds, and goes
// out beside all this: sidecar-firmware ace19d7 core/samp/preview.cpp's mix, 5 ms in and out. Nothing while none plays.
//
// The card's speed test (../library/sdtest.h) has this one do its reads, because only a render instance may ask for them.
//
// A stream has no way to start in the middle, so playback from a frame on (after a pause or another channel) lets the
// stream pass over what is before it, as fast as the card reads.
#include <new>
#include <string.h>

#include "../../upstream/core/rec/rec_names.h"
#include "../../upstream/core/samp/dsp.h"
#include "../../upstream/core/samp/sampler.h"
#include "exb_desc.h"
#include "rec_msg.h"
#include "requests.h"

namespace {

using namespace recmsg;
static_assert(kSources == rec::kSources && kAutoPort == kSidePort + rec::kSideFrame && kPorts == kAutoPort + 1, "upstream's sources");

constexpr uint32_t kHold = 4096;          // frames held until the streams are there
constexpr uint32_t kSay = 4800, kAsk = 480;   // frames between two words of it; while it waits for the streams
constexpr uint32_t kMeters = 96000, kMeter = 3168;   // how long 'R' 'M' lasts; between two messages (66 ms)
constexpr uint32_t kWave = 1584;          // between two messages of the scope's at most, with a column to say (33 ms)
constexpr int kWaveKeep = 64;             // its columns that wait at most
constexpr uint32_t kFade = 480;           // rec_play.h: 10 ms
constexpr uint32_t kPreviewFade = 240;    // 5 ms
constexpr uint32_t kAhead = 2048, kKeep = 960;   // frames of the playback read ahead: enough to fade out on
constexpr uint32_t kCueFrames = 4800;     // the stream's ring fills this long before the sound starts
constexpr int kCatchUp = 4;               // blocks written at most in one, while what was held goes out
constexpr uint32_t kRing = 65536;         // the sampler's: more than the second it keeps at most
constexpr int kRingUp = 2;                // as kCatchUp: gently, a second of it is as much as the stream's own ring takes
constexpr uint32_t kBar = 16;             // steps

struct Lane { uint8_t source, width, port[2]; };   // a file, its channels and their inputs

struct Wave {                             // one source's columns, 'R' 'X'
  uint32_t runs, since;                   // frames it still runs; since the last message
  uint8_t tag, left, right;
  uint32_t each, frames;                  // frames in a column; gathered of the one under way
  float lo, hi;
  int n;                                  // columns that wait to go out
  int16_t col[kWaveKeep][2];
};
struct Inst {
  // the take
  uint8_t seq, phase, fault, stereo;
  bool armed, go, was_playing, streams;
  uint32_t starts;                        // CLOCK's, as last seen
  uint32_t mask;
  int lanes;
  Lane lane[kSources];
  uint16_t stream[kSources];
  uint32_t frames, drops, silence;
  uint32_t head, held;                    // the held frames: held of them up to head
  float peak[kSources];
  // the playback
  uint8_t pseq, play, pfault, pwidth;
  bool pausing, stopping, passed, ready, eof;
  uint16_t pstream;
  uint32_t at, len, read, pos;            // from this frame; the file's length; frames read of it; frames heard
  uint32_t cue, ramp;
  uint32_t ahead_at, ahead;               // the frames read ahead
  float gain;
  // the browser's file
  bool bplay, bstop;
  int bslot;
  uint32_t bmost, bpos, bramp;            // frames at most; the frame it is at
  float bfrac, bgain, bnow;               // and between it and the next; bnow: the gain it is at on its way to bgain
  // the REC page's meters
  uint32_t meters, metered;               // frames they still run; since the last message
  float box_peak[kBoxPorts];
  Wave wave[2];                           // the touchscreen's scope, and the box's SCOPE page
  // the sampler
  Arm arm;
  uint8_t sphase;
  bool send, ssay, srun, clocked;         // send: it is to end now; srun: the box plays, as the sampler last saw
  uint32_t sstarts, bar;                  // CLOCK's starts and bar, as last seen
  uint64_t old_mark;                      // the mark that was there at that start: of the run before it
  uint32_t shead, sheld;                  // the ring: sheld frames up to shead that are not written
  uint32_t sframes, sbefore, swant, slost, ssince;
  uint64_t sstart;                        // the frame of the take's first
  uint32_t bars_left;
  float slevel, speak;
  // the card's speed test: one read
  bool dask, dsay;
  int dfetch;                             // -1 none
  ReadAsk dread;
  ReadDone ddone;
  uint64_t dat;
  // what it says
  uint32_t since;
  bool say, say_peaks, worst;
  float fifo[2][kAhead];
  float hold[kPorts][kHold];
  float ring[2][kRing];
  int16_t dbuf[kReadFrames * 2];
  uint8_t sink[6 * 64];                   // stress(): what a stream would have been given
};

void lanes_of(Inst& x) {
  x.lanes = 0;
  for (int i = 0; i < kSources; ++i) {
    if (!(x.mask >> i & 1)) continue;
    const rec::Source& s = rec::source(i);
    Lane& l = x.lane[x.lanes++];
    const int base = s.side ? kSidePort + s.ch : s.ch;
    l.source = (uint8_t)i, l.width = s.width, l.port[0] = (uint8_t)base, l.port[1] = (uint8_t)(base + 1);
    if (i >= rec::kVoice && i < rec::kVoice + rec::kVoices && x.stereo >> (i - rec::kVoice) & 1)
      l.width = 2, l.port[1] = (uint8_t)(kSidePort + rec::kSideR + i - rec::kVoice);
  }
}

void idle(Inst& x) { x.phase = kIdle, x.armed = x.go = x.streams = false, x.held = 0, x.say = true; }

void stop_playing(Inst& x, bool pause) {
  if (x.play == kPlays || x.play == kFades) {
    x.pausing = pause && (x.play == kPlays || x.pausing);
    x.play = kFades, x.say = true;
  } else if (x.play == kCue || (x.play == kPaused && !pause)) {
    x.play = pause ? kPaused : kOver, x.say = true;
  }
}

void begin(Inst& x) {                     // the take's first block is this one
  x.phase = kTakes, x.streams = false, x.fault = 0;
  x.frames = x.drops = x.silence = 0, x.head = x.held = 0, x.since = 0;
  x.say = true;
  stop_playing(x, false);                 // (never both, as upstream)
}

void sample_arm(Inst& x, const uint8_t* d, uint32_t n) {
  if (d[3] == kSampleArm && n >= sizeof(Arm)) {
    if (x.sphase != kIdle && d[2] == x.arm.seq) return void(x.ssay = true);   // (said twice)
    memcpy(&x.arm, d, sizeof x.arm);
    Arm& a = x.arm;
    if (a.left >= kPorts || (a.right >= kPorts && a.right != kNoPort)) return void(x.sphase = kIdle);
    if (a.before > kRing - 2 * kHold) a.before = kRing - 2 * kHold;
    x.sphase = kWaits, x.send = x.clocked = false, x.ssay = true;
    x.sheld = x.sframes = x.sbefore = x.slost = x.ssince = 0;
    x.slevel = x.speak = 0.0f;
  } else if (d[2] == x.arm.seq && x.sphase != kIdle) {
    if (d[3] == kSampleEnd) x.send = true;
    else if (d[3] == kSampleDrop) x.sphase = kIdle;
  }
}

uint32_t u32(const uint8_t* p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

void message(Inst& x, const uint8_t* d, uint32_t n) {
  if (n < 2 || d[0] != 'R') return;
  if (d[1] == 'C' && n >= 10) {
    const uint8_t seq = d[2], want = d[3];
    if (want == kDrop) return idle(x);
    if (want == kEnd) {
      x.armed = x.go = false;
      if (x.phase == kWaits || x.phase == kEnded) idle(x);
      return;
    }
    if (x.phase == kTakes || x.phase == kEnding) {
      if (seq == x.seq) return;           // (said twice)
      idle(x);
    }
    x.say = true;
    if (x.phase == kWaits && seq == x.seq) {
      x.armed = want != kNow, x.go = x.go || want == kNow;
      return;
    }
    x.seq = seq, x.stereo = d[4], x.mask = u32(d + 6) & ((1u << kSources) - 1);
    lanes_of(x);
    memset(x.peak, 0, sizeof x.peak);
    x.phase = kWaits, x.fault = 0, x.armed = want != kNow;
    x.go = want == kNow || (want == kArmAgain && x.go);
  } else if (d[1] == 'H' && n >= 4 && n >= 4u + 2u * d[3]) {
    if (d[2] != x.seq || d[3] != x.lanes || x.streams || (x.phase != kTakes && x.phase != kEnding)) return;
    for (int i = 0; i < x.lanes; ++i) x.stream[i] = (uint16_t)(d[4 + 2 * i] | d[5 + 2 * i] << 8);
    x.streams = x.say = true;
  } else if (d[1] == 'P' && n >= 16) {
    x.pseq = d[2], x.pwidth = d[3], x.pstream = (uint16_t)(d[4] | d[5] << 8);
    x.gain = (float)d[6] / 127.0f, x.gain *= x.gain;
    x.at = u32(d + 8), x.len = u32(d + 12);
    x.play = kCue, x.pfault = 0, x.passed = x.ready = x.eof = x.pausing = false;
    x.read = x.pos = x.at, x.cue = 0, x.ramp = 0, x.ahead = x.ahead_at = 0;
    x.say = true;
  } else if (d[1] == 'Q' && n >= 4) {
    if (d[2] != x.pseq) return;
    if (d[3] == kGoOn && x.play == kPaused) x.play = x.ready ? kPlays : kCue, x.ramp = 0, x.say = true;
    else if (d[3] != kGoOn) stop_playing(x, d[3] == kPause);
  } else if (d[1] == 'L' && n >= 3) {
    x.gain = (float)d[2] / 127.0f, x.gain *= x.gain;
  } else if (d[1] == 'M') {
    if (!x.meters) x.metered = 0, memset(x.box_peak, 0, sizeof x.box_peak);
    x.meters = kMeters;
  } else if (d[1] == 'X' && n >= 6) {
    if (d[3] >= kPorts || d[4] >= kPorts || d[5] >= kWaveShifts) return;
    Wave& w = x.wave[d[2] >> 7];
    if (!w.runs || d[2] != w.tag) w.n = 0, w.frames = w.since = 0;
    w.runs = kMeters, w.tag = d[2], w.left = d[3], w.right = d[4], w.each = (uint32_t)kWaveFrames << d[5];
  } else if (d[1] == 'B' && n >= sizeof(Preview)) {
    Preview p;
    memcpy(&p, d, sizeof p);
    x.bgain = p.gain;
    if (p.what == kPreviewStop) x.bstop = true;
    if (p.what != kPreviewPlay) return;
    x.bplay = true, x.bstop = false, x.bslot = p.slot, x.bmost = p.frames, x.bpos = x.bramp = 0, x.bfrac = 0.0f, x.bnow = p.gain;
  } else if (d[1] == 'D' && n >= sizeof(ReadAsk)) {
    memcpy(&x.dread, d, sizeof x.dread);
    x.dask = x.dread.frames <= kReadFrames, x.dat = exb_now();
  } else if (d[1] == 'T' && n >= 4) {
    sample_arm(x, d, n);
  } else if (d[1] == '?') {
    x.say = true;
  }
}

// PLAY and STOP, as upstream's transport_gate with the realtime bytes: `go` follows them while a take is armed, and between
// two takes of an armed recorder
void transport(Inst& x) {
  struct exb_clock c;
  exb_clock(&c);
  const bool playing = c.state == EXB_PLAY;
  if (playing != x.was_playing || (playing && c.starts != x.starts)) {
    if (x.armed) x.go = playing;
    x.was_playing = playing;
  }
  x.starts = c.starts;
}

// ---- recording

// `n` frames of each file, from what p points at
template <class Plane>
void write(Inst& x, Plane plane, uint32_t n) {
  bool all = true;
  for (int i = 0; i < x.lanes; ++i) {
    const Lane& l = x.lane[i];
    const float* p[2] = {plane(l.port[0]), plane(l.port[1])};
    if (x.worst) {                        // stress(): the runtime's work of a stream, with none open
      for (uint32_t k = 0; k < n; ++k)
        for (int c = 0; c < l.width; ++c) {
          float v = p[c][k];
          v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;
          const uint32_t q = (uint32_t)(int32_t)(v * 8388607.0f + (v >= 0.0f ? 0.5f : -0.5f));
          uint8_t* to = x.sink + (k % 64) * 6 + c * 3;
          to[0] = (uint8_t)q, to[1] = (uint8_t)(q >> 8), to[2] = (uint8_t)(q >> 16);
        }
      continue;
    }
    if (exb_stream_write(x.stream[i], p, (int)n) < (int)n) all = false;
  }
  if (!all) ++x.drops, x.silence += n;
}

float peak_of(const float* p, uint32_t n, float m) {
  for (uint32_t k = 0; k < n; ++k) {
    const float a = p[k] < 0.0f ? -p[k] : p[k];
    m = a > m ? a : m;
  }
  return m;
}
void peaks(Inst& x, const exb_block* b) {
  for (int i = 0; i < x.lanes; ++i) {
    const Lane& l = x.lane[i];
    for (int c = 0; c < l.width; ++c) x.peak[l.source] = peak_of(b->in[l.port[c]], b->frames, x.peak[l.source]);
  }
}

void hold(Inst& x, const exb_block* b) {
  const uint32_t n = b->frames;
  for (int i = 0; i < x.lanes; ++i)
    for (int c = 0; c < x.lane[i].width; ++c) {
      const int port = x.lane[i].port[c];
      for (uint32_t k = 0; k < n; ++k) x.hold[port][(x.head + k) % kHold] = b->in[port][k];
    }
  x.head = (x.head + n) % kHold, x.held += n;
}

void record(Inst& x, const exb_block* b) {
  const uint32_t n = b->frames;
  if (x.phase == kTakes) {
    x.frames += n;
    if (x.streams && !x.held && !x.worst) {
      write(x, [&](int port) { return b->in[port]; }, n);
    } else if (x.held + n <= kHold) {
      hold(x, b);
    } else {                              // LIBRARY never answered
      x.fault = kLate, x.frames = 0, x.held = 0, x.phase = kEnded, x.say = true, x.armed = x.go = false;
      return;
    }
  }
  if (!x.streams) return;
  for (uint32_t left = kCatchUp * n; x.held && left;) {
    const uint32_t from = (x.head + kHold - x.held) % kHold;
    uint32_t k = x.held < left ? x.held : left;
    if (k > kHold - from) k = kHold - from;
    write(x, [&](int port) { return x.hold[port] + from; }, k);
    x.held -= k, left -= k;
  }
  if (x.phase == kEnding && !x.held) x.phase = kEnded, x.say = true;
}

// ---- the sampler

// What the transport does in this block: the frame it happens at, b->frames when it does not
struct Moves { uint32_t play, stop, bar; };
Moves moves(Inst& x, const exb_block* b) {
  const uint32_t n = b->frames;
  Moves m = {n, n, n};
  if (x.worst) return m;
  struct exb_clock c;
  exb_clock(&c);
  const bool on = c.state == EXB_PLAY;
  if (on && c.starts != x.sstarts) m.play = m.bar = 0, x.bar = 0, x.old_mark = c.step_frame;   // PLAY starts bar 1
  if (!on && x.srun) m.stop = 0;
  x.srun = on, x.sstarts = c.starts;
  if (!on || m.play < n || c.step_frame == x.old_mark || c.step_frame >= b->frame + n) return m;   // (still to come: in its block)
  const uint32_t bar = c.step / kBar;
  if (bar != x.bar) x.bar = bar, m.bar = c.step_frame > b->frame ? (uint32_t)(c.step_frame - b->frame) : 0;
  return m;
}

uint32_t bars_frames(const Arm& a) {
  struct exb_clock c;
  exb_clock(&c);
  const uint32_t tempo = c.tempo >= 300 && c.tempo <= 3000 ? c.tempo : a.tempo;
  return (uint32_t)((float)a.bars * 4.0f * 600.0f / (float)tempo * (float)core::samp::kRate + 0.5f);
}
void sample_begins(Inst& x) {             // the frame that is in the ring now is the take's first
  const Arm& a = x.arm;
  uint32_t len = a.bars ? bars_frames(a) : a.most;
  x.clocked = a.bars && x.srun;
  if (x.clocked) len += len / 4 + core::samp::kRate / 10;   // the clock ends it (upstream's room for a tempo not measured yet)
  if (len > a.most) len = a.most;
  x.sbefore = x.sheld - 1, x.sframes = x.sheld, x.swant = x.sbefore + len, x.bars_left = a.bars;
  x.sphase = kTakes, x.ssay = true;
}

void sample(Inst& x, const exb_block* b, const Moves& m) {
  using namespace core::samp;
  const Arm& a = x.arm;
  const uint32_t n = b->frames;
  const bool two = a.right != kNoPort;
  const float *l = b->in[a.left], *r = b->in[two ? a.right : a.left];
  const float *f1 = b->in[kSidePort + 8], *f2 = b->in[kSidePort + 9], *f3 = b->in[kSidePort + 10], *f4 = b->in[kSidePort + 11];
  const float g = a.flags & kFromVoice ? 1.0f / kVoiceGain : 1.0f;
  const auto clip = [](float v) { return v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v; };
  for (uint32_t i = 0; i < n && (x.sphase == kWaits || x.sphase == kTakes); ++i) {
    float u = l[i] * g, v = r[i] * g;
    if (a.flags & kWithFx) u += (f1[i] + f3[i]) * g, v += (f2[i] + f4[i]) * g;
    u = clip(u), v = clip(v);
    if (x.sphase == kTakes && x.clocked && i == m.bar && !--x.bars_left) {   // the bar line is the next bar's
      x.sphase = kEnding, x.ssay = true;
      return;
    }
    const float au = u < 0.0f ? -u : u, av = v < 0.0f ? -v : v, top = two && av > au ? av : au;
    if (top > x.slevel) x.slevel = top;
    x.ring[0][x.shead] = u, x.ring[1][x.shead] = v;
    x.shead = (x.shead + 1) % kRing, ++x.sheld;
    if (x.sphase == kWaits) {
      const bool go = a.start == kManual || (a.start == kThreshold && top > a.threshold) || (a.start == kOnPlay && i == m.play) ||
                      (a.start == kOnBar && i == m.bar);
      if (go) x.speak = top, sample_begins(x), x.sstart = b->frame + i - x.sbefore;
      else if (x.sheld > a.before) x.sheld = a.before;
      if (!go || x.sframes < x.swant) continue;
    } else {
      ++x.sframes;
      if (top > x.speak) x.speak = top;
      if (x.sframes < x.swant && !x.send && !(a.start == kOnPlay && !a.bars && i == m.stop)) continue;
    }
    x.sphase = kEnding, x.ssay = true;
  }
}

void sample_out(Inst& x, uint32_t n) {    // the ring's frames to the stream
  const uint32_t w = x.arm.right != kNoPort ? 2 : 1;
  for (uint32_t left = kRingUp * n; x.sheld && left;) {
    const uint32_t from = (x.shead + kRing - x.sheld) % kRing;
    uint32_t k = x.sheld < left ? x.sheld : left;
    if (k > kRing - from) k = kRing - from;
    const float* p[2] = {x.ring[0] + from, x.ring[1] + from};
    if (x.worst) {
      for (uint32_t i = 0; i < k; ++i)
        for (uint32_t c = 0; c < w; ++c) memcpy(x.sink + (i % 32) * 8 + c * 4, p[c] + i, 4);
    } else if (exb_stream_write(x.arm.stream, p, (int)k) < (int)k) {
      x.slost += k;
    }
    x.sheld -= k, left -= k;
  }
  if (x.worst) x.sheld = kRing / 2;
  if (x.sphase == kEnding && !x.sheld) x.sphase = kEnded, x.ssay = true;
}

void sample_say(Inst& x, uint32_t n) {
  if (x.worst) return;
  if (x.sphase != kIdle && x.sphase != kEnded && (x.ssince += n) >= kSay) x.ssay = true;
  if (!x.ssay) return;
  const Sampled s = {'R', 'U', x.arm.seq, x.sphase, x.sframes, x.sbefore, x.slost, x.slevel, x.speak, x.sstart};
  if (exb_send(EXB_CONTROL_OF(req::kLibrary), EXB_EV_MSG, 0, 0, &s, sizeof s, 0)) return;   // (no room: with the next block)
  x.ssay = false, x.ssince = 0, x.slevel = 0.0f;
}

// ---- playback

void read_ahead(Inst& x, uint32_t want) {
  while (!x.eof && x.ahead < want) {
    const uint32_t to = (x.ahead_at + x.ahead) % kAhead;
    uint32_t n = want - x.ahead;
    if (n > kAhead - to) n = kAhead - to;
    if (x.read + n > x.len) n = x.len - x.read;
    if (!n) return (void)(x.eof = true);
    float* p[2] = {x.fifo[0] + to, x.fifo[1] + to};
    const int got = x.worst ? (int)n : exb_stream_read(x.pstream, p, (int)n);
    if (got > 0) x.read += (uint32_t)got, x.ahead += (uint32_t)got;
    if (got < (int)n) {                   // the card fell behind, or the stream is gone: what is here fades out
      x.eof = true, x.pfault = kUnder;
      return;
    }
  }
}

void cue(Inst& x, uint32_t n) {
  float* none[2] = {nullptr, nullptr};
  if (x.at && !x.ready) {
    if (!x.passed) exb_stream_read(x.pstream, none, (int)x.at), x.passed = true;
    ++x.read;                             // a frame a block until the stream is there
    if (x.read >= x.len) return (void)(x.play = kOver, x.pos = x.len, x.say = true);
    x.pos = x.read;
    if (exb_stream_read(x.pstream, none, 1) < 1) return;
  }
  x.ready = true;
  if ((x.cue += n) >= kCueFrames) x.play = kPlays, x.say = true;
}

void mix(Inst& x, const exb_block* b) {
  read_ahead(x, kKeep + b->frames);
  if (x.pfault && x.play == kPlays) x.play = kFades, x.pausing = false, x.say = true;
  float *l = b->out[0], *r = b->out[1];
  for (uint32_t i = 0; i < b->frames; ++i) {
    if (!x.ahead) return (void)(x.play = kOver, x.say = true);
    if (x.play == kPlays) x.ramp += x.ramp < kFade;
    else x.ramp -= x.ramp > 0;
    const float g = x.gain * (float)x.ramp * (1.0f / kFade), a = x.fifo[0][x.ahead_at];
    l[i] = a * g, r[i] = (x.pwidth == 2 ? x.fifo[1][x.ahead_at] : a) * g;
    x.ahead_at = (x.ahead_at + 1) % kAhead, --x.ahead, ++x.pos;
    if (x.play == kFades && !x.ramp) return (void)(x.play = x.pausing ? kPaused : kOver, x.pausing = false, x.say = true);
  }
  if (x.worst) x.read = 0;
}

void preview(Inst& x, const exb_block* b) {
  struct exb_pool_info i = {};
  const int16_t* const p = x.worst ? nullptr : exb_pool_head(x.bslot, &i);
  if (!p && !x.worst) return (void)(x.bplay = false);
  static constexpr int16_t kNone[8] = {};
  const int16_t* const from = p ? p : kNone;
  const uint32_t ch = p ? i.channels : 2, have = p ? i.head_frames : 2, most = have < x.bmost ? have : x.bmost;
  const float inc = p ? i.rate / (float)core::samp::kRate : 0.9f, step = (x.bgain - x.bnow) / (float)b->frames;
  for (uint32_t k = 0; k < b->frames; ++k) {
    if (x.bpos >= most || (x.bstop && !x.bramp)) {
      if (!x.worst) return (void)(x.bplay = false);
      x.bpos = 0;
    }
    if (x.bstop) --x.bramp;
    else x.bramp += x.bramp < kPreviewFade;
    x.bnow += step;
    const int16_t *a = from + x.bpos * ch, *z = x.bpos + 1 < most ? a + ch : a;
    const float g = x.bnow * (float)x.bramp * (1.0f / kPreviewFade / 32768.0f);
    b->out[0][k] += ((float)a[0] + (float)(z[0] - a[0]) * x.bfrac) * g;
    b->out[1][k] += ((float)a[ch - 1] + (float)(z[ch - 1] - a[ch - 1]) * x.bfrac) * g;
    x.bfrac += inc;
    const uint32_t whole = (uint32_t)x.bfrac;
    x.bpos += whole, x.bfrac -= (float)whole;
  }
  x.bnow = x.bgain;
}

// A read as a voice asks for it (../msamp/msamp_svc.cpp), and how long it took, to a block
void card_read(Inst& x) {
  if (x.dfetch >= 0) {
    const int got = exb_pool_fetched(x.dfetch);
    if (!got) return;
    x.dfetch = -1, x.dsay = true, x.ddone.ok = (uint32_t)got == x.ddone.us, x.ddone.us = (uint32_t)(exb_now() - x.dat);
  } else if (x.dask) {
    x.dask = false, x.ddone = {'R', 'D', x.dread.seq, 0, x.dread.frames};   // (us: the frames asked, until it is over)
    x.dfetch = exb_pool_fetch(x.dread.slot, x.dread.pos, x.dread.frames, x.dbuf, 0);
    if (x.dfetch < 0) x.dsay = true;
  }
  if (x.dsay) x.dsay = exb_send(EXB_CONTROL_OF(req::kLibrary), EXB_EV_MSG, 0, 0, &x.ddone, sizeof x.ddone, 0) != 0;
}

// ---- what it says

bool working(const Inst& x) { return (x.phase != kIdle && x.phase != kEnded) || (x.play >= kCue && x.play <= kFades); }

void say(Inst& x, uint32_t n) {
  if (x.worst) return;
  x.since += n;
  if (working(x) && x.since >= ((x.phase == kTakes || x.phase == kEnding) && !x.streams ? kAsk : kSay)) x.say = true;
  if (!x.say) return;
  const int to = EXB_CONTROL_OF(req::kLibrary);
  State s = {'R', 'S', x.seq, x.phase, x.pseq, x.play, (uint8_t)(x.fault | x.pfault), x.streams, x.frames, x.drops, x.silence, x.pos, 0};
  if (exb_send(to, EXB_EV_MSG, 0, 0, &s, sizeof s, 0)) return;   // (no room: with the next block)
  x.say = false, x.since = 0;
  if (x.phase != kWaits && x.phase != kTakes) return;
  for (int first = 0; first < kSources; first += kPeaks) {
    const int k = kSources - first < kPeaks ? kSources - first : kPeaks;
    uint8_t m[4 + 2 * kPeaks] = {'R', 'K', (uint8_t)first, (uint8_t)k};
    for (int i = 0; i < k; ++i) {
      const float p = x.peak[first + i];
      const uint32_t v = p >= 1.0f ? 1000 : (uint32_t)(p * 1000.0f);
      m[4 + 2 * i] = (uint8_t)v, m[5 + 2 * i] = (uint8_t)(v >> 8);
    }
    if (!exb_send(to, EXB_EV_MSG, 0, 0, m, 4 + 2 * k, 0)) memset(x.peak + first, 0, (size_t)k * sizeof x.peak[0]);
  }
}

void meters(Inst& x, const exb_block* b) {
  for (int c = 0; c < kBoxPorts; ++c) x.box_peak[c] = peak_of(b->in[c], b->frames, x.box_peak[c]);
  if (x.worst) return;
  x.meters -= b->frames < x.meters ? b->frames : x.meters;
  if ((x.metered += b->frames) < kMeter) return;
  uint8_t m[2 + 2 * kBoxPorts] = {'R', 'I'};
  for (int c = 0; c < kBoxPorts; ++c) {
    const uint32_t v = x.box_peak[c] >= 1.0f ? 32767 : (uint32_t)(x.box_peak[c] * 32767.0f);
    m[2 + 2 * c] = (uint8_t)v, m[3 + 2 * c] = (uint8_t)(v >> 8);
  }
  if (!exb_send(EXB_CONTROL_OF(req::kLibrary), EXB_EV_MSG, 0, 0, m, sizeof m, 0)) x.metered = 0, memset(x.box_peak, 0, sizeof x.box_peak);
}

void wave(Wave& w, const exb_block* b, bool worst) {  // upstream's tap_in: the columns go on whatever becomes of the messages
  const float *l = b->in[w.left], *r = b->in[w.right];
  const auto whole = [](float v) { return (int16_t)(v >= 32767.0f / 32768 ? 32767 : v <= -1.0f ? -32768 : (int)(v * 32768.0f)); };
  for (uint32_t i = 0; i < b->frames; ++i) {
    const float v = 0.5f * (l[i] + r[i]);
    if (!w.frames) w.lo = w.hi = v;
    w.lo = v < w.lo ? v : w.lo, w.hi = v > w.hi ? v : w.hi;
    if (++w.frames < w.each) continue;
    w.frames = 0;
    if (w.n < kWaveKeep) w.col[w.n][0] = whole(w.lo), w.col[w.n][1] = whole(w.hi), ++w.n;
  }
  if (worst) return void(w.n = 0);
  w.runs -= b->frames < w.runs ? b->frames : w.runs, w.since += b->frames;
  int gone = 0;
  while (w.n - gone >= kWaveCols || (w.n > gone && w.since >= kWave)) {
    const int k = w.n - gone < kWaveCols ? w.n - gone : kWaveCols;
    uint8_t m[4 + 4 * kWaveCols] = {'R', 'W', w.tag, (uint8_t)k};
    memcpy(m + 4, w.col + gone, (size_t)k * sizeof w.col[0]);
    if (exb_send(EXB_CONTROL_OF(req::kLibrary), EXB_EV_MSG, 0, 0, m, 4 + 4 * k, 0)) break;
    gone += k, w.since = 0;
  }
  if (gone) memmove(w.col, w.col + gone, (size_t)(w.n - gone) * sizeof w.col[0]), w.n -= gone;
}

// ---- the service

void* make(const exb_make*) {
  Inst* x = (Inst*)exb_alloc(sizeof(Inst));
  if (!x) return nullptr;
  new (x) Inst();
  x->dfetch = -1;
  x->say = true;                          // (LIBRARY hears that there is one)
  return x;
}

int process(void* inst, const exb_block* b) {
  Inst& x = *(Inst*)inst;
  for (uint32_t i = 0; i < b->n_events; ++i) {
    const exb_event& e = b->events[i];
    if (e.type == EXB_EV_MSG) message(x, (const uint8_t*)e.data, e.n);
  }
  if (!x.worst) transport(x);
  if (x.phase == kWaits && x.go) begin(x);
  else if (x.phase == kTakes && !x.go) x.phase = kEnding, x.say = true;
  if (x.phase == kWaits || x.phase == kTakes) peaks(x, b);
  if (x.phase == kTakes || x.phase == kEnding) record(x, b);
  if (x.play == kCue) cue(x, b->frames);
  else if (x.play == kPlays || x.play == kFades) mix(x, b);
  if (x.bplay) preview(x, b);
  if (x.meters) meters(x, b);
  for (Wave& w : x.wave)
    if (w.runs) wave(w, b, x.worst);
  const Moves m = moves(x, b);
  if (x.sphase == kWaits || x.sphase == kTakes) sample(x, b, m);
  if (x.sphase == kTakes || x.sphase == kEnding) sample_out(x, b->frames);
  if (x.dask || x.dsay || x.dfetch >= 0) card_read(x);
  say(x, b->frames);
  sample_say(x, b->frames);
  return working(x) || x.bplay || x.say || x.meters || x.wave[0].runs || x.wave[1].runs || x.ssay || x.dask || x.dsay || x.dfetch >= 0 || (x.sphase != kIdle && x.sphase != kEnded);
}

// The worst state (Q32): every source in a take, the voices in both sides, all of it by way of the held frames, a stereo file
// playing, and the sampler at a voice with the send FX's returns
void stress(void* inst) {
  Inst& x = *(Inst*)inst;
  x.worst = x.go = x.armed = x.streams = true;
  x.phase = kTakes, x.mask = (1u << kSources) - 1, x.stereo = 0xFF;
  lanes_of(x);
  x.play = kPlays, x.pwidth = 2, x.len = ~0u >> 1, x.gain = 0.5f, x.meters = 1;
  x.bplay = true, x.bmost = 2, x.bgain = x.bnow = 0.5f;
  for (Wave& w : x.wave) w.runs = 1, w.left = 0, w.right = 1, w.each = kWaveFrames;
  x.arm = {'R', 'T', 0, kSampleArm, kSidePort, kSidePort + rec::kSideR, kFromVoice | kWithFx, 0, 0, 0, 0, ~0u, 0.0f, 1200};
  x.sphase = kTakes, x.sheld = kRing / 2, x.swant = ~0u;
}

const exb_render kRender = {EXB_IF, nullptr, make, process, stress, nullptr};

}  // namespace

EXB_DESC = {.name = "RECORDER", .version = 1, .kind = EXB_KIND_RENDER, .in_count = kPorts, .out_count = 2, .queue = 32,
            .inst_bytes = sizeof(Inst) + 64};
// Nothing it plays carries an input, so the box's MAIN may come in although the take goes out there
constexpr uint32_t T = EXB_PORT_TAP;
EXB_PORTS = {{"MAIN L", T}, {"MAIN R", T | EXB_PORT_PAIR}, {"BD", T}, {"SD", T}, {"RS-CP", T}, {"BT", T}, {"LT", T}, {"MT-HT", T},
             {"CH-OH", T}, {"CY-CB", T}, {"IN L", T}, {"IN R", T | EXB_PORT_PAIR},
             {"VOICE1 L", T}, {"VOICE2 L", T}, {"VOICE3 L", T}, {"VOICE4 L", T},
             {"VOICE5 L", T}, {"VOICE6 L", T}, {"VOICE7 L", T}, {"VOICE8 L", T},
             {"FX1 L", T}, {"FX1 R", T | EXB_PORT_PAIR}, {"FX2 L", T}, {"FX2 R", T | EXB_PORT_PAIR},
             {"PRE L", T}, {"PRE R", T | EXB_PORT_PAIR}, {"POST L", T}, {"POST R", T | EXB_PORT_PAIR},
             {"VOICE1 R", T}, {"VOICE2 R", T}, {"VOICE3 R", T}, {"VOICE4 R", T},
             {"VOICE5 R", T}, {"VOICE6 R", T}, {"VOICE7 R", T}, {"VOICE8 R", T},
             {"AUTO", T},
             {"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
EXB_PARAMS = {{.name = "NONE", .def = 0, .mod = EXB_MOD_OFF, .hi = 16383}};
EXB_ENTRY { return &kRender; }

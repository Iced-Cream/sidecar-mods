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
// A stream has no way to start in the middle, so playback from a frame on (after a pause or another channel) lets the
// stream pass over what is before it, as fast as the card reads.
#include <new>
#include <string.h>

#include "../../upstream/core/rec/rec_names.h"
#include "exb_desc.h"
#include "rec_msg.h"
#include "requests.h"

namespace {

using namespace recmsg;
static_assert(kSources == rec::kSources && kPorts == kSidePort + rec::kSideFrame, "upstream's sources");

constexpr uint32_t kHold = 4096;          // frames held until the streams are there
constexpr uint32_t kSay = 4800, kAsk = 480;   // frames between two words of it; while it waits for the streams
constexpr uint32_t kMeters = 96000, kMeter = 3168;   // how long 'R' 'M' lasts; between two messages (66 ms)
constexpr uint32_t kFade = 480;           // rec_play.h: 10 ms
constexpr uint32_t kAhead = 2048, kKeep = 960;   // frames of the playback read ahead: enough to fade out on
constexpr uint32_t kCueFrames = 4800;     // the stream's ring fills this long before the sound starts
constexpr int kCatchUp = 4;               // blocks written at most in one, while what was held goes out

struct Lane { uint8_t source, width, port[2]; };   // a file, its channels and their inputs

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
  // the REC page's meters
  uint32_t meters, metered;               // frames they still run; since the last message
  float box_peak[kBoxPorts];
  // what it says
  uint32_t since;
  bool say, say_peaks, worst;
  float fifo[2][kAhead];
  float hold[kPorts][kHold];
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

// ---- the service

void* make(const exb_make*) {
  Inst* x = (Inst*)exb_alloc(sizeof(Inst));
  if (!x) return nullptr;
  new (x) Inst();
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
  if (x.meters) meters(x, b);
  say(x, b->frames);
  return working(x) || x.say || x.meters;
}

// The worst state (Q32): every source in a take, the voices in both sides, all of it by way of the held frames, and a
// stereo file playing
void stress(void* inst) {
  Inst& x = *(Inst*)inst;
  x.worst = x.go = x.armed = x.streams = true;
  x.phase = kTakes, x.mask = (1u << kSources) - 1, x.stereo = 0xFF;
  lanes_of(x);
  x.play = kPlays, x.pwidth = 2, x.len = ~0u >> 1, x.gain = 0.5f, x.meters = 1;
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
             {"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
EXB_PARAMS = {{.name = "NONE", .def = 0, .mod = EXB_MOD_OFF, .hi = 16383}};
EXB_ENTRY { return &kRender; }

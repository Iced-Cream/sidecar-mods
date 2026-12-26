// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/song_lanes.h - the SONG timeline of a take: upstream's build_lanes (core/song/replay.cpp), which walks all
// events once a lane, as two walks in pieces for a control step. Same lanes (../../tests/play/lanes_check.cpp). A take
// still being recorded may grow meanwhile: the lanes are of the events there were at begin().
#pragma once
#include <string.h>

#include "core_port.h"
#include "song/song.h"

namespace core {
namespace song {
struct LaneBuilder {
  Lanes o;                                   // whole once piece() has said true
  int n = 0;                                 // the events looked at

  bool busy() const { return at_ != kIdle; }
  void stop() { at_ = kIdle; }
  void begin(const Take& t) {
    memset(&o, 0, sizeof o);
    at_ = kFirst, n = t.n, i_ = nk_ = 0;
    t0_ = 0, len_ = t.end, mute_ = t.mutes, scene_ = t.scene, scene_at_ = 0;
    pat_ = t.pattern < 0 ? 0 : t.pattern;
    memset(mute_at_, 0, sizeof mute_at_);
  }
  bool piece(const Take& t, int events) {
    const int end = i_ + events < n ? i_ + events : n;
    for (; i_ < end; ++i_) at_ == kFirst ? first(t.ev[i_]) : point(t.ev[i_]);
    if (i_ < n) return false;
    i_ = 0;
    if (at_ == kFirst) return choose(), at_ = kPoints, false;
    return at_ = kIdle, true;
  }

 private:
  enum : uint8_t { kIdle, kFirst, kPoints } at_ = kIdle;
  struct Key { uint32_t key; int count, seen, step; int8_t lane; };
  int i_, pat_, scene_, nk_;
  uint32_t t0_, len_, mute_, mute_at_[kTracks], scene_at_;
  Key keys_[64];

  static void block(Block* to, int* n, int max, uint32_t a, uint32_t b, int v) {
    if (*n < max && b >= a) to[(*n)++] = {a, b, (uint8_t)v};
  }
  static bool moves(const Ev& e) { return e.type == kParam || e.type == kCc || e.type == kSc || e.type == kSrc; }
  int find(const Ev& e, uint32_t* key) const {
    *key = (uint32_t)e.type << 24 | (uint32_t)e.a << 16 | e.b;
    int j = 0;
    while (j < nk_ && keys_[j].key != *key) ++j;
    return j;
  }
  // The patterns, the mutes, the scenes, the tempo, the marks, and which keys moved how often
  void first(const Ev& e) {
    if (e.t > len_) len_ = e.t;
    if (e.type == kSw) {
      block(o.blocks, &o.nblocks, kLaneBlocks, t0_, e.t, pat_);
      pat_ = e.b, t0_ = e.t;
    } else if (e.type == kMute) {
      for (int k = 0; k < kTracks; ++k) {
        const bool was = mute_ >> k & 1, now = e.v >> k & 1;
        if (was && !now) block(o.mutes, &o.nmutes, kLaneMutes, mute_at_[k], e.t, k);
        if (!was && now) mute_at_[k] = e.t;
      }
      mute_ = e.v;
    } else if (e.type == kScene) {
      if (scene_) block(o.scenes, &o.nscenes, kLaneScenes, scene_at_, e.t, scene_);
      scene_ = e.a, scene_at_ = e.t;
    } else if (e.type == kTempo && o.ntempo < kLaneTempo) {
      o.tempo[o.ntempo++] = {e.t, (uint16_t)(e.v / 12)};
    } else if (e.type == kMark && o.nmarks < 16) {
      o.marks[o.nmarks++] = e.t;
    } else if (moves(e)) {
      uint32_t key;
      const int j = find(e, &key);
      if (j == nk_ && nk_ < 64) keys_[nk_++] = {key, 0, 0, 1, -1};
      if (j < nk_) ++keys_[j].count;
    }
  }
  // The ends of what was open, and the lanes: the busiest keys, in the order they came
  void choose() {
    o.length = len_;
    block(o.blocks, &o.nblocks, kLaneBlocks, t0_, len_, pat_);
    for (int k = 0; k < kTracks; ++k)
      if (mute_ >> k & 1) block(o.mutes, &o.nmutes, kLaneMutes, mute_at_[k], len_, k);
    if (scene_) block(o.scenes, &o.nscenes, kLaneScenes, scene_at_, len_, scene_);
    for (int c = 0; c < kLanes && c < nk_; ++c) {
      int best = -1;
      for (int j = 0; j < nk_; ++j)
        if (keys_[j].lane < 0 && (best < 0 || keys_[j].count > keys_[best].count)) best = j;
      keys_[best].lane = 0;
    }
    for (int j = 0; j < nk_; ++j) {
      Key& k = keys_[j];
      if (k.lane < 0) continue;
      k.lane = (int8_t)o.nlanes;
      Lane& l = o.lane[o.nlanes++];
      const int type = k.key >> 24, a = k.key >> 16 & 0xFF, b = k.key & 0xFFFF;
      if (type == kParam) param_label(a >= 0x40 ? -1 : a, b >> 7, b & 127, l.label, sizeof l.label);
      else if (type == kCc) sniprintf(l.label, sizeof l.label, "CH%d CC%d", a, b);
      else sniprintf(l.label, sizeof l.label, a == kScSend ? "SC SND%d" : a == kScKnob ? "SC FX%d" : "SC RT%d", b), l.sidecar = 1;
      k.step = (k.count + kLanePoints - 1) / kLanePoints;
    }
  }
  // The curves: a lane's points, evenly thinned when more than fit, and PERF
  void point(const Ev& e) {
    if (e.type == kPerf && o.nperf < kLanePoints) o.perf[o.nperf++] = {e.t, (uint16_t)(e.v << 7)};
    if (!moves(e)) return;
    uint32_t key;
    const int j = find(e, &key);
    if (j == nk_ || keys_[j].lane < 0) return;
    Key& k = keys_[j];
    Lane& l = o.lane[k.lane];
    if (l.n >= kLanePoints || (k.seen++ % k.step && k.seen != k.count)) return;
    const uint32_t v = e.type == kParam ? e.v : e.v << 7;
    l.p[l.n++] = {e.t, (uint16_t)(v > 16383 ? 16383 : v)};
  }
};
}  // namespace song
}  // namespace core

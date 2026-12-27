// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/effect_feed.h - what goes from the kit's effect settings (chains.h) to the effects' services and to the
// client mod: each instance's parameters, only those that are another than it has; the notes that start a PUMP; and what the
// mod has to know to ask for the effects and to route them. In place of what sidecar-firmware ace19d7's render cores read out
// of ins::control and master::control, and of core/fx/sidechain.h's trig counters.
//
//   to the mod:   'I' 'N' need[13] key[13] flags   a chain each: bit 0 it does something, bit 1 it has a send TYPE, bit 2 an AMP, and of
//                          a voice bits 3 to 5 it has a level into bus 1 to 3 (its knob's, or an LFO or MORPH moves it); its
//                          SIDECHAIN's source + 1 (chains.h), 0 none; bit 0 bus 3 returns POST, bit 1 the master takes the
//                          Rytm's stems in (SRC MIX). On a change, and again when the mod asks
//                 'I' 'B' bus base width           bus 1 or 2's HPF or LPF was turned on the INSERT page: the kit's BASE and WIDTH
//                 'I' 'V' voice field value        the touchscreen's OUT row: the kit's OUT, LEV, PAN or WID of a voice
//                 'I' 'O'                          the INSERT page's YES: the mod's own INSERT OUT page
//   from it:      'I' 'G' request                  a request was granted, and its instances are new; 'I' 'N': all of it again
//                 'I' 'B' bus type route base width   the kit's send FX: its TYPE, ROUTE (1 POST), BASE and WIDTH
//                 'I' 'M' off                      the Rytm's stems off its main bus, a bit each: the MASTER page counts the rest
//                 'I' 'S' chain knob value ..      settings (chains.h's numbers), as a page would set them
#pragma once
#include <string.h>

#include "../common/requests.h"
#include "captures.h"
#include "chains.h"
#include "effects.h"
#include "fx/insert.h"

namespace modsvc {

constexpr int kSends = 48;                      // parameters sent in one step; the rest goes on in the next

struct Feed {
  static constexpr int kSfx = req::kTracks, kBus3 = kSfx + 2, kMst = kBus3 + 1, kOuts = kMst + 1, kInsts = kOuts + req::kTracks, kMost = 54;
  static constexpr uint8_t kNew = 255;
  struct Has { int inst; uint8_t serial, v[kMost]; } has[kInsts];   // the instance, and what it was sent
  uint8_t told[2 * chains::kChains + 1], filters;    // the mod's; the buses it is to be told of, a bit each
  uint16_t eq;                                  // the chains whose POST EQ was moved, as last told
  uint32_t sends;                               // the voices' levels into the buses that were, a bit each
  bool dirty, owed, tell_all;                   // owed: the mod may have to be told; tell_all: whatever it was told

  void init() {
    for (Has& h : has) h.inst = -1;
    dirty = owed = tell_all = true;
  }
  void ask_again() { owed = tell_all = true; }
  void anew(Has& h, int inst) { h.inst = inst, ++h.serial, memset(h.v, kNew, sizeof h.v), dirty = true; }
  void look(const Effects& e) {
    for (int i = 0; i < kInsts; ++i) {
      const int inst = i < kSfx ? e.insert[i] : i < kBus3 ? e.fx[i - kSfx] : i == kBus3 ? e.bus3 : i == kMst ? e.master : e.out[i - kOuts];
      if (inst != has[i].inst) anew(has[i], inst);
    }
  }
  void granted(int request) {                   // its handles may be those of before
    const int i = request >= req::kInsert && request < req::kInsertBus ? request - req::kInsert
                  : request == req::kInsertBus                         ? kBus3
                  : request == req::kMaster                            ? kMst
                  : request >= req::kTrackOut && request < req::kTrackOut + req::kTracks ? kOuts + request - req::kTrackOut
                  : request == req::kSendFx || request == req::kSendFx + 1 ? kSfx + request - req::kSendFx
                                                                           : -1;
    if (i >= 0) anew(has[i], -1);
  }
  // Parameter q of effect i (../fx/chain.h, ../sendfx, ../master, ../trackout), -1 one that is the mod's
  template <class V>
  static int value(int i, int q, const V& voice_of) {
    using chains::knob;
    if (i < kSfx) return q < chains::kKnobs ? knob(voice_of[i], q) : -1;
    if (i < kBus3) {
      const int c = 8 + i - kSfx;
      return q == kFxLowAt || q == kFxLowAt + 1                ? knob(c, 14 + q - kFxLowAt)
             : q >= kFxSlotsAt && q < kFxSlotsAt + 12          ? knob(c, q - kFxSlotsAt)
             : q >= kFxScAt - 2 && q < kFxScAt + 7             ? knob(c, chains::kScAt + q - (kFxScAt - 2))
                                                               : -1;
    }
    if (i == kBus3) return q < chains::kKnobs ? knob(10, q) : q == chains::kKnobs ? 1 + knob(chains::kGlobal, 8) : -1;   // (LIMIT)
    if (i >= kOuts) return q >= kOutBus && q < kOutBus + 3 ? core::ins::send_knob(voice_of[i - kOuts], q - kOutBus) : -1;
    if (q < 28) return q % 7 == 6 ? knob(chains::kGlobal, 4 + q / 7) : knob(11 + q / 14, q / 7 % 2 * 6 + q % 7);
    if (q < 32) return knob(12, chains::kEqAt + q - 28);
    if (q < 50) return knob(11 + (q - 32) / 9, chains::kScAt + (q - 32) % 9);
    return q < kMost ? knob(chains::kGlobal, q - 50) : -1;
  }
  template <class V, class S>
  void send(const V& voice_of, S send_param) {
    if (chains::take_changed()) dirty = owed = true;
    if (!dirty) return;
    int left = kSends;
    for (int i = 0; i < kInsts; ++i) {
      if (has[i].inst < 0) continue;
      for (int q = 0; q < kMost; ++q) {
        const int v = value(i, q, voice_of);
        if (v < 0 || v == has[i].v[q]) continue;
        if (!left-- || !send_param(has[i].inst, q, v)) return;   // (its queue is full: with the next step)
        has[i].v[q] = (uint8_t)v;
      }
    }
    dirty = false;
  }
  // eq_moved: the chains whose POST EQ an LFO or MORPH moves, a bit each: they play with every knob of it flat. sends_moved:
  // the same of the voices' levels into the buses, voice x 3 + bus
  template <class T>
  void tell_mod(uint32_t eq_moved, uint32_t sends_moved, T tell) {
    using namespace chains;
    if (eq_moved != eq) eq = (uint16_t)eq_moved, owed = true;
    if (sends_moved != sends) sends = sends_moved, owed = true;
    if (owed) {
      uint8_t m[2 + sizeof told] = {'I', 'N'};
      for (int c = 0; c < kChains; ++c) {
        m[2 + c] = (uint8_t)((on(c) || eq >> c & 1) | has_send(c) << 1 | has_amp(c) << 2);
        for (int b = 0; c < 8 && b < 3; ++b)
          if (core::ins::send_knob(c, b) || sends >> (3 * c + b) & 1) m[2 + c] |= (uint8_t)(8 << b);
        m[2 + kChains + c] = (uint8_t)(knob(c, kScAt) ? knob(c, kScAt + 1) + 1 : 0);
      }
      m[2 + 2 * kChains] = (uint8_t)((knob(kGlobal, 8) != 0) | (knob(kGlobal, 1) != 0) << 1);
      if (!tell_all && !memcmp(told, m + 2, sizeof told)) owed = false;
      else if (tell(m, (int)sizeof m)) memcpy(told, m + 2, sizeof told), owed = tell_all = false;
    }
    for (int b = 0; b < 2; ++b) {
      uint8_t f[5] = {'I', 'B', (uint8_t)b};
      if (take_filter(b, f + 3, f + 4)) filters |= (uint8_t)(1u << b);
      if (filters >> b & 1 && tell(f, 5)) filters &= (uint8_t)~(1u << b);
    }
  }
  bool busy() const { return dirty || owed || filters; }
  captures::Target target(int k) const { const Has& h = has[k < kSfx ? k : kMst]; return {h.inst, h.serial}; }   // captures.h's

  // A note on Rytm track t (a bit each), or of Sidecar's voice v (-1 none): the PUMPs that listen to it
  static bool pumps() {                         // one listens to a Rytm track
    for (int c = 0; c < chains::kChains; ++c)
      if (chains::knob(c, chains::kScAt) == 1 && chains::knob(c, chains::kScAt + 1) < req::kTracks) return true;
    return false;
  }
  template <class V, class S>
  void trig(uint32_t tracks, int voice, const V& voice_of, S send_trig) const {
    for (int c = 0; c < chains::kChains; ++c) {
      if (chains::knob(c, chains::kScAt) != 1) continue;
      const int s = chains::knob(c, chains::kScAt + 1);
      if (!(s < req::kTracks ? tracks >> s & 1 : voice >= 0 && s == 15 + voice)) continue;
      if (c < 8) {
        for (int t = 0; t < req::kTracks; ++t)
          if (voice_of[t] == c && has[t].inst >= 0) send_trig(has[t].inst, 0);
      } else if (const int inst = has[c < 10 ? kSfx + c - 8 : c == 10 ? kBus3 : kMst].inst; inst >= 0) {
        send_trig(inst, c == 12);               // (the master's: which of its two chains)
      }
    }
  }
};

}  // namespace modsvc

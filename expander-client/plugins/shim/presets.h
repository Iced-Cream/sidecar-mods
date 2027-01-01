// SPDX-License-Identifier: GPL-3.0-or-later
// plugins/shim/presets.h - the presets of a machine whose manifest has a knob "text": "preset": what sidecar-firmware ace19d7
// core/user/um.cpp does for one voice (pv_decide, pre_apply, pv_params, the held note), on upstream's own rmp_presets.cpp.
// Compiled for such a plugin only. Library has the card's folder; ../../services/library/user_presets.h has the messages.
//
// Upstream's Rytm reports the sound's knobs, and a step's locks with its trig only. Here a voice gets what the knobs are now, so
// the mod says which preset the sound itself has ('R' 'H', ../../box/knobs.c). That one is loaded and told to the Rytm ('R' 'W'),
// whose knobs follow; any other that PRE picks is p-locked: it plays, and is told to nobody. The list has the generic presets'
// values, so those play at once. A native one comes from the card when it is first wanted, and its trig waits for it, 2 ms at
// most, as upstream's; the last one of each kind (the sound's, a p-locked one) is kept here.
#pragma once
#include "../../upstream/teensy/libraries/RytmPlugins/src/rmp_presets.cpp"

namespace {

class Presets {
 public:
  static constexpr int kPre = RXB_PRE;             // the preset knob's P, 0..15
  struct Host {                                    // the plugin: its load_entry, 0 loaded
    virtual int load(const uint8_t* bytes, int n, int16_t values[16]) = 0;
  };
  void init(Host* h) {
    host = h;
    static const uint8_t roles[16] = RXB_ROLES;
    for (int k = 0; k < 16; ++k) knobs.role[k] = roles[k], knobs.min[k] = kRange[k].lo, knobs.max[k] = kRange[k].hi;
    for (File& f : file) f.rev = 0;
    reset();
  }
  void reset() {                                   // the voice starts afresh
    rmp_pv_reset(&pv);
    first = anew = true, waiting = last_trig = false;
    want[0].on = want[1].on = false;
  }
  void knob(int k) { came |= 1u << k; }            // it has another value since the last report

  // The knobs are p: q is what the plugin's params() gets
  void report(const float* p, bool trig, uint64_t frame, float* q) {
    for (int k = 0; k < 16; ++k)                   // (what comes with a trig is its step's)
      if (!known || (!trig && (came >> k & 1))) sound[k] = p[k];
    known = true;
    last_trig = trig || (came >> kPre & 1);
    heard |= came >> kPre & 1;
    came = 0;
    if (last_trig) decide(p, true, frame);
    else if (own >= 0) decide_own(frame);
    params(p, frame, q);
  }
  void params(const float* p, uint64_t frame, float* q) {
    memcpy(q, last_trig ? p : sound, 16 * sizeof *q);
    rmp_pv_apply(&pv, q, last_trig, ms(frame));
    for (int k = 0; k < 16 && !last_trig; ++k)     // (the last step's locks hold on)
      if (k != kPre && p[k] != sound[k]) q[k] = p[k];
    rmp_pv_effective(&pv, &knobs, q);
  }
  bool loading() const { return want[0].on || want[1].on; }
  bool busy() const { return anew || (!told && asks < kTries) || loading(); }   // called for though nothing sounds

  // What has no answer is asked for again. True: the preset changed, params() again
  bool tick(const float* p, uint64_t frame) {
    if (frame - asked >= kAgain) {
      if (!told && asks < kTries) ask(frame);
      for (int w = 0; w < 2; ++w)
        if (want[w].on) want_send(w, frame);
    }
    if (saves) saves = false, save(p, frame);
    const bool now = anew && own >= 0;
    anew = false;
    if (now) again(p, frame);
    return now;
  }
  // A message of Library's. True: the preset changed, params() again
  bool msg(const uint8_t* d, int n, const float* p, uint64_t frame) {
    if (n < 2) return false;
    if (d[0] == 'S' && d[1] == 'N') return told = false, asks = 0, ask(frame), false;   // (the list it has stays until then)
    if (d[0] != 'R') return false;
    if (d[1] == 'S') return saves = true, false;   // (once the knobs that came with it are in)
    if (d[1] == 'I' && n >= 4 && d[3] <= RMP_PRESETS_MAX && n >= 4 + 17 * d[3]) {
      const bool other = rev != d[2] || total != d[3] || memcmp(list, d + 4, 17u * d[3]);
      told = true, asks = kTries;
      if (!other) return false;
      rev = d[2], total = d[3];
      memcpy(list, d + 4, 17u * total);
      for (File& f : file) f.rev = 0;
      rmp_pv_invalidate(&pv);                      // (the knobs' next report loads anew, and tells)
      const bool now = waiting || loading();
      want[0].on = want[1].on = waiting = false;
      if (now) again(p, frame);
      return now;
    }
    if (d[1] == 'H' && n >= 3) {
      if (own == d[2]) return false;
      own = d[2], sound[kPre] = own;
      if (known) again(p, frame);
      return known;
    }
    if (d[1] == 'N' && n >= 6 && d[2] < 2) {
      Want& w = want[d[2]];
      to = -1;
      if (!w.on || d[3] != rev || d[4] != w.entry) return false;
      if (!d[5]) return rmp_pv_failed(&pv, w.entry), w.on = false, true;
      to = d[2], file[to].rev = 0, file[to].n = 0;
      return false;
    }
    if (d[1] == 'P' && n > 6 && to >= 0) {
      File& f = file[to];
      const int off = d[2] | d[3] << 8, all = d[4] | d[5] << 8;
      if (off != f.n || all > (int)sizeof f.b || off + n - 6 > all) return to = -1, false;   // (asked for again)
      memcpy(f.b + off, d + 6, (size_t)n - 6);
      if ((f.n += n - 6) < all) return false;
      const int w = to;
      f.rev = rev, f.entry = want[w].entry, to = -1;
      if (!want[w].on) return false;
      want[w].on = false;
      load(w, want[w].entry, want[w].p, frame);
      if (!w && locked(p)) decide(p, true, frame);  // (the step that plays has another)
      return true;
    }
    return false;
  }

 private:
  static constexpr uint32_t kAgain = 2400, kTries = 200;     // 50 ms, ten seconds
  struct Want { bool on; uint8_t entry; float p[16]; };      // [0] the sound's own, to be told; [1] a p-locked one
  struct File { uint8_t rev, entry; int n; uint8_t b[4096]; };
  Host* host;
  rmp_pv pv;
  rmp_knobs knobs;
  Want want[2];
  File file[2];
  uint8_t list[RMP_PRESETS_MAX][17];               // an entry's kind, and a generic one's values
  uint8_t rev = 0;                                 // the list's, 0: none yet
  int total = 0, to = -1;
  uint32_t asks = 0;
  uint64_t asked = 0;
  bool first, anew, waiting, last_trig, heard = false, told = false, known = false, saves = false;   // heard: PRE has come
  int own = -1;                                    // the sound's PRE, as the mod said
  uint32_t came = 0;
  float sound[16];                                 // the sound's knobs, as far as a voice can tell

  static uint32_t ms(uint64_t frame) { return (uint32_t)(frame / 48); }
  static bool say(const uint8_t* m, int n) { return exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, n, 0) == 0; }
  void ask(uint64_t frame) {
    static const uint8_t m[2] = {'R', 'I'};
    say(m, sizeof m), ++asks, asked = frame;
  }
  void want_send(int w, uint64_t frame) {
    const uint8_t m[5] = {'R', 'L', (uint8_t)w, rev, want[w].entry};
    say(m, sizeof m), asked = frame;
  }
  bool locked(const float* p) const { return heard && (int)p[kPre] != own; }
  void decide_own(uint64_t frame) {
    float x[16];
    memcpy(x, sound, sizeof x), x[kPre] = (float)own;
    decide(x, false, frame);
  }
  void again(const float* p, uint64_t frame) {     // the sound's own, then the one that plays
    if (own >= 0) decide_own(frame);
    if (locked(p)) decide(p, true, frame);
  }
  void decide(const float* p, bool trig, uint64_t frame) {
    if (!heard && own < 0) return;                 // PRE is the plugin's default yet, and nobody's choice
    if (!rev) {
      waiting = true;
      if (!told && asks >= kTries) asks = 0;
      return;
    }
    waiting = false;
    rmp_pv_check(&pv, rev);
    bool sync = false;
    int e = rmp_pv_decide(&pv, kPre, total, trig, first, p, &sync);
    first = false;
    if (trig && want[0].on && total) {             // the sound's new preset has not come yet
      int x = (int)p[kPre];
      x = x > total - 1 ? total - 1 : x;
      if (x == want[0].entry) return (void)(want[1].on = false);
      if (e < 0 && x != pv.failed) e = x, sync = false;
    }
    if (e < 0) {
      if (trig) want[1].on = false;
      return;
    }
    const int w = sync ? 0 : 1;
    if (list[e][0] == RMP_PRESET_GENERIC) return (void)(want[w].on = false, load(w, e, p, frame));
    for (const File& f : file)
      if (f.rev == rev && f.entry == e) return (void)(want[w].on = false, load(w, e, p, frame));
    const bool asked_for = want[w].on && want[w].entry == e;
    want[w].on = true, want[w].entry = (uint8_t)e;
    memcpy(want[w].p, p, sizeof want[w].p);
    if (!asked_for) want_send(w, frame);
  }
  void load(int w, int e, const float* p, uint64_t frame) {
    int16_t values[16];
    for (int k = 0; k < 16; ++k) values[k] = -1;
    if (list[e][0] == RMP_PRESET_GENERIC) {
      for (int k = 0; k < 16; ++k) values[k] = list[e][1 + k] > 127 ? -1 : list[e][1 + k];
    } else {
      const File* f = file[w].rev == rev && file[w].entry == e ? &file[w] : &file[1 - w];
      if (host->load(f->b, f->n, values)) return rmp_pv_failed(&pv, e);
    }
    uint8_t k[16], v[16], m[6 + 16] = {'R', 'W', (uint8_t)e, (uint8_t)total, 0, 0};
    const int n = rmp_pv_load(&pv, e, w == 0, values, &knobs, ms(frame), p, k, v);
    for (int i = 0; i < n; ++i) m[4 + (k[i] >> 3)] |= (uint8_t)(1u << (k[i] & 7)), m[6 + i] = v[i];
    if (n) say(m, 6 + n);
  }
  void save(const float* p, uint64_t frame) {      // what "um=save" writes: the knobs as they play
    float q[16];
    uint8_t m[18] = {'R', 'V'};
    bool roles = false;
    rmp_pv as = pv;
    params(p, frame, q), pv = as;
    for (uint8_t r : knobs.role) roles |= r != RMP_ROLE_FREE;
    for (int k = 0; k < 16; ++k)
      m[2 + k] = k == kPre || !(RXB_KNOBS >> k & 1) || (roles && knobs.role[k] == RMP_ROLE_FREE) ? 255
                 : !(q[k] > 0.0f) ? 0 : q[k] >= 127.0f ? 127 : (uint8_t)(q[k] + 0.5f);
    say(m, sizeof m);
  }
};

}  // namespace

// SPDX-License-Identifier: GPL-3.0-or-later
// services/samples/samples_svc.cpp - SAMPLES, the control part that stands between Sidecar's sample machines and
// expander-core's box sample pool (port plan WP5.1; D6, Q37, D13). It is the control blob of the request its voices are
// in: a voice says which SMP row it has and which pool slot it plays, this asks BOX POOL to load, pin and unpin, and
// tells the voice the row's slot. It knows no library, pool list, page or preset (WP5.2): a row's file is what it is
// told with ROW.
//
// What it replaces of sidecar-firmware ace19d7: DSP SAMPLE's side of the pool RAM (core/pool/sample_ram_pool.cpp want,
// pin, unpin; core/voices.cpp prepare_stream's want and trigger_stream's pin). Upstream's rules kept: a sample is loaded
// when a voice first has it (nothing up front), and the one a voice plays is pinned until that voice plays another or
// leaves the machine. One more: the row a voice has selected is pinned too, so its next trig finds it.
//
// Messages (EXB_EV_MSG, 7-bit bytes; u14 is two bytes and n5 five, low first; a row is upstream's pool_slot, bank * 127
// + 1..127, 0 none):
//   from the mod, later the library control service:
//     'S' 'R' u14 row, path...     the row's file, as SAMPLES names it ("/shared/Samples/kick.wav"); no path: empty
//   from a voice:
//     'S' 'W' u14 row              it has this row selected, or trigs it (0: none): loaded if it is not, else used now
//     'S' 'P' u14 slot             it plays this pool slot from now on (0x3FFF: none)
//   to a voice that asked for the row:
//     'S' 'S' u14 row, u14 slot, n5 frames     where the row is (0x3FFF: nowhere yet, or no longer)
//   to and from BOX POOL: services/boxpool/boxpool.c in expander-core. The mod opens this instance to the box for bytes
//   (INVITE), or the pool cannot answer.
#include <string.h>

#include "exb_desc.h"
#include "sample_rows.h"

namespace {

using namespace rows;
constexpr int kPath = 160;            // upstream's lib::kPath
constexpr int kVoices = 16;           // the voices of one request
constexpr uint16_t kNoEntry = 0x3FFF, kNews = 0x3FFF;
constexpr uint32_t kRetryUs = 2000;   // a full queue: tried again
enum : uint8_t { kNone, kLoading, kReady };
enum { WANT = 1, PIN = 2, UNPIN = 3, TOUCH = 5, STATE = 0x41 };   // BOX POOL's

struct Row {
  char path[kPath];
  uint32_t frames;
  uint16_t entry, slot;               // the pool's
  uint16_t asked;                     // the voices told of it, a bit each
  uint8_t st;
  bool due;                           // a WANT the pool has not taken yet
};
struct Voice {
  uint16_t inst;
  uint16_t sel;                       // the row it has
  uint16_t play;                      // the slot it plays
  uint16_t pin_sel, pin_play;         // the slots the pool holds for it
  bool on, from;                      // from: it reads the box pool (exb_pool_from)
};
struct Samples {
  Row row[kRows + 1];
  Voice v[kVoices];
  int pool;                           // BOX POOL's control instance, -1 not there
  bool retry;

  void send(const uint8_t* d, int n, bool* ok) {
    if (pool < 0 || exb_send(pool, EXB_EV_MSG, 0, 0, d, n, 0) < 0) *ok = false, retry = retry || pool >= 0;
  }
  bool ask14(int op, uint32_t x) {
    uint8_t m[3] = {(uint8_t)op};
    bool ok = true;
    put14(m + 1, x);
    send(m, 3, &ok);
    return ok;
  }
  void want(int r) {
    Row& w = row[r];
    if (!w.path[0]) return;
    uint8_t m[14 + kPath] = {WANT};   // the whole sample, no size and no hash known (the library's, WP5.2)
    int n = (int)strlen(w.path);
    bool ok = true;
    put14(m + 1, (uint32_t)r);        // the tag: the row
    memcpy(m + 14, w.path, (size_t)n);
    send(m, 14 + n, &ok);
    w.due = !ok;
    if (w.st == kNone) w.st = kLoading;
  }
  void tell(int k, int r) {
    uint8_t m[11] = {'S', 'S'};
    const Row& w = row[r];
    const bool in = w.st == kReady;
    put14(m + 2, (uint32_t)r);
    put14(m + 4, in ? w.slot : kNoSlot);
    put5(m + 6, in ? w.frames : 0);
    exb_send(v[k].inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
  }
  void tell_all(int r) {
    for (int k = 0; k < kVoices; ++k)
      if (v[k].on && row[r].asked >> k & 1) tell(k, r);
  }
  // one of a voice's two pins moved to `to`: the pool counts them, so two voices may hold one slot
  void move_pin(uint16_t* pin, uint16_t to) {
    if (*pin == to) return;
    if (*pin != kNoSlot && pool >= 0) {
      if (!ask14(UNPIN, *pin)) return;
    }
    *pin = kNoSlot;
    if (to != kNoSlot && ask14(PIN, to)) *pin = to;
  }
  void pins(int k) {
    Voice& x = v[k];
    const Row& w = row[x.sel];
    move_pin(&x.pin_play, x.on ? x.play : kNoSlot);
    move_pin(&x.pin_sel, x.on && x.sel && w.st == kReady ? w.slot : kNoSlot);
  }
  void all_pins() {
    for (int k = 0; k < kVoices; ++k) pins(k);
  }

  int voice(uint16_t inst) {
    int fr = -1;
    for (int k = 0; k < kVoices; ++k) {
      if (v[k].on && v[k].inst == inst) return k;
      if (!v[k].on && v[k].pin_sel == kNoSlot && v[k].pin_play == kNoSlot && fr < 0) fr = k;
    }
    if (fr < 0) return -1;
    v[fr] = Voice{inst, 0, kNoSlot, kNoSlot, kNoSlot, true, false};
    for (int r = 0; r <= kRows; ++r) row[r].asked &= (uint16_t)~(1u << fr);
    return fr;
  }
  // the voices still in the request; another's pins go
  void voices_check() {
    for (int k = 0; k < kVoices; ++k) {
      bool in = false;
      for (int part = 0, first, count; part < kVoices && !in; ++part)
        in = exb_part(-1, part, &first, &count) == 0 && v[k].inst >= first && v[k].inst < first + count;
      if (v[k].on && !in) v[k].on = false, v[k].play = kNoSlot, pins(k);
    }
  }
  // BOX POOL there, gone, or made again (its handle may be the same): the rows in use asked for once more, and its
  // answers set right whatever changed
  void pool_check() {
    struct exb_open o;
    int now = -1;
    for (int i = 0; now < 0 && exb_open(i, &o) == 0; ++i)
      if (o.part == EXB_OPEN_CONTROL && !memcmp(o.name, "BOX POOL", 9) &&
          (o.kinds & (EXB_OPEN_READ | EXB_OPEN_BYTES)) == (EXB_OPEN_READ | EXB_OPEN_BYTES)) now = o.first;
    if (now != pool) {
      pool = now;
      for (int k = 0; k < kVoices; ++k) v[k].pin_sel = v[k].pin_play = v[k].play = kNoSlot;
      for (int r = 1; r <= kRows; ++r)
        if (row[r].st != kNone) drop(r);
    }
    for (int k = 0; k < kVoices; ++k) v[k].from = false;
    if (pool < 0) return;
    for (int k = 0; k < kVoices; ++k)
      if (v[k].on) reads(k), want(v[k].sel);
  }
  void reads(int k) {
    if (!v[k].from && pool >= 0) v[k].from = exb_pool_from(v[k].inst, pool) == 0;
  }
  // the row's sample is no longer where it was
  void drop(int r) {
    Row& w = row[r];
    const bool was = w.st == kReady;
    w.st = kNone, w.entry = kNoEntry, w.slot = kNoSlot, w.frames = 0, w.due = false;
    if (was) tell_all(r);
    for (int k = 0; k < kVoices; ++k)
      if (v[k].on && v[k].sel == r) pins(k);
  }

  void from_pool(const uint8_t* d, uint32_t n) {
    if (n < 26 || d[0] != STATE) return;
    const uint32_t tag = get14(d + 1), entry = get14(d + 3), slot = get14(d + 5), frames = get5(d + 9);
    const bool ready = d[7] == 2 && d[8] & 1, loading = d[7] == 1 || (d[7] == 2 && !ready);   // (a prefix grows)
    if (tag != kNews) {   // a WANT's answer
      if (tag < 1 || tag > (uint32_t)kRows || !row[tag].path[0]) return;
      state((int)tag, entry, ready, loading, slot, frames);
      return;
    }
    if (entry == kNoEntry) return;
    for (int r = 1; r <= kRows; ++r)   // (two rows may name one content: one entry)
      if (row[r].st != kNone && row[r].entry == entry) state(r, entry, ready, loading, slot, frames);
  }
  void state(int r, uint32_t entry, bool ready, bool loading, uint32_t slot, uint32_t frames) {
    Row& w = row[r];
    if (ready && w.st == kReady && w.slot == slot && w.frames == frames) {
      w.entry = (uint16_t)entry;
      return;
    }
    if (w.st == kReady) drop(r);
    if (!ready) {
      if (!loading) drop(r);   // failed or gone: the next W asks again
      else w.st = kLoading, w.entry = (uint16_t)entry;
      return;
    }
    w.st = kReady, w.entry = (uint16_t)entry, w.slot = (uint16_t)slot, w.frames = frames;
    for (int k = 0; k < kVoices; ++k)   // pinned before a voice hears of it
      if (v[k].on && v[k].sel == r) pins(k);
    tell_all(r);
  }

  void set_row(int r, const uint8_t* path, uint32_t n) {
    if (r < 1 || r > kRows || n >= (uint32_t)kPath) return;
    Row& w = row[r];
    if (strlen(w.path) == n && !memcmp(w.path, path, n)) return;
    drop(r);
    memcpy(w.path, path, n);
    w.path[n] = 0;
    for (int k = 0; k < kVoices; ++k)
      if (v[k].on && v[k].sel == r) {
        want(r);
        break;
      }
  }
  void selected(int k, int r) {
    if (r > kRows) return;
    v[k].sel = (uint16_t)r;
    pins(k);
    if (!r) return;
    Row& w = row[r];
    w.asked |= (uint16_t)(1u << k);
    if (w.st == kReady) ask14(TOUCH, w.entry), tell(k, r);
    else if (w.st == kNone) want(r);
  }
  void msg(uint16_t who, const uint8_t* d, uint32_t n) {
    if (who == pool) return from_pool(d, n);
    if (n < 4 || d[0] != 'S') return;
    const int x = (int)get14(d + 2);
    if (who == kFromMod) {
      if (d[1] == 'R') set_row(x, d + 4, n - 4);
      return;
    }
    if (d[1] != 'W' && d[1] != 'P') return;
    const int k = voice(who);
    if (k < 0) return;
    reads(k);
    if (d[1] == 'W') selected(k, x);
    else v[k].play = (uint16_t)x, pins(k);
  }
  void step(const struct exb_step* s) {
    for (uint32_t i = 0; i < s->n_events; ++i) {
      const struct exb_event& e = s->events[i];
      if (e.type == EXB_EV_MSG) msg(e.a, (const uint8_t*)e.data, e.n);
      else if (e.type == EXB_EV_OPEN) pool_check();
      else if (e.type == EXB_EV_GRANT) voices_check();
      else if (e.type == EXB_EV_WAKE) {
        retry = false;
        for (int r = 1; r <= kRows; ++r)
          if (row[r].due) want(r);
        all_pins();
      }
    }
    if (retry) exb_wake(kRetryUs);
  }
};

void* make(const struct exb_make*) {
  Samples* x = (Samples*)exb_alloc(sizeof(Samples));
  if (!x) return nullptr;
  memset(x, 0, sizeof *x);
  for (Row& w : x->row) w.entry = kNoEntry, w.slot = kNoSlot;
  for (Voice& k : x->v) k.play = k.pin_sel = k.pin_play = kNoSlot;
  x->pool = -1;
  return x;
}
void step(void* inst, const struct exb_step* s) { static_cast<Samples*>(inst)->step(s); }

const struct exb_control kControl = {EXB_IF, nullptr, make, step, nullptr, nullptr};

}  // namespace

EXB_DESC = {.name = "SAMPLES", .version = 1, .kind = EXB_KIND_CONTROL, .queue = 64, .inst_bytes = sizeof(Samples) + 64};
EXB_PORTS = {};
EXB_PARAMS = {{.name = "NONE", .def = 0, .mod = EXB_MOD_OFF, .hi = 16383}};
EXB_ENTRY { return &kControl; }

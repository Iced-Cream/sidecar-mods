// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/scene_edit.h - a scene locked from the Rytm's own pages: PAGE + T15 or T16 held and a turn. Replaces
// sidecar-firmware ace19d7 core/mod/scene.cpp's stock_edit, capture and capture_clear. The client mod has the keys and the
// knobs, and says ('M', then; box/scene_lock.c):
//   'E' ev side n                       the side (0 A, 1 B) held (1), let go (0), or scene n picked for it (2)
//   'T' side track p delta func v(2)    a turn: whole steps, with FUNC sixteenths, and the kit's value x 128
//   'X' side track p                    a push: that lock goes
// with track 12 the FX track, p the Rytm's sound word or 80 + the number of a parameter of the voice's machine. Each is answered
// by a line for the Rytm's header (5A 01 08 n text). The lock moves from its own value, else from the kit's.
// Included at the end of modulation_svc.cpp, after page_state.h.
#pragma once

namespace scene_edit {
constexpr int kLine = 16, kOwn = 0x80;

struct Edit {
  char o[4 + kLine + 1];
  Text t;
  int to, side;
  Edit(int from, int s) : t(o + 4, kLine + 1), to(from), side(s) {}
  char ab() const { return side ? 'B' : 'A'; }
  bool say(const char* s) { return t.s(s), send(); }
  bool send() {
    o[0] = (char)kRytmMsg, o[1] = 1, o[2] = kOpLine, o[3] = (char)t.n;
    return Mod::answer(to, o, 4 + t.n), false;
  }
  int scene() const { return side ? it->sc.b : it->sc.a; }
  // What the message is about; 0: it is said why not
  Tid target(int track, int p) {
    if (it->edit_side != side) return say("EDIT ENDED"), 0;     // (another kit since the key went down)
    if (scene() < 0) return t.s("SET ").c(ab()), say(" FIRST"), 0;
    const Tid x = p & kOwn ? (track < kTracks ? tid(kV, kTrackVoice[track], p & 0x7F) : 0) : modsvc::rytm_tid(track, p);
    if (!modsvc::valid(x) || !Scenes::target_ok(x)) return say("NOT LOCKABLE"), 0;
    return x;
  }
  void label(Tid x) {
    char b[8];
    core::mod::param_label(x, b, sizeof b);
    t.c(ab()).c(' ');
    if (b[0] == '-') param_name(x, t);          // (the voice plays no machine now)
    else t.s(b);
    t.c(' ');
  }
};

void held(int from, int ev, int side, int n) {
  if (side > 1) return;
  if (ev == 0) {
    if (it->edit_side == side) it->edit_side = -1;
    return;
  }
  if (ev == 2 && n < kScenes) core::scene::set_ab(side ? it->sc.a : n, side ? n : it->sc.b);
  else if (ev != 1) return;
  it->edit_side = side;
  Edit e(from, side);
  if (e.scene() < 0) e.t.s("SET ").c(e.ab()).s(": T1-12");
  else e.t.s("EDIT ").c(e.ab()).s(": SCENE ").d(e.scene() + 1);
  e.send();
}
void turned(int from, const uint8_t* d) {
  Edit e(from, d[2]);
  const int delta = (int8_t)d[5], base = (d[7] | d[8] << 8) & kFaderMax;
  const Tid x = e.target(d[3], d[4]);
  if (!x) return;
  const Scene& s = it->sc.s[e.scene()];
  const int i = Scenes::find(s, x), was = i >= 0 ? s.l[i].v : base;
  const int top = kind_of(x) == kV ? (int)kVoiceTop : 127;
  int v;
  if (modsvc::override_only(x)) {                       // a list: an entry a step
    v = (was + 64) / 128 + (delta > 0) - (delta < 0);
    v = (v < 0 ? 0 : v > top ? top : v) * 128;
  } else {
    v = was + delta * (d[6] ? 8 : 128);
    const int most = top * 128 + 127 > kFaderMax ? kFaderMax : top * 128 + 127;
    v = v < 0 ? 0 : v > most ? most : v;
  }
  if (!core::scene::lock(e.scene(), x, (uint16_t)v)) return (void)e.say("SCENE FULL");
  const int now = (v + 64) / 128, kit = (base + 64) / 128;
  e.label(x), e.t.d(now).c(' ').c(now > kit ? '>' : now < kit ? '<' : '=').d(kit);
  e.send();
}
void pushed(int from, const uint8_t* d) {
  Edit e(from, d[2]);
  if (const Tid x = e.target(d[3], d[4])) e.label(x), e.say(core::scene::unlock(e.scene(), x) ? "CLR" : "NONE");
}
}  // namespace scene_edit

namespace {
bool Mod::edit_msg(int from, const uint8_t* d, int n) {
  if (d[1] == 'E' && n >= 5) return scene_edit::held(from, d[2], d[3], d[4]), true;
  if (d[1] == 'T' && n >= 9 && d[2] <= 1) return scene_edit::turned(from, d), true;
  if (d[1] == 'X' && n >= 5 && d[2] <= 1) return scene_edit::pushed(from, d), true;
  return false;
}
}  // namespace

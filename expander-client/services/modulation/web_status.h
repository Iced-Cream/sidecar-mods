// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/web_status.h - what the web page's Modulation, Mixer, Master FX, Send FX and Sidechain read and say
// (../../web/README.md, "The channel"): the members lfo, ins and fx of upstream's status, the topic "levels" and "spectrum" (spectrum.h), and the lines
// lfo=, ins=C:sc:... and killfx. In place of sidecar-firmware ace19d7's core/lfo.cpp, core/fx/insert.cpp, master.cpp and out.cpp
// json() and command(), pi/engine/kernel.cpp's "fx" and pi/engine/ws_topics.h levels(). Included at the end of
// modulation_svc.cpp, after fx_view.h.
//
// Where and how often: in the service's step, only while a page is open. Once a second, and 40 and 250 ms after a line of
// the page's own, the three members are made, a few texts a step, each sent when it is another than the last. The levels come
// as often as the page asks (40 ms at most): each time the effects' services are asked for their peaks (../common/meters.h),
// whose answers the touchscreen's view gets too.
//
// Different from upstream: the sends are BOX RETURN's levels as they are set; a user slot goes by its number; "dec" and
// "open" of a voice's OUT, which the page does not read, are left out.
#pragma once

namespace {
const char* const kWebTopics[] = {"levels", "spectrum"};
constexpr uint32_t kWebMs = 1000, kLevelsMs = 40;

Text& quoted(Text& o, const char* s) {
  o.c('"');
  for (; *s; ++s) o.c(*s == '"' || *s == '\\' || (uint8_t)*s < 0x20 || (uint8_t)*s > 0x7E ? '_' : *s);
  return o.c('"');
}
template <class F>
Text& numbers(Text& o, int n, F f) {            // [f(0),f(1)..]
  for (int k = 0; k < n; ++k) o.c(k ? ',' : '[').d(f(k));
  return o.c(']');
}
template <class F>
Text& words(Text& o, int n, F f) {
  for (int k = 0; k < n; ++k) quoted(o.c(k ? ',' : '['), f(k));
  return o.c(']');
}
const char* send_type_name(int t, char* b, int cap) {
  Text o(b, cap);
  if (const char* n = send_names::builtin(t)) o.s(n);
  else if (t >= send_names::kFirstUser) o.s("UFX").d(t - send_names::kFirstUser + 1);
  else o.c('?');
  return b;
}
int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : upper(c) >= 'A' && upper(c) <= 'F' ? upper(c) - 'A' + 10 : -1; }
}  // namespace

void Mod::web_init() { show_web.topics.init(kWebTopics), show_web.part = -1, show_web.spec.init(); }

// ---- lfo
bool Mod::lfo_piece(Text& o) {
  WebShow& w = show_web;
  const int i = w.at++;
  if (!i) o.s("{\"lfo\":{\"n\":").d(kLfos).s(",\"pt\":1,\"kit\":").d(kit + 1).s(",\"full\":0,\"trk\":").d(selected).s(",\"l\":[");
  const LfoSet& s = lfo.set[i];
  const Kind k = kind_of(s.t);
  const int np = Lfos::params(k);
  // a voice's Ps by the machine it plays, "-" one that has no name for it
  const uint32_t used = k == kV ? voice_used(index_of(s.t)) : 0;
  const bool there = k == kV && voice_plays(index_of(s.t));
  char b[12];
  const auto label = [&](int p) -> const char* {
    if (k != kV) return core::mod::param_label(tid(k, index_of(s.t), p), b, sizeof b);
    if (there && used >> p & 1) voice_name(index_of(s.t), p, b, 5);
    else Text(b, sizeof b).c('-');
    return b;
  };
  char t[8];
  Text target(t, sizeof t);
  if (s.t) prefix_name(s.t, target);
  else target.s("OFF");
  quoted(o.s(i ? ",{\"tgt\":" : "{\"tgt\":"), t).s(",\"par\":").d(s.t ? param_of(s.t) : 0).s(",\"pn\":");
  quoted(o, s.t ? label(param_of(s.t)) : "-").s(",\"np\":").d(np).s(",\"wav\":").d(s.wave).s(",\"rate\":").d(s.rate).s(",\"rn\":");
  core::lfo::rate_name(core::lfo::get(i), b, sizeof b);
  quoted(o, b).s(",\"sync\":").d(s.sync).s(",\"trig\":").d(s.retrig).s(",\"dep\":").d(s.depth).s(",\"base\":64,\"des\":\"");
  for (int q = 0; q < kSteps; ++q) {
    static const char* const kHex = "0123456789abcdef";
    const int v = s.step[q] + 64;
    o.c(kHex[v >> 4 & 15]).c(kHex[v & 15]).c(kHex[s.shape[q] & 15]);
  }
  o.s("\",\"ph\":").d(s.t ? (int)(lfo.run[i].ph * 1000) : 0);
  if (np) words(o.s(",\"pns\":"), np, label);
  o.c('}');
  if (i < kLfos - 1) return false;
  o.s("]}}");
  return true;
}

// ---- ins, with the SIDECHAINs, the voices' OUT and the master
bool Mod::ins_piece(Text& o) {
  using namespace core::ins;
  namespace m = core::master;
  constexpr int kShown = kM0;                   // (the master's two are mfx)
  int at = show_web.at++;
  if (at < kShown) {
    const int c = at;
    if (!c) o.s("{\"ins\":{\"kit\":").d(kit + 1).s(",\"route3\":").d(control.route3).s(",\"c\":[");
    quoted(o.s(c ? ",{\"n\":" : "{\"n\":"), chain_name(c)).s(",\"s\":[");
    for (int s = 0; s < core::ins::kSlots; ++s) {
      const int t = control.type[c][s];
      quoted(o.s(s ? ",{\"t\":" : "{\"t\":"), type_name(t)).s(",\"p\":");
      numbers(o, kParams, [&](int k) { return param(c, s, k); }).s(",\"l\":");
      numbers(o, kParams, [&](int k) { return fx_playing(c, 4 * s + k); });
      if (m::send_type(t)) o.s(",\"mix\":").d(m::control.mix[m::slot_index(c, s)]);
      if (t) words(o.s(",\"n4\":"), kParams, [&](int k) { return labels(t).label[k]; });
      o.c('}');
    }
    numbers(o.s("],\"peq\":"), kEqParams, [&](int k) { return eq_param(c, k); });
    numbers(o.s(",\"peql\":"), kEqParams, [&](int k) { return fx_playing(c, 8 + k); });
    if (c < kVoices) {
      numbers(o.s(",\"send\":"), kBuses, [&](int k) { return send_knob(c, k); });
    } else if (c < kBus0 + 2) {
      int b, w;
      chains::filter(c - kBus0, &b, &w);
      o.s(",\"bw\":[").d(b).c(',').d(w).c(']');
    }
    o.c('}');
    return false;
  }
  at -= kShown;
  if (at < kChains) {
    const int c = at, mode = sc_mode(c);
    if (!c) o.s("],\"sc\":[");
    else o.c(',');
    if (!sc_on(c)) return o.s("{\"m\":\"OFF\"}"), false;
    char why[16];
    sc_status(c, why, sizeof why);
    quoted(quoted(o.s("{\"m\":"), core::sc::mode_name(mode)).s(",\"s\":"), core::sc::src_name(sc_src(c)));
    numbers(o.s(",\"p\":"), core::sc::kParams, [&](int k) { return sc_param(c, k); });
    numbers(o.s(",\"l\":"), core::sc::kParams, [&](int k) { return fx_playing(c, 12 + k); });
    words(o.s(",\"n\":"), core::sc::kParams, [&](int k) { return core::sc::label(mode, k); });
    quoted(o.s(",\"st\":"), why).s(",\"mon\":").d(sc_mon(c)).c('}');
    return false;
  }
  at -= kChains;
  if (!at) {
    static const char* const kRoute[] = {"trk", "pre", "post"};
    for (int v = 0; v < kVoices; ++v) {
      int inst = -1;
      for (int t = 0; inst < 0 && t < kTracks; ++t)
        if (kTrackVoice[t] == v) inst = fx.out[t];
      const auto set = [&](int k) {
        const int x = inst < 0 ? -1 : exb_param_value(inst, k);
        return x < 0 ? kOutDef[k] : x >> 7;
      };
      const int r = core::ui::out_route(v);
      quoted(o.s(v ? ",{\"route\":" : "],\"out\":[{\"route\":"), kRoute[r < 3 ? r : 0]).s(",\"lev\":").d(set(0)).s(",\"pan\":").d(set(1)).s(",\"wid\":").d(set(2)).c('}');
    }
    const int gr = show_web.limiter ? (int)(-200.0f * log10f(1.0f - (float)(show_web.limiter < 65500 ? show_web.limiter : 65500) / 65535.0f) + 0.5f) : 0;
    show_web.limiter = 0;
    o.s("],\"mfx\":{\"byp\":").d(m::control.byp).s(",\"src\":").s(m::control.src == m::kMix ? "\"mix\"" : "\"ret\"").s(",\"lev\":").d(m::control.lev);
    o.s(",\"trim\":").d(-(int)m::control.trim).s(",\"gr\":").d(gr / 10).c('.').d(gr % 10).s(",\"on\":").d(m::on()).s(",\"s\":[");
    return false;
  }
  if (--at < m::kSlots) {
    const int c = m::chain(at), s = m::slot(at), t = control.type[c][s];
    quoted(o.s(at ? ",{\"t\":" : "{\"t\":"), type_name(t)).s(",\"p\":");
    numbers(o, kParams, [&](int k) { return param(c, s, k); });
    words(o.s(",\"l\":"), kParams, [&](int k) { return labels(t).label[k]; });
    char b[12];
    words(o.s(",\"v\":"), kParams, [&](int k) -> const char* { return t ? (slot_value_text(c, s, k, param(c, s, k), b, sizeof b), b) : ""; });
    o.s(",\"mix\":").d(m::control.mix[at]).s(",\"pair\":").d(m::pair(at)).s(",\"send\":").d(m::send_type(t)).c('}');
    return false;
  }
  numbers(o.s("],\"peq\":"), kEqParams, [&](int k) { return eq_param(m::kEqChain, k); });
  o.s(",\"fxcap\":").d(m::kFxSlots).s(",\"fxused\":").d(chains::sends()).s(",\"rep\":").d(m::control.known).s(",\"onmain\":").d(m::stems_on_main()).s("}}}");
  return true;
}

// ---- fx
bool Mod::fx_piece(Text& o) {
  o.s("{\"fx\":[");
  for (int k = 0; k < 2; ++k) {
    char b[12];
    quoted(o.s(k ? ",{\"type\":" : "{\"type\":"), send_type_name(core::fx::control.knob[k][0], b, sizeof b)).s(",\"post\":").d(core::fx::control.knob[k][1] >= 64);
    numbers(o.s(",\"send\":"), kTracks, [&](int t) {
      const int v = fx.ret < 0 ? -1 : exb_param_value(fx.ret, kRetSend + 2 * t + k);
      return v < 0 ? 0 : v;
    }).c('}');
  }
  o.s("]}");
  return true;
}

// ---- the levels: {"master":[L,R],"strips":[V1..V8,B1,B2,B3,M]}. A voice's is the louder of its pair and its own track; the
// master's the loudest of all that plays out, as upstream's: the voices, and MASTER while it is there
void Mod::page_meter(int from, const uint8_t* d) {
  const auto u16 = [&](int k) { return d[2 * k] | d[2 * k + 1] << 8; };
  const auto more = [&](int strip, int v) {
    if (uint16_t& p = show_web.peak[strip]; v > p) p = (uint16_t)v;
  };
  const int a = u16(0), b = u16(1), pair = a > b ? a : b;
  for (int k = 0; k < 2; ++k)
    if (from == fx.fx[k]) more(8 + k, pair);
  if (from == fx.bus3) more(10, pair);
  if (from == fx.master) {
    more(11, u16(1));
    if (u16(2) > show_web.limiter) show_web.limiter = (uint16_t)u16(2);
  }
  for (int t = 0; t < kTracks; ++t) {
    if (from != fx.out[t]) continue;
    const int v = kTrackVoice[t], raw = pair / (core::ui::out_route(v) == 2 ? 4 : 2);   // (the pair came by its way's ceiling)
    more(v, raw > u16(2) ? raw : u16(2)), more(11, raw > u16(2) ? raw : u16(2));
  }
}
void Mod::web_levels(uint32_t now) {
  WebShow& w = show_web;
  const uint32_t ms = w.topics.every(0, kLevelsMs, kLevelsMs);
  if (!ms || (now - w.levels_ms < ms && !w.topics.due(0)) || web.busy()) return;
  w.levels_ms = now;
  Text o(w.levels[w.side ^ 1], sizeof w.levels[0]);
  const auto level = [&](int k) {
    const int v = (w.peak[k] * 1000 + 32767) / 65535;
    o.c((char)('0' + v / 1000)).c('.').c((char)('0' + v / 100 % 10)).c((char)('0' + v / 10 % 10)).c((char)('0' + v % 10));
  };
  o.s("{\"master\":["), level(11), o.c(','), level(11), o.s("],\"strips\":[");
  for (int k = 0; k < WebShow::kStrips; ++k) level(k), o.c(k < WebShow::kStrips - 1 ? ',' : ']');
  o.c('}');
  if (w.topics.push(web, 0, o.b, o.n, strcmp(w.levels[0], w.levels[1]) != 0)) w.side ^= 1;
  memset(w.peak, 0, sizeof w.peak);
  for (int inst : fx.out) ask_meters(inst);
  for (int inst : fx.fx) ask_meters(inst);
  ask_meters(fx.bus3), ask_meters(fx.master);
}

// ---- the spectrum (spectrum.h). True: an analysis is under way
bool Mod::web_spectrum(const exb_step* st) {
  Spectrum& s = show_web.spec;
  const uint32_t now = ms(st), every = show_web.topics.every(1, Spectrum::kMs, Spectrum::kMs);
  if (!every || s.strip < 0) return s.at = -1, false;
  if (s.at < 0) {
    if (now - s.ms < every && !show_web.topics.due(1)) return false;
    s.begin(st->frame, now);
    const bool all = s.strip == 11 && fx.master < 0;
    if (s.strip == 11) s.add(fx.master, tap::kPost);
    for (int t = 0; t < kTracks; ++t)
      if (all ? core::ui::out_route(kTrackVoice[t]) == 2 : kTrackVoice[t] == s.strip) s.add(fx.out[t], all ? tap::kPost : tap::kStrip);
    for (int k = 0; k < 2; ++k)
      if (all || s.strip == 8 + k) s.add(fx.fx[k], all ? tap::kPost : tap::kStrip);
    if (s.strip == 10 || (all && core::ins::control.route3)) s.add(fx.bus3, all ? tap::kPost : tap::kStrip);
    s.ask(now);
  } else if (s.at < s.n) {
    s.read();
  } else if (!web.busy()) {                     // (the text may be on its way still)
    int n;
    const char* t = s.whole(&n);
    if (show_web.topics.push(web, 1, t, n, s.news())) s.side ^= 1;
  }
  return s.at >= 0;
}

// ---- the step
bool Mod::web_piece(Text& o) { return show_web.part == WebShow::kLfo ? lfo_piece(o) : show_web.part == WebShow::kIns ? ins_piece(o) : fx_piece(o); }

uint32_t Mod::web_step(const exb_step* st) {
  WebShow& w = show_web;
  const uint32_t now = ms(st);
  if (w.topics.opened()) memset(w.told, 0, sizeof w.told), w.soon_ms = now | 1;   // it is told all
  if (!w.topics.any()) return w.part = -1, ~0u;
  web_levels(now);
  const bool analysing = web_spectrum(st);
  const auto past = [&](uint32_t& at) { return at && (int32_t)(now - at) >= 0 && (at = 0, true); };
  if (w.part < 0 && !web.busy() && (past(w.soon_ms) || past(w.again_ms) || now - w.round_ms >= kWebMs)) w.part = w.at = w.n = 0, w.round_ms = now;
  if (w.part >= 0 && !web.busy()) {             // (the text may be on its way still)
    Text o(w.text + w.n, (int)sizeof w.text - w.n);
    const bool whole = web_piece(o);
    w.n += o.n;
    if (o.cut) w.part = -1;                     // (does not happen: test_console.py has the fullest kit)
    else if (whole) {
      const uint32_t h = hash(w.text, (size_t)w.n);
      if (h != w.told[w.part] && web.push(0, "status", w.text, w.n)) w.told[w.part] = h;
      w.at = w.n = 0;
      if (++w.part == WebShow::kPartCount) w.part = -1;
    }
  }
  if (w.part >= 0 || analysing) return 500;
  const uint32_t ms = w.topics.every(0, kLevelsMs, kLevelsMs), bands = w.spec.strip < 0 ? 0 : w.topics.every(1, Spectrum::kMs, Spectrum::kMs);
  if (bands && (!ms || bands < ms)) return bands * 1000;
  return (ms ? ms : w.soon_ms || w.again_ms ? 40 : 250) * 1000;
}

// ---- lfo=N:KEY:VALUE, N 1..26 or T1A..T12B, FXA, FXB; "lfo" alone: what is on
void Mod::lfo_line(int from, const char* l, int size, Text& o) {
  const SceneLine x(size > 4 ? l + 4 : l, size > 4 ? size - 4 : 0);
  const auto name = [&](int i, Text& t) {
    if (i < 24) t.c('T').d(i / 2 + 1);
    else t.s("FX");
    t.c("AB"[i & 1]);
  };
  const auto say_one = [&](int i, Text& t) {
    const LfoSet& s = lfo.set[i];
    char b[12];
    name(i, t);
    if (!s.t) return (void)t.s(" OFF");
    prefix_name(s.t, t.c(' '));
    t.c(' ').s(core::mod::param_label(s.t, b, sizeof b)).c(' ').s(core::lfo::wave_name(s.wave));
    core::lfo::rate_name(core::lfo::get(i), b, sizeof b);
    t.c(' ').s(b).c(' ').s(core::lfo::retrig_name(s.retrig)).c(' ').sign(s.depth);
  };
  if (size == 3) {
    o.s("lfo:");
    bool any = false;
    char* const start = o.b;
    for (int i = 0; i < kLfos; ++i) {
      if (!lfo.set[i].t) continue;
      char one[64];
      Text t(one, sizeof one);
      say_one(i, t);
      if (o.n + 2 + t.n > kLineMax) say(from, o), o = Text(start, kLineMax + 1), o.s("lfo:"), any = false;
      o.s(any ? ", " : " ").s(one), any = true;
    }
    if (!any) o.s(" all off");
    return say(from, o);
  }
  int i = -1, v = 0;
  if (x.dec(0, 1, kLfos, &v)) i = v - 1;
  for (int k = 0; i < 0 && k < kLfos; ++k) {
    char b[6];
    Text t(b, sizeof b);
    name(k, t);
    if (x.is(0, b)) i = k;
  }
  bool ok = false;
  const auto value = [&](int f, int lo, int hi) { return f < x.n && number(x.f[f], x.len[f], lo, hi, &v, true); };
  const auto held = [&](int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; };
  if (i >= 0) {
    LfoSet s = lfo.set[i];
    if (x.is(1, "off")) {
      s.t = 0, ok = true;
    } else if (x.is(1, "tgt") && x.n == 3) {
      int t = x.is(2, "OFF") ? 0 : -1;
      for (int k = 1; t < 0 && k < core::lfo::kTRt; ++k) {
        char b[8];
        Text n(b, sizeof b);
        prefix_name(lfo_tid(k, 0), n);
        if (x.is(2, b)) t = k;
      }
      if (t < 0 && x.dec(2, 0, core::lfo::kTRt - 1, &v)) t = v;
      ok = t >= 0;
      if (ok && t != lfo_target(s.t)) {         // upstream's landing: a voice's P2 where its machine has one, else its first
        const uint32_t used = is_voice(t) ? voice_used(t - core::lfo::kTVoice) : 0;
        s.t = lfo_tid(t, is_voice(t) ? (used >> 1 & 1 ? 1 : nth_param(used, 0)) : t < core::lfo::kTIns ? 0 : 1);
      }
    } else if (x.is(1, "par")) {
      if ((ok = s.t && value(2, 0, 127))) s.t = tid(kind_of(s.t), index_of(s.t), held(0, Lfos::params(kind_of(s.t)) - 1));
    } else if (x.is(1, "wav")) {
      if ((ok = value(2, 0, kWaves - 1))) s.wave = (uint8_t)v;
    } else if (x.is(1, "rate")) {
      if ((ok = value(2, -999, 999))) s.rate = (uint8_t)held(0, s.sync ? kDivs - 1 : kFreeRates - 1);
    } else if (x.is(1, "sync")) {
      if ((ok = value(2, 0, 1)) && v != s.sync) s.sync = (uint8_t)v, s.rate = v ? 8 : 64;   // 1/4, about 0.6 Hz
    } else if (x.is(1, "trig")) {
      if ((ok = value(2, 0, kRetrigs - 1))) s.retrig = (uint8_t)v;
    } else if (x.is(1, "dep")) {
      if ((ok = value(2, -999, 999))) s.depth = (int8_t)held(-64, 63);
    } else if (x.is(1, "st") && value(2, 0, kSteps - 1)) {   // st:I:V:S
      const int k = v;
      if ((ok = value(3, -999, 999))) s.step[k] = (int8_t)held(-64, 63);
      if (ok && x.n > 4 && (ok = value(4, 0, kShapes - 1))) s.shape[k] = (uint8_t)v;
    } else if (x.is(1, "des") && x.n == 3 && x.len[2] >= 3 * kSteps) {
      ok = true;
      for (int k = 0; k < 3 * kSteps; ++k) ok &= hex(x.f[2][k]) >= 0;
      for (int k = 0; ok && k < kSteps; ++k) {
        const char* const h = x.f[2] + 3 * k;
        const int y = hex(h[0]) << 4 | hex(h[1]);
        s.step[k] = (int8_t)(y > 127 ? 63 : y - 64), s.shape[k] = (uint8_t)(hex(h[2]) % kShapes);
      }
    } else if (x.is(1, "pre")) {
      static const char* const kPre[kPresets] = {"ramp", "tri", "steps", "rnd"};
      for (int k = 0; !ok && k < kPresets; ++k)
        if (x.is(2, kPre[k])) Lfos::preset(&s, k, next_seed()), s.wave = kDesign, ok = true;
    }
    const LfoSet was = lfo.set[i];
    ok = ok && lfo.put(i, s, tp);
    if (ok && memcmp(&was, &lfo.set[i], sizeof was)) lfo_dirty = true, pages::changed();
  }
  if (!ok) cannot(o, "lfo", l, size, "lfo=N:tgt:V1|FX1|..|par|wav|rate|sync|trig|dep:V | st:I:V:S | des:HEX | pre:NAME | off");
  else say_one(i, o.s("lfo: "));
  say(from, o);
}

// ---- ins=C:sc:mode:pump|duck|off | src:NAME | p1..p6:V | mon:on|off|renew | off
bool Mod::sc_line(const SceneLine& x, int c, Text& o) {
  using namespace core::ins;
  namespace sc = core::sc;
  const uint32_t now = (uint32_t)(exb_now() / 1000);
  int v = 0;
  if (x.is(2, "off")) {
    set_sc_mode(c, sc::kOff);
  } else if (x.is(2, "mode")) {
    int m = 0;
    while (m < sc::kModes && !x.is(3, sc::mode_name(m))) ++m;
    if (m == sc::kModes) return false;
    set_sc_mode(c, m);
  } else if (x.is(2, "src")) {
    int s = 0;
    while (s < sc::kSrcs && !x.is(3, sc::src_name(s))) ++s;
    if (s == sc::kSrcs) return false;
    set_sc_src(c, s);
  } else if (x.is(2, "mon")) {                  // (the page's own: it ends 3 s after the last of these)
    const bool on = x.is(3, "on") || x.is(3, "1");
    if (x.is(3, "renew")) chains::renew_mon(c, now);
    else if (on || x.is(3, "off") || x.is(3, "0")) chains::lease_mon(c, on, now);
    else return false;
  } else {
    int k = 0;
    for (; k < sc::kParams; ++k)
      if (const char name[3] = {'p', (char)('1' + k), 0}; x.is(2, name)) break;
    if (k == sc::kParams || !x.dec(3, 0, 127, &v)) return false;
    set_sc_param(c, k, v), fx_edited(tid(kIns, c, 12 + k));
  }
  pages::changed();
  char why[16];
  sc_status(c, why, sizeof why);
  o.s("ins: ").s(chain_name(c)).s(" SIDECHAIN ").s(sc::mode_name(sc_mode(c)));
  if (!sc_on(c)) return true;
  o.s(" src ").s(sc::src_name(sc_src(c)));
  for (int k = 0; k < sc::kParams; ++k) {
    char b[12];
    sc_value_text(sc_mode(c), k, sc_param(c, k), b, sizeof b);
    o.c(' ').s(sc::label(sc_mode(c), k)).c(' ').s(b);
  }
  o.s(" (").s(why).c(')').s(sc_mon(c) ? " MON" : "");
  return true;
}

// Every tail of the effects ends (upstream's all_sound_off: a burst is one). The voices play on, as on 0.5.3 with a Rytm that
// has the mod. A track's INSERT has none of the send TYPEs, so nothing of it is ended
void Mod::kill_fx(uint32_t now) {
  const bool again = killed_ms && now - killed_ms < 100;
  killed_ms = now | 1;
  const uint8_t m = 1;
  const int all[4] = {fx.fx[0], fx.fx[1], fx.bus3, fx.master};
  for (int inst : all)
    if (!again && inst >= 0) exb_send(inst, EXB_EV_MSG, 0, 0, &m, 1, 0);
}

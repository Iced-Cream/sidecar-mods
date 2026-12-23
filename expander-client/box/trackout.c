/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/trackout.c - Track OUT on the Rytm (port plan WP4.3), included by sidecar.c after sendfx.c.
 *
 * Where a Sidecar track plays: OUT (TRK, PRE or POST) with LEV, PAN and WID, as upstream 0.5.3's INSERT OUT view
 * (sidecar-firmware core/ui/page_ins.cpp, core/fx/out.h). Upstream mixed on the Pi and kept the values in the Pi's own
 * kit file; here:
 *
 *   - the values are the kit's, one set a voice as upstream's (RS and CP share one, MT and HT, CH and OH, CY and CB);
 *   - each track on a Sidecar machine has its own TRACK OUT service (services/README.md "TRACK OUT"), after its voice
 *     group. TRK needs it as much as PRE and POST: it holds the voice gain and the track's limit;
 *   - OUT is only routes, re-aimed: the runtime's ramp takes the place of upstream's crossfade;
 *   - the core's track mute gates every route a track leaves by, its feed for the send FX too (xr_outs);
 *   - the page is drawn here and opens on UP + AMP, as upstream's.
 */
#include <analog-rytm-mk2/load.h>
#include <analog-rytm-mk2/screen.h>
#include "xb_screen.h"

/* --- the kit's values ---------------------------------------------------------------------------------------------
 * The kit's 55 spare bits are the send FX's, so these are in the project's extension: they stay with the kit in its project
 * and read as their defaults after a SysEx dump or a move to another project. */
#define TRK_VOICES 8                                    /* BD SD RS/CP BT LT MT/HT CH/OH CY/CB: the profile's voice units */
enum { TRK_OUT, TRK_LEV, TRK_PAN, TRK_WID, TRK_FIELDS };
enum { OUT_TRK, OUT_PRE, OUT_POST, OUT_COUNT };
#ifndef SC_HOST
STORE_FIELD(trk_out); STORE_FIELD(trk_lev); STORE_FIELD(trk_pan); STORE_FIELD(trk_wid);
#define TRK_FIELD(sym) STORE(sym)
#define TRK_GET(field, kit, v) core_store_get_at((field), (kit), 0, (unsigned)(v))
#define TRK_SET(field, kit, v, x) core_store_set_at((field), (kit), 0, (unsigned)(v), (unsigned)(x))
#endif
static const unsigned trk_field[TRK_FIELDS] = { TRK_FIELD(trk_out), TRK_FIELD(trk_lev), TRK_FIELD(trk_pan),
                                                TRK_FIELD(trk_wid) };
/* the voice each track plays through, as expander-core's xr.c has it */
static const uint8_t trk_voice[XR_TRACKS] = { 0, 1, 2, 2, 3, 4, 5, 5, 6, 6, 7, 7 };
static const char trk_name[TRK_VOICES][6] = { "BD", "SD", "RS/CP", "BT", "LT", "MT/HT", "CH/OH", "CY/CB" };

static int trk_value(void *kit, int voice, int f) {
  int v = kit ? (int)TRK_GET(trk_field[f], kit, voice) : f == TRK_OUT ? OUT_TRK : f == TRK_LEV ? 100 : 64;
  return f == TRK_OUT && v >= OUT_COUNT ? OUT_TRK : v;
}

/* --- the link: a request and six routes a track --------------------------------------------------------------------- */

/* the service's ports and parameters */
#define TRK_IN_L 0
#define TRK_IN_R 1
#define TRK_P_TRK 0
#define TRK_P_L 1
#define TRK_P_R 2
#define TRK_P_FEED 3
#define TRK_NPARAM 3                                    /* LEV PAN WID, 0..127 x 128 */
#define TRK_OUT_ST 16                                   /* the machines' own switch: 1 renders in stereo */
#define TRK_CH_VOICE 4                                  /* the box's outs: MAIN L/R, FX L/R, then the eight voice inputs */
#define TRK_DRY_GAIN 2867                               /* the voice gain, 0.35 of XW_GAIN_UNITY, when no service applies it */

static struct {
  uint16_t group;                                       /* the track's voice group, XW_NONE14 while it has none */
  uint16_t inst;                                        /* its TRACK OUT, XW_NONE14 while it has none */
  uint16_t member;                                      /* the playing machine instance that was told OUT ST */
  uint8_t st;                                           /* what it was told */
  uint8_t due;                                          /* send LEV, PAN and WID again */
  uint8_t out;                                          /* the OUT that plays: PRE and POST need BOX RETURN */
  uint16_t sent[TRK_NPARAM];
} trk[XR_TRACKS];

static struct xl_part trk_part[XR_TRACKS] = {
  { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 },
  { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 },
  { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 } };
static uint16_t trk_count[XR_TRACKS], trk_first[XR_TRACKS];
/* ranked with its voice: one is no use without the other */
#define TRK_REQ_INIT(t) { .rank = SC_RANK_TRACK + (t), .nparts = 1, .control = XL_NONE, .parts = &trk_part[t], \
                          .g_count = &trk_count[t], .g_first = &trk_first[t], .g_group = XW_NONE14 }

static void trk_route(int n, int on, struct xw_end src, struct xw_end dst) {
  struct xl_route *r = &sc_routes[n];
  uint8_t flags = on ? XL_RT_ON : 0;                    /* never XL_RT_INSERT: dropped, it would pass 9 dB too loud */
  if (r->flags == flags && (!on || (r->src.kind == src.kind && r->src.id == src.id && r->src.port == src.port &&
                                    r->dst.kind == dst.kind && r->dst.id == dst.id && r->dst.port == dst.port)))
    return;
  r->src = src;
  r->dst = dst;
  r->flags = flags;
  xl_route(&xb_link, sc_decl.place, (uint16_t)n);
}

/* Track t's routes: the group into the service, and the service out by OUT. With the service refused (no room, or a Pi
   that lacks it) the voice goes straight to its track at the voice gain; while it is still asked for, nothing plays. */
static void trk_routes(int t) {
  uint16_t g = trk[t].group, i = trk[t].inst, ret = xr_return();
  int dry = i == XW_NONE14 && ((sc_reqs[TRK_REQ + t].st & XL_REQ_NOITEM) ||
                               ((sc_reqs[TRK_REQ + t].st & (XL_REQ_GRANTED | XL_REQ_DUE | XL_REQ_ASKING)) == XL_REQ_GRANTED));
  int up = g != XW_NONE14 && i != XW_NONE14, off = trk[t].out != OUT_TRK, n = TRK_ROUTE_OUT(t);
  uint8_t unit = trk_voice[t], port = trk[t].out == OUT_PRE ? XR_RET_PRE : XR_RET_POST;
  struct xw_end gl = { 1, g, 0 }, gr = { 1, g, 1 }, il = { 1, i, TRK_IN_L }, ir = { 1, i, TRK_IN_R };
  struct xw_end trk_o = { 1, i, TRK_P_TRK }, l = { 1, i, TRK_P_L }, r = { 1, i, TRK_P_R }, feed = { 1, i, TRK_P_FEED };
  struct xw_end voice = { 0, (uint16_t)(TRK_CH_VOICE + unit), 0 };
  struct xw_end rl = { 1, ret, port }, rr = { 1, ret, (uint8_t)(port + 1) }, stem = { 1, ret, (uint8_t)(XR_RET_STEM + unit) };
  dry = dry && g != XW_NONE14;
  if (up || dry) xr_outs(sc_decl.place, t, (uint16_t)n, 3, dry ? TRK_DRY_GAIN : XW_GAIN_UNITY);   /* the gains, before they go on */
  sc_routes[TRK_ROUTE_IN_L(t)].gain = sc_routes[TRK_ROUTE_IN_R(t)].gain = XW_GAIN_UNITY;
  trk_route(TRK_ROUTE_IN_L(t), up, gl, il);
  trk_route(TRK_ROUTE_IN_R(t), up, gr, ir);
  if (dry) trk_route(n, 1, gl, voice);
  else trk_route(n, up, off ? l : trk_o, off ? rl : voice);
  trk_route(n + 1, up && off, r, rr);
  trk_route(n + 2, up && off, feed, stem);
}

static int trk_param(uint16_t inst, uint16_t first, int n, const uint16_t *v) {
  uint8_t out[32];
  struct xw_box_param m = { inst, XW_NONE14, first, (uint8_t)n, v };
  return xl_send(&xb_link, out, xw_enc_box_param(out, sizeof out, &m));
}

/* Track t as the kit and the grants have it now. A send the ring refuses is tried again at the next tick. */
static void trk_track(int t, void *kit) {
  struct xl_req *voice = &sc_reqs[t], *r = &sc_reqs[TRK_REQ + t];
  int v = trk_voice[t], k, change = trk[t].due;
  uint16_t w[TRK_NPARAM], member = XW_NONE14;
  uint8_t owner, st;
  if (!(voice->st & XL_REQ_ON)) {                       /* no Sidecar machine on it */
    if (!(r->st & XL_REQ_ON)) return;
    trk[t].group = trk[t].inst = trk[t].member = XW_NONE14;
    trk_routes(t);
    xl_release(&xb_link, sc_decl.place, (uint8_t)(TRK_REQ + t));
    return;
  }
  if (!(r->st & XL_REQ_ON)) {
    trk[t].inst = trk[t].member = XW_NONE14;
    r->st |= XL_REQ_ON | XL_REQ_DUE;
    xl_request(&xb_link, sc_decl.place, (uint8_t)(TRK_REQ + t));
  }
  if (!(voice->st & XL_REQ_GRANTED)) trk[t].group = XW_NONE14;
  else if (!(voice->st & (XL_REQ_DUE | XL_REQ_ASKING))) trk[t].group = voice->g_group;   /* else: keep what plays */
  if (usr_quiet(t)) trk[t].group = XW_NONE14;           /* a user slot with nothing to play: users.c */
  trk[t].out = (uint8_t)(xr_return() == XW_NONE14 || trk[t].inst == XW_NONE14 ? OUT_TRK : trk_value(kit, v, TRK_OUT));
  trk_routes(t);
  if (xl_state(&xb_link) != XL_OPEN) return;
  if (trk[t].inst != XW_NONE14) {
    for (k = 0; k < TRK_NPARAM; k++) {
      w[k] = (uint16_t)(trk_value(kit, v, TRK_LEV + k) << 7);
      change |= w[k] != trk[t].sent[k];
    }
    if (change && trk_param(trk[t].inst, 0, TRK_NPARAM, w)) {
      for (k = 0; k < TRK_NPARAM; k++) trk[t].sent[k] = w[k];
      trk[t].due = 0;
    }
  }
  if (!xr_track(t, &member, &owner) || owner != sc_decl.place) return;
  st = trk[t].out != OUT_TRK;
  if (member != XW_NONE14 && (member != trk[t].member || st != trk[t].st)) {
    uint16_t on = st ? 16383 : 0;                       /* a switch of the machine services: on from 8192 */
    if (trk_param(member, TRK_OUT_ST, 1, &on)) { trk[t].member = member; trk[t].st = st; }
  }
}

/* A GRANT for a track's voice (req 0..11) or its service. */
static void trk_grant(int t, int service) {
  const struct xl_req *r = &sc_reqs[TRK_REQ + t];
  if (service) {
    uint16_t inst = (r->st & XL_REQ_GRANTED) && trk_count[t] ? trk_first[t] : XW_NONE14;
    if (inst != trk[t].inst || !(r->g_flags & 1)) trk[t].due = 1;   /* another instance, or not KEPT */
    trk[t].inst = inst;
  } else if (!(sc_reqs[t].g_flags & 1)) trk[t].member = XW_NONE14;
  trk_track(t, SFX_AUDIO_KIT());
}
/* every value again: after a replay */
static void trk_again(void) {
  int t;
  for (t = 0; t < XR_TRACKS; t++) { trk[t].due = 1; trk[t].member = XW_NONE14; }
}

/* --- the page: INSERT OUT -------------------------------------------------------------------------------------------
 * Drawn as 0.5.3's view. A OUT, B LEV, C PAN, D WID; E is DEC on DSP SAMPLE only, a machine this mod does not have yet.
 * It shows the selected track's voice, and the last drum track's while the FX track is selected. */
#define TRK_REST 450                                    /* 300 ms of blocks: OUT's first report after a rest steps at once */
#define TRK_GAP 90                                      /* 60 ms between two steps */
#define TRK_COUNTS 6                                    /* counts a step */
#define TRK_DETENT 3                                    /* counts past PAN's centre before it leaves it */
#define TRK_DETENT_IDLE 2250                            /* 1.5 s: the detent holds again from the centre */
static struct {
  uint8_t track;                                        /* the drum track shown */
  int8_t touched;                                       /* the last knob turned, -1 none: the bottom bar */
  int8_t dir;
  int16_t counts, detent;
  uint32_t turned, stepped, held;
  uint32_t shown;                                       /* what the page showed when it was last drawn */
} trk_pg = { .touched = -1 };
static uint32_t trk_bits[256], trk_bmp[(CORE_BITMAP_SIZE + 3) / 4 + 1];
#define TRK_PX ((uint8_t *)trk_bits)

static void trk_flip(int x0, int y0, int w, int h) {    /* a box of the glass, y from the top */
  int x, y;
  for (x = x0; x < x0 + w; x++)
    for (y = y0; y < y0 + h; y++) TRK_PX[x * 8 + (y >> 3)] ^= (uint8_t)(0x80u >> (y & 7));
}
static void trk_text(int font, int x, int y, int align, const char *s) {
  core_text_draw(trk_bmp, font, x, 64 - core_font_height(font) - y, align, s);
}
static void trk_label(char *buf, int f, int v) {
  static const char out[OUT_COUNT][5] = { "TRK", "PRE", "POST" };
  if (f == TRK_OUT) sc_put(buf, out[v]);
  else if (f != TRK_PAN) sc_num(buf, 0, v, 1);
  else if (v == 64) sc_put(buf, "C");
  else { buf[0] = v < 64 ? 'L' : 'R'; sc_num(buf, 1, v < 64 ? 64 - v : v - 64, 1); }
}

static void trk_draw(void *bmp) {
  static const char label[TRK_FIELDS][4] = { "OUT", "LEV", "PAN", "WID" };
  void *kit = core_current_kit_item();
  int voice = trk_voice[trk_pg.track], out = trk_value(kit, voice, TRK_OUT), e, k, v = -1;
  uint32_t *to = *(uint32_t **)((uint8_t *)bmp + 16);
  char s[24];
  for (k = 0; k < 256; k++) trk_bits[k] = 0;
  core_bitmap_init(trk_bmp, 128, 64, trk_bits, 0);
  trk_text(CORE_FONT_MAIN, 2, 2, CORE_ALIGN_LEFT, "INSERT OUT");
  trk_text(CORE_FONT_MAIN, 126, 2, CORE_ALIGN_RIGHT, trk_name[voice]);
  trk_flip(0, 0, 128, 9);
  trk_text(CORE_FONT_LIST, 64, 16, CORE_ALIGN_CENTRE,
           out == OUT_TRK ? "THROUGH THE RYTM'S TRACK" : "RYTM FLTR AMP DEL REV OFF");
  for (e = 0; e < 8; e++) {
    int x = 16 + 32 * (e & 3), y = e < 4 ? 28 : 43;
    if (e < TRK_FIELDS) trk_label(s, e, trk_value(kit, voice, e));
    else sc_put(s, "-");
    trk_text(CORE_FONT_LIST, x, y, CORE_ALIGN_CENTRE, e < TRK_FIELDS ? label[e] : "-");
    trk_text(CORE_FONT_MAIN, x, y + 6, CORE_ALIGN_CENTRE, s);
  }
  for (k = 0; k < 128; k += 2) trk_flip(k, 41, 1, 1);
  if (trk_pg.touched > TRK_OUT && trk_pg.touched < TRK_FIELDS) {   /* the knob turned: its value, and as a bar */
    const char *n = trk_name[voice];
    char num[8];
    v = trk_value(kit, voice, trk_pg.touched);
    trk_label(num, trk_pg.touched, v);
    for (k = 0; *n; n++) s[k++] = *n;
    s[k++] = ' ';
    for (n = label[trk_pg.touched]; *n; n++) s[k++] = *n;
    s[k++] = ':';
    for (n = num; *n; n++) s[k++] = *n;
    s[k] = 0;
    trk_text(CORE_FONT_LIST, 2, 57, CORE_ALIGN_LEFT, s);
    trk_flip(88, 57, 38, 5);
    trk_flip(89, 58, 36, 3);
    trk_flip(90, 59, (v * 34 + 63) / 127, 1);
  } else
    trk_text(CORE_FONT_LIST, 2, 57, CORE_ALIGN_LEFT, out == OUT_PRE ? "PRE: 2/3, MASTER FX ON" :
             out == OUT_POST ? "POST: 0/1, NOTHING AFTER" : "A: TRK PRE POST  NO: BACK");
  trk_flip(0, 55, 128, 9);
  for (k = 0; k < 256; k++) to[k] = trk_bits[k];
}

/* OUT is a list, paced as upstream's (core/ui/README.md, "List knobs"): -1, 0 or 1 entries for a report */
static int trk_list(int32_t delta) {
  uint32_t now = core_block;
  int8_t dir = delta > 0 ? 1 : -1;
  int rest = now - trk_pg.turned > TRK_REST;
  trk_pg.turned = now;
  if (rest || dir != trk_pg.dir) { trk_pg.counts = 0; trk_pg.dir = dir; }
  if (!rest) {
    trk_pg.counts = (int16_t)(trk_pg.counts + (delta < 0 ? -delta : delta));
    if (trk_pg.counts < TRK_COUNTS || now - trk_pg.stepped < TRK_GAP) return 0;
  }
  trk_pg.counts = 0;
  trk_pg.stepped = now;
  return dir;
}
/* PAN stops on its centre, and leaves it once turned TRK_DETENT counts further; FUNC leaves it at once */
static int trk_pan_turn(int v, int step, int func) {
  uint32_t now = core_block;
  int to = v + step, d;
  if (v != 64) {
    if ((v < 64) == (to < 64) && to != 64) return to;
    trk_pg.detent = 0;
    trk_pg.held = now;
    return 64;
  }
  if (now - trk_pg.held >= TRK_DETENT_IDLE) trk_pg.detent = 0;
  trk_pg.held = now;
  if (func) { trk_pg.detent = 0; return to; }
  d = trk_pg.detent + step;
  trk_pg.detent = (int16_t)d;
  if (d >= -TRK_DETENT && d <= TRK_DETENT) return 64;
  trk_pg.detent = 0;
  return 64 + d + (d > 0 ? -TRK_DETENT : TRK_DETENT);
}

static struct xb_page trk_page;
static void trk_enc(int32_t e, int32_t delta, int32_t func) {
  void *kit = core_current_kit_item();
  int voice = trk_voice[trk_pg.track], v, to, t, top;
  if (!delta || !kit) return;
  trk_pg.touched = (int8_t)e;
  xb_page_redraw(&trk_page);
  if (e < 0 || e >= TRK_FIELDS) return;
  v = trk_value(kit, voice, e);
  top = e == TRK_OUT ? OUT_COUNT - 1 : 127;
  if (delta > 127) delta = 127;
  if (delta < -127) delta = -127;
  to = e == TRK_OUT ? v + trk_list(delta) : e == TRK_PAN ? trk_pan_turn(v, delta * (func ? 8 : 1), func) : v + delta * (func ? 8 : 1);
  to = to < 0 ? 0 : to > top ? top : to;
  if (to == v) return;
  TRK_SET(trk_field[e], kit, voice, to);
  core_project_edited();
  for (t = 0; t < XR_TRACKS; t++) if (trk_voice[t] == voice) trk_track(t, SFX_AUDIO_KIT());
}
static void trk_shown(int32_t on) { if (on) trk_pg.touched = -1; }
/* The keys the page takes and does nothing with, as 0.5.3's mask (sidecar-firmware core/ui/remote.cpp, kCatchKeys): those
 * that open or change a stock screen, which would change unseen under the page. NO is the core's navigation's. The trigs,
 * pads, pad modes, TRK, FUNC and the transport stay stock's. Bits are the Rytm profile's codes. */
#define TRK_K(c) (1u << ((c) & 31))
static const uint32_t trk_keys[4] = {
  TRK_K(16) | 0x3Fu << 21 | TRK_K(27) | TRK_K(28) | TRK_K(29) | TRK_K(30) | TRK_K(31),   /* FX, TRIG..LFO, the arrows, YES */
  0xFFu << (36 - 32) | TRK_K(46) | TRK_K(47) | TRK_K(49),   /* PUSH A..H, SONG, CHAIN, PAGE */
  TRK_K(64) | TRK_K(65) | TRK_K(68) | TRK_K(69),            /* GLOBAL, QPER, SAMPLER, PLAYMODE (without FUNC: stock's) */
};
static struct xb_page trk_page = { .draw = trk_draw, .enc = trk_enc, .shown = trk_shown, .keys = trk_keys, .encs = 0xff };

/* sidecar.c's page and shortcut lists point here. Keys are the Rytm profile's codes (expander-core box/ar2/profile.toml). */
#define TRK_KEY_UP 29
#define TRK_KEY_AMP 25
#define TRK_PAGE { "INSERT OUT", 0, XN_BOX, 0, 0, &trk_page }
#define TRK_SHORTCUT(page) { TRK_KEY_UP, TRK_KEY_AMP, XN_K_OPEN, (page), 0 }

/* ev_tick (UI task, about 20 a second): the kit, the selected track and the machines may have changed */
void trk_tick(void *ctrl);
void trk_tick(void *ctrl) {
  void *kit = SFX_AUDIO_KIT();
  int t = core_current_track(), k;
  uint32_t now;
  (void)ctrl;
  if (t >= 0 && t < XR_TRACKS && t != trk_pg.track) {
    if (trk_voice[t] != trk_voice[trk_pg.track]) trk_pg.touched = -1;
    trk_pg.track = (uint8_t)t;
  }
  if (xb_page_on_top(&trk_page)) {
    now = trk_voice[trk_pg.track];
    for (k = 0; k < TRK_FIELDS; k++) now = now << 7 | (uint32_t)trk_value(core_current_kit_item(), trk_voice[trk_pg.track], k);
    if (now != trk_pg.shown) { trk_pg.shown = now; xb_page_redraw(&trk_page); }
  }
  if (!sc_decl.on) return;
  for (t = 0; t < XR_TRACKS; t++) trk_track(t, kit);
}

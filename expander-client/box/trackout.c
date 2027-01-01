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
 *   - OUT is the service's: it fades between its ports, each with its own route, so a new OUT needs no answer of the Pi's;
 *   - after a kit change a track keeps the old kit's values until its first note in the new one, which they go ahead of, in
 *     the same audio block (decided 2026-12-23; 0.5.3 took them up to 50 ms after the change);
 *   - the core's track mute gates every route a track leaves by, its feeds for the send FX too (xr_outs);
 *   - the page is drawn here and opens on UP + AMP, as upstream's.
 */
#include <analog-rytm-mk2/load.h>
#include <analog-rytm-mk2/seq.h>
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

/* --- the link: a request and nine routes a track ------------------------------------------------------------------- */

/* the service's ports and parameters */
#define TRK_IN_L 0
#define TRK_IN_R 1
#define TRK_P_TRK 0
#define TRK_P_PRE 1                                     /* and 2 */
#define TRK_P_FEED 3
#define TRK_P_POST 4                                    /* and 5 */
#define TRK_NVALUES 4                                   /* LEV PAN WID, 0..127 x 128, and OUT: 1 + OUT_*, or TRK_SHUT */
#define TRK_V_OUT 3
#define TRK_SHUT 4                                      /* no port plays */
#define TRK_NPARAM 5                                    /* and HIT, last: a note starts with these values */
#define TRK_OUT_ST 16                                   /* the machines' own switch: 1 renders in stereo */
#define TRK_CH_VOICE 4                                  /* the box's outs: MAIN L/R, FX L/R, then the eight voice inputs */
#define TRK_DRY_GAIN 2867                               /* the voice gain, 0.35 of XW_GAIN_UNITY, when no service applies it */

#ifndef SC_HOST
#define TRK_AUDIO_KIT() (*(const volatile int32_t *)0x800067b8)   /* the kit the audio side plays */
#define TRK_KIT(k) core_kit_item(k)
#define TRK_HEARD(kit) ((kit) == TRK_KIT(TRK_AUDIO_KIT()))
#define TRK_HANDLE(kit) core_ext_handle(STORE_KIT, (kit), 0)      /* the kit's record of these fields */
#define MD_TRIG(t) (((const volatile int32_t *)0x8000e508u)[t] == 1)   /* track t trigs this block (expander-core's XR_TRIG) */
#endif
#define TRK_KITS 128
#ifndef SC_HOST
static uint8_t *usr_audio_sound(int t) {
  void *kit = TRK_KIT(TRK_AUDIO_KIT());
  return kit ? USR_KIT_SOUND(kit, t) : 0;
}
#endif

/* Contexts: requests, grants and routes are the UI task's. What the services are told is the audio interrupt's alone
   (trk_hit, trk_block), so that a hit's values can go ahead of it; the UI task asks for it with `look`. */
static struct {
  uint16_t group;                                       /* the track's voice group, XW_NONE14 while it has none */
  volatile uint16_t inst;                               /* its TRACK OUT, XW_NONE14 while it has none */
  volatile uint32_t member;                             /* its kit's machine's instances: count << 16 | first, 0 none */
  volatile uint8_t due;                                 /* a fresh service: every value again */
  volatile uint8_t forget;                              /* fresh machine instances: OUT ST again */
  volatile uint8_t adopt;                               /* the audio side's kit counts from now, not from its first note */
  volatile uint8_t look;                                /* a value, a grant or BOX RETURN may have changed */
  uint8_t out;                                          /* the OUT that plays: PRE and POST need BOX RETURN */
  /* the audio interrupt's */
  uint8_t shut, late;                                   /* the track left Sidecar's machines, or is silent; the kit was new at the last block too */
  int16_t kit;                                          /* the kit whose values it has, -1 none yet */
  uint16_t sent[TRK_NVALUES];
  volatile uint8_t news;                                /* a value may have changed inside its record: read them again */
  volatile uint8_t check;                               /* its turn to be read without news: a look does, a note does not */
  uint8_t ret;                                          /* BOX RETURN was there when they were read */
  int16_t knows;                                        /* `sent` is what this kit holds, TRK_UNKNOWN for not so ... */
  uint16_t handle;                                      /* ... while its record is this one (trk_current) */
  struct { uint16_t first; uint8_t n, st; } told[SC_NMACH];   /* the machine instances that know OUT ST; n 0: free */
  uint8_t told_at;
#define TRK_UNKNOWN (-2)
} trk[XR_TRACKS] = { [0 ... XR_TRACKS - 1] = { .inst = XW_NONE14, .knows = TRK_UNKNOWN } };   /* 0 is an instance: another's */

static struct xl_part trk_part[XR_TRACKS] = {
  { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 },
  { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 },
  { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 }, { SC_ITEMS_TRACK_OUT, 1, 1 } };
static uint16_t trk_count[XR_TRACKS], trk_first[XR_TRACKS];
/* ranked with its voice: one is no use without the other */
#define TRK_REQ_INIT(t) { .rank = SC_RANK_TRACK + (t), .nparts = 1, .control = XL_NONE, .parts = &trk_part[t], \
                          .g_count = &trk_count[t], .g_first = &trk_first[t], .g_group = XW_NONE14 }

static void trk_route_as(int n, int on, struct xw_end src, struct xw_end dst, uint8_t flag) {
  struct xl_route *r = &sc_routes[n];
  uint8_t flags = on ? XL_RT_ON | flag : 0;
  if (r->flags == flags && (!on || (r->src.kind == src.kind && r->src.id == src.id && r->src.port == src.port &&
                                    r->dst.kind == dst.kind && r->dst.id == dst.id && r->dst.port == dst.port)))
    return;
  r->src = src;
  r->dst = dst;
  r->flags = flags;
  xl_route(&xb_link, sc_decl.place, (uint16_t)n);
}

/* Never XL_RT_INSERT here: a dropped TRACK OUT would pass 9 dB too loud. The routes out of an INSERT have it (inserts.c) */
static void trk_route(int n, int on, struct xw_end src, struct xw_end dst) { trk_route_as(n, on, src, dst, 0); }

/* The OUTs a voice can come to: those its kits name, a bit each. A route waits for each, since the first note in another
   kit can't wait for one, and only for those, since the box has 128 routes. One kit is read a tick. */
static uint8_t trk_uses[TRK_VOICES], trk_found[TRK_VOICES], trk_scan;
static void trk_look_through(void) {
  void *kit = TRK_KIT(trk_scan);
  int v;
  for (v = 0; kit && v < TRK_VOICES; v++) trk_found[v] |= (uint8_t)(1u << trk_value(kit, v, TRK_OUT));
  if (++trk_scan < TRK_KITS) return;
  trk_scan = 0;
  for (v = 0; v < TRK_VOICES; v++) { trk_uses[v] = trk_found[v]; trk_found[v] = 0; }
}

static uint16_t ins_through(int t, uint16_t g, uint16_t i);   /* inserts.c */
static int ins_open(int t);
static int ins_track(int t, int machine);
static void ins_release(int t), ins_room(int (*machine)(int t)), ins_keys(void), mst_tick(void), bus_tick(void), ins_stage_fresh(int t);
static int ins_stereo(int t, uint8_t st);

/* Track t's routes: the group into the service, through the track's INSERT where it has one, and the service's ports out. With the service refused (no room, or a Pi
   that lacks it) the voice goes straight to its track at the voice gain; while it is still asked for, nothing plays. */
static void trk_routes(int t) {
  uint16_t g = trk[t].group, i = trk[t].inst, ret = xr_return(), stutter = sfx_stutter();
  int dry = i == XW_NONE14 && ((sc_reqs[TRK_REQ + t].st & XL_REQ_NOITEM) ||
                               ((sc_reqs[TRK_REQ + t].st & (XL_REQ_GRANTED | XL_REQ_DUE | XL_REQ_ASKING)) == XL_REQ_GRANTED));
  int up = g != XW_NONE14 && i != XW_NONE14, n = TRK_ROUTE_OUT(t), v = trk_voice[t], k, k_pre, k_post;
  unsigned uses = trk_uses[v] | trk_found[v] | 1u << trk[t].out | 1u << trk_value(core_current_kit_item(), v, TRK_OUT) |
                  1u << trk_value(TRK_KIT(TRK_AUDIO_KIT()), v, TRK_OUT);
  struct xw_end gl = { 1, g, 0 }, gr = { 1, g, 1 }, il = { 1, i, TRK_IN_L }, ir = { 1, i, TRK_IN_R };
  struct xw_end trk_o = { 1, i, TRK_P_TRK }, feed = { 1, i, TRK_P_FEED };
  struct xw_end voice = { 0, (uint16_t)(TRK_CH_VOICE + v), 0 }, stem = { 1, ret, (uint8_t)(XR_RET_STEM + v) },
                stems = { 1, stutter, SFX_STEMS };
  uint16_t x = ins_through(t, g, i);
  int by = (up || (dry && g != XW_NONE14)) && x != XW_NONE14;
  struct xw_end xl = { 1, x, 0 }, xr = { 1, x, 1 };
  dry = dry && g != XW_NONE14;
  k_pre = up && ret != XW_NONE14 && uses >> OUT_PRE & 1;
  k_post = up && ret != XW_NONE14 && uses >> OUT_POST & 1;
  if (up || dry) xr_outs(sc_decl.place, t, (uint16_t)n, TRK_NOUTS, dry ? TRK_DRY_GAIN : XW_GAIN_UNITY);   /* the gains, before they go on */
  sc_routes[TRK_ROUTE_IN_L(t)].gain = sc_routes[TRK_ROUTE_IN_R(t)].gain = XW_GAIN_UNITY;
  sc_routes[INS_ROUTE + 2 * t].gain = sc_routes[INS_ROUTE + 2 * t + 1].gain = XW_GAIN_UNITY;
  if (by && up) {                                       /* its way on is up before the voice goes into it: a tick later ... */
    trk_route_as(INS_ROUTE + 2 * t, 1, xl, il, XL_RT_INSERT);
    trk_route_as(INS_ROUTE + 2 * t + 1, 1, xr, ir, XL_RT_INSERT);
    if (!ins_open(t)) by = 0;
  }
  trk_route(TRK_ROUTE_IN_L(t), up || by, gl, by ? xl : il);
  trk_route(TRK_ROUTE_IN_R(t), up || by, gr, by ? xr : ir);
  if (x == XW_NONE14 || !up) {                                     /* ... and goes once it no longer does */
    trk_route(INS_ROUTE + 2 * t, 0, xl, il);
    trk_route(INS_ROUTE + 2 * t + 1, 0, xr, ir);
  }
  if (dry) trk_route_as(n, 1, by ? xl : gl, voice, by ? XL_RT_INSERT : 0);
  else trk_route(n, up && (ret == XW_NONE14 || uses >> OUT_TRK & 1), trk_o, voice);
  for (k = 0; k < 2; k++) {
    struct xw_end pre = { 1, i, (uint8_t)(TRK_P_PRE + k) }, post = { 1, i, (uint8_t)(TRK_P_POST + k) };
    struct xw_end to_pre = { 1, ret, (uint8_t)(XR_RET_PRE + k) }, to_post = { 1, ret, (uint8_t)(XR_RET_POST + k) };
    trk_route(n + 1 + k, k_pre, pre, to_pre);
    trk_route(n + 4 + k, k_post, post, to_post);
  }
  trk_route(n + 3, k_pre || k_post, feed, stem);
  trk_route(n + 6, (k_pre || k_post) && stutter != XW_NONE14, feed, stems);   /* in the place of the voice's silent stem */
}

static int pl_sequences(int t);                         /* play.c: Play has the track's notes, and no trig comes for them */

static int trk_param(uint16_t inst, uint16_t first, int n, const uint16_t *v) {
  uint8_t out[48];
  struct xw_box_param m = { inst, XW_NONE14, first, (uint8_t)n, v };
  return xl_send(&xb_link, out, xw_enc_box_param(out, sizeof out, &m));
}

/* --- what the services are told: the audio interrupt's --------------------------------------------------------------- */

/* The machine's instances render in stereo or not. 0: a send was refused. */
static int trk_stereo(int t, uint16_t first, uint8_t n, uint8_t st) {
  uint16_t on = st ? 16383 : 0;                         /* a switch of the machine services: on from 8192 */
  int k, i;
  if (trk[t].forget) {
    trk[t].forget = 0;
    for (k = 0; k < SC_NMACH; k++) trk[t].told[k].n = 0;
  }
  if (!n || first == XW_NONE14) return 1;
  for (k = 0; k < SC_NMACH && (!trk[t].told[k].n || trk[t].told[k].first != first); k++) {}
  if (k == SC_NMACH) {
    k = trk[t].told_at;
    trk[t].told_at = (uint8_t)((k + 1) % SC_NMACH);
    trk[t].told[k].n = 0;
  } else if (trk[t].told[k].n >= n && trk[t].told[k].st == st) return 1;
  for (i = 0; i < n; i++) if (!trk_param((uint16_t)(first + i), TRK_OUT_ST, 1, &on)) return 0;
  trk[t].told[k].first = first; trk[t].told[k].n = n; trk[t].told[k].st = st;
  return 1;
}
/* 1: the service has trk[t].kit's values, without reading them, which costs a hit's block 4 % of its time. The core shares
   records and copies one before a write to it, so whatever gives a kit other contents (LOAD, RELOAD KIT, a paste, an undo, a
   SysEx kit) gives it another record in the same moment, ahead of ev_kit's tick; this mod's own writes set `news`; and a
   project's load, where a handle comes to mean another record, has trk_loads. Nothing locks or modulates these fields. */
#define TRK_LOADS 40                                    /* 2 s of ticks past the last item handed over (sc_adopt) */
static volatile uint8_t trk_loads;                      /* ticks for which a load may still be under way */
static int trk_current(int t, void *kit) {
  return trk[t].knows == trk[t].kit && !(trk[t].news | trk[t].due | trk[t].shut | trk_loads) &&
         trk[t].ret == (xr_return() != XW_NONE14) && TRK_HANDLE(kit) == trk[t].handle;
}
/* The values of trk[t].kit, when the service has others. 0: a send was refused. */
static int trk_send(int t, int hit) {
  uint16_t w[TRK_NPARAM], inst = trk[t].inst;
  void *kit = trk[t].kit >= 0 ? TRK_KIT(trk[t].kit) : 0;
  int v = trk_voice[t], k, change = trk[t].due;
  if (kit && inst != XW_NONE14 && (hit || !trk[t].check) && trk_current(t, kit)) return 1;
  trk[t].news = trk[t].check = 0;
  trk[t].knows = TRK_UNKNOWN;                           /* until they are sent */
  trk[t].out = (uint8_t)(xr_return() == XW_NONE14 || inst == XW_NONE14 ? OUT_TRK : trk_value(kit, v, TRK_OUT));
  if (inst == XW_NONE14) return 1;
  for (k = 0; k < TRK_V_OUT; k++) w[k] = (uint16_t)(trk_value(kit, v, TRK_LEV + k) << 7);
  w[TRK_V_OUT] = (uint16_t)(1 + trk[t].out);
  w[TRK_NVALUES] = 1;
  for (k = 0; k < TRK_NVALUES; k++) change |= w[k] != trk[t].sent[k];
  if (change) {
    if (!trk_param(inst, 0, hit ? TRK_NPARAM : TRK_NVALUES, w)) return 0;
    for (k = 0; k < TRK_NVALUES; k++) trk[t].sent[k] = w[k];
    trk[t].due = 0;
  }
  if (kit) {
    trk[t].handle = (uint16_t)TRK_HANDLE(kit);
    trk[t].ret = xr_return() != XW_NONE14;
    trk[t].knows = trk[t].kit;
  }
  return 1;
}
/* No port plays, until trk_adopt opens it with every value. 0: the send was refused. */
static int trk_close(int t) {
  uint16_t none = TRK_SHUT;
  if (!trk_param(trk[t].inst, TRK_V_OUT, 1, &none)) return 0;
  trk[t].sent[TRK_V_OUT] = none;
  trk[t].shut = 1;
  return 1;
}
/* A user slot with nothing to play is shut here and not by its routes, which the UI task would take down after the first
   notes and put up again after the next kit's. Without a service there are only the routes (trk_track). */
static int trk_silent(int t) { return trk[t].inst != XW_NONE14 && usr_quiet_heard(t); }
/* The audio side's kit is the track's from here on. A way out that was shut opens at once, note or not: its first note may
   be a block away. */
static int trk_adopt(int t, int hit, uint16_t first, uint8_t n) {
  trk[t].kit = (int16_t)TRK_AUDIO_KIT();
  if (trk_silent(t)) {
    if ((!trk[t].shut || trk[t].due) && !trk_close(t)) return 0;
    trk[t].adopt = trk[t].late = trk[t].due = 0;
    return 1;
  }
  if (!trk_send(t, hit || trk[t].shut) || !trk_stereo(t, first, n, trk[t].out != OUT_TRK) ||
      !ins_stereo(t, trk[t].out != OUT_TRK)) return 0;
  trk[t].adopt = trk[t].late = trk[t].shut = 0;
  return 1;
}


/* struct xr_mod's `hit`: ahead of a note, or as the track goes to a kit without Sidecar's machines */
static int trk_hit(int t, int on, uint16_t first, uint8_t n) {
  hot.rest = 0;
  if (on) return trk_adopt(t, 1, first, n) ? XR_HIT_DONE : XR_HIT_LATER;
  if (trk[t].inst == XW_NONE14) return XR_HIT_CORE;     /* the voice goes straight to its track, or nowhere */
  return trk_close(t) ? XR_HIT_DONE : XR_HIT_LATER;
}

/* ev_param_block, before the voices' engines: what is not a hit's. At most one track is looked at a block. */
#define TRK_PUT_OFF 8                                   /* blocks, 5 ms */
static int trk_any_trig(void) {
  int t, any = 0;
  for (t = 0; t < XR_TRACKS; t++) any |= MD_TRIG(t);
  return any;
}
#define TRK_STOPPED 1500                                /* a second of blocks */
void trk_block(uint32_t pre);
__attribute__((noinline)) void trk_block(uint32_t pre) {
  static uint8_t at, put_off;
  static uint32_t since;
  int32_t kit = TRK_AUDIO_KIT();
  int k, t, settled, rest = 1;
  if (!pre || !sc_decl.on || xl_state(&xb_link) != XL_OPEN) return;
  if (kit != hot.kit) { hot.kit = kit; since = core_block; hot.rest = 0; }
  if (hot.rest) return;
  /* stopped: the next note may be a keyboard's, which the box does not see */
  settled = !core_transport() && core_block - since > TRK_STOPPED;
  for (k = 0; k < XR_TRACKS; k++) {
    int fresh, mine;
    uint32_t m;
    t = at;
    at = (uint8_t)(at + 1 < XR_TRACKS ? at + 1 : 0);
    if (trk[t].inst == XW_NONE14 && !trk[t].member) continue;
    if (trk[t].shut && (xr_away(t) || (trk_silent(t) && !trk[t].due))) { trk[t].look = rest = 0; continue; }
    fresh = trk[t].shut || trk[t].kit != kit;
    if (!fresh && !trk[t].look) continue;
    /* A new kit's values wait for its first note, unless nothing can ring on: a fresh service; or no trig will come: Play
       sequences the track; or stock gave the track the whole kit at once (LOAD, RELOAD KIT), which shows a block later. */
    mine = trk[t].shut || trk[t].adopt || trk[t].due || trk[t].kit < 0 || settled || pl_sequences(t) || trk[t].late;
    if (fresh && !mine) {
      trk[t].late = !xr_old_kit(t);
      rest = 0;
      continue;
    }
    /* a look that is not a new kit's can wait for a block without a trig, which has the voices' starts to do */
    if (!fresh && !trk[t].adopt && !trk[t].due && put_off < TRK_PUT_OFF && trk_any_trig()) { put_off++; at = (uint8_t)t; return; }
    put_off = 0;
    trk[t].look = 0;
    m = trk[t].member;
    if (!trk_adopt(t, 0, (uint16_t)m, (uint8_t)(m >> 16))) trk[t].look = 1;
    return;
  }
  hot.rest = (uint8_t)rest;
}

/* --- the UI task's side ---------------------------------------------------------------------------------------------- */

/* Track t's requests and routes, as the grants have them now. */
static void trk_track(int t) {
  struct xl_req *voice = &sc_reqs[t], *r = &sc_reqs[TRK_REQ + t];
  uint16_t member = XW_NONE14;
  uint8_t owner;
  int over = ins_track(t, (voice->st & XL_REQ_ON) != 0);
  if (!(voice->st & XL_REQ_ON)) {                       /* no Sidecar machine loaded for it */
    if (!(r->st & XL_REQ_ON)) return;
    trk[t].group = trk[t].inst = XW_NONE14;
    trk[t].member = 0;
    trk[t].kit = -1;
    trk[t].shut = 0;
    trk_routes(t);
    if (over) ins_release(t);
    xl_release(&xb_link, sc_decl.place, (uint8_t)(TRK_REQ + t));
    return;
  }
  if (!(r->st & XL_REQ_ON)) {
    trk[t].inst = XW_NONE14;
    trk[t].forget = 1;
    r->st |= XL_REQ_ON | XL_REQ_DUE;
    xl_request(&xb_link, sc_decl.place, (uint8_t)(TRK_REQ + t));
  }
  if (!(voice->st & XL_REQ_GRANTED)) trk[t].group = XW_NONE14;
  else if (!(voice->st & (XL_REQ_DUE | XL_REQ_ASKING))) trk[t].group = voice->g_group;   /* else: keep what plays */
  if (trk[t].inst == XW_NONE14 && usr_quiet(t)) trk[t].group = XW_NONE14;   /* (with a service: trk_silent) */
  trk_routes(t);
  if (!xr_track(t, &member, &owner) || owner != sc_decl.place || member == XW_NONE14) trk[t].member = 0;
  else trk[t].member = (uint32_t)(voice->g_first[0] == member && voice->g_count[0] ? voice->g_count[0] : 1) << 16 | member;
  trk[t].look = 1;
  hot.rest = 0;
}

static int trk_has(int t) { return (sc_reqs[t].st & XL_REQ_ON) != 0; }   /* a machine of Sidecar's is loaded for it */

/* A GRANT for a track's voice (req 0..11) or its service. */
static void trk_grant(int t, int service) {
  const struct xl_req *r = &sc_reqs[TRK_REQ + t];
  if (service) {
    uint16_t inst = (r->st & XL_REQ_GRANTED) && trk_count[t] ? trk_first[t] : XW_NONE14;
    int again = inst != trk[t].inst || !(r->g_flags & 1);   /* another instance, or not KEPT */
    if (again) trk[t].shut = 0;                         /* it starts open: nothing of the track plays into it yet */
    trk[t].inst = inst;
    if (again) trk[t].due = 1;
    if (again && inst != XW_NONE14) ins_stage_fresh(t);    /* the levels into the buses are Modulation's */
  } else trk[t].forget = 1;                             /* the list of machines changed: a handle may be another's now */
  trk_track(t);
}
/* every value again: after a replay */
static void trk_again(void) {
  int t;
  for (t = 0; t < XR_TRACKS; t++) trk[t].due = trk[t].forget = 1;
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
             out == OUT_POST ? "POST: 0/1, NOTHING AFTER" : "A: TRK PRE POST  YES: BACK");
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

/* A value of the edited kit: from the page here, and from the touchscreen (inserts.c) */
static void trk_set(void *kit, int voice, int f, int to) {
  int t;
  TRK_SET(trk_field[f], kit, voice, to);
  core_project_edited();
  for (t = 0; t < XR_TRACKS; t++)
    if (trk_voice[t] == voice) {
      trk[t].news = 1;
      if (TRK_HEARD(kit)) trk[t].adopt = 1;     /* a knob turned is heard, first note or not */
      trk_track(t);
    }
}
static struct xb_page trk_page;
static void trk_enc(int32_t e, int32_t delta, int32_t func) {
  void *kit = core_current_kit_item();
  int voice = trk_voice[trk_pg.track], v, to, top;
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
  trk_set(kit, voice, e, to);
}
/* names.c's: every voice's four values of a kit, V1..V8 in upstream's order (ins_voice). A bundle's are taken as the page's are */
static void trk_carry(void *kit, uint8_t *v, int set) {
  static const uint8_t of[TRK_VOICES] = { 0, 3, 1, 4, 6, 5, 7, 2 };   /* ins_voice's, the other way round */
  int k, f, t;
  for (k = 0; k < TRK_VOICES * TRK_FIELDS; k++) {
    f = k % TRK_FIELDS;
    if (!set) v[k] = (uint8_t)trk_value(kit, of[k / TRK_FIELDS], f);
    else TRK_SET(trk_field[f], kit, of[k / TRK_FIELDS], f == TRK_OUT && v[k] >= OUT_COUNT ? OUT_TRK : v[k] & 127);
  }
  if (!set) return;
  xb_page_redraw(&trk_page);
  for (t = 0; t < XR_TRACKS; t++) trk[t].news = 1;
  for (t = 0; TRK_HEARD(kit) && t < XR_TRACKS; t++) {
    trk[t].adopt = 1;
    trk_track(t);
  }
}
static void st_alone(const struct xb_page *keep);         /* status.c */
static void trk_shown(int32_t on) {
  if (!on) return;
  trk_pg.touched = -1;
  st_alone(&trk_page);                                  /* UP + AMP alone opens it */
}
/* The keys the page takes and does nothing with but YES, as 0.5.3's mask (sidecar-firmware core/ui/remote.cpp, kCatchKeys): those
 * that open or change a stock screen, which would change unseen under the page. NO is the core's navigation's. The trigs,
 * pads, pad modes, TRK, FUNC and the transport stay stock's. Bits are the Rytm profile's codes. */
#define TRK_K(c) (1u << ((c) & 31))
#define TRK_KEY_YES 31
#define TRK_KEY_NO 32
#define TRK_CODE_INSERT 35                              /* services/common/page_codes.h */
static uint32_t trk_keys[4] = {
  TRK_K(16) | 0x3Fu << 21 | TRK_K(27) | TRK_K(28) | TRK_K(29) | TRK_K(30) | TRK_K(31),   /* FX, TRIG..LFO, the arrows, YES */
  0xFFu << (36 - 32) | TRK_K(46) | TRK_K(47) | TRK_K(49),   /* PUSH A..H, SONG, CHAIN, PAGE */
  TRK_K(64) | TRK_K(65) | TRK_K(68) | TRK_K(69),            /* GLOBAL, QPER, SAMPLER, PLAYMODE (without FUNC: stock's) */
};
static void md_shortcut(uint8_t code);                  /* modulation.c */
static int md_there(void);
/* YES: the INSERT page, as in 0.5.3. NO too where that page opened this one: the core's navigation did not, and closes only its own */
static void trk_key(uint32_t code, uint32_t down) {
  if (!down || (code != TRK_KEY_YES && code != TRK_KEY_NO)) return;
  if (code == TRK_KEY_NO && !md_there()) xb_page_close(&trk_page);   /* no INSERT page to go back to */
  else md_shortcut(TRK_CODE_INSERT);
}
static void trk_closed(void) { trk_keys[1] &= ~TRK_K(TRK_KEY_NO); }
static struct xb_page trk_page = { .draw = trk_draw, .key = trk_key, .enc = trk_enc, .shown = trk_shown, .closed = trk_closed, .keys = trk_keys, .encs = 0xff };
static void trk_page_from_insert(void) {                /* the INSERT page's YES (inserts.c) */
  trk_keys[1] |= TRK_K(TRK_KEY_NO);
  xb_page_open(&trk_page);
}

/* sidecar.c's page and shortcut lists point here. Keys are the Rytm profile's codes (expander-core box/ar2/profile.toml). */
#define TRK_KEY_UP 29
#define TRK_KEY_AMP 25
#define TRK_PAGE { "INSERT OUT", 0, XN_BOX, 0, 0, &trk_page }
#define TRK_SHORTCUT(page) { TRK_KEY_UP, TRK_KEY_AMP, XN_K_OPEN, (page), 0 }

/* ev_tick (UI task, about 20 a second): the kit, the selected track and the machines may have changed */
void trk_tick(void *ctrl);
void trk_tick(void *ctrl) {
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
  if (trk_loads) trk_loads--;
  if (!sc_decl.on) return;
  trk[trk_scan % XR_TRACKS].check = 1;                  /* and every track in turn, should a write ever be missed */
  trk_look_through();
  for (t = 0; t < XR_TRACKS; t++) trk_track(t);
  ins_room(trk_has);
  ins_keys();
  mst_tick();
  bus_tick();
}

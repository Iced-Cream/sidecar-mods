/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/sendfx.c - the send FX on the Rytm (port plan WP4.2), included by sidecar.c.
 *
 * Replaces, for the expander, sidecar-mods a24720d mods/0025-sendfx-report (the kit words and their reports),
 * mods/0029-sendfx-ui (the pages) and mods/0030-fx-in (the FX return on AUDIO IN). What is where:
 *
 *   - AMPLITUDE 2 (AMP pressed again): SFX1 and SFX2, the track's sends, in the sound's index 0 as 0.5.3 kept them, so a
 *     0.5.3 sound keeps its sends. expander-core reads them there and sends them to BOX RETURN; nothing here does.
 *   - SEND FX 1 and 2 (on the FX track, behind DELAY and REVERB): TYPE, ROUT, P2..P5, BASE and WID, one set a slot, as
 *     kit fields of core-ar2's storage. P2..P5 are lockable parameters of the FX track.
 *   - One render service a slot that is not OFF (services: SEND FX), its input the slot's bus of BOX RETURN, its outputs
 *     the box's own FX and MAIN channels, its values as one PARAM of eight whenever one changes.
 *   - 0.5.3's kits and patterns, turned into these fields once as they load.
 *   - The Rytm's delay and reverb return in AUDIO IN's place in the stream to the Pi, when a service asks for it.
 */
#include <analog-rytm-mk2/lock.h>
#include <analog-rytm-mk2/moments.h>
#include <analog-rytm-mk2/obsend.h>
#include <analog-rytm-mk2/pages.h>
#include <analog-rytm-mk2/params.h>

#define SFX_SLOTS 2
#define SFX_P 4                                         /* P2..P5 */

/* --- the kit's fields ------------------------------------------------------------------------------------------------
 * A kit has 55 spare bits beside core's own handle. TYPE (as a 5-bit code), ROUT and P2..P4 of both slots take 54 of
 * them, so they travel with the kit everywhere. P5, BASE and WID are in the project's extension: they stay with the kit in
 * its project, and read as their defaults after a SysEx dump or a move to another project. */
#ifndef SC_HOST
STORE_FIELD(sfx1_type); STORE_FIELD(sfx1_rout); STORE_FIELD(sfx1_base); STORE_FIELD(sfx1_wid);
STORE_FIELD(sfx1_p2); STORE_FIELD(sfx1_p3); STORE_FIELD(sfx1_p4); STORE_FIELD(sfx1_p5);
STORE_FIELD(sfx2_type); STORE_FIELD(sfx2_rout); STORE_FIELD(sfx2_base); STORE_FIELD(sfx2_wid);
STORE_FIELD(sfx2_p2); STORE_FIELD(sfx2_p3); STORE_FIELD(sfx2_p4); STORE_FIELD(sfx2_p5);
#define SFX_FIELD(sym) STORE(sym)
#define SFX_GET(field, kit) core_store_get((field), (kit), 0)
#define SFX_SET(field, kit, v) core_store_set((field), (kit), 0, (unsigned)(v))
#endif
enum { F_TYPE, F_ROUT, F_BASE, F_WID, F_P2, F_COUNT = F_P2 + SFX_P };
static const unsigned sfx_field[SFX_SLOTS][F_COUNT] = {
  { SFX_FIELD(sfx1_type), SFX_FIELD(sfx1_rout), SFX_FIELD(sfx1_base), SFX_FIELD(sfx1_wid),
    SFX_FIELD(sfx1_p2), SFX_FIELD(sfx1_p3), SFX_FIELD(sfx1_p4), SFX_FIELD(sfx1_p5) },
  { SFX_FIELD(sfx2_type), SFX_FIELD(sfx2_rout), SFX_FIELD(sfx2_base), SFX_FIELD(sfx2_wid),
    SFX_FIELD(sfx2_p2), SFX_FIELD(sfx2_p3), SFX_FIELD(sfx2_p4), SFX_FIELD(sfx2_p5) } };

/* --- the effects -----------------------------------------------------------------------------------------------------
 * Upstream's TYPE ids (sidecar-firmware core/fx/send_fx.h, sim/protocol.py SENDFX_TYPES), which the service takes as they
 * are: 0..18 built in, 64..67 the user slots (WP8). Kept as a code: the id up to 18, then 19..22 for the user slots. */
#define T_STUTTER 15
#define T_USER 64
#define T_BUILT_IN 19
#define T_USERS 4
static int sfx_code(int id) {
  return id < T_BUILT_IN ? id : id >= T_USER && id < T_USER + T_USERS ? T_BUILT_IN + id - T_USER : 0;
}
static int sfx_id(int code) {
  return code < T_BUILT_IN ? code : code < T_BUILT_IN + T_USERS ? T_USER + code - T_BUILT_IN : 0;
}

/* P2..P5's zones: from `lo` up a value reads as the name, with `show` the name and v - lo + base. A knob whose zones
   carry `step` moves by zone and keeps its zone's lo. In knob and lo order. */
struct sfx_zone { uint8_t p, lo, base, show, step; char name[6]; };
struct sfx_type { uint8_t id; char name[8]; char label[SFX_P][5]; uint8_t nz; const struct sfx_zone *z; };
static const struct sfx_zone sfx_z_comb[] = { { 1, 0, 0, 1, 0, "POS" }, { 1, 64, 0, 1, 0, "NEG" } };
static const struct sfx_zone sfx_z_halo[] = { { 0, 127, 0, 0, 0, "FRZ" } };
static const struct sfx_zone sfx_z_space[] = {
  { 0, 64, 0, 0, 0, "1/16" }, { 0, 80, 0, 0, 0, "1/8T" }, { 0, 96, 0, 0, 0, "1/8" }, { 0, 112, 0, 0, 0, "1/8D" },
  { 2, 0, 0, 0, 1, "H1" }, { 2, 16, 0, 0, 1, "H2" }, { 2, 32, 0, 0, 1, "H3" }, { 2, 48, 0, 0, 1, "H1+2" },
  { 2, 64, 0, 0, 1, "H2+3" }, { 2, 80, 0, 0, 1, "H123" }, { 2, 96, 0, 0, 1, "H23+S" }, { 2, 112, 0, 0, 1, "H123S" } };
static const struct sfx_zone sfx_z_rings[] = { { 1, 0, 0, 1, 0, "MODAL" }, { 1, 32, 0, 1, 0, "MONO" },
                                               { 1, 64, 0, 1, 0, "STRNG" }, { 1, 96, 0, 1, 0, "CHORD" } };
static const struct sfx_zone sfx_z_cloud[] = { { 0, 0, 0, 1, 0, "ROOM" }, { 0, 32, 0, 1, 0, "HALL" },
                                               { 0, 64, 0, 1, 0, "PLATE" }, { 0, 96, 0, 1, 0, "AMBNC" } };
static const struct sfx_zone sfx_z_stutter[] = {
  { 0, 0, 0, 0, 1, "OFF" }, { 0, 64, 0, 0, 1, "ON" },
  { 1, 0, 0, 0, 1, "1/64" }, { 1, 19, 0, 0, 1, "1/32" }, { 1, 37, 0, 0, 1, "1/16" }, { 1, 55, 0, 0, 1, "1/8" },
  { 1, 74, 0, 0, 1, "1/4" }, { 1, 92, 0, 0, 1, "1/2" }, { 1, 110, 0, 0, 1, "1BAR" },
  { 2, 0, 0, 0, 0, "NONE" }, { 2, 1, 1, 1, 0, "DCY" }, { 2, 64, 1, 1, 0, "PTCH" } };
#define Z(a) (uint8_t)(sizeof(a) / sizeof(a)[0]), a
/* in the order TYPE steps them, as 0.5.3's Sidecar listed them */
static const struct sfx_type sfx_types[] = {
  { 0, "OFF", { "P2", "P3", "P4", "P5" }, 0, 0 },
  { 1, "CHORUS", { "RATE", "DPTH", "DLY", "FDBK" }, 0, 0 },
  { 2, "COMB", { "TUNE", "DCY", "DAMP", "SPRD" }, Z(sfx_z_comb) },
  { 16, "CRUSH", { "RATE", "BITS", "DRV", "TONE" }, 0, 0 },
  { 17, "RINGMOD", { "FREQ", "SPRD", "SHPE", "LFO" }, 0, 0 },
  { 18, "HALO", { "DCY", "MOD", "TONE", "SHIM" }, Z(sfx_z_halo) },
  { 5, "SPACE", { "TIME", "RPT", "MODE", "AGE" }, Z(sfx_z_space) },
  { 6, "RINGS", { "PTCH", "MODL", "BRIT", "DCY" }, Z(sfx_z_rings) },
  { 8, "CLDSEED", { "CHAR", "DCY", "DAMP", "MOD" }, Z(sfx_z_cloud) },
  { T_STUTTER, "STUTTER", { "ENG", "LEN", "D/P", "GATE" }, Z(sfx_z_stutter) },
};
#define SFX_NTYPES (int)(sizeof sfx_types / sizeof sfx_types[0])

static int sfx_listed(int id) {                         /* its place in the list, -1 when not there */
  int k;
  for (k = 0; k < SFX_NTYPES; k++) if (sfx_types[k].id == id) return k;
  return -1;
}
static const struct sfx_type *sfx_type_of(int id) {     /* an unlisted id: OFF's plain labels */
  int k = sfx_listed(id);
  return &sfx_types[k < 0 ? 0 : k];
}
/* TYPE steps through the list, plus the kit's own id where the list lacks it, placed after the listed ids below it, until
   the knob leaves it (0029's tpos and tid) */
static int sfx_type_n(int cur) { return SFX_NTYPES + (sfx_listed(cur) < 0); }
static int sfx_type_pos(int cur) {
  int k = sfx_listed(cur), n = 1;
  if (k >= 0) return k;
  for (k = 1; k < SFX_NTYPES; k++) n += sfx_types[k].id < cur;
  return n;
}
static int sfx_type_at(int cur, int pos) {
  int n = sfx_type_n(cur), own = sfx_listed(cur) < 0 ? sfx_type_pos(cur) : n;
  if (pos < 0) pos = 0;
  if (pos > n - 1) pos = n - 1;
  return pos == own ? cur : sfx_types[pos > own ? pos - 1 : pos].id;
}

/* the steps of P(p + 2) under a type, 0 for a dial; step k's stored value */
static int sfx_steps(const struct sfx_type *t, int p) {
  int k, n = 0;
  for (k = 0; k < t->nz; k++) n += t->z[k].p == p && t->z[k].step;
  return n;
}
static int sfx_step_value(const struct sfx_type *t, int p, int step) {
  int k, v = 0;
  for (k = 0; k < t->nz; k++)
    if (t->z[k].p == p && t->z[k].step && step-- >= 0) v = t->z[k].lo;
  return v;
}
static int sfx_step_of(const struct sfx_type *t, int p, int v) {
  int k, n = -1;
  for (k = 0; k < t->nz; k++) if (t->z[k].p == p && t->z[k].step && t->z[k].lo <= v) n++;
  return n < 0 ? 0 : n;
}

/* --- the kit's values ------------------------------------------------------------------------------------------- */

/* the kit the audio side plays (core-ar2's own reader of it, smooth.c); the pages edit the current one, the same but for
   the moment of a change */
#ifndef SC_HOST
#define SFX_AUDIO_KIT() core_kit_item((int)*(const volatile uint32_t *)0x800067b8u)
#endif

static int sfx_kit_type(void *kit, int s) { return sfx_id((int)SFX_GET(sfx_field[s][F_TYPE], kit)); }
/* what slot s plays: STUTTER is one slot at a time, FX 1's first (upstream's rule) */
static int sfx_plays(void *kit, int s) {
  int t = kit ? sfx_kit_type(kit, s) : 0;
  return s && t == T_STUTTER && sfx_kit_type(kit, 0) == T_STUTTER ? 0 : t;
}

/* --- the link: a request a slot, and their routes ---------------------------------------------------------------- */

/* the service's ports and parameters (services: SEND FX) */
#define SFX_IN 0
#define SFX_STEMS 1
#define SFX_NPARAM 8                                    /* TYPE ROUTE P2 P3 P4 P5 BASE WIDTH */
/* the box's channels, the profile's order: outs MAIN L/R then FX L/R; ins MAIN L/R then the eight stems */
#define SFX_CH_MAIN 0
#define SFX_CH_FX 2
#define SFX_CH_STEM 2

#define SFX_REQ 16                                      /* requests 16 and 17 (sidecar.c has the numbers) */
#define SFX_ROUTE XR_TRACKS                             /* routes 12..: 5 a slot, then the 8 stems into STUTTER's */
#define SFX_SLOT_ROUTES 5
#define SFX_NROUTES (SFX_SLOTS * SFX_SLOT_ROUTES + 8)
#define SFX_RANK 8                                      /* Q33: shed after every track, before the master */
#define SFX_HOLD 20                                     /* ev_ticks (1 s) an OFF slot keeps its service, for its fade */

/* sidecar.c's, filled there */
#define SC_NREQS (SFX_REQ + SFX_SLOTS)
#define SC_NROUTES (SFX_ROUTE + SFX_NROUTES)
static struct xl_req sc_reqs[SC_NREQS];
static struct xl_route sc_routes[SC_NROUTES];
extern struct xb_decl sc_decl;

static struct {
  volatile uint16_t inst;                               /* the slot's instance, XW_NONE14 while it has none */
  volatile uint8_t due;                                 /* send every value again */
  uint8_t idle;                                         /* ticks OFF */
  uint8_t gap;                                          /* render blocks since its last PARAM */
  uint16_t sent[SFX_NPARAM];
} sfx[SFX_SLOTS] = { { .inst = XW_NONE14 }, { .inst = XW_NONE14 } };

static struct xl_part sfx_part[SFX_SLOTS] = { { SC_ITEMS_SEND_FX, 1, 1 }, { SC_ITEMS_SEND_FX, 1, 1 } };
static uint16_t sfx_count[SFX_SLOTS], sfx_first[SFX_SLOTS];
#define SFX_REQ_INIT(s) { .rank = SFX_RANK + (s), .nparts = 1, .control = XL_NONE, .parts = &sfx_part[s], \
                          .g_count = &sfx_count[s], .g_first = &sfx_first[s], .g_group = XW_NONE14 }

static void sfx_route(int n, int on, struct xw_end src, struct xw_end dst) {
  struct xl_route *r = &sc_routes[SFX_ROUTE + n];
  uint8_t flags = on ? XL_RT_ON : 0;
  if (r->flags == flags && (!on || (r->src.kind == src.kind && r->src.id == src.id && r->src.port == src.port &&
                                    r->dst.kind == dst.kind && r->dst.id == dst.id && r->dst.port == dst.port)))
    return;
  r->src = src;
  r->dst = dst;
  r->gain = XW_GAIN_UNITY;
  r->flags = flags;
  xl_route(&xb_link, sc_decl.place, (uint16_t)(SFX_ROUTE + n));
}

/* the routes follow the instances, BOX RETURN's and which slot stutters */
static void sfx_routes(void) {
  void *kit = SFX_AUDIO_KIT();
  uint16_t ret = xr_return(), stutter = XW_NONE14;
  int s, k;
  for (s = 0; s < SFX_SLOTS; s++) {
    uint16_t inst = sfx[s].inst;
    struct xw_end bus = { 1, ret, (uint8_t)(XR_RET_BUS1 + s) }, in = { 1, inst, SFX_IN };
    int n = s * SFX_SLOT_ROUTES;
    sfx_route(n, inst != XW_NONE14 && ret != XW_NONE14, bus, in);
    for (k = 0; k < 4; k++) {                           /* PRE L R, POST L R */
      struct xw_end out = { 1, inst, (uint8_t)k };
      struct xw_end ch = { 0, (uint16_t)((k < 2 ? SFX_CH_FX : SFX_CH_MAIN) + (k & 1)), 0 };
      sfx_route(n + 1 + k, inst != XW_NONE14, out, ch);
    }
    if (sfx_plays(kit, s) == T_STUTTER) stutter = inst;
  }
  for (k = 0; k < 8; k++) {
    struct xw_end stem = { 0, (uint16_t)(SFX_CH_STEM + k), 0 }, in = { 1, stutter, SFX_STEMS };
    sfx_route(SFX_SLOTS * SFX_SLOT_ROUTES + k, stutter != XW_NONE14, stem, in);
  }
}

/* every value again: after a replay */
static void sfx_again(void) { sfx[0].due = sfx[1].due = 1; }

static void sfx_grant(int s) {
  const struct xl_req *r = &sc_reqs[SFX_REQ + s];
  uint16_t inst = (r->st & XL_REQ_GRANTED) && sfx_count[s] ? sfx_first[s] : XW_NONE14;
  if (inst != sfx[s].inst || !(r->g_flags & 1)) sfx[s].due = 1;      /* another instance, or not KEPT */
  sfx[s].inst = inst;
  sfx_routes();
}

/* 1 while the Pi can't play slot s's TYPE: 0029's !NAME */
static int sfx_missing(void *kit, int s) {
  const struct xl_req *r = &sc_reqs[SFX_REQ + s];
  int t = kit ? sfx_kit_type(kit, s) : 0;
  if (!t || xl_state(&xb_link) != XL_OPEN) return 0;
  return !sfx_plays(kit, s) || sfx_listed(t) < 0 || (r->st & XL_REQ_NOITEM) ||
         ((r->st & XL_REQ_GRANTED) && !sfx_count[s]);
}

/* ev_tick (UI task, about 20 a second): ask for the service of a slot that plays, let it go once it has been OFF for a
   second, and keep BOX RETURN on for them */
static void fxin_answer(void);
void sfx_tick(void *ctrl);
void sfx_tick(void *ctrl) {
  void *kit = SFX_AUDIO_KIT();
  int s, any = 0;
  (void)ctrl;
  if (!sc_decl.on) return;
  for (s = 0; s < SFX_SLOTS; s++) {
    struct xl_req *r = &sc_reqs[SFX_REQ + s];
    if (sfx_plays(kit, s)) {
      sfx[s].idle = 0;
      if (!(r->st & XL_REQ_ON)) {
        r->st |= XL_REQ_ON | XL_REQ_DUE;
        xl_request(&xb_link, sc_decl.place, (uint8_t)(SFX_REQ + s));
      }
    } else if ((r->st & XL_REQ_ON) && ++sfx[s].idle >= SFX_HOLD) {
      xl_release(&xb_link, sc_decl.place, (uint8_t)(SFX_REQ + s));
      sfx[s].inst = XW_NONE14;
    }
    any |= (r->st & XL_REQ_ON) != 0;
  }
  xr_return_want(sc_decl.place, any);
  sfx_routes();
  fxin_answer();
}

/* ev_render_out (audio interrupt, 1500 a second; after the block took its trigs): the values that play, as the service's
   eight parameters, whenever one changes, a slot at most every 8 blocks. P2..P5 come from core with the trig's lock, the
   scene, the performances and the FX LFO in them. */
#define SFX_LOOK 4                                      /* blocks between looks */
#define SFX_GAP 8
void sfx_block(void);
void sfx_block(void) {
  static uint8_t blocks;
  static int handle[SFX_SLOTS * SFX_P];
  int v[SFX_SLOTS * SFX_P], s, k;
  void *kit;
  if (++blocks < SFX_LOOK) return;
  blocks = 0;
  for (s = 0; s < SFX_SLOTS; s++) if (sfx[s].gap < SFX_GAP) sfx[s].gap = (uint8_t)(sfx[s].gap + SFX_LOOK);
  if ((sfx[0].inst == XW_NONE14 && sfx[1].inst == XW_NONE14) || xl_state(&xb_link) != XL_OPEN ||
      !(kit = SFX_AUDIO_KIT()))
    return;
  for (k = 0; k < SFX_SLOTS * SFX_P; k++)
    if (!handle[k]) handle[k] = core_param_handle(sfx_field[k / SFX_P][F_P2 + k % SFX_P]);
  core_param_values(TRACK_FX, handle, SFX_SLOTS * SFX_P, 0, v);
  for (s = 0; s < SFX_SLOTS; s++) {
    uint16_t w[SFX_NPARAM];
    uint8_t out[48];
    struct xw_box_param m = { sfx[s].inst, XW_NONE14, 0, SFX_NPARAM, w };
    int change = sfx[s].due;
    if (sfx[s].inst == XW_NONE14 || sfx[s].gap < SFX_GAP) continue;
    w[0] = (uint16_t)sfx_plays(kit, s);
    w[1] = SFX_GET(sfx_field[s][F_ROUT], kit) ? 127 : 0;
    for (k = 0; k < SFX_P; k++) {
      int p = v[s * SFX_P + k];
      p = p == CORE_PARAM_NONE ? (int)SFX_GET(sfx_field[s][F_P2 + k], kit) : (p + 128) >> 8;
      w[2 + k] = (uint16_t)(p < 0 ? 0 : p > 127 ? 127 : p);
    }
    w[6] = (uint16_t)SFX_GET(sfx_field[s][F_BASE], kit);
    w[7] = (uint16_t)SFX_GET(sfx_field[s][F_WID], kit);
    for (k = 0; k < SFX_NPARAM; k++) change |= w[k] != sfx[s].sent[k];
    if (!change || !xl_send(&xb_link, out, xw_enc_box_param(out, sizeof out, &m))) continue;
    for (k = 0; k < SFX_NPARAM; k++) sfx[s].sent[k] = w[k];
    sfx[s].due = 0;
    sfx[s].gap = 0;
  }
}

/* --- the sends: the sound's index 0, SFX1 in bits 8..14 and SFX2 in bits 1..7 --------------------------------------
 * Both share one word and one lock, as in 0.5.3: a lock holds the pair, and clearing it clears both. */
static int sfx_half(int word, int k) { return k ? word >> 1 & 0x7f : word >> 8 & 0x7f; }
static int sfx_merge(int word, int k, int v) {
  v = v < 0 ? 0 : v > 127 ? 127 : v;
  return k ? (word & 0x7f00) | v << 1 : v << 8 | (word & 0xfe);
}
#ifndef SC_HOST
/* stock's locks of the current pattern, found as core-ar2 finds them (lockroom.c, trackedit.c, rows.c; OS 1.74) */
#define APP ((unsigned (*)(void))0x4017fa0au)
#define CURRENT_PATTERN ((unsigned (*)(unsigned))0x400af0acu)
#define TRACK_REC ((unsigned (*)(unsigned, int))0x400ab29eu)
#define LOCK_SET ((int (*)(unsigned, int, int, int, int))0x400c058cu)   /* (track record, step, code, value, fine) */
#define SOUND_SET(t) ((void *)(*(volatile uint32_t *)0x419f28a8u + 0x1240u + 0x1cu * (unsigned)(t)))
#define TRACK_LOCKS 5674
#define STEP_LOCKS 88
static const volatile uint8_t *sfx_locks(int track, unsigned *rec) {    /* the track's step records; code 0 comes first */
  unsigned obj, at;
  *rec = TRACK_REC(CURRENT_PATTERN(APP()), track);
  if (!*rec || !(obj = *(unsigned *)(*rec + 0x2c))) return 0;
  at = (*(unsigned (**)(unsigned))(*(unsigned *)obj + 0x28))(obj);
  return at ? (const volatile uint8_t *)(at + TRACK_LOCKS * (unsigned)track) : 0;
}
static int sfx_record(int track) {                      /* the parameter id behind the sound's index 0 */
  void *set = SOUND_SET(track);
  return (*(int (**)(void *, int))(*(uint8_t **)set + 0x4c))(set, 0);
}
/* the sends' word as the track's knobs have it now. Not the live kit's copy: stock writes a turn there up to half a second
   later, so a fast turn would start again from the old value at each step. */
static int sfx_knob_word(int track) {
  void *set = SOUND_SET(track);
  int id = sfx_record(track);
  return id > 0 ? (*(int (**)(void *, int))(*(uint8_t **)set + 0x28))(set, id) : -1;
}
static int sfx_lock_word(int track, int step) {         /* the step's lock, -1 for none */
  unsigned rec;
  const volatile uint8_t *l = sfx_locks(track, &rec);
  if (!l) return -1;
  l += STEP_LOCKS * step;
  return l[0] & 0x80 ? -1 : l[0] << 8 | l[1];
}
static int sfx_lock_put(int track, int step, int word) {
  unsigned rec;
  const volatile uint8_t *l = sfx_locks(track, &rec);
  int k, id = sfx_record(track);
  if (!l) return 0;
  for (k = 0; k < 64 && l[STEP_LOCKS * k] & 0x80; k++) {}
  if (k == 64 && id > 0 && core_lock_room(track, id, 0) < 1) return 0;   /* the track's first takes two rows */
  return LOCK_SET(rec, step, 0, word, 1);
}
static int sfx_lock_drop(int track, int step) {
  void *set = SOUND_SET(track);
  int id = sfx_record(track);
  return id > 0 ? (*(int (**)(void *, int, int))(*(uint8_t **)set + 0x44))(set, id, step) : 0;
}
#endif
static int sfx_send_word(void) {                        /* the current track's sends, -1 for none */
  int t = core_current_track(), w = t >= 0 && t < 12 ? sfx_knob_word(t) : -1;
  return w < 0 ? -1 : w & 0x7ffe;
}

/* --- the knobs ---------------------------------------------------------------------------------------------------- */
CORE_KNOBS;
#define SFX_KNOBS 18
enum { K_SEND = 0, K_KIT = 2, K_LOCK = 10 };            /* SFX1 SFX2; TYPE ROUT BASE WID a slot; P2..P5 a slot */
struct sfx_knob { uint8_t s, f; };                      /* the slot (or send) and its field */
static struct sfx_knob sfx_knob(int32_t id) {
  int k = id - CORE_KNOB(0);
  struct sfx_knob r = { (uint8_t)(k & 1), F_COUNT };    /* F_COUNT: a send */
  if (k >= K_LOCK) { r.s = (uint8_t)((k - K_LOCK) / SFX_P); r.f = (uint8_t)(F_P2 + (k - K_LOCK) % SFX_P); }
  else if (k >= K_KIT) { r.s = (uint8_t)((k - K_KIT) / 4); r.f = (uint8_t)((k - K_KIT) % 4); }
  return r;
}

/* a field's value on its knob (8.8), and back: a stepped knob's is its step */
static int sfx_show(struct sfx_knob k, int type, int v) {
  const struct sfx_type *t = sfx_type_of(type);
  if (k.f == F_TYPE) v = sfx_type_pos(sfx_id(v));
  else if (k.f >= F_P2 && k.f < F_COUNT && sfx_steps(t, k.f - F_P2)) v = sfx_step_of(t, k.f - F_P2, v);
  return v << 8;
}
static int sfx_top(struct sfx_knob k, int type) {       /* the knob's last value */
  int n;
  if (k.f == F_TYPE) return sfx_type_n(type) - 1;
  if (k.f == F_ROUT) return 1;
  n = k.f >= F_P2 && k.f < F_COUNT ? sfx_steps(sfx_type_of(type), k.f - F_P2) : 0;
  return n ? n - 1 : 127;
}
static int sfx_unshow(struct sfx_knob k, int type, int v) {
  const struct sfx_type *t = sfx_type_of(type);
  int top = sfx_top(k, type);
  v = v < 0 ? 0 : v > top ? top : v;
  if (k.f == F_TYPE) return sfx_code(sfx_type_at(type, v));
  return k.f >= F_P2 && k.f < F_COUNT && sfx_steps(t, k.f - F_P2) ? sfx_step_value(t, k.f - F_P2, v) : v;
}
static int sfx_type_now(int s) {
  void *kit = core_current_kit_item();
  return kit ? sfx_kit_type(kit, s) : 0;
}

static int sfx_get(int32_t id, int32_t *value) {
  struct sfx_knob k = sfx_knob(id);
  void *kit = core_current_kit_item();
  *value = 0;
  if (k.f == F_COUNT) {
    int w = sfx_send_word();
    if (w >= 0) *value = sfx_half(w, k.s) << 8;
  } else if (kit) *value = sfx_show(k, sfx_kit_type(kit, k.s), (int)SFX_GET(sfx_field[k.s][k.f], kit));
  return 1;
}

static int sfx_delta(void *view, int32_t id, int32_t delta, int32_t func) {
  static int32_t last, acc;
  struct sfx_knob k = sfx_knob(id);
  void *kit = core_current_kit_item();
  int32_t v;
  int steps;
  (void)view; (void)func;
  if (id != last) { last = id; acc = 0; }
  acc += delta;
  steps = acc / 256;
  acc -= steps * 256;
  if (!steps || !kit) return 1;
  if (k.f == F_COUNT) {
    int w = sfx_send_word(), t = core_current_track();
    if (w >= 0) core_param_set(t, 0, sfx_merge(w, k.s, sfx_half(w, k.s) + steps), 0);
    return 1;
  }
  sfx_get(id, &v);
  SFX_SET(sfx_field[k.s][k.f], kit, sfx_unshow(k, sfx_kit_type(kit, k.s), (v >> 8) + steps));
  return 1;
}

/* a name, then a number with a space before it while the whole fits 7 characters (0029's rule) */
static int sfx_name_num(char *buf, const char *name, int v) {
  int n = 0;
  while (name[n]) { buf[n] = name[n]; n++; }
  if (n + 1 + (v > 99 ? 3 : v > 9 ? 2 : 1) <= 7) buf[n++] = ' ';
  return sc_num(buf, n, v, 1);
}
static int sfx_text(struct core_text *t) {
  struct sfx_knob k = sfx_knob(t->id);
  int v = t->value >> 8, type, hit = -1, z;
  char *b = t->buf;
  if (v < 0) v = 0;
  if (k.f == F_ROUT) return sc_put(b, v ? "POST" : "PRE");
  if (k.f == F_COUNT || k.f == F_BASE || k.f == F_WID) return sc_num(b, 0, v > 127 ? 127 : v, 1);
  type = sfx_type_now(k.s);
  if (k.f == F_TYPE) {
    int id = sfx_type_at(type, v), at = sfx_listed(id);
    if (id == type && sfx_missing(core_current_kit_item(), k.s)) *b++ = '!';
    if (at >= 0) return sc_put(b, sfx_types[at].name);
    sc_put(b, id < T_USER ? "FX" : "UFX");
    return sc_num(b, id < T_USER ? 2 : 3, id < T_USER ? id : id - T_USER + 1, 1);
  }
  v = sfx_unshow(k, type, v);
  {
    const struct sfx_type *ty = sfx_type_of(type);
    for (z = 0; z < ty->nz; z++) if (ty->z[z].p == k.f - F_P2 && ty->z[z].lo <= v) hit = z;
    if (hit < 0) return sc_num(b, 0, v, 1);
    if (!ty->z[hit].show) return sc_put(b, ty->z[hit].name);
    return sfx_name_num(b, ty->z[hit].name, v - ty->z[hit].lo + ty->z[hit].base);
  }
}
const struct core_param sfx_params = { CORE_KNOB(0), CORE_KNOB(SFX_KNOBS - 1), sfx_get, sfx_delta, sfx_text };

/* how each knob looks now: P2..P5 follow the slot's TYPE. Looks, as 0029's: 60 AMP DEL (a send), 41 SMP's number, which
   draws the value's text in the dial's place and turns by step, 81 the stock PRE / POST, 45 the stock OFF / ON, 410 a
   plain dial. The FX LFO's list (core_face_dst) keeps the parameters' fixed names. */
#define LOOK_SEND 60
#define LOOK_TEXT 41
#define LOOK_ROUTE 81
#define LOOK_SWITCH 45
#define LOOK_DIAL 410
static const char *const sfx_long[SFX_SLOTS] = { "Send FX 1", "Send FX 2" };
static const struct core_knob_face *sfx_face(int32_t id, void *sound) {
  static struct core_knob_face face[SFX_KNOBS];
  static const char *const send[2] = { "SFX1", "SFX2" };
  static const char *const fixed[F_P2] = { "TYPE", "ROUT", "BASE", "WID" };
  struct sfx_knob k = sfx_knob(id);
  struct core_knob_face *f = &face[id - CORE_KNOB(0)];
  int type, n;
  (void)sound;
  if (core_face_dst) return 0;
  f->name = sfx_long[k.s];
  if (k.f == F_COUNT) {
    f->label = send[k.s];
    f->look = LOOK_SEND;
    f->max = 127 << 8;
    return f;
  }
  type = sfx_type_now(k.s);
  n = sfx_top(k, type);
  f->max = n << 8;
  f->def = k.f == F_WID ? 127 << 8 : 0;
  if (k.f < F_P2) {
    f->label = fixed[k.f];
    f->look = k.f == F_TYPE ? LOOK_TEXT : k.f == F_ROUT ? LOOK_ROUTE : LOOK_DIAL;
    return f;
  }
  f->label = sfx_type_of(type)->label[k.f - F_P2];
  f->look = n == 127 ? LOOK_DIAL : n == 1 ? LOOK_SWITCH : LOOK_TEXT;
  return f;
}
const struct core_knob_faces sfx_faces = { CORE_KNOB(0), CORE_KNOB(SFX_KNOBS - 1), sfx_face };

/* the pages: a second press of AMP on a drum track, of DELAY and of REVERB on the FX track. Fixed page ids,
   because the +Drive's linker gives none out; a flashed mod's "pages" start at 12 and keep clear of them. */
#define SFX_PAGE_ID 100                                 /* ..102 */
const struct core_page sfx_page_amp = { SFX_PAGE_ID, "AMPLITUDE 2", { CORE_KNOB(K_SEND), CORE_KNOB(K_SEND + 1) } };
#define SFX_PAGE(sym, s, title) \
  const struct core_page sym = { SFX_PAGE_ID + 1 + (s), title, { CORE_KNOB(K_KIT + 4 * (s)), CORE_KNOB(K_KIT + 4 * (s) + 1), \
    CORE_KNOB(K_LOCK + 4 * (s)), CORE_KNOB(K_LOCK + 4 * (s) + 1), CORE_KNOB(K_LOCK + 4 * (s) + 2), \
    CORE_KNOB(K_LOCK + 4 * (s) + 3), CORE_KNOB(K_KIT + 4 * (s) + 2), CORE_KNOB(K_KIT + 4 * (s) + 3) } }
SFX_PAGE(sfx_page_1, 0, "SEND FX 1");
SFX_PAGE(sfx_page_2, 1, "SEND FX 2");
const struct core_view_page sfx_view_amp = { CORE_VIEW_AMP, SFX_PAGE_ID, 0 };
const struct core_view_page sfx_view_1 = { CORE_VIEW_DELAY, SFX_PAGE_ID + 1, 0 };
const struct core_view_page sfx_view_2 = { CORE_VIEW_REVERB, SFX_PAGE_ID + 2, 0 };

/* --- locks -------------------------------------------------------------------------------------------------------- */

/* P2..P5: core's lockable FX track parameters. Core keeps the locks and shows them through the scale below. */
#define SFX_LOCKABLE(sym, s, p, lb) \
  const struct core_lock_param sym = { SFX_FIELD(sfx##s##_p##p), CORE_KNOB(K_LOCK + 4 * (s - 1) + (p - 2)), 0, 127, lb, \
                                       "FX" #s " P" #p, CORE_LOCK_CATEGORY("SEND") }
SFX_LOCKABLE(sfx_lock_12, 1, 2, "1P2"); SFX_LOCKABLE(sfx_lock_13, 1, 3, "1P3");
SFX_LOCKABLE(sfx_lock_14, 1, 4, "1P4"); SFX_LOCKABLE(sfx_lock_15, 1, 5, "1P5");
SFX_LOCKABLE(sfx_lock_22, 2, 2, "2P2"); SFX_LOCKABLE(sfx_lock_23, 2, 3, "2P3");
SFX_LOCKABLE(sfx_lock_24, 2, 4, "2P4"); SFX_LOCKABLE(sfx_lock_25, 2, 5, "2P5");
static int32_t sfx_scale_show(int32_t id, int32_t v) {
  struct sfx_knob k = sfx_knob(id);
  return sfx_show(k, sfx_type_now(k.s), v);
}
static int32_t sfx_scale_unshow(int32_t id, int32_t dial) {
  struct sfx_knob k = sfx_knob(id);
  return sfx_unshow(k, sfx_type_now(k.s), dial >> 8);
}
const struct core_param_scale sfx_scale = { CORE_KNOB(K_LOCK), CORE_KNOB(SFX_KNOBS - 1), sfx_scale_show,
                                            sfx_scale_unshow, 0 };

/* The sends lock in stock's own row of the sound's index 0, where 0.5.3 has them and BOX RETURN's levels come from.
   TYPE, ROUT, BASE and WID take no lock, as in 0.5.3. */
static int sfx_is_send(int32_t id, int32_t track) { return id < CORE_KNOB(K_KIT) && track >= 0 && track < 12; }
static int sfx_lock_get(int32_t id, int32_t track, int32_t step) {
  int w = sfx_is_send(id, track) ? sfx_lock_word(track, step) : -1;
  return w < 0 ? -1 : sfx_half(w, sfx_knob(id).s) << 8;
}
static int sfx_lock_set(int32_t id, int32_t track, int32_t step, int32_t value) {
  int w;
  if (!sfx_is_send(id, track)) return 0;
  if ((w = sfx_lock_word(track, step)) < 0 && (w = sfx_send_word()) < 0) return 0;
  return sfx_lock_put(track, step, sfx_merge(w, sfx_knob(id).s, value >> 8));
}
static int sfx_lock_turn(int32_t id, int32_t track, int32_t step, int32_t delta) {
  int w, v;
  if (!sfx_is_send(id, track)) return -1;
  if (step & CORE_LOCK_RECORDING) {                     /* the sound took the turn: its whole word, both sends */
    if ((w = sfx_send_word()) >= 0) sfx_lock_put(track, step & 0xff, w);
    return w < 0 ? -1 : sfx_half(w, sfx_knob(id).s) << 8;
  }
  if ((w = sfx_lock_word(track, step)) < 0 && (w = sfx_send_word()) < 0) return -1;
  v = sfx_half(w, sfx_knob(id).s) + (delta > 0 ? (delta + 255) >> 8 : -((255 - delta) >> 8));
  v = v < 0 ? 0 : v > 127 ? 127 : v;
  return sfx_lock_set(id, track, step, v << 8) ? v << 8 : -1;
}
static int sfx_lock_clear(int32_t id, int32_t track, int32_t step) {
  return sfx_is_send(id, track) ? sfx_lock_drop(track, step) : 0;
}
const struct core_param_lock sfx_locks_own = { CORE_KNOB(0), CORE_KNOB(K_LOCK - 1), sfx_lock_get, sfx_lock_turn,
                                               sfx_lock_set, sfx_lock_clear, 0, 0 };

/* --- 0.5.3's kits and patterns ------------------------------------------------------------------------------------
 * 0.5.3 kept TYPE and P1 (ROUT) in two of stock's unused FX words and P2..P5 in the stored kit's spare bytes, a value in
 * bits 8..14 and one in bits 1..7 of each word. The spare bytes are where core-ar2 keeps a kit's fields too, and an ID
 * beside them doesn't say who wrote them last: 0.5.3 leaves the ID of an earlier build of this mod where it was. Its
 * kit save writes the 12 sounds without one, though, so those decide. Core does the same for an ID this build knows (it
 * hands the kit over with id 0) but not for another layout's. BASE and WID were never in 0.5.3's kit: they start open. */
#define OLD_FX_WORD(slot) (0x7ca + 2 * (slot))
#define OLD_P 0x816
#define OLD_SOUND_ID(t) (46 + 162 * (t) + 0x73)         /* a stored kit's sound t: its layout ID, 4 bytes */
static int sfx_sounds_bare(const unsigned char *src) {  /* none of the kit's sounds carries an ID */
  int t, k, any = 0;
  for (t = 0; t < 12; t++) for (k = 0; k < 4; k++) any |= src[OLD_SOUND_ID(t) + k];
  return !any;
}
static void sfx_adopt_kit(void *kit, const unsigned char *src, unsigned id) {
  static const uint16_t head[SFX_SLOTS] = { OLD_FX_WORD(20), OLD_FX_WORD(37) };
  int s, p, t;
  if (!src || (id && !sfx_sounds_bare(src))) return;
  for (s = 0; s < SFX_SLOTS; s++) {
    t = sfx_code(src[head[s]] & 0x7f);
    if (t) SFX_SET(sfx_field[s][F_TYPE], kit, t);
    if (src[head[s] + 1] & 0x80) SFX_SET(sfx_field[s][F_ROUT], kit, 1);
    for (p = 0; p < SFX_P; p++) {
      int b = src[OLD_P + 4 * s + p], v = p & 1 ? b >> 1 : b & 0x7f;
      if (v) SFX_SET(sfx_field[s][F_P2 + p], kit, v);
    }
  }
}
/* its lock rows of P2..P5 on the FX track: 42..45 the high halves of the four words, 46..49 the low ones */
static void sfx_adopt_pattern(void *pat) {
  int s, p, k;
  short v[64];
  for (s = 0; s < SFX_SLOTS; s++)
    for (p = 0; p < SFX_P; p++) {
      if (core_pattern_old_locks(pat, TRACK_FX, 42 + 4 * (p & 1) + 2 * s + (p >> 1), v) <= 0) continue;
      for (k = 0; k < 64; k++) if (v[k] > 127) v[k] >>= 7;   /* a code this build gives two rows reads as the first */
      core_pattern_locks_put(pat, TRACK_FX, sfx_field[s][F_P2 + p], v);
    }
}

/* --- the FX return on AUDIO IN (0030) -----------------------------------------------------------------------------
 * On, AUDIO IN's two channels of the stream to the Pi carry the Rytm's delay and reverb return at the MIX page's
 * levels, so the Pi can record or process them; the Rytm's own outputs, its sampler and AUDIO IN there do not change.
 * Off at boot and whenever the session closes. A service of this mod asks with a MSG of two bytes, 0030's numbers kept:
 *   26 00 off, 26 01 on, 26 02 which; the answer to each is 27 00 or 27 01. */
#define FXIN_ASK 0x26
#define FXIN_IS 0x27
static volatile uint8_t fxin_on;
static uint16_t fxin_to = XW_NONE14;                    /* an answer is due to this instance */

static void fxin_closed(void) { fxin_on = 0; fxin_to = XW_NONE14; }
static void fxin_answer(void) {
  uint8_t out[24], b[2] = { FXIN_IS, fxin_on };
  struct xw_box_msg m = { fxin_to, XW_NONE14, b, 2 };
  if (fxin_to != XW_NONE14 && xl_send(&xb_link, out, xw_enc_box_msg(out, sizeof out, &m))) fxin_to = XW_NONE14;
}
static void fxin_msg(uint16_t inst, const uint8_t *packed, int len) {
  uint8_t b[4];
  if (xw_unpack78(packed, len, b, sizeof b) != 2 || b[0] != FXIN_ASK) return;
  if (b[1] < 2) fxin_on = b[1];
  fxin_to = inst;
  fxin_answer();
}

/* gd x delay + 2 gr x reverb a side, saturating: gd and gr the PRE and POST return gains together (an effect has one of
   the two), the reverb twice as both stock return mixers add it twice (0024's measurement). ev_ob_send: after the
   block's effects are made, before stock sends the frames. The addresses are 0030's, RAM, the same on 1.73 and 1.74. */
#ifndef SC_HOST
#define FX_GAIN_PRE ((const volatile int32_t *)0x42fb4ab4u)      /* the delay's, the reverb's */
#define FX_GAIN_POST ((const volatile int32_t *)0x42fb4abcu)
#define FX_DELAY ((const int32_t *)0x80007c44u)                  /* 32 stereo frames */
#define FX_REVERB ((const int32_t *)0x80007b44u)
/* The MAC unit arrives in signed fractional mode with saturation (obsend.h). */
static void fxin_mix(int32_t *to, const int32_t *delay, const int32_t *reverb, int32_t gd, int32_t gr, int32_t n) {
  int32_t d, r;
  do {
    __asm__ volatile(
      "move.l (%[dl])+,%[d]\n\t"
      "move.l (%[rv])+,%[r]\n\t"
      "mac.l %[d],%[gd],%%acc0\n\t"
      "mac.l %[r],%[gr],%%acc0\n\t"
      "mac.l %[r],%[gr],%%acc0\n\t"
      "move.l (%[dl])+,%[d]\n\t"
      "move.l (%[rv])+,%[r]\n\t"
      "mac.l %[d],%[gd],%%acc1\n\t"
      "mac.l %[r],%[gr],%%acc1\n\t"
      "mac.l %[r],%[gr],%%acc1\n\t"
      "movclr.l %%acc0,%[d]\n\t"
      "move.l %[d],(%[to])\n\t"
      "movclr.l %%acc1,%[d]\n\t"
      "move.l %[d],4(%[to])"
      : [d] "=&d"(d), [r] "=&d"(r), [dl] "+a"(delay), [rv] "+a"(reverb)
      : [gd] "d"(gd), [gr] "d"(gr), [to] "a"(to)
      : "memory");
    to += CORE_OB_WORDS;
  } while (--n > 0);
}
#endif
void sfx_ob_send(int32_t *frames, int32_t n);
void sfx_ob_send(int32_t *frames, int32_t n) {
  if (!fxin_on || n <= 0) return;
  fxin_mix(frames + CORE_OB_IN_L, FX_DELAY, FX_REVERB, FX_GAIN_PRE[0] + FX_GAIN_POST[0],
           FX_GAIN_PRE[1] + FX_GAIN_POST[1], n);
}

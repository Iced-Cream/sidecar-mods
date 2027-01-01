/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/sidecar.c - the Sidecar client mod on the expander, Analog Rytm MKII 1.74 (port plan WP2.2).
 *
 * Replaces, for the expander, sidecar-mods a24720d mods/0021-ext (ext.c): its machine data (names, home and voice
 * masks, P1..P8 records), ext_render's trig and P1..P8 report and its USB MIDI sending, and the voice byte. Upstream
 * did all of that in the mod; on the expander the shared parts are expander-core's Rytm layer (box/ar2/xr.h,
 * docs/RYTM-LAYER.md: the track machine registry Q38, parameter write-back Q39, track mute Q42, the marks Q43), so
 * this file is tables only (its larger parts are the files included below):
 *
 *   - the machines Sidecar adds to the Rytm, each a core_machines entry whose engine is the core's xr_engine (stock's
 *     DISABLE, then the TRIG and PARAM reports, 0021's report sites) and a struct xr_machine naming its render
 *     service and the service parameter behind each of P1..P8;
 *   - one voice-group request per Rytm track (Q30's members by use: the core writes the parts and asks), ranked for
 *     Q33's shed order;
 *   - MASTER in front of the box's outputs (master.c), and the voices' ways into the insert buses (buses.c);
 *   - a TRACK OUT service, an INSERT (inserts.c) and six routes per track, from the group to the voice's own input or BOX RETURN (trackout.c);
 *   - the mod's link declaration (struct xb_decl) with its items, the render services, packed by
 *     expander-core's box/tools/pack.py from items.toml.
 *
 * Nothing here is box-code that a flashed mod and a +Drive mod do differently: every table is in the mod's RAM, and
 * the payload is read by the core (core_payload flashed, dl_payload_read from the +Drive).
 *
 * Not in this skeleton (port plan rows): declared machine pages. The sample machines' second pages and inputs are
 * samples.c's, the MIDI machine is midi.c's, the user slots U1..U5 and UFX1..UFX4 users.c's.
 *
 * Sounds saved by upstream 0.5.3 (decided 2026-12-20): see "0.5.3's sounds" at the end.
 *
 * Per-kit and per-pattern Sidecar data (Q46): none on the box. Sidecar's services keep them as the Pi's item
 * records, keyed by expander-core on core_x_id + scope + core-ar2's handles and told to the services by LIVE; the
 * mod holds no record versions of its own.
 */
#include <stdint.h>
#include <analog-rytm-mk2/machines.h>
#include <analog-rytm-mk2/store.h>
#include "xb_decl.h"
#include "ar2/xr.h"
#include "wire/xw.h"
#include "../upstream/engines/MDKit/glue/md_tables.h"   /* MD's engines, types and the names of their controls (MIT) */
#include "items.h"                                      /* pack.py from items.toml: sc_items, SC_ITEMS_* */

#ifndef SC_PAYLOAD
#error "SC_PAYLOAD: the payload id of the mod id (FNV-1a 32), from expander-client/tools/build_client.py"
#endif

/* A machine's slot: 0.5.3's own (0021's FM_MACHINE 40, JUNO_MACHINE 41, DD_MACHINE 42, EXT_MACHINE 44, WT_MACHINE
   46, DSP_MACHINE 51, DSPS_MACHINE 45, SAMPLER 43, GRANULAR 47, LIVE IN 48, CHOP 49, MULTISAMPLE 52, the user slots 35..39), so a kit saved with upstream 0.5.3 loads with the same machines (decided 2026-12-20). 45 and 43 lack some of
   the eight knob records (below), the others have them all. The linker names each as the resource machine:<slot> and refuses a second claim; other
   mods' machines by count (machine_knobs) are given slots past these. */
#define SC_SLOT(i) ((i) == 0 ? 44 : (i) == 1 ? 41 : (i) == 2 ? 51 : (i) == 3 ? 40 : (i) == 4 ? 42 : (i) == 5 ? 46 : \
                    (i) == 6 ? 45 : (i) == 7 ? 43 : (i) == 8 ? 47 : (i) == 9 ? 48 : (i) == 10 ? 49 : (i) == 11 ? 52 : 23 + (i))

/* The machines, in items.toml's order: machine i plays item i, and U1..U5 the items U1..U5. */
enum { SC_PLAITS, SC_JUNO, SC_DAISYSP, SC_FM, SC_MD, SC_WAVETABLE, SC_DSPS, SC_SAMPLER,
       SC_GRANULAR, SC_LIVEIN, SC_CHOP, SC_MSAMP, SC_USER1, SC_NMACH = SC_USER1 + 5 };
_Static_assert(SC_ITEMS_SEND_FX == SC_USER1 && SC_ITEMS_TRACK_OUT == SC_USER1 + 1 && SC_ITEMS_PLAY == SC_USER1 + 2 &&
               SC_ITEMS_LIBRARY == SC_USER1 + 3 && SC_ITEMS_RECORDER == SC_USER1 + 4 && SC_ITEMS_MODULATION == SC_USER1 + 5 &&
               SC_ITEMS_DISPLAY == SC_USER1 + 6 && SC_ITEMS_INSERT == SC_USER1 + 7 && SC_ITEMS_SEND_FX_INS == SC_USER1 + 8 &&
               SC_ITEMS_MASTER == SC_USER1 + 9 && SC_ITEMS_MASTER_FX == SC_USER1 + 10 &&
               SC_ITEMS_INSERT_AMP == SC_USER1 + 11 && SC_ITEMS_MASTER_AMP == SC_USER1 + 12 && SC_ITEMS_INSERT_BUS == SC_USER1 + 13,
               "items.toml lists one render service a machine, then SEND FX, TRACK OUT, Play, Library, RECORDER, Modulation, Display, INSERT, SEND FX INS, MASTER, MASTER FX, INSERT AMP, MASTER AMP and INSERT BUS");
_Static_assert(SC_ITEMS_U5 == SC_ITEMS_U1 + 4 && SC_ITEMS_UFX1 == SC_ITEMS_U1 + 5 && SC_ITEMS_UFX4 == SC_ITEMS_U1 + 8 &&
               SC_ITEMS_SIDECAR_PAGE == SC_ITEMS_UFX4 + 1 && SC_ITEMS_COUNT == SC_ITEMS_SIDECAR_PAGE + 1,
               "items.toml ends with U1..U5, UFX1..UFX4 and the web page");
_Static_assert(SC_ITEMS_PLAITS == SC_PLAITS && SC_ITEMS_JUNO == SC_JUNO && SC_ITEMS_DAISYSP == SC_DAISYSP &&
               SC_ITEMS_6_OP_FM == SC_FM && SC_ITEMS_MD == SC_MD && SC_ITEMS_WAVETABLE == SC_WAVETABLE &&
               SC_ITEMS_DSP_SAMPLE == SC_DSPS && SC_ITEMS_SAMPLER == SC_SAMPLER && SC_ITEMS_GRANULAR == SC_GRANULAR &&
               SC_ITEMS_LIVE_IN == SC_LIVEIN && SC_ITEMS_CHOP == SC_CHOP && SC_ITEMS_MULTISAMPLE == SC_MSAMP,
               "items.toml's order is the machines' order");

/* a live sound's word for sound index i (see "0.5.3's sounds") */
#define SC_LIVE_WORD(i) (0x14 + 2 * (i))
#define SC_LIVE_MACHINE 104                             /* and its machine byte */

/* value texts, from the sound's word (8.8): the zones are the services' (upstream's), value x n / 128 */
static int sc_zone(int32_t value, int n) {
  int32_t i = (value * n) >> 15;
  return i < 0 ? 0 : i > n - 1 ? n - 1 : (int)i;
}
/* and what they write */
static int sc_put(char *buf, const char *s) {
  int n = 0;
  while (s[n] && n < 11) { buf[n] = s[n]; n++; }
  buf[n] = 0;
  return 1;
}
static int sc_num(char *buf, int n, int v, int digits) {   /* v at n, at least digits wide */
  char d[4];
  int k = 0;
  do { d[k++] = (char)('0' + v % 10); v /= 10; } while (v && k < 4);
  while (k < digits) d[k++] = '0';
  while (k) buf[n++] = d[--k];
  buf[n] = 0;
  return 1;
}

/* Request numbers (decided 2026-12-22): 0..11 the tracks, 12 Play (play.c), 13 Modulation (modulation.c), 14
   Library, 15 Display (display.c; control services), 16 and 17 the send FX, 18..29 each track's TRACK OUT, 30 the
   recorder (recorder.c), 31 and 32 the send FX's user slots, 33 the auto sampler's machine (recorder.c), 34..45 each track's
   INSERT (inserts.c), 46 bus 3's chain (buses.c), 47 MASTER (master.c).
   services/common/requests.h has the same numbers for the services. */
#define TRK_REQ 18
#define SFX_SLOTS 2
#define REC_REQ (TRK_REQ + XR_TRACKS)
#define SFX_USER_REQ (REC_REQ + 1)
#define SPARE_REQ (SFX_USER_REQ + SFX_SLOTS)
#define INS_REQ (SPARE_REQ + 1)
#define BUS_REQ (INS_REQ + XR_TRACKS)
#define MST_REQ (BUS_REQ + 1)
#define SC_NREQS (MST_REQ + 1)
/* Route numbers: 0..11 each track's group into its TRACK OUT (left), 12..29 the send FX's, then seven a track out of its
   TRACK OUT (in a row, for the core's mute: TRK, PRE L and R, FEED, POST L and R, FEED into STUTTER), then the right of each group, then
   the send FX's user slots, then the recorder's, then two a track out of its INSERT, then the master's, then the box's channels into GRANULAR and LIVE IN,
   twelve a track (samples.c), the sidechains' sources (inserts.c), and the voices' ways into the buses, six a track, with bus 3's way out (buses.c), then the Analog Four's and the computer's (outside.c): last, so
   that where the box has no route left it is one of these that is refused. */
#define TRK_ROUTE_IN_L(t) (t)
#define TRK_NOUTS 7
#define TRK_ROUTE_OUT(t) (SFX_ROUTE + SFX_NROUTES + TRK_NOUTS * (t))
#define TRK_ROUTE_IN_R(t) (SFX_ROUTE + SFX_NROUTES + TRK_NOUTS * XR_TRACKS + (t))
#define SFX_ROUTE_USER TRK_ROUTE_IN_R(XR_TRACKS)
#define REC_ROUTE (SFX_ROUTE_USER + SFX_SLOTS * SFX_USER_ROUTES)
#define REC_NROUTES 51
#define INS_ROUTE (REC_ROUTE + REC_NROUTES)
#define INS_NROUTES (2 * XR_TRACKS)
#define MST_ROUTE (INS_ROUTE + INS_NROUTES)
#define MST_NROUTES 12
#define SM_ROUTE (MST_ROUTE + MST_NROUTES)
#define SM_NROUTES (12 * XR_TRACKS)
#define INS_KEY_ROUTE (SM_ROUTE + SM_NROUTES)
#define INS_NKEYS (4 * (XR_TRACKS + SFX_SLOTS + 3))
#define BUS_ROUTE (INS_KEY_ROUTE + INS_NKEYS)
#define BUS_TRACK_ROUTES 6
#define BUS_ROUTE_OUT (BUS_ROUTE + BUS_TRACK_ROUTES * XR_TRACKS)
#define EXT_ROUTE (BUS_ROUTE_OUT + 2)
#define EXT_CHANNELS 12
#define EXT_NROUTES (2 + 2 * EXT_CHANNELS)
#define SC_NROUTES (EXT_ROUTE + EXT_NROUTES)

/* Shed ranks (Q33, the highest shed first): inserts above the tracks, the tracks from the highest track down, then
   send FX, then the master. The voice groups and their TRACK OUTs take 16 + track, the send FX 8 and 9 and
   their user slots 10 and 11 (sendfx.c);
   MASTER 7, the recorder 6, Library 5, Play 4 and Modulation 3, 48 + track the INSERTs.
   The auto sampler's machine takes 40: it goes before any track does; Display, 41, before all that sounds. */
#define SC_RANK_TRACK 16

/* What sc_param_block reads in every block, on one line of the data cache (16 bytes). */
static struct {
  volatile uint16_t lh, lt;             /* play.c: the queue of word locks, its writer's end and its reader's */
  uint8_t nlk;                          /* play.c: the word locks that hold */
  volatile uint8_t on;                  /* Play has answered the hello */
  volatile uint8_t owe;                 /* play.c: some pad's end is still to be said */
  volatile uint8_t let;                 /* the audio interrupt has let go of all of Play's since it went */
  volatile uint8_t rest;                /* trk_block found nothing to do: until the kit changes, a look or a hit */
  volatile uint8_t awake;               /* params.c: the audio interrupt has something to do */
  volatile uint8_t notes;               /* the Modulation service wants 'N' */
  uint8_t look;                         /* blocks since the QUICK PERF knob was looked at */
  int32_t kit;                          /* the audio side's kit as trk_block last saw it */
} __attribute__((aligned(16))) hot = { .kit = -1 };

#include "users.c"
#include "browse.c"
#include "row_names.c"
#include "sendfx.c"
#include "trackout.c"
#include "inserts.c"
#include "master.c"
#include "buses.c"
#include "outside.c"
#include "play.c"
#include "play_pages.c"
#include "samples.c"
#include "recorder.c"
#include "midi.c"
#include "knobs.c"
#include "params.c"
static int sc_mine(int m);
#include "modulation.c"
#include "display.c"
extern struct xr_mod sc_xr;
#include "scene_lock.c"
#include "status.c"
#include "src_view.c"
#include "msg_box.c"
#include "juno.c"
#include "up_map.c"
#include "bank_list.c"

/* --- each audio block ------------------------------------------------------------------------------------------------------
 * ev_param_block, once before stock's LFO pass and once after it: play.c's, trackout.c's, params.c's and modulation.c's
 * parts, in that order. In most blocks none has anything to do. Asking here costs a few lines of the instruction cache,
 * where a call of each, twice a block, cost about 1.5 % of the Rytm's CPU. */
void sc_param_block(uint32_t pre);
void sc_param_block(uint32_t pre) {
  if (pre) {
    if (hot.lt != hot.lh || (hot.on ? hot.owe || hot.nlk || !mi_rests() : !hot.let)) pl_words(1);
    if (!hot.rest || hot.kit != TRK_AUDIO_KIT()) trk_block(1);
    if (hot.awake) prm_block(1);
    if (hot.notes) md_trigs();
    if (++hot.look >= MD_QP_LOOK) { hot.look = 0; md_look(); }
  } else {
    if (hot.nlk) pl_words(0);
    if (hot.awake) prm_block(0);
  }
}

/* --- the link: one voice-group request per track, the send FX's, then one TRACK OUT per track ------------- */

static struct xl_part sc_parts[XR_TRACKS][SC_NMACH];   /* room for every machine, as xr.h asks */
static uint16_t sc_count[XR_TRACKS][SC_NMACH], sc_first[XR_TRACKS][SC_NMACH];
#define SC_REQ(t) { .rank = SC_RANK_TRACK + (t), .control = XL_NONE, .parts = sc_parts[t], .g_count = sc_count[t], \
                    .g_first = sc_first[t], .g_group = XW_NONE14 }
static struct xl_req sc_reqs[SC_NREQS] = { SC_REQ(0), SC_REQ(1), SC_REQ(2), SC_REQ(3), SC_REQ(4), SC_REQ(5),
                                            SC_REQ(6), SC_REQ(7), SC_REQ(8), SC_REQ(9), SC_REQ(10), SC_REQ(11),
                                            PL_REQ_INIT, MD_REQ_INIT, LIB_REQ_INIT, DSP_REQ_INIT,
                                            SFX_REQ_INIT(0), SFX_REQ_INIT(1),
                                            TRK_REQ_INIT(0), TRK_REQ_INIT(1), TRK_REQ_INIT(2), TRK_REQ_INIT(3),
                                            TRK_REQ_INIT(4), TRK_REQ_INIT(5), TRK_REQ_INIT(6), TRK_REQ_INIT(7),
                                            TRK_REQ_INIT(8), TRK_REQ_INIT(9), TRK_REQ_INIT(10), TRK_REQ_INIT(11),
                                            REC_REQ_INIT, SFX_USER_INIT(0), SFX_USER_INIT(1), SPARE_REQ_INIT,
                                            INS_REQ_INIT(0), INS_REQ_INIT(1), INS_REQ_INIT(2), INS_REQ_INIT(3),
                                            INS_REQ_INIT(4), INS_REQ_INIT(5), INS_REQ_INIT(6), INS_REQ_INIT(7),
                                            INS_REQ_INIT(8), INS_REQ_INIT(9), INS_REQ_INIT(10), INS_REQ_INIT(11),
                                            BUS_REQ_INIT, MST_REQ_INIT };
static struct xl_route sc_routes[SC_NROUTES];

static uint8_t sc_state;                                /* the session's last state (xl's session bits), for tests */
static void sc_session(struct xl *x, uint8_t mod, int state) {
  (void)x; (void)mod;
  sc_state = (uint8_t)state;
  if (!(state & XL_S_OPEN) || (state & XL_S_FRESH)) {   /* a runtime back within a tick opens without a close */
    fxin_closed();
    ins_closed((state & XL_S_FRESH) != 0);
    mst_closed((state & XL_S_FRESH) != 0);
    bus_closed((state & XL_S_FRESH) != 0);
    pl_closed((state & XL_S_FRESH) != 0);
    usr_closed((state & XL_S_FRESH) != 0);
    rec_closed((state & XL_S_FRESH) != 0);
    md_closed((state & XL_S_FRESH) != 0);
    dsp_closed((state & XL_S_FRESH) != 0);
  }
}
static void sc_grant(struct xl *x, uint8_t mod, uint8_t req) {
  (void)x; (void)mod;
  if (req < XR_TRACKS) trk_grant(req, 0);               /* a voice: the core reads it too */
  else if (req >= SFX_REQ && req < SFX_REQ + SFX_SLOTS) sfx_grant(req - SFX_REQ);
  else if (req >= TRK_REQ && req < TRK_REQ + XR_TRACKS) trk_grant(req - TRK_REQ, 1);
  else if (req >= INS_REQ && req < INS_REQ + XR_TRACKS) { ins_grant(req - INS_REQ); trk_track(req - INS_REQ); }
  else if (req == BUS_REQ) bus_grant();
  else if (req == MST_REQ) mst_grant();
  else if (req >= SFX_USER_REQ && req < SFX_USER_REQ + SFX_SLOTS) sfx_user_grant(req - SFX_USER_REQ);
  else if (req == PL_REQ) pl_grant();
  else if (req == LIB_REQ) usr_grant();
  else if (req == REC_REQ) rec_grant();
  else if (req == MD_REQ) md_grant();
  else if (req == DSP_REQ) dsp_grant();
  else if (req == SPARE_REQ) spare_grant();
}
static int sc_live(struct xl *x, uint8_t mod, int turn) {
  (void)x; (void)mod; (void)turn;
  sfx_again();
  trk_again();
  smp_src_again();
  pl_live();
  usr_again();
  rec_again();
  md_again();
  return 0;
}
static void sc_msg(struct xl *x, uint8_t mod, uint16_t inst, const uint8_t *packed, int len) {
  (void)x; (void)mod;
  /* usr_msg takes whatever else Library says, so it comes after the others of Library's */
  if (!pl_msg(inst, packed, len) && !bw_msg(inst, packed, len) && !rn_msg(inst, packed, len) && !bl_msg(inst, packed, len) && !ext_msg(inst, packed, len) && !mb_msg(inst, packed, len) && !rec_msg(inst, packed, len) && !jn_msg(inst, packed, len) && !fxin_msg(inst, packed, len) && !usr_msg(inst, packed, len) && !md_msg(inst, packed, len)) dsp_msg(inst, packed, len);
}
static int sc_msg_now(struct xl *x, uint8_t mod, uint16_t inst, const uint8_t *packed, int len) {
  (void)x; (void)mod;
  return pl_msg_now(inst, packed, len) || md_msg_now(inst, packed, len);
}
static const struct xl_cbs sc_cbs = { .session = sc_session, .grant = sc_grant, .live = sc_live, .msg = sc_msg,
                                      .msg_now = sc_msg_now };
static struct xl_mod sc_mod = { .id = SC_PAYLOAD, .label = { 7, "SIDECAR" }, .cb = &sc_cbs, .reqs = sc_reqs,
                                .routes = sc_routes, .nroutes = SC_NROUTES, .nreqs = SC_NREQS };

static void sc_page_want(uint16_t inst, int open) {     /* a service's own page: Play's, Library's or Modulation's */
  pl_page_want(inst, open);
  rec_page_want(inst, open);
  md_page_want(inst, open);
  st_wanted(inst, open);
}
static const struct xn_page sc_pages[] = { TRK_PAGE, ST_PAGE };
static const struct xn_key sc_keys[] = { TRK_SHORTCUT(0), PL_SHORTCUTS, ST_SHORTCUTS, MD_SHORTCUTS, DSP_SHORTCUTS };
struct xb_decl sc_decl = { .mod = &sc_mod, .items = sc_items, .nitems = SC_ITEMS_COUNT, .payload = SC_PAYLOAD,
                           .page_want = sc_page_want,
                           .samples = 1,                /* Library's rows and the sample machines: the core's box sample pool */

                           .pages = sc_pages, .npages = sizeof sc_pages / sizeof sc_pages[0],
                           .keys = sc_keys, .nkeys = sizeof sc_keys / sizeof sc_keys[0] };

/* --- the machines ------------------------------------------------------------------------------------------------
 * Upstream's P1..P8 are the services' parameters 0..7 (services/README.md). core-ar2 shows sound index 9 (its
 * knobs[0]) on H and indices 10..16 on A..G, so P8 is index 9 and P1..P7 are 10..16: the knobs read A..H as
 * upstream's pages do, and `param` maps the block's words (index 9 first) back to P8, P1..P7. */
#define SC_PARAM { 7, 0, 1, 2, 3, 4, 5, 6 }
#define SC_MACH(i, nm, lb, ...) { .slot = SC_SLOT(i), .item = (i), .page = XR_NONE, .plays = 1, .param = SC_PARAM, \
                             .base = nm, .base_label = lb, .name = nm, .label = lb, __VA_ARGS__ }
/* P9..P16 too, the SMPL page's sample words (samples.c). jump: the block words that pick a thing */
#define SC_MACH16(i, nm, lb, jump, ...) { .slot = SC_SLOT(i), .item = (i), .page = XR_NONE, .plays = 1, .param = { __VA_ARGS__ }, \
                                    .nparam = 16, .jumps = (jump), .base = nm, .base_label = lb, .name = nm, .label = lb }
#define SC_P16 7, 0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 15
static struct xr_machine sc_machines[SC_NMACH] = {
  SC_MACH16(SC_PLAITS, "PLAITS", "PLTS", 0, SC_P16),
  SC_MACH(SC_JUNO, "JUNO", "JUNO"),
  SC_MACH(SC_DAISYSP, "DAISYSP", "DSP"),
 /* P13..P16 are the chord, the sample words 21..24 (samples.c); it has no P9..P12 */
  { .slot = SC_SLOT(SC_FM), .item = SC_FM, .page = XR_NONE, .plays = 1, .nparam = 16, .base = "6-OP FM", .base_label = "6OP",
    .name = "6-OP FM", .label = "6OP", .param = { 7, 0, 1, 2, 3, 4, 5, 6, XR_PNONE, XR_PNONE, XR_PNONE, XR_PNONE, 12, 13, 14, 15 } },
  SC_MACH16(SC_MD, "MD", "MD", 0, 7, 0, 1, 2, 3, 4, 5, 6, 8, 9, 10, XR_PNONE, XR_PNONE, XR_PNONE, XR_PNONE, XR_PNONE),   /* P9..P11 ENGINE TYPE LEV */
  SC_MACH16(SC_WAVETABLE, "WAVETABLE", "WTBL", 1 << 1 | 1 << 12, SC_P16),   /* TBL (P1) and TBLB (P13) name a table */
  /* P9..P16 too, the sample words (samples.c); SAMPLER has no use for P1..P8 */
  /* jumps: bit 10 SMP (P11), bit 1 the row in P1 */
  SC_MACH16(SC_DSPS, "DSP SAMPLE", "DSPS", 1 << 10, 7, 0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 15),
  SC_MACH16(SC_SAMPLER, "SAMPLER", "SMPR", 1 << 10, XR_PNONE, XR_PNONE, XR_PNONE, XR_PNONE, XR_PNONE, XR_PNONE, XR_PNONE, XR_PNONE,
            8, 9, 10, 11, 12, 13, 14, 15),
  SC_MACH16(SC_GRANULAR, "GRANULAR", "GRAN", 1 << 1, 7, 0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 15),
  SC_MACH16(SC_LIVEIN, "LIVE IN", "LVIN", 0, 7, 0, 1, 2, 3, 4, 5, 6, 8, XR_PNONE, XR_PNONE, XR_PNONE, XR_PNONE, XR_PNONE,
            XR_PNONE, XR_PNONE),
  SC_MACH16(SC_CHOP, "CHOP", "CHOP", 1 << 1, 7, 0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 15),
  SC_MACH16(SC_MSAMP, "MULTISAMP", "MSMP", 1 << 1, 7, 0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 15),
/* nparam is 16 while its plugin has a second page of knobs (knobs.c) */
#define SC_USER(k) { .slot = USR_SLOT0 + (k), .item = SC_ITEMS_U1 + (k), .page = XR_NONE, .plays = 1, .param = { SC_P16 }, \
                     .nparam = 8, .base = usr_base[k], .base_label = usr_label[k] }
  SC_USER(0), SC_USER(1), SC_USER(2), SC_USER(3), SC_USER(4),
};

/* Every track may play every machine, as 0021's (home -1, every voice). */
#define SC_ALL XR_NONE
struct xr_mod sc_xr = { &sc_decl, sc_machines, SC_NMACH,
  { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 },             /* track t: request t */
  { XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE },
                                                        /* trackout.c routes the groups and names the outs (xr_outs) */
  { XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE, XL_NONE },
  { 0 },
  pl_trig, 0, { 0 },                                    /* the trigs of Play's tracks */
  trk_hit,                                              /* TRACK OUT's values go ahead of a hit */
  pl_keys };                                            /* the keyboards' notes: Play's */

/* What Play is told of a track (33): upstream's voice byte, the voice's number and the machine's flag */
static int sc_voice_byte(int track) {
  static const uint8_t voice[12] = { 0, 2, 7, 7, 1, 3, 5, 5, 4, 4, 6, 6 };
  static const uint8_t flag[SC_NMACH] = { 0x00, 0x08, 0x10, 0x48, 0x40, 0x28, 0x20, 0x20, 0x38, 0x78, 0x18, 0x30, 0x50, 0x58, 0x60, 0x68, 0x70 };
  const struct xr_machine *m = xr_track(track, 0, 0);
  if (mi_on(track)) return voice[track];                /* no flag is left for the MIDI machine: mi_tracks */
  return m >= sc_machines && m < sc_machines + SC_NMACH ? voice[track] | flag[m - sc_machines] : PL_NONE;
}

/* The knobs, A..H as upstream 0.5.3's machine pages, defaults the services' (0..127). knobs[0] is H.
 * CORE_MACHINE_ORDER (core-ar2 0.38): the SRC page shows knobs[1..7] on A..G and knobs[0] on H in every slot. Without
 * it the hidden slots 40, 41 and 42 keep their stock machine's order on A..G (6-OP FM read P1 P4 P3 P2 P5 P7 P6,
 * JUNO P1 P4 P6 P2 P7 P5 P3, MD P1 P3 P4 P2 P7 P5 P6 in the skeleton's emulator gate, 2026-12-20); the TEST slots
 * 44, 46 and 51 get the public order from core-ar2 0.15 either way. The sound's words do not move. From core-ar2 0.38 the
 * flag also gives each knob its position's CC and NRPN, CC 16..23 and NRPN 1:0..7 on A..H as on 0.5.3 (knobs[0] on H:
 * CC 23). */
#define K(n, l, d) { n, l, 0, 127, d, 0 }
#define KC(n, l, d) { n, l, 0, 127, d, 1 }                 /* centred, as stock's Tune */

/* --- how the knobs look and read ---------------------------------------------------------------------------------
 * 0.5.3 gave each record the look of a stock knob (0021's copy_desc, 0026's cu_knob looks) and its own value text,
 * by the slot's record ids. Here the same through core-ar2: CORE_MACHINE_LOOKS (a stock id's look per knob) and
 * CORE_MACHINE_FNS (core-ar2 0.38: the value text by knob, so no record id is named). Without them a TEST slot's
 * records draw as the test machine's (PLAITS' LPG and TUN and DAISYSP's ENG as switches, WAVETABLE's CUT as ERR and
 * SUB as a number) and no knob shows a name (the skeleton's emulator gate, 2026-12-20). The looks, 0.5.3's:
 *   SC_DIAL   103 BD HARD DEC, a 0..127 dial (0021's REC_DIAL)
 *   SC_TUNE   100 BD HARD TUN, a centred dial (REC_TUNE)
 *   SC_LEVEL  101 BD HARD LEV, a level bar (REC_LEVEL)
 *   SC_BIPOL   40 SMPL FIN, a centred dial (REC_BIPOLAR)
 *   SC_NAME    41 SMP's number look, which draws the value's text in place of the graphic: ENG, PAT, TBL, WARP and
 *              INP read as names where 0.5.3 drew its text there */
#define SC_DIAL { 103, 0 }
#define SC_TUNE { 100, 0 }
#define SC_LEVEL { 101, 0 }
#define SC_BIPOL { 40, 0 }
#define SC_NAME { 41, 0 }

/* PLAITS' 17 models (0021's ext_engine_names, curated 2026-10-09) */
static const char sc_plaits_eng[17][8] = { "VA VCF", "PHASDST", "WAVTERR", "STRMACH", "CHIPTUN", "VA", "WAVSHAP",
  "2OP FM", "GRANULR", "HARMONC", "WAVETBL", "CHORDS", "SPEECH", "SWARM", "PARTICL", "STRING", "MODAL" };
/* DAISYSP's models and what strikes the resonator (0021's dsp_engine_names, dsp_input_names) */
static const char sc_dsp_eng[3][7] = { "MODAL", "STRING", "RESON" };
static const char sc_dsp_inp[11][6] = { "INT", "NAT", "NOISE", "BD", "SD", "RS/CP", "BT", "LT", "MT/HT", "CH/OH",
                                        "CY/CB" };
/* WAVETABLE's warp modes (0026's cu_warp, nine zones since 0.5.2) */
static const char sc_warp[9][5] = { "OFF", "SYNC", "PWM", "FM", "FRMT", "QNT", "BEND", "SQZE", "RM" };

static int sc_text_plaits(int32_t k, int32_t v, char *buf) {
  return k == 1 ? sc_put(buf, sc_plaits_eng[sc_zone(v, 17)]) : 0;
}
static int sc_text_daisysp(int32_t k, int32_t v, char *buf) {
  return k == 1 ? sc_put(buf, sc_dsp_eng[sc_zone(v, 3)]) : k == 5 ? sc_put(buf, sc_dsp_inp[sc_zone(v, 11)]) : 0;
}
/* JUNO's and 6-OP FM's PAT: the patch's name in the project's list, "---" for an empty row, past the end the last one, as it plays
   (0021's pat_text). JUNO without a list: the factory patch as the 106's buttons, bank A/B, group 1..8, number 1..8
   (jn_patch_text); so until the names are in, and FM's voice by its number */
static int sc_pat(int list, int p, char *buf) {
  int total;
  const char *name = rn_name(list, 0, p, &total);
  return total ? sc_put(buf, name ? name : "---") : 0;
}
static int sc_text_juno(int32_t k, int32_t v, char *buf) {
  int p = sc_zone(v, 128);
  if (k != 1) return 0;
  if (sc_pat(RN_JUNO, p, buf)) return 1;
  buf[0] = p < 64 ? 'A' : 'B';
  buf[1] = (char)('1' + (p & 63) / 8);
  buf[2] = (char)('1' + p % 8);
  buf[3] = 0;
  return 1;
}
static int sc_text_fm(int32_t k, int32_t v, char *buf) {
  int p = sc_zone(v, 128);
  return k != 1 ? 0 : sc_pat(RN_FM, p, buf) ? 1 : sc_num(buf, 0, p, 1);
}
/* WAVETABLE's TBL: the table's name; WARP: the mode */
static int sc_text_wavetable(int32_t k, int32_t v, char *buf) {
  if (k == 1) return sm_value(V_TABLE, v, buf);
  return k == 3 ? sc_put(buf, sc_warp[sc_zone(v & ~0xff, 9)]) : 0;   /* 0026 zones the whole value: v >> 8 x 9 / 128 */
}
static const struct core_machine_fns sc_fns_plaits = { sc_text_plaits, 0 };
static const struct core_machine_fns sc_fns_juno = { sc_text_juno, 0 };
static const struct core_machine_fns sc_fns_daisysp = { sc_text_daisysp, 0 };
static int sc_text_dsps(int32_t k, int32_t v, char *buf) { return k == 1 ? sc_text_daisysp(k, v, buf) : 0; }
static const struct core_machine_fns sc_fns_dsps = { sc_text_dsps, 0 };
static const struct core_machine_fns sc_fns_fm = { sc_text_fm, 0 };
static const struct core_knob_face *sc_face_wavetable(int32_t k, void *sound) {   /* TBL stays in its bank, as SMP does */
  static struct core_knob_face tbl;
  return k == 1 ? sm_banked(&tbl, sound ? sound : sm_sound(core_current_track()), 10, 1) : 0;
}
static const struct core_machine_fns sc_fns_wavetable = { sc_text_wavetable, sc_face_wavetable };

/* knobs[]' order: [0] is H */
static const struct core_machine_look sc_looks_plaits[8] = { SC_LEVEL, SC_NAME, SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL,
                                                             SC_DIAL, SC_TUNE };
static const struct core_machine_look sc_looks_juno[8] = { SC_DIAL, SC_NAME, SC_BIPOL, SC_BIPOL, SC_BIPOL, SC_BIPOL,
                                                           SC_BIPOL, SC_BIPOL };
static const struct core_machine_look sc_looks_daisysp[8] = { SC_LEVEL, SC_NAME, SC_DIAL, SC_DIAL, SC_DIAL, SC_NAME,
                                                              SC_DIAL, SC_TUNE };
static const struct core_machine_look sc_looks_fm[8] = { SC_DIAL, SC_NAME, SC_BIPOL, SC_BIPOL, SC_DIAL, SC_DIAL,
                                                         SC_TUNE, SC_LEVEL };
static const struct core_machine_look sc_looks_md[8] = { SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL,
                                                         SC_DIAL };
static const struct core_machine_look sc_looks_wavetable[8] = { SC_DIAL, SC_NAME, SC_DIAL, SC_NAME, SC_DIAL, SC_DIAL,
                                                                SC_LEVEL, SC_BIPOL };

/* MD's eight controls are the drum's (samples.c), by its ENGINE and TYPE: their names follow them */
static const struct core_knob_face *sc_face_md(int32_t k, void *sound) {
  static struct core_knob_face f[8];
  const char *const *n = mdt_label[sm_md_set(sound)][(k - 1) & 7];   /* P8, P1..P7 */
  k &= 7;
  f[k].name = n[0][0] ? n[0] : "-";
  f[k].label = n[1][0] ? n[1] : "-";
  return &f[k];
}
static const struct core_machine_fns sc_fns_md = { 0, sc_face_md };

#define SC_FLAGS (CORE_MACHINE_ORDER | CORE_MACHINE_LOOKS | CORE_MACHINE_FNS)
#define SC_ENTRY(sym, i, looks, fns, ...) \
  const struct core_machine sym = { SC_SLOT(i), xr_engine, -1, 0xFF, SC_FLAGS, sc_machines[i].name, \
                                    sc_machines[i].label, { __VA_ARGS__ }, looks, fns }
SC_ENTRY(sc_machine_plaits, SC_PLAITS, sc_looks_plaits, &sc_fns_plaits, K("Level", "LEV", 100),
         K("Engine", "ENG", 45), K("Harmonics", "HRM", 64), K("Timbre", "TIM", 64), K("Morph", "MOR", 64),
         K("Decay", "DEC", 64), K("LPG Colour", "LPG", 64), KC("Tune", "TUN", 64));
SC_ENTRY(sc_machine_juno, SC_JUNO, sc_looks_juno, &sc_fns_juno, K("Gate", "LEN", 64),
         K("Patch", "PAT", 0), K("Cutoff", "CUT", 64), K("Resonance", "RES", 64), K("Env Amount", "ENV", 64),
         K("Attack", "ATK", 64), K("Decay", "DEC", 64), K("Release", "REL", 64));
SC_ENTRY(sc_machine_daisysp, SC_DAISYSP, sc_looks_daisysp, &sc_fns_daisysp, K("Level", "LEV", 100),
         K("Engine", "ENG", 45), K("Structure", "STR", 64), K("Brightness", "BRI", 64), K("Damping", "DMP", 64),
         K("Input", "INP", 64), K("Exciter", "EXC", 64), KC("Tune", "TUN", 64));
SC_ENTRY(sc_machine_fm, SC_FM, sc_looks_fm, &sc_fns_fm, K("Length", "LEN", 64),
         K("Patch", "PAT", 45), K("Timbre", "TIM", 64), K("Morph", "MOR", 64), K("Decay", "DEC", 64),
         K("LPG Colour", "LPG", 64), KC("Tune", "TUN", 64), K("Level", "LEV", 100));
SC_ENTRY(sc_machine_md, SC_MD, sc_looks_md, &sc_fns_md, K("Param 8", "P8", 24),   /* FM BD, as 0.5.3 starts it */
         K("Param 1", "P1", 0), K("Param 2", "P2", 64), K("Param 3", "P3", 32), K("Param 4", "P4", 127),
         K("Param 5", "P5", 35), K("Param 6", "P6", 14), K("Param 7", "P7", 64));
SC_ENTRY(sc_machine_wavetable, SC_WAVETABLE, sc_looks_wavetable, &sc_fns_wavetable, K("Resonance", "RES", 0),
         K("Table", "TBL", 1), K("Position", "POS", 0), K("Warp", "WARP", 0), K("Amount", "AMT", 0),
         K("Unison", "UNI", 0), K("Sub Osc", "SUB", 0), K("Cutoff", "CUT", 64));

/* DSP SAMPLE: its slot has records for 9..12, 15 and 16, and core-ar2 lends it two of a TEST machine no mod fills. A shows SMP
   and ENG is on the SMPL page (samples.c). MIX is 0 at first, 0.5.3's: the sample alone, the resonator an option. P6 has
   0.5.3's label; its host never read it, and neither does the service */
static const struct core_machine_look sc_looks_dsps[8] = { SC_LEVEL, SC_NAME, SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL, SC_TUNE };
const struct core_machine sc_machine_dsps = { SC_SLOT(SC_DSPS), xr_engine, -1, 0xFF,
  SC_FLAGS | CORE_MACHINE_DESTS | CORE_MACHINE_BORROW, sc_machines[SC_DSPS].name, sc_machines[SC_DSPS].label, {
  K("Level", "LEV", 100), K("Engine", "ENG", 45), K("Structure", "STR", 64), K("Brightness", "BRI", 64),
  K("Damping", "DMP", 64), K("Mix", "MIX", 0), K("Seed", "SEED", 64), KC("Tune", "TUN", 64) }, sc_looks_dsps, &sc_fns_dsps };
/* SAMPLER: every knob is a sample word (samples.c), so the slot's own records show nowhere and stay stock's */
const struct core_machine sc_machine_sampler = { SC_SLOT(SC_SAMPLER), xr_engine, -1, 0xFF, 0, sc_machines[SC_SAMPLER].name,
  sc_machines[SC_SAMPLER].label, { { 0 } }, 0, 0 };

/* The four with records of core-ar2's shared set (CORE_MACHINE_SHARE): their slots, the TEST machines 47, 48, 49 and 52, have 17
   records among them. The names, looks, defaults and texts are 0.5.3's (0026's cu_grk, cu_lik, cu_cpk, cu_srck); a list
   reads as a name in place of the dial. SRC and INST are rows, as SMP is: centred is the record's fine flag, with which a
   saved p-lock keeps the word's fraction, the bank */
static const struct core_knob_face *sc_face_row(int32_t k, void *sound, int def) {
  static struct core_knob_face row;
  return k == 1 ? sm_banked(&row, sound ? sound : sm_sound(core_current_track()), 10, def) : 0;
}
static const struct core_knob_face *sc_face_src(int32_t k, void *sound) { return sc_face_row(k, sound, 10); }
static const struct core_knob_face *sc_face_inst(int32_t k, void *sound) { return sc_face_row(k, sound, 0); }
#define SC_VALUES(fn, ...) \
  static int fn(int32_t k, int32_t v, char *buf) { \
    static const uint8_t kind[8] = { __VA_ARGS__ };     /* P8, P1..P7 */ \
    return sm_value(kind[k & 7], v, buf); \
  }
SC_VALUES(sc_text_granular, V_WIN, V_ROW, V_LOOK, V_LOOK, V_LOOK, V_LOOK, V_LOOK, V_LOOK)
SC_VALUES(sc_text_livein, V_LOOK, V_INPT, V_LOOK, V_GATE, V_LOOK, V_MON, V_LOOK, V_LOOK)
SC_VALUES(sc_text_chop, V_LOOK, V_ROW, V_SLC, V_SEMI, V_PCT, V_SEED, V_PCT, V_PCT)
SC_VALUES(sc_text_msamp, V_LOOK, V_INSTR, V_LOOK, V_LOOK, V_ONOFF, V_LOOK, V_LOOK, V_LOOK)
static const struct core_machine_fns sc_fns_granular = { sc_text_granular, sc_face_src };
static const struct core_machine_fns sc_fns_livein = { sc_text_livein, 0 };
static const struct core_machine_fns sc_fns_chop = { sc_text_chop, sc_face_src };
static const struct core_machine_fns sc_fns_msamp = { sc_text_msamp, sc_face_inst };
static const struct core_machine_look sc_looks_granular[8] = { SC_NAME, SC_NAME, SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL };
static const struct core_machine_look sc_looks_livein[8] = { SC_LEVEL, SC_NAME, SC_BIPOL, SC_LEVEL, SC_DIAL, SC_NAME, SC_DIAL, SC_DIAL };
static const struct core_machine_look sc_looks_chop[8] = { SC_LEVEL, SC_NAME, SC_DIAL, SC_BIPOL, SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL };
static const struct core_machine_look sc_looks_msamp[8] = { SC_BIPOL, SC_NAME, SC_DIAL, SC_LEVEL, SC_NAME, SC_BIPOL, SC_BIPOL, SC_BIPOL };
#define SC_SHARED(sym, i, looks, fns, ...) \
  const struct core_machine sym = { SC_SLOT(i), xr_engine, -1, 0xFF, SC_FLAGS | CORE_MACHINE_DESTS | CORE_MACHINE_SHARE, \
                                    sc_machines[i].name, sc_machines[i].label, { __VA_ARGS__ }, looks, fns }
SC_SHARED(sc_machine_granular, SC_GRANULAR, sc_looks_granular, &sc_fns_granular, K("Window", "WIN", 0),
          KC("Source", "SRC", 10), K("Position", "POS", 0), K("Spray", "SPRY", 20), K("Grain Size", "SIZE", 64),
          K("Density", "DENS", 64), K("Pitch Rand", "PRND", 0), K("Reverse", "REV", 0));
SC_SHARED(sc_machine_livein, SC_LIVEIN, sc_looks_livein, &sc_fns_livein, K("Sustain", "SUS", 0),
          K("Input", "INPT", 80), K("Gain", "GAIN", 64), K("Gate", "GATE", 0), K("Hold", "HOLD", 28),
          K("Monitor", "MON", 0), K("Attack", "ATK", 0), K("Decay", "DEC", 77));
SC_SHARED(sc_machine_chop, SC_CHOP, sc_looks_chop, &sc_fns_chop, K("Level", "LEV", 100),
          KC("Sample", "SRC", 10), K("Slice", "SLC", 0), K("Tune", "TUNE", 64), K("Morph", "MRPH", 0),
          K("Shuffle Seed", "SEED", 0), K("Neighbour", "NBR", 0), K("Velocity", "VEL", 64));
SC_SHARED(sc_machine_msamp, SC_MSAMP, sc_looks_msamp, &sc_fns_msamp, K("Release", "REL", 64),
          KC("Instrument", "INST", 0), K("Velocity", "VEL", 127), K("Level", "LEV", 100), K("Release Trig", "RTRG", 0),
          K("Attack", "ATK", 64), K("Decay", "DEC", 64), K("Sustain", "SUS", 64));

/* the user slots: plain names and dials, until the slot's plugin has said what its knobs are (knobs.c) */
#define SC_USER_ENTRY(sym, k) \
  static int sym##_text(int32_t p, int32_t v, char *buf) { return pk_text(k, (p - 1) & 7, v, buf); } \
  static const struct core_knob_face *sym##_face(int32_t p, void *sound) { (void)sound; return pk_face(k, (p - 1) & 7); } \
  static const struct core_machine_fns sym##_fns = { sym##_text, sym##_face }; \
  SC_ENTRY(sym, SC_USER1 + (k), sc_looks_md, &sym##_fns, K("Param 8", "P8", 64), K("Param 1", "P1", 64), K("Param 2", "P2", 64), \
           K("Param 3", "P3", 64), K("Param 4", "P4", 64), K("Param 5", "P5", 64), K("Param 6", "P6", 64), K("Param 7", "P7", 64))
SC_USER_ENTRY(sc_machine_u1, 0);
SC_USER_ENTRY(sc_machine_u2, 1);
SC_USER_ENTRY(sc_machine_u3, 2);
SC_USER_ENTRY(sc_machine_u4, 3);
SC_USER_ENTRY(sc_machine_u5, 4);

/* the MIDI machine (midi.c): no xr machine, so an engine and names of its own. 0 is OFF on every knob but CHAN. Slot 50
   has no records for PROG and PB: core-ar2 lends it two of a TEST machine no mod fills (CORE_MACHINE_BORROW) */
static int mi_src_text(int32_t k, int32_t value, char *buf) {
  static const char dst[4][5] = { "OFF", "DIN", "USBC", "USBA" };
  int v = value >> 8;
  if (v < 0) v = 0;
  if (k == 1) return sc_put(buf, dst[sc_zone(value, 4)]);
  if (k == 2) return sc_num(buf, 0, sc_zone(value, 16) + 1, 1);
  if (!v) return sc_put(buf, "OFF");
  if (k == 5) return sc_num(buf, 0, v, 1);              /* PROG as a synth counts them */
  if (k == 6) {                                         /* PB, 64 the centre */
    if (v == 64) return sc_put(buf, "0");
    buf[0] = v < 64 ? '-' : '+';
    return sc_num(buf, 1, v < 64 ? 64 - v : v - 64, 1);
  }
  return sc_num(buf, 0, k == 3 || k == 4 ? v - 1 : (v - 1) * 127 / 126, 1);   /* a bank; AT and MW as they are sent */
}
static const struct core_machine_fns mi_fns = { mi_src_text, 0 };
static const struct core_machine_look mi_looks[8] = { SC_DIAL, SC_NAME, SC_NAME, SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL, SC_DIAL };
const struct core_machine sc_machine_midi = { MI_SLOT, mi_engine, -1, 0xFF,
  SC_FLAGS | CORE_MACHINE_DESTS | CORE_MACHINE_BORROW, "MIDI", "MIDI", {
  K("Mod Wheel", "MW", 0), K("Destination", "DST", 32), K("Channel", "CHAN", 0), K("Bank", "BANK", 0),
  K("Sub Bank", "SBNK", 0), K("Program", "PROG", 0), K("Pitch Bend", "PB", 0), K("Aftertouch", "AT", 0) }, mi_looks, &mi_fns };

/* --- 0.5.3's sounds ----------------------------------------------------------------------------------------------
 * Upstream 0.5.3 kept P1..P8 at sound indices 9..16 (ext_render's report: block word k is P(k+1)) and patched the SRC
 * page to show index 9 on A. core-ar2 shows index 9 on H, so this mod keeps P8 at index 9 and P1..P7 at 10..16
 * (above). A sound 0.5.3 saved is turned round once as it loads (core-ar2 0.20's ev_store_adopt, on every load path:
 * project, library, pool, SysEx, copy): when its machine is one of these twelve or a user slot, index 9 takes its P8 (index 16) and
 * 10..16 its P1..P7 (9..15).
 *   - Which sounds: only those handed over with no layout ID (id 0). 0.5.3 used no core storage, so its sounds carry
 *     none; this mod declares a sound field (sc_conv, set on each sound turned round), so every sound a build of it
 *     saves carries one, and a later build with another layout gets id != 0 and leaves the words alone. Stock loads
 *     these machines as DISABLE, so a stock save cannot hand one back with id 0.
 *   - The arpeggiator's code (0..1023, 45 of play.c) is read from the stored sound's + 0x78 on every track and kept in
 *     the sound field sc_arp. A user slot's sound has its plugin's fingerprint at + 0x7a: kept in sc_tag (users.c).
 *   - Where: the live sound's word for index i at +0x14 + 2i (0004-lfo-rnd's design.md: index 0 at +0x14; the machine
 *     byte at +104, as expander-core's xr.c reads it). Inferred, not traced: the emulator gate confirms it with a
 *     kit saved by 0.5.3.
 *   - Patterns: 0.5.3's p-locks of P1..P8 are keyed by sound index too. core-ar2 0.38 hands each pattern of a project
 *     with no layout ID to the same handler once the whole project has loaded (STORE_PATTERN); for each track whose
 *     sound in the pattern's kit is one of these machines, core_pattern_locks_map turns the track's locks round
 *     the same way (code 16 to 9, 9..15 to 10..16) and core writes them into the stored project, so it happens once.
 *     A trig's sound lock to a pool sound is not looked at: the kit's sound decides. */
#ifndef SC_MARK                                         /* the host test counts the marks instead */
STORE_FIELD(sc_conv);
#define SC_MARK(live) core_store_set(STORE(sc_conv), (live), 0, 1)
#endif
void sc_adopt(unsigned scope, void *live, const unsigned char *src, unsigned id);
static int sc_mine(int m) {
  int k;
  for (k = 0; k < SC_NMACH; k++) if (m == SC_SLOT(k)) return 1;
  return m == MI_SLOT;
}
/* a lock of code c moves to sc_turn[c]: P8 (16) to 9, P1..P7 (9..15) to 10..16, the rest stay */
static const unsigned char sc_turn[42] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 13, 14, 15, 16, 9, 17, 18, 19, 20, 21,
                                           22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41 };
static void sc_adopt_pattern(void *pat) {
  const uint8_t *snd;
  int t;
  for (t = 0; t < 12; t++)
    if ((snd = core_pattern_sound(pat, t)) != 0 && sc_mine(snd[SC_LIVE_MACHINE]))
      core_pattern_locks_map(pat, t, sc_turn);
}
void sc_adopt(unsigned scope, void *live, const unsigned char *src, unsigned id) {
  uint8_t *snd = (uint8_t *)live;
  uint16_t w[8];
  int k;
  trk_loads = TRK_LOADS;
  if (!live) return;
  if (scope == STORE_KIT) {
    sfx_adopt_kit(live, src, id);
    return;
  }
  if (id) return;
  if (scope == STORE_PATTERN) {
    sc_adopt_pattern(live);
    sfx_adopt_pattern(live);
    return;
  }
  if (scope == STORE_SOUND && src) {                    /* its arpeggiator, two bytes stock leaves alone (0021) */
    unsigned arp = (unsigned)src[0x78] << 8 | src[0x79];
    if (arp && arp <= 0x3ff) PL_ARP_SET(live, arp);
    if (usr_machine_of(snd) >= 0) USR_TAG_SET(live, ((unsigned)src[0x7a] << 8 | src[0x7b]) & 0x3fff);
  }
  if (scope != STORE_SOUND || !sc_mine(snd[SC_LIVE_MACHINE])) return;
  for (k = 0; k < 8; k++) w[k] = *(uint16_t *)(snd + SC_LIVE_WORD(9 + k));
  *(uint16_t *)(snd + SC_LIVE_WORD(9)) = w[7];
  for (k = 0; k < 7; k++) *(uint16_t *)(snd + SC_LIVE_WORD(10 + k)) = w[k];
  SC_MARK(live);
}

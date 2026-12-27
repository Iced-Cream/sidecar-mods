/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/inserts.c - the insert effects on the box: which chain needs its service, the routes through it and its sidechain's
 * source. Included by sidecar.c after trackout.c, which asks here where a track's sound comes from.
 *
 * Replaces, for the expander, what sidecar-firmware ace19d7 core/fx/insert.cpp and sidechain.h did inside one engine (a
 * voice's row through its chain, a key bus every source writes). The settings are not here: Modulation keeps them with each
 * kit, draws the INSERT and MASTER pages and sends the effects their values (decided 2026-12-26). It tells this file
 *
 *   'I' 'N' need[13] key[13] flags   a chain each (0..7 the voices in upstream's order, ins_voice; 8..10 bus 1 to 3, 11 and 12 the master's, master.c): need bit 0 it
 *                    does something, bit 1 it has a TYPE of the send FX, bit 2 an AMP, bits 3 to 5 a voice has a level into bus 1 to 3 (buses.c);
 *                    key its sidechain's source + 1, 0 none; flags bit 0 bus 3 returns POST, bit 1 the
 *                    master's SRC is MIX
 *   'I' 'B' bus base width   bus 1 or 2's HPF or LPF was turned on the INSERT page: the kit's BASE and WID
 *   'I' 'V' voice field value   the touchscreen's INSERTS page set the kit's OUT, LEV, PAN or WID (TRK_OUT ..) of a voice
 *   'I' 'O'          the INSERT page's YES: the INSERT OUT page
 *
 * and hears
 *
 *   'I' 'G' request  its instances are new, and have nothing yet
 *   'I' 'N' 0        all of it again
 *   'I' 'M' off      the stems off ROUTE TO MAIN, a bit each (master.c)
 *   'I' 'B' bus type route base width   the kit's send FX: what its pages show of them
 *
 * A track's INSERT stands between its voice group and its TRACK OUT. It is asked for while the voice's chain does something
 * and the track has a machine of Sidecar's, and once there it stays until the track has none: a chain that does nothing
 * passes the voice untouched, so a kit without one needs no other route. When a chain that is needed finds no room, those
 * kept like that go. A chain with an AMP needs INSERT AMP, which is dearer: where that finds no room, INSERT plays the rest
 * of the chain, and Modulation hears from it that it has no AMP. An insert goes first of all when the Pi runs out (Q33); the runtime then passes the voice dry on the same
 * routes (docs/WIRE.md, the INSERT flag).
 *
 * All of this is the UI task's, but ins_stereo.
 */
#define INS_CHAINS 13
#define INS_BUS 8                                       /* its first bus; bus 1 and 2's chains are in the SEND FX services */
#define INS_KEYS 4                                      /* a source is at most two tracks' two sides */
#define INS_RANK 48                                     /* + track */
#define INS_P_KEY 2                                     /* INSERT's and SEND FX's input */
#define INS_P_OUT_ST 25
#define INS_CH_INPUT 10                                 /* AUDIO IN L among the box's channels, then R */
#define INS_CODE TRK_CODE_INSERT
#define INS_CODE_MASTER 36
#define INS_ROUTE_OUT(t) (INS_ROUTE + 2 * (t))
#define INS_ROUTE_KEY(n) (INS_KEY_ROUTE + INS_KEYS * (n))   /* tracks, bus 1 and 2, the master's two, bus 3 */
_Static_assert(INS_NROUTES == 2 * XR_TRACKS && INS_NKEYS == INS_KEYS * (XR_TRACKS + SFX_SLOTS + 3), "sidecar.c's count of the inserts' routes");

#define INS_FRESH_BUS (1u << (XR_TRACKS + SFX_SLOTS + 1))
#define INS_FRESH_STAGE(t) (1u << (XR_TRACKS + SFX_SLOTS + 2 + (t)))
static struct {
  uint8_t need[INS_CHAINS], key[INS_CHAINS], flags;     /* as Modulation said last */
  uint8_t retry;                                        /* it said something: ask again for what was refused */
  uint32_t fresh;                                       /* 'I' 'G' is due: a bit a track, then the send FX, MASTER, bus 3, and each track's TRACK OUT */
  uint8_t ask;                                          /* 'I' 'N' is due */
  uint8_t told[SFX_SLOTS][4], tell;                     /* 'I' 'B' as said, and a bit a bus to be said again */
} ins;
static struct {
  uint16_t inst;                                        /* XW_NONE14 while it has none */
  uint16_t group, stage;                                /* dropped: the ends of the routes it passes the voice on by */
  uint8_t dropped;
  uint8_t open;                                         /* the routes out of it have been up: the voice goes into it */
  uint8_t plain;                                        /* there was no room for one with AMP */
  volatile uint8_t st;                                  /* OUT ST + 1 as sent, 0 not yet */
} ins_t[XR_TRACKS] = { [0 ... XR_TRACKS - 1] = { .inst = XW_NONE14 } };

/* Upstream's voice of a track, V1..V8 less one: BD BT SD LT CH/OH MT/HT CY/CB RS/CP, where trk_voice has the Rytm's order.
   Modulation numbers the chains and the sidechains' voices by it, the recorder its files */
static int ins_voice(int t) {
  static const uint8_t of[TRK_VOICES] = { 0, 2, 7, 1, 3, 5, 4, 6 };
  return of[trk_voice[t]];
}

#define INS_PART { SC_ITEMS_INSERT, 1, 1 }
static struct xl_part ins_part[XR_TRACKS] = { INS_PART, INS_PART, INS_PART, INS_PART, INS_PART, INS_PART,
                                              INS_PART, INS_PART, INS_PART, INS_PART, INS_PART, INS_PART };
static uint16_t ins_count[XR_TRACKS], ins_first[XR_TRACKS];
#define INS_REQ_INIT(t) { .rank = INS_RANK + (t), .nparts = 1, .control = XL_NONE, .parts = &ins_part[t], \
                          .g_count = &ins_count[t], .g_first = &ins_first[t], .g_group = XW_NONE14 }

/* --- a track's way through its INSERT ------------------------------------------------------------------------------------- */

/* The instance track t's voice goes through, from its group g to its TRACK OUT i: one that was dropped only while both ends
   are those it had, since no new route can be made to it. */
static uint16_t ins_through(int t, uint16_t g, uint16_t i) {
  if (ins_t[t].dropped && (g != ins_t[t].group || i != ins_t[t].stage)) {
    ins_t[t].inst = XW_NONE14;
    ins_t[t].dropped = ins_t[t].open = 0;
  }
  if (!ins_t[t].dropped) { ins_t[t].group = g; ins_t[t].stage = i; }
  return g == XW_NONE14 ? XW_NONE14 : ins_t[t].inst;
}
static int ins_open(int t) {
  if (sc_routes[INS_ROUTE_OUT(t)].st & sc_routes[INS_ROUTE_OUT(t) + 1].st & XL_RS_UP) ins_t[t].open = 1;
  return ins_t[t].open;
}
/* INSERT AMP from the first chain on that has an AMP until the request goes, or room is short (ins_room). 1: it has another
   item now */
static int ins_build(int t) {
  uint16_t plain = (uint16_t)(sc_decl.first + SC_ITEMS_INSERT), amp = (uint16_t)(sc_decl.first + SC_ITEMS_INSERT_AMP);
  int on = (sc_reqs[INS_REQ + t].st & XL_REQ_ON) != 0;
  uint16_t want = ins_t[t].plain || usr_dead(&xb_link.t->items[amp]) ? plain :
                  ins.need[ins_voice(t)] >> 2 & 1 ? amp : on ? ins_part[t].item : plain;
  if (ins_part[t].item == want) return 0;
  ins_part[t].item = want;
  return 1;
}
static void ins_ask(int t) {
  ins_build(t);
  sc_reqs[INS_REQ + t].st |= XL_REQ_ON;
  usr_ask(INS_REQ + t);
}
static void ins_drop(int t) {                           /* the routes first: trk_routes takes them round it */
  ins_t[t].inst = XW_NONE14;
  ins_t[t].dropped = ins_t[t].open = 0;
}
static int ins_refused(int t) {                         /* asked, answered, and not there */
  uint8_t st = sc_reqs[INS_REQ + t].st;
  return (st & (XL_REQ_ON | XL_REQ_GRANTED | XL_REQ_DUE | XL_REQ_ASKING)) == (XL_REQ_ON | XL_REQ_GRANTED) && !ins_count[t];
}
/* trk_track's, before its routes. 1: release the request after them */
static int ins_track(int t, int machine) {
  int on = (sc_reqs[INS_REQ + t].st & XL_REQ_ON) != 0;
  if (!machine) { ins_drop(t); return on; }
  if (ins.need[ins_voice(t)] & 1 && (ins_build(t) || !on)) ins_ask(t);
  return 0;
}
static void ins_release(int t) { xl_release(&xb_link, sc_decl.place, (uint8_t)(INS_REQ + t)); }

static void ins_grant(int t) {                          /* sc_grant's, before trk_track */
  const struct xl_req *r = &sc_reqs[INS_REQ + t];
  if ((r->st & XL_REQ_GRANTED) && ins_count[t]) {
    if (ins_t[t].inst != ins_first[t] || !(r->g_flags & 1)) {
      ins_t[t].st = 0;
      ins.fresh |= 1u << t;
    }
    if (ins_t[t].inst != ins_first[t]) ins_t[t].open = 0;   /* the new one gets its way out first, too */
    ins_t[t].inst = ins_first[t];
    ins_t[t].dropped = 0;
  } else if (r->st & XL_REQ_NOITEM) ins_drop(t);
  else if (ins_t[t].inst != XW_NONE14) ins_t[t].dropped = 1;
}
static void ins_closed(int fresh) {                     /* another runtime: nothing of the last one's is there */
  int t;
  for (t = 0; fresh && t < XR_TRACKS; t++) { ins_drop(t); ins_t[t].st = 0; }
}

/* One that a needed chain found no room for: those no kit's chain needs now make some. From trk_tick */
static void ins_room(int (*machine)(int t)) {
  int t, wanted = -1, spare = 0;
  uint16_t amp = (uint16_t)(sc_decl.first + SC_ITEMS_INSERT_AMP);
  for (t = 0; t < XR_TRACKS; t++)
    if (ins.need[ins_voice(t)] & 1 && sc_reqs[INS_REQ + t].st & XL_REQ_ON && machine(t) && ins_build(t)) ins_ask(t);
  for (t = 0; t < XR_TRACKS; t++)
    if (ins.need[ins_voice(t)] & 1 && ins_refused(t) && machine(t)) wanted = t;
  if (wanted < 0) { ins.retry = 0; return; }
  for (t = 0; t < XR_TRACKS; t++)
    if (!(ins.need[ins_voice(t)] & 1) && sc_reqs[INS_REQ + t].st & XL_REQ_ON) {
      spare = 1;
      ins_drop(t);
      trk_routes(t);
      ins_release(t);
    } else if (ins_part[t].item == amp && !(ins.need[ins_voice(t)] >> 2 & 1)) {
      spare = 1;
      ins_part[t].item = (uint16_t)(sc_decl.first + SC_ITEMS_INSERT);
      usr_ask(INS_REQ + t);
    }
  for (t = 0; !spare && !ins.retry && t < XR_TRACKS; t++)
    if (ins_part[t].item == amp && ins_refused(t) && machine(t)) { ins_t[t].plain = 1; ins_ask(t); }
  if (!spare && !ins.retry) return;
  ins.retry = 0;
  for (t = 0; t < XR_TRACKS; t++) if (ins.need[ins_voice(t)] & 1 && ins_refused(t)) ins_ask(t);
}

/* The audio interrupt's, with the machine's (trk_stereo): the chain runs in stereo or not. 0: the send was refused. */
static int ins_stereo(int t, uint8_t st) {
  uint16_t on = st, inst = ins_t[t].inst;
  if (inst == XW_NONE14 || ins_t[t].dropped || ins_t[t].st == st + 1) return 1;
  if (!trk_param(inst, INS_P_OUT_ST, 1, &on)) return 0;
  ins_t[t].st = (uint8_t)(st + 1);
  return 1;
}

static void ins_stage_fresh(int t) { ins.fresh |= INS_FRESH_STAGE(t); }
static void sfx_fresh(int s) { ins.fresh |= 1u << (XR_TRACKS + s); }
static int sfx_sends(int s) { return ins.need[INS_BUS + s] >> 1 & 1; }

/* --- the sidechains' sources ------------------------------------------------------------------------------------------------ */

/* Source s: 0..11 a track of the Rytm's, by its voice's own channel; 12 AUDIO IN L, 13 R, 14 their mean; 15..22 a voice of
   Sidecar's before its chain, the mean of its sides. Both sides of a voice are the same in mono. */
static void ins_key(int n, uint16_t inst, int port, int s) {
  int t, k = 0, r = INS_ROUTE_KEY(n);
  struct xw_end key = { 1, inst, (uint8_t)port }, from[INS_KEYS];
  int half = s == 14 || s >= 15;
  for (t = 0; t < INS_KEYS; t++) { from[t].kind = 0; from[t].id = 0; from[t].port = 0; }   /* (a channel of the box) */
  if (inst == XW_NONE14) s = -1;
  if (s >= 0 && s < XR_TRACKS) from[k++].id = (uint16_t)(SFX_CH_STEM + trk_voice[s]);
  if (s == 12 || s == 14) from[k++].id = INS_CH_INPUT;
  if (s == 13 || s == 14) from[k++].id = INS_CH_INPUT + 1;
  for (t = 0; s >= 15 && t < XR_TRACKS; t++)
    if (ins_voice(t) == s - 15 && trk[t].group != XW_NONE14 && k + 2 <= INS_KEYS) {
      struct xw_end l = { 1, trk[t].group, 0 }, rr = { 1, trk[t].group, 1 };
      from[k++] = l;
      from[k++] = rr;
    }
  for (t = 0; t < INS_KEYS; t++) {
    uint16_t gain = half ? XW_GAIN_UNITY / 2 : XW_GAIN_UNITY;
    if (t < k && sc_routes[r + t].gain != gain) { sc_routes[r + t].gain = gain; sc_routes[r + t].flags = 0; }   /* said again below */
    trk_route(r + t, t < k, from[t], key);
  }
}
static void ins_keys(void) {
  int t, s;
  for (t = 0; t < XR_TRACKS; t++)
    ins_key(t, ins_t[t].dropped || trk[t].group == XW_NONE14 ? XW_NONE14 : ins_t[t].inst, INS_P_KEY,
                                            ins.key[ins_voice(t)] - 1);
  for (s = 0; s < SFX_SLOTS; s++) ins_key(XR_TRACKS + s, sfx[s].inst, INS_P_KEY, ins.key[INS_BUS + s] - 1);
}

/* --- with Modulation ---------------------------------------------------------------------------------------------------------- */

static int md_send(const uint8_t *d, int n);            /* modulation.c */

static void mst_again(void), mst_retry(void), bus_retry(void);   /* master.c, buses.c */
static void ins_again(void) { ins.ask = 1; ins.tell = 3; mst_again(); }   /* it is new, or a replay is over */
/* 1: it was one of these */
static int ins_msg(const uint8_t *b, int n) {
  void *kit = core_current_kit_item();
  int k, amps = 0;
  if (n < 2 || b[0] != 'I') return 0;
  if (b[1] == 'N' && n >= 3 + 2 * INS_CHAINS) {
    for (k = 0; k < INS_CHAINS; k++) amps |= (ins.need[k] ^ b[2 + k]) & 4;
    for (k = 0; amps && k < XR_TRACKS; k++) ins_t[k].plain = 0;   /* others may leave room now */
    for (k = 0; k < INS_CHAINS; k++) { ins.need[k] = b[2 + k]; ins.key[k] = b[2 + INS_CHAINS + k]; }
    ins.flags = b[2 + 2 * INS_CHAINS];
    ins.retry = 1;
    mst_retry();
    bus_retry();
  } else if (b[1] == 'B' && n >= 5 && b[2] < SFX_SLOTS && kit) {
    SFX_SET(sfx_field[b[2]][F_BASE], kit, b[3] & 127);
    SFX_SET(sfx_field[b[2]][F_WID], kit, b[4] & 127);
    core_project_edited();
    ins.told[b[2]][2] = b[3] & 127;                     /* it knows */
    ins.told[b[2]][3] = b[4] & 127;
  } else if (b[1] == 'V' && n >= 5 && b[3] < TRK_FIELDS && b[4] < (b[3] == TRK_OUT ? OUT_COUNT : 128) && kit) {
    for (k = 0; k < XR_TRACKS && ins_voice(k) != b[2]; k++) {}
    if (k < XR_TRACKS && trk_value(kit, trk_voice[k], b[3]) != b[4]) trk_set(kit, trk_voice[k], b[3], b[4]);
  } else if (b[1] == 'O') xb_page_open(&trk_page);
  return 1;
}
/* From md_tick, its instance there */
static void ins_tell(void) {
  static const uint8_t all[3] = { 'I', 'N', 0 };
  void *kit = core_current_kit_item();
  int k, s;
  if (ins.ask && md_send(all, 3)) ins.ask = 0;
  for (k = 0; ins.fresh && k < 2 * XR_TRACKS + SFX_SLOTS + 2; k++) {
    int b = k - XR_TRACKS - SFX_SLOTS;
    uint8_t m[3] = { 'I', 'G', (uint8_t)(k < XR_TRACKS ? INS_REQ + k : b < 0 ? SFX_REQ + k - XR_TRACKS : !b ? MST_REQ : b == 1 ? BUS_REQ : TRK_REQ + b - 2) };
    if (!(ins.fresh >> k & 1)) continue;
    if (!md_send(m, 3)) return;
    ins.fresh &= ~(1u << k);
  }
  for (s = 0; kit && s < SFX_SLOTS; s++) {
    uint8_t m[7] = { 'I', 'B', (uint8_t)s, (uint8_t)sfx_kit_type(kit, s), SFX_GET(sfx_field[s][F_ROUT], kit) ? 1 : 0,
                     (uint8_t)SFX_GET(sfx_field[s][F_BASE], kit), (uint8_t)SFX_GET(sfx_field[s][F_WID], kit) };
    int same = !(ins.tell >> s & 1);
    for (k = 0; k < 4; k++) same = same && m[3 + k] == ins.told[s][k];
    if (same || !md_send(m, 7)) continue;
    for (k = 0; k < 4; k++) ins.told[s][k] = m[3 + k];
    ins.tell &= (uint8_t)~(1u << s);
  }
}

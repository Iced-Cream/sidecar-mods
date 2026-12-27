/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/buses.c - the insert buses on the box: the voices' ways into bus 1 to 3, and bus 3's chain. Included by sidecar.c after
 * master.c.
 *
 * Replaces, for the expander, what sidecar-firmware ace19d7 core/fx/insert.cpp's voice_sends and bus3 did inside one engine.
 * The levels (the INSERT page's H SEND) are Modulation's: it gives each track's TRACK OUT the three gains, and this file which
 * (voice, bus) has one that is not 0 or is being moved, in need's bits 3 to 5 (inserts.c).
 *
 * TRACK OUT's outputs BUS 1 and 2 play into the SEND FX of the slot, beside BOX RETURN's bus (and into the slot's plugin, as that
 * does), BUS 3 into INSERT BUS. That is asked for while a voice has a level into bus 3 and bus 3's chain does something, and half a
 * minute longer, since a pattern may bring that kit back. Its return goes where ROUTE says, PRE or POST, through MASTER while there is one
 * (mst_way). One that is refused or shed is silent: its input is nothing but the voices' levels, so it never passes dry.
 *
 * A route is there only for a level that is there, since the box has 256 of them, and a second longer, for TRACK OUT's glide to 0.
 *
 * All of this is the UI task's.
 */
#define BUS_COUNT 3
#define BUS_CHAIN 10                                    /* B3 among Modulation's chains */
#define BUS_P_OUT 6                                     /* TRACK OUT's BUS 1 */
#define BUS_HOLD (30 * CORE_TICK_HZ)
#define BUS_KEEP CORE_TICK_HZ
#define BUS_KEY (XR_TRACKS + SFX_SLOTS + 2)             /* its place among the sidechains' sources */
#define BUS_ROUTE_IN(t, k) (BUS_ROUTE + BUS_TRACK_ROUTES * (t) + (k))
_Static_assert(BUS_TRACK_ROUTES == 2 * BUS_COUNT, "sidecar.c's count: bus 1's SEND FX and plugin, bus 2's, bus 3's L and R");

static struct {
  uint16_t inst;                                        /* INSERT BUS, XW_NONE14 while there is none */
  uint16_t idle;
  uint8_t retry, any;                                   /* any: some route was there at the last look */
  uint8_t keep[XR_TRACKS][BUS_COUNT];                   /* ticks its route stays */
} bus = { .inst = XW_NONE14 };
static struct xl_part bus_part = { SC_ITEMS_INSERT_BUS, 1, 1 };
static uint16_t bus_count, bus_first;
#define BUS_REQ_INIT { .rank = 12, .nparts = 1, .control = XL_NONE, .parts = &bus_part, .g_count = &bus_count, .g_first = &bus_first, \
                       .g_group = XW_NONE14 }

static uint16_t bus_out(void) { return bus.inst; }
/* also from sfx_routes, so that they follow the send FX and MASTER at once */
static void bus_routes(void) {
  int t, b, k, any = 0;
  for (t = 0; t < XR_TRACKS; t++)
    for (b = 0; b < BUS_COUNT; b++) {
      struct xw_end from = { 1, trk[t].inst, (uint8_t)(BUS_P_OUT + b) };
      int on = bus.keep[t][b] && trk[t].inst != XW_NONE14;
      any |= bus.keep[t][b];
      if (!bus.any && !bus.keep[t][b]) continue;
      for (k = 0; k < 2; k++) {
        struct xw_end to = { 1, b == 2 ? bus.inst : k ? sfx[b].user : sfx[b].inst, (uint8_t)(b == 2 ? k : SFX_IN) };
        int n = BUS_ROUTE_IN(t, 2 * b + k);
        sc_routes[n].gain = XW_GAIN_UNITY;
        trk_route(n, on && to.id != XW_NONE14, from, to);
      }
    }
  bus.any = any != 0;
  for (k = 0; k < 2; k++) {
    int post = ins.flags & 1;
    struct xw_end out = { 1, bus.inst, (uint8_t)k }, ch = { 0, (uint16_t)((post ? SFX_CH_MAIN : SFX_CH_FX) + k), 0 };
    sc_routes[BUS_ROUTE_OUT + k].gain = XW_GAIN_UNITY;
    trk_route(BUS_ROUTE_OUT + k, bus.inst != XW_NONE14, out, mst_way(2 * post + k, ch));
  }
}

static void bus_grant(void) {
  const struct xl_req *r = &sc_reqs[BUS_REQ];
  uint16_t inst = (r->st & XL_REQ_GRANTED) && bus_count ? bus_first : XW_NONE14;
  if (inst != XW_NONE14 && (inst != bus.inst || !(r->g_flags & 1))) ins.fresh |= INS_FRESH_BUS;
  bus.inst = inst;
  bus_routes();
}
static void bus_closed(int fresh) {                     /* another runtime: nothing of the last one's is there */
  if (fresh) { bus.inst = XW_NONE14; bus_routes(); }
}
static void bus_retry(void) { bus.retry = 1; }

/* From trk_tick */
static void bus_tick(void) {
  struct xl_req *r = &sc_reqs[BUS_REQ];
  int t, b, sends = 0;
  for (t = 0; t < INS_BUS; t++) sends |= ins.need[t] >> 3;
  if (!sends && !bus.any && !(r->st & XL_REQ_ON)) { bus.retry = 0; return; }   /* a kit without a level: nothing to look at */
  sends = 0;
  for (t = 0; t < XR_TRACKS; t++)
    for (b = 0; b < BUS_COUNT; b++)
      if (ins.need[ins_voice(t)] >> (3 + b) & 1) bus.keep[t][b] = BUS_KEEP;
      else if (bus.keep[t][b]) bus.keep[t][b]--;
  for (t = 0; t < INS_BUS; t++) sends |= ins.need[t] >> 5 & 1;
  if (sends && ins.need[BUS_CHAIN] & 1) {
    int on = (r->st & XL_REQ_ON) != 0, gone = on && !(r->st & (XL_REQ_DUE | XL_REQ_ASKING)) && !bus_count;
    bus.idle = 0;
    if (!on || (bus.retry && gone)) {
      r->st |= XL_REQ_ON;
      usr_ask(BUS_REQ);
    }
  } else if ((r->st & XL_REQ_ON) && ++bus.idle >= BUS_HOLD) {
    bus.inst = XW_NONE14;
    bus_routes();
    xl_release(&xb_link, sc_decl.place, BUS_REQ);
  }
  bus.retry = 0;
  bus_routes();
  ins_key(BUS_KEY, bus.inst, INS_P_KEY, ins.key[BUS_CHAIN] - 1);
}

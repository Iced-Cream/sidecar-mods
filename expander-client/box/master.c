/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/master.c - the master FX on the box: its request, its place after BOX RETURN and the send FX, and what it needs of the
 * Rytm's mix. Included by sidecar.c after inserts.c, whose words from Modulation say what the kit's two chains (M1, M2) need.
 *
 * Replaces, for the expander, what sidecar-firmware ace19d7 pi/engine/masterfx_pi.cpp had of the Rytm (its output pairs and
 * the mix report, mods/0030-fx-in mix_tick). The settings are Modulation's, as an INSERT's (inserts.c).
 *
 * MASTER stands in front of MAIN L R and MAIN FX: what BOX RETURN, the send FX, bus 3, the computer and the Analog Four play there goes through it instead, POST
 * and PRE each on its own pair. It has a way out first, then BOX RETURN's routes, which are expander-core's (xr_return_to),
 * and the others' turn to it, each under its own number. It is there while a kit has something on a chain or SRC on MIX,
 * and half a minute longer, since a pattern may bring that kit back. Then all goes straight out again first, and it is
 * released once the runtime has those routes: an instance's own end with it, and nothing would play until they came.
 * Refused, or gone, all plays straight out as without it.
 * One the runtime dropped is passed dry on its routes (the INSERT flag) for as long as what plays into it is the same.
 *
 * SRC MIX: the Rytm's eight stems, and its pans and who is off ROUTE TO MAIN, 20 times a second when they change.
 *
 * All of this is the UI task's.
 */
#define MST_CHAIN 11                                    /* M1 among Modulation's chains, then M2 */
#define MST_HOLD (30 * CORE_TICK_HZ)
#define MST_LEAVE (2 * CORE_TICK_HZ)                    /* the longest it waits for the routes round it */
#define MST_IN_POST 0                                   /* its inputs, L then R; the outputs are the same */
#define MST_IN_PRE 2
#define MST_IN_STEM 4
#define MST_IN_KEY 12
#define MST_P_PAN 54                                    /* PAN 1..8, OFF MAIN, KNOWN */
#define MST_ROUTE_OUT MST_ROUTE
#define MST_ROUTE_STEM (MST_ROUTE + 4)
_Static_assert(MST_NROUTES == 12, "sidecar.c's count of the master's routes");
/* Stock's own, RAM of OS 1.74 (0030's of 1.73 through re/os/1.74.toml) */
#ifndef SC_HOST
#define MST_PAN(t) (((const volatile int16_t *)0x8000f7a8u)[42 * (t) + 38])   /* track t's as its voice reads it, 8.8 */
#define MST_OWNER(v) (((const volatile uint8_t *)0x40291138u)[v])             /* the track that plays the Rytm's voice v */
#define MST_OFF_MAIN (*(const volatile uint8_t *)0x80006466u)                 /* the voices off the main bus */
#endif

static struct {
  uint16_t inst;                                        /* XW_NONE14 while there is none */
  uint16_t from[3 + SFX_SLOTS];                         /* what plays into it: BOX RETURN, the send FX, bus 3 and outside.c's */
  uint8_t open;                                         /* its routes out have been up: all goes into it */
  uint8_t dropped, retry, plain;                        /* as an INSERT's */
  uint8_t leaving;                                      /* nothing is to go into it any more; it goes when nothing does */
  uint8_t builds;                                       /* the needs its build was picked by */
  uint8_t due, known;                                   /* the mix again to it, and to Modulation */
  uint16_t idle;
  uint16_t mix[10];                                     /* PAN 1..8, OFF MAIN, KNOWN as sent */
} mst = { .inst = XW_NONE14 };
static struct xl_part mst_part = { SC_ITEMS_MASTER, 1, 1 };
static uint16_t mst_count, mst_first;
#define MST_REQ_INIT { .rank = 7, .nparts = 1, .control = XL_NONE, .parts = &mst_part, .g_count = &mst_count, .g_first = &mst_first, \
                       .g_group = XW_NONE14 }

/* Where output k of a send FX goes, PRE L R, POST L R: the box's channel (sendfx.c), or MASTER */
static struct xw_end mst_way(int k, struct xw_end ch) {
  struct xw_end in = { 1, mst.inst, (uint8_t)(k < 2 ? MST_IN_PRE + k : MST_IN_POST + k - 2) };
  return mst.open ? in : ch;
}
static uint16_t bus_out(void);                          /* buses.c: INSERT BUS */
static uint16_t ext_into(void);                         /* outside.c: the computer and the Analog Four */
static void mst_routes(void) {
  uint16_t x = mst.inst;
  int k, was = mst.open, up = XL_RS_UP, mix = x != XW_NONE14 && ins.flags >> 1 & 1;
  for (k = 0; k < 4; k++) {
    struct xw_end out = { 1, x, (uint8_t)k }, ch = { 0, (uint16_t)(k < 2 ? SFX_CH_MAIN + k : SFX_CH_FX + k - 2), 0 };
    if (x != XW_NONE14) {
      sc_routes[MST_ROUTE_OUT + k].gain = XW_GAIN_UNITY;
      trk_route_as(MST_ROUTE_OUT + k, 1, out, ch, XL_RT_INSERT);
      up &= sc_routes[MST_ROUTE_OUT + k].st;
    }
  }
  if (x == XW_NONE14 || mst.leaving) mst.open = 0;
  else if (up) mst.open = 1;
  if (mst.open != was) {
    xr_return_to(sc_decl.place, mst.open ? x : XW_NONE14, MST_IN_PRE, MST_IN_POST);
    sfx_routes();
  }
  for (k = 0; k < 8; k++) {
    struct xw_end stem = { 0, (uint16_t)(SFX_CH_STEM + k), 0 }, in = { 1, x, (uint8_t)(MST_IN_STEM + k) };
    sc_routes[MST_ROUTE_STEM + k].gain = XW_GAIN_UNITY;
    trk_route(MST_ROUTE_STEM + k, mix, stem, in);
  }
  if (x == XW_NONE14) for (k = 0; k < 4; k++) {          /* nothing goes into it any more */
    struct xw_end none = { 0, 0, 0 };
    trk_route(MST_ROUTE_OUT + k, 0, none, none);
  }
}
static void mst_drop(void) {
  mst.inst = XW_NONE14;
  mst.dropped = mst.leaving = 0;
  mst_routes();
}
/* 1: the runtime has answered for every route to the box's outputs, BOX RETURN's (expander-core's) and all of this mod's among them */
static int mst_left(void) {
  int m, n;
  for (m = 0; m < xb_link.t->nmods; m++) {
    const struct xl_mod *mod = xb_link.t->mods[m];
    for (n = 0; mod && n < mod->nroutes; n++) {
      const struct xl_route *r = &mod->routes[n];
      if (r->flags & XL_RT_ON && !r->dst.kind && r->st & (XL_RS_DIRTY | XL_RS_ASKING)) return 0;
    }
  }
  return 1;
}

static void mst_grant(void) {
  const struct xl_req *r = &sc_reqs[MST_REQ];
  if ((r->st & XL_REQ_GRANTED) && mst_count) {
    if (mst.inst != mst_first || !(r->g_flags & 1)) {
      mst.due = 1;
      ins.fresh |= 1u << (XR_TRACKS + SFX_SLOTS);
    }
    if (mst.inst != mst_first) mst_drop();               /* the new one gets its way out first, too */
    mst.inst = mst_first;
    mst.dropped = 0;
  } else if (r->st & XL_REQ_NOITEM) mst_drop();
  else if (mst.inst != XW_NONE14) mst.dropped = 1;
  mst_routes();
}
static void mst_closed(int fresh) {                     /* another runtime: nothing of the last one's is there */
  if (fresh) mst_drop();
}
static void mst_again(void) { mst.due = mst.known = 1; }
static void mst_retry(void) { mst.retry = 1; }

/* The Rytm's mix to MASTER, and who is still on main to Modulation, whose page says it */
static void mst_mix(void) {
  static const uint8_t voice[8] = { 0, 2, 7, 1, 3, 5, 4, 6 };   /* a stem's voice of the Rytm's */
  static const uint8_t bit[8] = { 3, 1, 7, 2, 0, 5, 4, 6 };     /* and its bit in MST_OFF_MAIN */
  uint16_t w[10];
  uint8_t m[3] = { 'I', 'M', 0 }, off = MST_OFF_MAIN;
  int k, change = mst.due;
  w[8] = 0;
  w[9] = 1;
  for (k = 0; k < 8; k++) {
    int t = MST_OWNER(voice[k]), v = t < XR_TRACKS ? MST_PAN(t) : 64 << 8;
    v = v < 0 ? 0 : (v + 0x80) >> 8;
    w[k] = (uint16_t)(v > 127 ? 127 : v);
    w[8] |= (uint16_t)((off >> bit[k] & 1) << k);
  }
  for (k = 0; k < 10; k++) change |= w[k] != mst.mix[k];
  if (w[8] != mst.mix[8]) mst.known = 1;
  if (change) {
    if (!trk_param(mst.inst, MST_P_PAN, 10, w)) return;
    for (k = 0; k < 10; k++) mst.mix[k] = w[k];
    mst.due = 0;
  }
  m[2] = (uint8_t)w[8];
  if (mst.known && md_send(m, 3)) mst.known = 0;
}

/* MASTER, or a dearer build from the first kit on that needs it until the service goes: MASTER FX with the send FX's TYPEs
   and AMP, MASTER AMP with AMP alone. Where there is no room for one, MASTER plays the rest. 1: the request has another item now */
static int mst_build(int on) {
  uint16_t plain = (uint16_t)(sc_decl.first + SC_ITEMS_MASTER), more = (uint16_t)(sc_decl.first + SC_ITEMS_MASTER_FX);
  uint16_t amp = (uint16_t)(sc_decl.first + SC_ITEMS_MASTER_AMP), has = on ? mst_part.item : plain, want = has;
  uint8_t needs = (ins.need[MST_CHAIN] | ins.need[MST_CHAIN + 1]) & 6;
  if (needs != mst.builds) mst.plain = 0;
  mst.builds = needs;
  if (needs & 2) want = more;
  else if (needs && has != more) want = amp;
  if (mst.plain || usr_dead(&xb_link.t->items[want])) want = plain;
  if (mst_part.item == want) return 0;
  mst_part.item = want;
  return 1;
}
/* From trk_tick */
static void mst_tick(void) {
  struct xl_req *r = &sc_reqs[MST_REQ];
  uint16_t from[3 + SFX_SLOTS] = { xr_return(), sfx[0].inst, sfx[1].inst, bus_out(), ext_into() };
  int k, other = 0;
  if ((ins.need[MST_CHAIN] | ins.need[MST_CHAIN + 1]) & 1 || ins.flags & 2) {
    int on = (r->st & XL_REQ_ON) != 0, gone = on && !(r->st & (XL_REQ_DUE | XL_REQ_ASKING)) && !mst_count;
    mst.idle = mst.leaving = 0;
    if (gone && !mst.retry && mst_part.item != sc_decl.first + SC_ITEMS_MASTER) mst.plain = 1;
    if (mst_build(on) || !on || (mst.retry && gone)) {
      r->st |= XL_REQ_ON;
      usr_ask(MST_REQ);
    }
  } else if ((r->st & XL_REQ_ON) && ++mst.idle >= MST_HOLD) {
    if (mst.inst != XW_NONE14 && !mst.leaving) mst.leaving = 1;   /* mst_routes, below */
    else if (mst.inst == XW_NONE14 || mst_left() || mst.idle >= MST_HOLD + MST_LEAVE) {
      mst_drop();
      xl_release(&xb_link, sc_decl.place, MST_REQ);
    }
  }
  mst.retry = 0;
  for (k = 0; k < 3 + SFX_SLOTS; k++) { other |= from[k] != mst.from[k]; mst.from[k] = from[k]; }
  if (mst.dropped && other) mst_drop();                 /* no new route can be made to it */
  mst_routes();
  ins_key(XR_TRACKS + SFX_SLOTS, mst.dropped ? XW_NONE14 : mst.inst, MST_IN_KEY, ins.key[MST_CHAIN] - 1);
  ins_key(XR_TRACKS + SFX_SLOTS + 1, mst.dropped ? XW_NONE14 : mst.inst, MST_IN_KEY + 1, ins.key[MST_CHAIN + 1] - 1);
  if (mst.inst != XW_NONE14 && !mst.dropped && ins.flags & 2) mst_mix();
}

/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/outside.c - sound from beside the Rytm: a computer on the Expander's USB-C port and the Analog Four. Included by sidecar.c after
 * buses.c.
 *
 * Replaces, for the expander, what sidecar-firmware ace19d7 pi/engine/ob_usb.cpp's FillOut added of the computer and of a4_in.cpp,
 * and what it gave the computer to record. Routes alone do it (expander-runtime docs/WIRE.md, `end`):
 *
 *   the computer's OUT 1..12   onto the Rytm's twelve channels in their order, at unity: MAIN, MAIN FX, then the eight voices
 *   the computer's IN 1..12    the Rytm's twelve channels: MAIN, the eight voices, AUDIO IN
 *   the Analog Four            a pair of the channels it streams, onto MAIN FX. The wire knows no model: it is whatever other box
 *                              the runtime has, and silent while there is none
 *
 * What comes to MAIN and MAIN FX goes through MASTER while there is one, as in 0.5.3 (mst_way).
 *
 * The runtime refuses a computer's channel (BAD) while its port shows no audio device, and says so at the first route: IN 1's, the
 * only one asked for until it is up. No route is asked for twice, but every one is at each replay.
 *
 * Library has the settings (services/library/outside.h), and says them whenever it is told of the port:
 *   to Library:   'S' 'R' port             EXT_UNKNOWN, EXT_NONE or EXT_THERE; when it changes, to a new Library, after a replay
 *   from Library: 'S' 'R' on ch gain(14)   on: 1 the computer's OUT, 2 the Analog Four; ch, gain: its left channel and level
 *
 * All of this is the UI task's.
 */
#define EXT_A4 0                                        /* the routes, from EXT_ROUTE: L R */
#define EXT_REC 2                                       /* the computer's IN 1..12 */
#define EXT_PLAY (EXT_REC + EXT_CHANNELS)               /* its OUT 1..12 */
_Static_assert(EXT_PLAY + EXT_CHANNELS == EXT_NROUTES, "sidecar.c's count of these routes");
enum { EXT_UNKNOWN, EXT_NONE, EXT_THERE };
enum { EXT_ON_COMPUTER = 1, EXT_ON_A4 = 2 };
#define EXT_END_COMPUTER 2                              /* the wire's kinds of a route's end */
#define EXT_END_OTHER 3

static struct {
  uint8_t port;                                         /* EXT_UNKNOWN.. */
  uint8_t on, ch;                                       /* Library's; the computer is on until it says otherwise, as in 0.5.3 */
  uint16_t gain;
  uint8_t told, due;                                    /* the port as Library knows it; it is to be told */
} ext = { .on = EXT_ON_COMPUTER };

/* what plays into MASTER from here: another value, other routes (mst_tick) */
static uint16_t ext_into(void) {
  return (uint16_t)((ext.port == EXT_THERE && ext.on & EXT_ON_COMPUTER) | (ext.on & EXT_ON_A4 ? 2 | ext.ch << 2 : 0));
}
/* also from sfx_routes, so that they follow MASTER at once */
static void ext_routes(void) {
  const struct xl_route *first = &sc_routes[EXT_ROUTE + EXT_REC];
  int k;
  if (first->st & XL_RS_UP) ext.port = EXT_THERE;
  else if (first->flags && first->code == XW_CODE_BAD && !(first->st & (XL_RS_DIRTY | XL_RS_SENT | XL_RS_ASKING))) ext.port = EXT_NONE;
  for (k = 0; k < 2; k++) {
    struct xl_route *r = &sc_routes[EXT_ROUTE + EXT_A4 + k];
    struct xw_end from = { EXT_END_OTHER, (uint16_t)(ext.ch + k), 0 }, ch = { 0, (uint16_t)(SFX_CH_FX + k), 0 };
    if (r->gain != ext.gain) { r->gain = ext.gain; r->flags &= (uint8_t)~XL_RT_ON; }      /* said again */
    trk_route(EXT_ROUTE + EXT_A4 + k, ext.on & EXT_ON_A4, from, mst_way(k, ch));
  }
  for (k = 0; k < EXT_CHANNELS; k++) {
    struct xw_end box = { 0, (uint16_t)k, 0 }, computer = { EXT_END_COMPUTER, (uint16_t)k, 0 };
    int there = ext.port == EXT_THERE;
    sc_routes[EXT_ROUTE + EXT_REC + k].gain = sc_routes[EXT_ROUTE + EXT_PLAY + k].gain = XW_GAIN_UNITY;
    trk_route(EXT_ROUTE + EXT_REC + k, there || !k, box, computer);
    trk_route(EXT_ROUTE + EXT_PLAY + k, there && ext.on & EXT_ON_COMPUTER, computer,
              k < SFX_CH_FX ? mst_way(2 + k, box) : k < SFX_CH_FX + 2 ? mst_way(k - SFX_CH_FX, box) : box);
  }
}

static void ext_say(int again) {                        /* rec_tick's: there is a Library */
  uint8_t m[3] = { 'S', 'R', ext.port };
  ext.due |= (uint8_t)again;
  if ((!ext.due && ext.told == ext.port) || !usr_send(m, 3)) return;
  ext.due = 0;
  ext.told = m[2];
}
static int ext_msg(uint16_t inst, const uint8_t *packed, int len) {     /* 1: it was Library's of these */
  uint8_t b[80];
  int n;
  if (inst == XW_NONE14 || inst != lib.inst) return 0;
  n = xw_unpack78(packed, len, b, sizeof b);
  if (n < 6 || b[0] != 'S' || b[1] != 'R') return 0;
  ext.on = b[2];
  ext.ch = b[3];
  ext.gain = (uint16_t)((b[4] & 0x7f) | (b[5] & 0x7f) << 7);
  ext_routes();
  return 1;
}

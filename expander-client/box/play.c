/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/play.c - the Rytm's side of Play, Sidecar's sequencer service (port plan WP3.2a), included by sidecar.c.
 *
 * Replaces, for the expander, the Rytm's half of upstream 0.5.3's sequencer link: sidecar-mods a24720d
 * mods/0026-remote-ui's seq link (2C, 2D, 2E), its analog pin (46, "1033") and its override of the Rytm's own words
 * (5A 05), and mods/0021-ext's trig reports (04, 11) and arpeggiator words (45). Upstream's detours of stock code are
 * core-ar2 0.38's events here, and expander-core 0.9.0 hands over the trigs of the tracks Play plays (xr.h, `trig`).
 * services/play/README.md has the messages; the ones to Play are:
 *
 *   - what the box is doing (pl_tick, 20 a second): the pattern and the queued one with their items, scale, mutes, solo,
 *     recording, SEQ mode, what each track plays, the arpeggiators, the kit's send FX, the project's name. Each is sent
 *     when it differs from what Play was last told, and all of it again after Play says hello;
 *   - a pattern change, from the clock's interrupt at the step where the new pattern sounds (pl_step);
 *   - trigs, pads and releases of Play's tracks, from the audio interrupt (pl_trig).
 *
 * From Play, taken as they come in (pl_msg_now): the tracks it plays and their pins (2E), their silence (46), locks of
 * the Rytm's own sound words (62) and MIDI OUT (4F). The rest at the next pass (pl_msg), a played chord for the step it was
 * recorded on (28) among them.
 *
 * Its pages, with their keys and LEDs, are play_pages.c.
 *
 * While Play is not granted, or the link is down, the tracks play as without it: the core sends their trigs.
 */
#include <analog-rytm-mk2/seq.h>
#include <analog-rytm-mk2/ui.h>
#include <analog-rytm-mk2/load.h>
#include <analog-rytm-mk2/keys.h>
#include <analog-rytm-mk2/lock.h>
#include <analog-rytm-mk2/track.h>
#include <std1.h>

#define PL_REQ 12
#define PL_RANK 4                       /* Q33: shed after the send FX: nothing plays right without it */
#define PL_REQ_INIT { .st = XL_REQ_ON | XL_REQ_DUE, .rank = PL_RANK, .control = SC_ITEMS_PLAY, .g_group = XW_NONE14 }
#define PL_NONE 0x7f
#define SC_SONG 0x64                    /* services/play/play.h kSong, kTrackVoices */
#define SC_VOICES 0x66
#define PL_FILL_KEY 0xb2                /* FILL (0026's K_FILL, measured) */
#define PL_BLOCK 32                     /* frames */
#define PL_CHORD_BLOCKS 1500            /* a chord comes within a second of its last pad, as upstream */

/* Stock's own, RAM and tables of OS 1.74 (0026's addresses of 1.73 through re/os/1.74.toml) */
#ifndef SC_HOST
#define PL_SOLOS ((const volatile uint8_t *)0x407c23c5u)          /* the solo mask, big-endian */
#define PL_OWNER(v) (((const volatile uint8_t *)0x40291138u)[v])  /* the track each analog voice plays */
#define PL_VEL ((volatile uint16_t *)0x800067c4u)                 /* + 2 t: the velocity the amp's VCA takes */
#define PL_DEC_40 (((const uint32_t *)0x401ee61cu)[40])           /* the amp envelope's rates: DEC 40, ATK 0 */
#define PL_ATK_0 (*(const uint32_t *)0x401eea1cu)
/* what the voices read this block, 42 a track (0026 design.md, "pm"): stock rebuilds them from its smoother every block,
   the LFO adds to them. Not core_track_words: those are the smoother's targets, where a value stays until the next trig */
#define PL_WORDS(t) ((volatile uint16_t *)(0x8000f7a8u + 84u * (uint32_t)(t)))
#define PL_DATA(item) ((const volatile uint8_t *)(item))
#define PL_KEPT() ((void *)((char *)core_pattern_item(0) - 85760))   /* stock's copy of the pattern in hand, which RELOAD takes
                                                                        back: a pattern's size ahead of the 128 */
#define PL_ARP(snd) core_store_get(STORE(sc_arp), (snd), 0)
#define PL_ARP_SET(snd, v) core_store_set(STORE(sc_arp), (snd), 0, (v))
STORE_FIELD(sc_arp);
#endif

extern struct xr_mod sc_xr;
static int sc_voice_byte(int track);    /* sidecar.c: what the 33 says of a track */
/* play_pages.c: Play's pages, their keys and LEDs, the font and SONG's note route */
static void pp_tick(int again);
static void pp_gone(void);
static int pp_msg(const uint8_t *b, int n);
/* midi.c: the tracks on the MIDI machine */
static unsigned mi_tracks(void);
static int mi_any(void);
static void mi_told(int again);
static void mi_give(void);

static struct {
  volatile uint16_t inst;               /* Play's instance, XW_NONE14 while there is none */
  uint8_t hello, wait, first;           /* 35 is due; ticks until it is said again; the next 2E is the first */
  volatile uint8_t again;               /* Play wants everything */
  /* from the 2E and the 46 (the MIDI task writes, whole words) */
  volatile uint16_t mask, pin, pinned, silent;
  volatile uint16_t arp, hand;          /* tracks with an arpeggiator on; with more than one instance for the pads */
  uint8_t grid, live, kit, fill;
  uint8_t keys;                         /* KEYS as last seen: 1 the selected track, 2 by channel; 0 not yet */
  int name_due;                         /* the pattern Play wants named + 1, and the ticks until it is said */
  uint8_t name_wait;
  uint8_t edit_wait;                    /* ticks until the trig edits go on: an item was just made for one of them */
  /* the pattern change: written by stock a step before it sounds */
  int pat;                              /* the clock's last */
  volatile uint16_t from;               /* 0x100 | the pattern still sounding, 0 none under way */
  uint32_t due;                         /* the tick since PLAY the new one is due at */
  uint32_t base;                        /* and the one this one started at, */
  unsigned at;                          /* with that step of its own (from 0): its steps are counted from there */
  int due_pos;                          /* the step of its own the new one starts at: 0 unless it keeps the position */
  volatile uint8_t jump;                /* 1: it is a jump (DIRECT START, DIRECT JUMP, TEMP JUMP) */
  uint8_t after, after_step;            /* the track that led in the jump's first step + 1, and that step of its */
  uint8_t twice;                        /* the jump came in the last step but one, */
  uint32_t over;                        /* and then the new one starts again on this tick, 0 not */
  int coming, coming_from;              /* the queued pattern as last seen, -1 none, the one playing then, and the tick */
  uint32_t coming_at;
  volatile int seen_pat;                /* the pattern on the screen and the last item of its the Pi has: pl_seen */
  volatile uint16_t seen;
  volatile uint8_t busy;                /* the UI task is saying which pattern plays */
  uint32_t tick;                        /* the clock's ticks since PLAY, this one not counted: 24 a sixteenth */
  uint8_t sw[13], sw_due;               /* a 2D 03 that did not go yet */
  uint8_t way[39], way_due;             /* and the 2D 02 of a change under way */
  /* the pads (audio interrupt): the note a track holds + 1, and one whose end is still to be said */
  uint8_t held[12], owed[12];           /* hot.owe: some track's is */
  uint8_t back[4];                      /* the MIDI task's: a dump of Play's comes next: its kind (0 none), number, checksum */
} pl = { .inst = XW_NONE14, .pat = -1, .coming = -1, .seen_pat = -1 };

/* what Play was last told: the length, then the bytes; length 0: say it */
static struct {
  uint8_t machines[1 + 16], pattern[1 + 39], scale[13][1 + 10], mutes[1 + 5], solos[1 + 5], rec[1 + 5], mode[1 + 5],
      fill[1 + 4], sel[1 + 4], keys[1 + 4], arp[12][1 + 5], name[1 + 19], fx[1 + 40];
} pl_was;

static int pl_send(const uint8_t *d, int n) {
  uint8_t out[80];
  struct xw_box_msg m = { pl.inst, XW_NONE14, d, (uint16_t)n };
  return m.inst != XW_NONE14 && xl_send(&xb_link, out, xw_enc_box_msg(out, sizeof out, &m));
}
/* 1: Play has it, or has it now */
static int pl_say(uint8_t *was, const uint8_t *m, int n) {
  int k;
  if (was[0] == n) {
    for (k = 0; k < n && was[1 + k] == m[k]; k++) {}
    if (k == n) return 1;
  }
  if (!pl_send(m, n)) return 0;
  was[0] = (uint8_t)n;
  for (k = 0; k < n; k++) was[1 + k] = m[k];
  return 1;
}
static uint8_t pl_lo(unsigned v) { return (uint8_t)(v & 0x7f); }
static uint8_t pl_hi(unsigned v) { return (uint8_t)(v >> 7 & 0x7f); }

/* --- whose trigs Play takes ------------------------------------------------------------------------------------------ */

static void pl_take(void) {
  sc_xr.taken = hot.on ? (uint32_t)(pl.mask | pl.pin | pl.arp | pl.hand) : 0;
}
/* no Play: the tracks are the core's again, and what it holds of the Rytm's is let go (the frames and words by the
   audio interrupt, which sees the masks) */
static void pl_gone(void) {
  int t;
  hot.on = 0;
  pl.mask = pl.pin = pl.pinned = pl.silent = pl.hand = 0;
  pl_take();
  hot.let = 0;
  for (t = 0; t < 12; t++) sc_xr.voices[t] = 0;
}

/* A trig of a taken track (audio interrupt). The Rytm's sequencer's go as 04, which Play drops on a track it sequences
   itself and plays on one it only holds open. A pad's go as notes (10), but an arpeggiator's own track takes the trig.
   The Rytm's pads are mono on a track: a new note ends the one before without a release, and Play is told of it after
   the new one, as the Rytm's own MIDI has it (services/play/live.cpp makes a hand's chord of that). */
static int pl_owes(int t) {
  uint8_t m[5] = { 0x10, 1, (uint8_t)t, (uint8_t)(pl.owed[t] - 1), 0 };
  if (!pl.owed[t]) return 1;
  if (!pl_send(m, 5)) return 0;
  pl.owed[t] = 0;
  return 1;
}
/* The keyboards' notes of a track (expander-core's KEYS and COMPUTER NOTES): Play has them for its recording and its
   arpeggiators, on a track with no machine of ours to hand them to the Rytm, which plays it. The computer's stay out of
   such a track's: a route would keep them from the Rytm. UI task, at each pass */
static uint16_t pl_keys(int track, int how) {
  pl.keys = how & XR_KEYS_CHANNEL ? 2 : 1;
  return hot.on && (!(how & XR_KEYS_COMPUTER) || sc_voice_byte(track) != PL_NONE) ? pl.inst : XW_NONE14;
}
static int pl_sequences(int t) { return hot.on && (pl.mask >> t & 1); }

static int pl_trig(int t, const struct xr_trig *g) {
  unsigned b = 1u << t, plays = pl.mask | (pl.pin & ~pl.arp);
  uint8_t m[6] = { 0x04, 1, (uint8_t)t, g->note, g->velocity, 0 };
  if (g->seq && !((plays | pl.arp) & b)) return XR_TRIG_PLAY;   /* taken for the pads alone */
  if (g->seq || !((plays | pl.hand) & b)) {
    if (g->velocity) { m[5] = !g->seq; return pl_send(m, 6); }
    m[0] = 0x11;
    return pl_send(m, 3);
  }
  if (!pl_owes(t)) return XR_TRIG_LATER;
  m[0] = 0x10;
  if (g->velocity) {
    if (!pl_send(m, 5)) return XR_TRIG_LATER;
    if (pl.held[t] && pl.held[t] != g->note + 1) { pl.owed[t] = pl.held[t]; hot.owe = 1; }
    pl.held[t] = (uint8_t)(g->note + 1);
    pl_owes(t);
  } else if (pl.held[t]) {
    m[3] = (uint8_t)(pl.held[t] - 1);
    if (!pl_send(m, 5)) return XR_TRIG_LATER;
    pl.held[t] = 0;
  }
  return XR_TRIG_TAKEN;
}

/* A chord on the pads while the Rytm records live. Stock records one note a step, the last pad's; Play makes a chord of them
   all and sends it (28), and pl_chord writes it into that step. */
static struct { volatile uint8_t have, step, pat; volatile uint32_t at; } pl_rec[12];

/* ev_live_rec: a track Play sequences records in Play, and stock writes nothing */
int32_t pl_live_rec(int32_t track, int32_t note, int32_t vel, int32_t step);
int32_t pl_live_rec(int32_t track, int32_t note, int32_t vel, int32_t step) {
  int p;
  (void)note; (void)vel;
  if (track < 0 || track > 11) return 0;
  if (hot.on && (pl.mask >> track & 1)) return 1;
  p = core_current_pattern();
  pl_rec[track].step = (uint8_t)(step < 0 ? 0 : step > 63 ? 63 : step);   /* stock's own clamp */
  pl_rec[track].pat = (uint8_t)p;
  pl_rec[track].at = core_block;
  pl_rec[track].have = p >= 0;
  return 0;
}

/* --- the Rytm's own words (62) ---------------------------------------------------------------------------------------
 * A lock of one of the 42 sound words, due so many frames after it came. Stock rebuilds the words every block, so a lock
 * is laid on them every block while it lasts: words 1..8 before the LFO, which reads them, the others after it with the
 * LFO's move kept. The queue has one writer (the MIDI task) and one reader (the audio interrupt). */
#define PL_LQ 256
#define PL_LOCKS 48
static struct pl_lock { uint32_t at; uint16_t v; uint8_t t, w, on; } pl_lq[PL_LQ];
static struct { uint8_t t, w; uint16_t v, base; } pl_lk[PL_LOCKS];

static void pl_lock_in(const uint8_t *b) {   /* <track> <word> <on> <value, two> <frames, two> */
  struct pl_lock *e = &pl_lq[hot.lh % PL_LQ];
  unsigned room = PL_LQ - (uint16_t)(hot.lh - hot.lt);
  if (b[0] > 11 || b[1] < 1 || b[1] > 41 || room < (b[2] ? 64u : 1u)) return;   /* an end always has room */
  e->t = b[0]; e->w = b[1]; e->on = b[2];
  e->v = (uint16_t)((b[3] << 7 | b[4]) << 1);
  e->at = core_block + (uint32_t)(b[5] << 7 | b[6]) / PL_BLOCK;
  hot.lh = (uint16_t)(hot.lh + 1);
}
static void pl_locks_due(void) {
  while (hot.lt != hot.lh) {
    const struct pl_lock *e = &pl_lq[hot.lt % PL_LQ];
    int k;
    if ((int32_t)(core_block - e->at) < 0) return;
    for (k = 0; k < hot.nlk && (pl_lk[k].t != e->t || pl_lk[k].w != e->w); k++) {}
    if (e->on && (k < hot.nlk || hot.nlk < PL_LOCKS)) {
      if (k == hot.nlk) { pl_lk[k].t = e->t; pl_lk[k].w = e->w; hot.nlk++; }
      pl_lk[k].v = e->v;
    } else if (!e->on && k < hot.nlk) pl_lk[k] = pl_lk[--hot.nlk];
    hot.lt = (uint16_t)(hot.lt + 1);
  }
}
void pl_words(uint32_t pre);
__attribute__((noinline)) void pl_words(uint32_t pre) {
  int k, t;
  if (pre) {
    if (!hot.on) {
      hot.lt = hot.lh;
      hot.nlk = hot.owe = 0;
      for (t = 0; t < 12; t++) pl.held[t] = pl.owed[t] = 0;
      hot.let = 1;
      return;
    }
    if (hot.owe) {
      for (t = 0; t < 12 && pl_owes(t); t++) {}
      hot.owe = t < 12;
    }
    pl_locks_due();
    mi_give();
  }
  for (k = 0; k < hot.nlk; k++) {
    volatile uint16_t *w = PL_WORDS(pl_lk[k].t) + pl_lk[k].w;
    int v = pl_lk[k].v;
    if (pre) {
      pl_lk[k].base = *w;
      if (pl_lk[k].w < 9) *w = (uint16_t)v;
    } else if (pl_lk[k].w >= 9) {
      v += *w - pl_lk[k].base;
      *w = (uint16_t)(v < 0 ? 0 : v > 0x7fff ? 0x7fff : v);
    }
  }
}

/* --- the analog pin (0026's 1033) ------------------------------------------------------------------------------------
 * On a pinned track the voice's analog chain is a static path for the expander's audio, whose notes have their own
 * envelopes: the amp envelope held open at velocity 127 and the filter envelope at depth 0, so a track without trigs
 * sounds and a trig of the Rytm's cuts nothing. Silent (46): the amp closes with a stock decay, which stops the open
 * voice's hiss. A voice no longer pinned closes the same way until stock starts it. The frame's words are upstream's:
 * + 168 and + 232 + 8 v the amp's left and right (target and flags, rate), + 296 + 8 v the filter's, + 10 and + 26 + 2 v
 * the VCA's levels, already times the velocity. */
static struct { uint8_t was, open, closing; } pl_pin;
static __attribute__((noinline)) void pl_frame_pins(uint32_t *frame) {
  uint8_t *f = (uint8_t *)frame, now = 0;
  uint32_t m = pl.pinned, rate[2], v, k;
  rate[0] = (PL_DEC_40 & 0xfffffu) | 0xb0100000u;                       /* the consumer's own encodings: DEC, */
  rate[1] = (PL_ATK_0 & 0xfffffu);                                      /* ATK 0 to hold (3) or to start (b) */
  for (v = 0; v < 8; v++) {
    uint32_t t = PL_OWNER(v), a = 0, r = 0;
    uint8_t bit = (uint8_t)(1u << v);
    uint32_t *amp[2] = { (uint32_t *)(void *)(f + 168 + 8 * v), (uint32_t *)(void *)(f + 232 + 8 * v) };
    if (t < 12 && (m >> t & 1)) {
      uint32_t vel = PL_VEL[t];
      now |= bit;
      pl_pin.closing &= (uint8_t)~bit;
      if (pl.silent >> t & 1) { a = 0x80; r = rate[0]; pl_pin.open &= (uint8_t)~bit; }
      else if (pl_pin.open & bit) { a = 0x7f; r = rate[1] | 0x30000000u; }
      else { a = 0x4000007fu; r = rate[1] | 0xb0000000u; pl_pin.open |= bit; }
      *(uint32_t *)(void *)(f + 296 + 8 * v) = 0;
      if (vel != 0x7f00) {              /* in a trig's own block the levels carry its velocity */
        for (k = 0; k < 2 && vel >= 0x100; k++) {
          uint16_t *l = (uint16_t *)(void *)(f + (k ? 26 : 10) + 2 * v);
          uint32_t x = (uint32_t)*l * 0x7f00u / vel;
          *l = (uint16_t)(x > 0xffff ? 0xffff : x);
        }
        PL_VEL[t] = 0x7f00;
      }
    } else {
      if (pl_pin.was & bit) { pl_pin.closing |= bit; pl_pin.open &= (uint8_t)~bit; }
      if (!(pl_pin.closing & bit)) continue;
      if (amp[0][0] & 0x40000000u) { pl_pin.closing &= (uint8_t)~bit; continue; }   /* stock starts it: stock's */
      a = 0x80; r = rate[0];
    }
    for (k = 0; k < 2; k++) { amp[k][0] = a; amp[k][1] = r; }
  }
  pl_pin.was = now;
}
void pl_frame(uint32_t *frame);
void pl_frame(uint32_t *frame) {                        /* small, as it runs every block */
  if (pl.pinned || pl_pin.was || pl_pin.closing) pl_frame_pins(frame);
}

/* --- the pattern change ------------------------------------------------------------------------------------------------
 * Stock makes the next pattern the playing one some ticks before it sounds, in one of two ways:
 *   - at the old one's end: while its last step starts, a master step ahead, in a tick without a step (pl_clock sees it);
 *   - a jump (DIRECT START, DIRECT JUMP, TEMP JUMP): 4 ticks ahead, with the step it starts at called in that same tick
 *     and again when it sounds. DIRECT JUMP and TEMP JUMP keep the position. In the old one's last step but one stock has
 *     its wrap set already: the new one plays one step and starts again at its first, whatever its length. Play hears
 *     that with the first of them, as it plans ahead.
 * Play is told at once which step it is (the 2D 02, from the clock) and at that step that it sounds (the 2D 03). Until
 * then the 2D 02 says the old one plays and the new one waits. */
static const uint8_t pl_ticks[7] = { 12, 16, 24, 32, 48, 96, 192 };     /* a step at core_track_speed 0..6 */
/* The box layer's pass gives the pattern on the screen an item of its own, and the Pi hears of the copy a tick or two
   later: until then what is in it is only under the one before. This runs just ahead of that pass, so it has that one. */
static uint16_t pl_handle(int p) {
  unsigned h = core_ext_handle(STORE_PATTERN, core_pattern_item(p), 0);
  return h && h < XW_NONE14 ? (uint16_t)h : XW_NONE14;
}
static int pl_told(uint16_t h) { return xb_link.lv_set && !xb_link.lv_due && xb_link.lv_pattern == h; }
static void pl_seen(void) {
  int p = core_current_pattern();
  uint16_t h = pl_handle(p < 0 ? 0 : p);
  if (p == pl.seen_pat && !pl_told(h)) return;
  pl.seen_pat = -1;                     /* pl_step may come in between */
  pl.seen = h;
  pl.seen_pat = p;
}
/* the item pattern p has at the Pi now, for a word that can't wait for the box layer's LIVE. Any context */
static unsigned pl_known(int p) {
  unsigned h = pl_handle(p);
  return pl.seen_pat == p && !pl_told((uint16_t)h) ? pl.seen : h;
}
static const volatile uint8_t *pl_data(int p);
static uint8_t pl_speed(const volatile uint8_t *d, int t) {   /* one for all tracks unless ADVANCED */
  uint8_t s = !d ? 2 : d[85689] == 1 ? d[917 * t + 0x2c7] : d[85690];
  return s < 7 ? s : 2;
}
static uint32_t pl_master(const volatile uint8_t *d) {        /* the ticks of a step of the pattern itself */
  return pl_ticks[d && d[85690] < 7 ? d[85690] : 2];
}
static unsigned pl_len(const volatile uint8_t *d) {           /* its length, 0 INF */
  unsigned n = d ? (unsigned)(d[85683] << 8 | d[85684]) : 16;
  return n < 2 ? 0 : n;
}
static int pl_length(const volatile uint8_t *d, int t);
/* The step (from 0) pattern `to` goes on at when it takes over from `from` by a jump: the old one's next, in the
   patterns' own steps, which every track has whatever its speed, round its own length. DIRECT START is at 0. */
static int pl_goes_on(int from, int to, uint32_t steps, uint8_t *last) {
  const volatile uint8_t *d = pl_data(from), *n = pl_data(to);
  unsigned p = pl.at + (pl.tick + 4 - pl.base) / pl_master(d), len = pl_len(d);
  int t, zero = 1, same = 1, most = 0;
  if (len) p %= len;
  *last = p + 1 == len;
  if ((len = pl_len(n)) != 0) p %= len;
  for (t = 0; t < 12; t++) {
    int s = core_track_step(t), l = n ? pl_length(n, t) : 16;
    if (!(steps >> t & 1) || s < 0) continue;
    if (s) zero = 0;
    if (s > most) most = s;
    if (s != (int)(p % (unsigned)(l < 1 ? 1 : l))) same = 0;
  }
  return same ? (int)p : zero ? 0 : most;
}
/* a tick since PLAY: whole sixteenths, as the CLOCK marks count them, and the ticks past them, as a step of a 2x, 3/2 or
   3/4 pattern may start between two */
static void pl_when(uint8_t *s, uint8_t *past, uint32_t tick) {
  uint32_t n = tick / 24;
  s[0] = (uint8_t)(n >> 14 & 0x7f); s[1] = pl_hi(n); s[2] = pl_lo(n);
  *past = (uint8_t)(tick - n * 24);
}
static void pl_sounds(int to, int pos, int again) {   /* again: the ticks after which it starts again, 0 not */
  unsigned h = pl_known(to);            /* here: a chain's next was never queued */
  pl.sw[0] = 0x2d; pl.sw[1] = 1; pl.sw[2] = 3; pl.sw[3] = (uint8_t)to;
  pl.sw[4] = pl_hi(h); pl.sw[5] = pl_lo(h);
  pl.sw[6] = pl_hi((unsigned)pos); pl.sw[7] = pl_lo((unsigned)pos);
  pl_when(pl.sw + 8, pl.sw + 12, pl.tick);
  pl.sw[11] = (uint8_t)(again / 4);
  pl.base = pl.tick; pl.at = (unsigned)pos;
  pl.sw_due = 1;
}
void pl_step(uint32_t steps, uint32_t trigs);
void pl_step(uint32_t steps, uint32_t trigs) {
  int t, lead = -1, zero = 0, to = core_pattern_now(), pos = 0, again = 0;
  const volatile uint8_t *d;
  (void)trigs;
  if (steps & CORE_SEQ_FIRST) { pl.tick = pl.base = 0; pl.at = 0; pl.after = 0; pl.over = 0; return; }
  if (to < 0) return;
  if (pl.over && pl.tick >= pl.over) {
    t = pl.tick == pl.over; pl.over = 0; pl.after = 0;
    if (t && !pl.from && to == pl.pat) { pl_sounds(to, 0, 0); return; }
  }
  if (pl.after && steps >> (pl.after - 1) & 1) {
    t = pl.after - 1; pl.after = 0;
    if (!pl.from && to == pl.pat && !core_track_step(t) && pl.after_step + 1 != core_track_length(t)) { pl_sounds(to, 0, 0); return; }
  }
  if (!pl.from && to == pl.pat) return;
  /* before a change is due: a fast track of the old pattern's, or a jump to the pattern that comes anyway */
  if (pl.from && to == pl.pat && pl.tick < pl.due) return;
  for (t = 0; t < 12; t++) {
    if (!(steps >> t & 1)) continue;
    if (lead < 0 || core_track_step(t) > pos) { lead = t; pos = core_track_step(t); }
    zero |= !core_track_step(t);
  }
  if (lead < 0) return;
  if (to != pl.pat) {                   /* pl_clock, next in this tick, has the rest */
    pl.jump = 1;
    pl.due_pos = pl_goes_on(pl.from ? pl.from & 0x7f : pl.pat, to, steps, &pl.twice);
    if (pl.from) pl.twice = 0;
    return;
  }
  if (pl.jump) {
    /* the old one's length says so, whatever the new one's. In ADVANCED a track's own first step tells nothing */
    d = pl_data(to);
    pl.after = d && d[85689] == 1 ? 0 : (uint8_t)(lead + 1); pl.after_step = (uint8_t)core_track_step(lead);
    if (pl.twice && (!pl.after || pl.after_step + 1 != core_track_length(lead))) again = (int)pl_master(d);
    pl.over = again ? pl.tick + (uint32_t)again : 0;
    pos = pl.due_pos;
  } else if (zero) pos = 0;
  pl_sounds(to, pos, again);
}
/* A change is under way: Play plans ahead, so it is told at once which one and where. The UI task's passes may be a step
   late with it: they wait for LIVE, and stock's kit change goes before. */
static void pl_way(int from, int to) {
  const volatile uint8_t *d = pl_data(to);
  unsigned a = pl_known(from), b = pl_known(to), len = pl_master(pl_data(from));
  int t;
  /* a change at the end comes 3 or 4 ticks before the last step does */
  pl.due = pl.jump ? pl.tick + 3 : pl.base + (pl.tick - pl.base + len + len / 2) / len * len;
  pl.way[0] = 0x2d; pl.way[1] = 1; pl.way[2] = 2; pl.way[3] = (uint8_t)from; pl.way[4] = (uint8_t)to;
  pl.way[5] = pl_hi(a); pl.way[6] = pl_lo(a); pl.way[7] = pl_hi(b); pl.way[8] = pl_lo(b);
  pl_when(pl.way + 9, pl.way + 12, pl.due);
  pl.way[13] = pl_hi((unsigned)pl.due_pos); pl.way[14] = pl_lo((unsigned)pl.due_pos);
  /* its SCALE: the 2D 04 only comes once it plays */
  for (t = 0; t < 12; t++) {
    if (!(t & 1)) pl.way[15 + t / 2] = (uint8_t)(pl_speed(d, t) | pl_speed(d, t + 1) << 3);
    pl.way[21 + t] = d ? pl_lo(d[917 * t + 0x2c5]) : 16;
  }
  a = d ? (unsigned)(d[85683] << 8 | d[85684]) : 16; b = d ? (unsigned)(d[85685] << 8 | d[85686]) : 1;
  pl.way[33] = pl_lo(a); pl.way[34] = pl_hi(a);
  pl.way[35] = d ? pl_lo(d[85690]) : 2; pl.way[36] = d ? pl_lo(d[85689]) : 0;
  pl.way[37] = pl_lo(b); pl.way[38] = pl_hi(b);
  pl.way_due = 1;
}
void pl_clock(void);                    /* ev_seq_tick: after pl_step in the same tick */
void pl_clock(void) {
  int now = core_pattern_now(), play = core_transport() == 1;
  if (pl.sw_due && !pl.busy && (!hot.on || pl_send(pl.sw, 13))) {
    pl.sw_due = pl.way_due = 0; pl.from = 0;
    if (now == pl.pat) pl.jump = 0;     /* else it is this tick's */
  }
  pl.tick = play ? pl.tick + 1 : 0;
  if (now != pl.pat && now >= 0) {
    if (play && pl.pat >= 0 && (!pl.from || pl.jump)) {   /* a jump takes the place of a change under way */
      int from = pl.from ? pl.from & 0x7f : pl.pat;
      if (!pl.jump) pl.due_pos = 0;
      pl_way(from, now);
      pl.from = (uint16_t)(0x100 | from);
    }
    pl.pat = now;
  }
  if (!pl.from) pl.jump = 0;
  if (pl.way_due && !pl.busy && (!hot.on || pl_send(pl.way, 39))) pl.way_due = 0;
  if (!play) { pl.after = 0; pl.over = 0; }
  if (!play && pl.from) { pl.from = 0; pl.sw_due = pl.way_due = 0; }                 /* stopped before it: the 2D 02 says it all */
}

/* --- the box's events -------------------------------------------------------------------------------------------------- */

void pl_mode(uint32_t mode, uint32_t old, uint32_t now);
void pl_mode(uint32_t mode, uint32_t old, uint32_t now) {
  (void)old;
  if (mode == MODE_GRID_REC) pl.grid = now != 0;
  if (mode == MODE_LIVE_REC) pl.live = now != 0;
}
void pl_kit(int32_t kit, int32_t how);
void pl_kit(int32_t kit, int32_t how) {
  (void)kit;
  if (how == CORE_KIT_SELECTED || how == CORE_KIT_RELOADED) pl.kit = 1;
}

/* The trig edits (2D 0A), upstream's numbers. A page's edit names no page in core's report: it is said when the track has
   only one. */
static uint8_t pl_eq[8][11];
static uint8_t pl_eh, pl_et;
static const volatile uint8_t *pl_data(int p) { return PL_DATA(core_pattern_item(p)); }
static int pl_length(const volatile uint8_t *d, int t) {
  return d[85689] == 1 ? d[917 * t + 0x2c5] : d[85683] << 8 | d[85684];
}
int32_t pl_clip(uint32_t pre, const struct core_clip *c);
int32_t pl_clip(uint32_t pre, const struct core_clip *c) {
  static const uint8_t ops[5][6] = { { 1, 2, 3, 4, 16, 17 }, { 5, 6, 7, 8, 18, 19 }, { 0 }, { 9, 10, 11, 12, 0, 0 },
                                     { 13, 14, 15, 0, 0, 0 } };
  int op = c->kind < 5 && c->op < 6 ? ops[c->kind][c->op] : 0, p = core_current_pattern(), k;
  uint8_t *e = pl_eq[pl_eh & 7];
  if (pre || !op || !hot.on || p < 0 || (uint8_t)(pl_eh - pl_et) >= 8) return 0;
  if (c->kind == CLIP_PAGE && (c->track > 11 || pl_length(pl_data(p), c->track) > 16)) return 0;
  e[0] = 0x2d; e[1] = 1; e[2] = 0x0a; e[3] = (uint8_t)op; e[4] = (uint8_t)p;
  e[5] = c->kind != CLIP_PATTERN && c->track < 12 ? c->track : PL_NONE;
  e[6] = 1;                             /* core tells of those that acted */
  for (k = 7; k < 11; k++) e[k] = 0;
  if (c->op == CLIP_UNDO) e[8] = c->undo == CLIP_CLEAR ? 1 : 2;
  if (c->kind == CLIP_TRACK && c->op >= CLIP_RELOAD) {   /* Play moves the track's steps: the saved copy's item, if it has its own */
    void *kept = PL_KEPT();
    unsigned h = core_ext_handle(STORE_PATTERN, kept, 0);
    if (h == pl_handle(p)) h = 0;
    else if (h && c->op == CLIP_SAVE && core_ext_shared(STORE_PATTERN, kept)) {   /* a pasted pattern's too: not that one's steps */
      h = core_ext_handle(STORE_PATTERN, kept, 1);
      pl.edit_wait = 3;                 /* its SPLIT goes out before the edit names it */
    }
    if (h < XW_NONE14) { e[8] = pl_lo(h); e[9] = pl_hi(h); }
  }
  pl_eh++;
  return 0;
}

/* --- what the box is doing (UI task, each tick) ------------------------------------------------------------------------- */

/* the item of live pattern p for Play's records, which is the pattern's own handle in core's storage. The pattern on the
   screen is the box layer's to name (it tells the runtime of it, LIVE); another one only has one if it was named before.
   -1: not said yet. This runs ahead of the box layer's pass, and LIVE may wait there for messages before it: until it has
   gone the box layer still has the pattern shown before, whose steps Play would read for this one. */
static int pl_item(int p) {
  unsigned h;
  if (p < 0 || p > 127) return XW_NONE14;
  h = pl_handle(p);
  if (p == core_current_pattern() && xb_link.lv_set) {
    unsigned told = xb_link.lv_pattern < XW_NONE14 ? xb_link.lv_pattern : XW_NONE14;
    if (xb_link.lv_due || told != h) return -1;
  } else if (p == core_current_pattern()) return XW_NONE14;
  return (int)h;
}
/* Stock empties its queue some 0.2 s before the change, and Play has the new pattern's first step planned by then: the
   queued one stays the next for two steps more. One taken back that late is a prediction that fails, as Play knows them. */
static int pl_coming(int now, int next) {
  const volatile uint8_t *d = pl_data(now);
  uint32_t hold = 2u * pl_ticks[d && d[85690] < 7 ? d[85690] : 2];
  if (core_transport() != 1) { pl.coming = -1; return next; }
  if (next >= 0 && next != now) { pl.coming = next; pl.coming_from = now; pl.coming_at = pl.tick; return next; }
  if (pl.coming < 0 || pl.coming_from != now || pl.tick - pl.coming_at > (hold < 48 ? 48 : hold)) { pl.coming = -1; return next; }
  return pl.coming;
}
static int pl_say_pattern(void) {
  int now = core_pattern_now(), next = core_pattern_next(), ok;
  unsigned from = pl.from;
  int a, b;
  uint8_t m[39];                        /* no initialiser: it would call memset */
  m[0] = 0x2d; m[1] = 1; m[2] = 2;
  /* the clock has not seen the change yet: said now, the pattern would sound already and its 2D 03 have no name for it */
  if (!from && now != pl.pat && pl.pat >= 0 && core_transport() == 1) return 1;
  if (from) { next = now; now = (int)(from & 0x7f); }
  if (now < 0) now = core_current_pattern();
  if (now < 0) return 1;
  if (!from) next = pl_coming(now, next);
  if (next < 0 || next == now) next = PL_NONE;
  a = pl_item(now);
  b = next == PL_NONE ? XW_NONE14 : pl_item(next);
  if (a < 0 || b < 0) return 1;         /* at the next tick; the rest need not wait */
  m[3] = (uint8_t)now; m[4] = (uint8_t)next;
  m[5] = pl_hi((unsigned)a); m[6] = pl_lo((unsigned)a); m[7] = pl_hi((unsigned)b); m[8] = pl_lo((unsigned)b);
  /* under way: Play is told where, as a chain's next, a jump's or one picked late was never queued, and Play plans ahead */
  for (ok = 9; ok < 39; ok++) m[ok] = pl.way[ok];
  pl.busy = 1;                          /* the clock's 2D 03 waits: never this 02 after it */
  ok = pl.from != from || pl_say(pl_was.pattern, m, from ? 39 : 9);
  pl.busy = 0;
  return ok;
}
static int pl_say_scale(int p) {
  const volatile uint8_t *d = pl_data(p);
  int t;
  for (t = 0; d && t < 13; t++) {
    unsigned len = t < 12 ? d[917 * t + 0x2c5] : (unsigned)(d[85683] << 8 | d[85684]);
    unsigned chg = (unsigned)(d[85685] << 8 | d[85686]);
    uint8_t m[10] = { 0x2d, 1, 4, t < 12 ? (uint8_t)t : PL_NONE, pl_lo(len), pl_hi(len),
                      pl_lo(t < 12 ? pl_speed(d, t) : d[85690]),
                      pl_lo(d[85689]), pl_lo(chg), pl_hi(chg) };
    if (!pl_say(pl_was.scale[t], m, t < 12 ? 8 : 10)) return 0;
  }
  return 1;
}
static int pl_say_2d(uint8_t *was, int kind, int a, int b) {
  uint8_t m[5] = { 0x2d, 1, (uint8_t)kind, (uint8_t)a, (uint8_t)b };
  return pl_say(was, m, 5);
}
/* the pattern was written (0B): a sum of its bytes, 4 KB a tick, as upstream. Only FILL asks, and FILL runs while the
   Rytm is stopped, so it is not made while the Rytm plays. */
static int pl_say_written(int p) {
  static uint32_t sum[32], seen;
  static int pat = -1, k;
  static uint8_t due;
  const uint8_t *d = (const uint8_t *)pl_data(p);
  const volatile uint32_t *w = (const volatile uint32_t *)(const void *)((uintptr_t)d & ~(uintptr_t)3);
  uint32_t s = 0, n = 85760 / 4 + 1, i;
  uint8_t m[4] = { 0x2d, 1, 0x0b, (uint8_t)p };
  if (core_transport() == 1 || !d) { pat = -1; return 1; }
  if (p != pat) { pat = p; k = 0; seen = 0; }
  for (i = (uint32_t)k * 1024; i < n && i < (uint32_t)(k + 1) * 1024; i++) s = (s << 1 | s >> 31) + w[i];
  if ((seen >> k & 1) && s != sum[k]) due = 1;
  sum[k] = s;
  seen |= 1u << k;
  k = (uint32_t)(k + 1) * 1024 < n ? k + 1 : 0;
  if (due && pl_send(m, 4)) due = 0;
  return !due;
}
/* the send FX as the kit has them, for SONG: a track's two sends (the sound's index 0), and a slot's six knobs in 0025's
   order: TYPE, ROUT, P2..P5. The last byte was the Sidecar's own routing, which the kit has here: 0. */
static int pl_say_fx(void) {
  uint8_t m[40];                        /* filled by hand: an initialiser would call memset, and there is none here */
  void *kit = core_current_kit_item();
  int t, s, k;
  if (!kit) return 1;
  m[0] = SC_SONG; m[1] = 1; m[2] = 2;
  for (t = 0; t < 12; t++) {
    const uint8_t *snd = (const uint8_t *)core_pattern_sound(core_current_pattern_item(), t);
    if (!snd) return 1;
    m[3 + 2 * t] = snd[SC_LIVE_WORD(0)] & 0x7f;
    m[4 + 2 * t] = snd[SC_LIVE_WORD(0) + 1] >> 1;
  }
  for (s = 0; s < SFX_SLOTS; s++) {
    m[27 + 6 * s] = pl_lo((unsigned)sfx_kit_type(kit, s));
    m[28 + 6 * s] = SFX_GET(sfx_field[s][F_ROUT], kit) ? 64 : 0;
    for (k = 0; k < SFX_P; k++) m[29 + 6 * s + k] = pl_lo(SFX_GET(sfx_field[s][F_P2 + k], kit));
  }
  m[39] = 0;
  return pl_say(pl_was.fx, m, 40);
}
static void pl_fx_set(int kind, int i, int v) {         /* SONG's replay, and its undo */
  void *kit = core_current_kit_item();
  if (!kit || v > 127) return;
  if (kind == 0 && i < 24) {
    const uint8_t *snd = (const uint8_t *)core_pattern_sound(core_current_pattern_item(), i / 2);
    int w = snd ? snd[SC_LIVE_WORD(0)] << 8 | snd[SC_LIVE_WORD(0) + 1] : -1;
    if (w >= 0) core_param_set(i / 2, 0, i & 1 ? (w & 0x7f00) | v << 1 : v << 8 | (w & 0xfe), 0);
  } else if (kind == 1 && i < 12) {
    int s = i / 6, k = i % 6;
    if (k == 0) SFX_SET(sfx_field[s][F_TYPE], kit, sfx_code(v));
    else if (k == 1) SFX_SET(sfx_field[s][F_ROUT], kit, v >= 64);
    else SFX_SET(sfx_field[s][F_P2 + k - 2], kit, v);
  }
}

static int pl_say_sound(void) {
  void *pat = core_current_pattern_item();
  uint8_t m[20];
  const char *name = core_project_name();
  unsigned arp = 0, midi = mi_tracks();
  int t, n, again = !pl_was.machines[0];
  m[0] = 0x33; m[1] = 1;
  for (t = 0; t < 12; t++) m[2 + t] = (uint8_t)sc_voice_byte(t);
  m[14] = pl_hi(midi); m[15] = pl_lo(midi);
  if (!pl_say(pl_was.machines, m, 16)) return 0;
  mi_told(again);
  if (pl.kit) {
    m[0] = 0x3b; m[2] = 1;              /* 1: from the coming pattern's start */
    if (!pl_send(m, pl.from ? 3 : 2)) return 0;
    pl.kit = 0;
  }
  for (t = 0; t < 12; t++) {
    void *snd = pat ? core_pattern_sound(pat, t) : 0;
    unsigned c = snd ? PL_ARP(snd) & 0x3ff : 0;
    uint8_t a[5] = { 0x45, 1, (uint8_t)t, pl_lo(c), pl_hi(c) };
    if (c % 6 && sc_voice_byte(t) != PL_NONE) arp |= 1u << t;
    if (!pl_say(pl_was.arp[t], a, 5)) return 0;
  }
  pl.arp = (uint16_t)arp;
  m[0] = SC_SONG; m[2] = 1;
  for (n = 0; name && n < 16 && name[n]; n++) m[3 + n] = name[n] & 0x7f;
  return pl_say(pl_was.name, m, 3 + n);
}

void pl_tick(void *ctrl);
void pl_tick(void *ctrl) {
  static const uint8_t hello[2] = { 0x35, 1 };
  int p, t, sel = core_current_track(), mode, again = pl.again;
  unsigned mutes, solos;
  (void)ctrl;
  if (!sc_decl.on || pl.inst == XW_NONE14 || xl_state(&xb_link) != XL_OPEN) return;
  if (pl.hello || (!hot.on && !--pl.wait)) {
    if (!pl_send(hello, 2)) { pl.hello = 1; return; }
    pl.hello = 0;
    pl.first = 1;
    pl.wait = CORE_TICK_HZ;
  }
  if (!hot.on) return;
  if (again) {
    uint8_t *w = (uint8_t *)&pl_was;
    unsigned k;
    pl.again = 0;
    for (k = 0; k < sizeof pl_was; k++) w[k] = 0;
  }
  pl_seen();
  pp_tick(again);
  if (pl.name_due) {                    /* its GIVEN goes out before the 2D 02 names it, as the box layer's LIVE */
    if (!pl.name_wait) {
      if (pl.name_due - 1 != core_current_pattern()) core_ext_handle(STORE_PATTERN, core_pattern_item(pl.name_due - 1), 1);
      pl.name_wait = 3;
    } else if (!--pl.name_wait) { pl.name_due = 0; pl_was.pattern[0] = 0; }
  }
  if (!pl.name_wait && !pl_say_pattern()) return;
  if (!pl_say_sound()) return;
  pl_take();
  p = pl.from ? pl.from & 0x7f : core_pattern_now();
  if (p < 0) p = core_current_pattern();
  if (p < 0) return;
  if (sel >= 0 && sel < 12) {
    uint8_t m[4] = { 0x49, 1, 2, (uint8_t)sel };
    if (!pl_say(pl_was.sel, m, 4)) return;
  }
  if (pl.keys) {
    uint8_t m[4] = { 0x49, 1, 3, (uint8_t)(pl.keys - 1) };
    if (!pl_say(pl_was.keys, m, 4)) return;
  }
  mode = pl.grid && sel >= 0 && sel < 12 && (pl.mask >> sel & 1);
  mutes = core_track_mutes() & 0x1fff;
  solos = (unsigned)(PL_SOLOS[0] << 8 | PL_SOLOS[1]) & 0x1fff;
  if (!pl_say_2d(pl_was.mode, 0x08, mode, mode ? sel : PL_NONE) ||
      !pl_say_2d(pl_was.mutes, 0x05, pl_lo(mutes), pl_hi(mutes)) ||
      !pl_say_2d(pl_was.solos, 0x0d, pl_lo(solos), pl_hi(solos)) ||
      !pl_say_2d(pl_was.rec, 0x06, pl.live, pl.grid))
    return;
  {
    uint8_t m[4] = { 0x2d, 1, 0x0c, pl.fill };
    if (!pl_say(pl_was.fill, m, 4)) return;
  }
  if (!pl_say_scale(p)) return;
  if (pl.edit_wait && --pl.edit_wait) return;
  for (; pl_et != pl_eh; pl_et++)
    if (!pl_send(pl_eq[pl_et & 7], 11)) return;
  t = core_current_pattern();
  if (t >= 0) pl_say_written(t);
  pl_say_fx();
}

/* --- the link ----------------------------------------------------------------------------------------------------------- */

static void pl_grant(void) {
  const struct xl_req *r = &sc_reqs[PL_REQ];
  uint16_t inst = r->st & XL_REQ_GRANTED ? r->g_control : XW_NONE14;
  if (inst == pl.inst && (r->g_flags & 1)) return;
  pl_gone();
  pp_gone();
  pl.inst = inst;
  pl.hello = 1;
}
static void pl_live(void) { pl.hello = 1; }             /* after a replay: Play started its box side over */
static void pl_closed(int fresh) {
  pl_gone();
  pp_gone();
  pl.hello = 1;
  if (fresh) pl.inst = XW_NONE14;
}

static int pl_msg_now(uint16_t inst, const uint8_t *packed, int len) {   /* the MIDI task: what must not wait */
  uint8_t b[16];
  int n = inst == pl.inst ? xw_unpack78(packed, len, b, sizeof b) : 0;
  if (n < 2 || b[1] != 1) return 0;
  switch (b[0]) {
  case 0x2e:                            /* <mask lo hi> <flags: 2 say all again, 4 the mask is not pinned> 0 0 <pin lo hi> */
    if (n < 5) return 1;
    pl.mask = (uint16_t)((b[2] | b[3] << 7) & 0xfff);
    pl.pin = (uint16_t)(n >= 9 ? (b[7] | b[8] << 7) & 0xfff : 0);
    pl.pinned = (uint16_t)((b[4] & 4 ? 0 : pl.mask) | pl.pin);
    if (pl.first || (b[4] & 2)) { pl.first = 0; pl.again = 1; }
    hot.on = 1;
    pl_take();
    return 1;
  case 0x46:
    if (n >= 4) pl.silent = (uint16_t)((b[2] | b[3] << 7) & 0xfff);
    return 1;
  case 0x62:
    if (n >= 9) pl_lock_in(b + 2);
    return 1;
  case SC_SONG:                         /* 05 <kind> <number> <checksum, two bytes>: the dump that follows is Play's own */
    if (n < 7 || b[2] != 5) return 0;
    for (n = 0; n < 4; n++) pl.back[n] = b[3 + n];
    return 1;
  case 0x4f:                            /* <status & 7F> <data> [<data>] */
    b[2] |= 0x80;
    if (n >= 4 && n <= 5) core_midi_din_try_send(n - 2, b + 2);
    return 1;
  default:
    return 0;
  }
}
/* ev_sysex_in (MIDI task): a kit or pattern of Play's own goes back where it was (SONG's replay and undo, FILL's write), so
   what the mods keep with the kit, its sounds or the pattern there stays with it. Any other dump may be another project's:
   core gives what that brings no records. */
int32_t pl_dump_in(const unsigned char *d, int32_t len, int32_t iface);
int32_t pl_dump_in(const unsigned char *d, int32_t len, int32_t iface) {
  static const uint8_t head[6] = { 0xf0, 0, 0x20, 0x3c, 7, 0 };
  uint8_t kind = pl.back[0];
  void *item;
  int k;
  (void)iface;
  if (!kind || len <= 15) return 0;
  for (k = 0; k < 6; k++) if (d[k] != head[k]) return 0;
  if (d[6] != kind || d[9] != pl.back[1] || d[len - 5] != pl.back[2] || d[len - 4] != pl.back[3]) return 0;
  pl.back[0] = 0;
  item = kind == 0x58 ? core_current_kit_item() : kind == 0x5a ? core_current_pattern_item()
       : kind == 0x54 ? core_pattern_item(d[9] & 127) : 0;
  if (item) core_ext_keep(kind == 0x58 ? STORE_KIT : STORE_PATTERN, item);
  return 0;
}

/* A played chord into the step its last pad was recorded on (upstream 0026's pc_apply): <track> <root> <CHD> <INV> <SPR> <VOI>.
   The step's note becomes the root, and its locks of the sample words 21..24 the chord. Velocity, micro timing and length stay
   as stock recorded them. All four locks fit in the pattern's lock rows or nothing is written. Play is told how it went:
   0 written, 1 no step recorded in the last second, 2 no room, 3 not recording or no chord on this machine. */
#define PL_CHORD_LEV 46                 /* stock's record of the last of them, LEV: a lock of it takes one row */
#define PL_CHORD_WORD 21                /* a lock's code is its word's number */
static int pl_chord_write(const uint8_t *b, uint8_t *step) {
  struct core_track_edit e;
  void *pat = core_current_pattern_item();
  const uint8_t *snd;
  int t = b[0], m, k, s, room, need = 0, has[4];
  if (t > 11 || !pl.live) return 3;
  snd = pat ? core_pattern_sound(pat, t) : 0;
  m = snd ? snd[SC_LIVE_MACHINE] : -1;
  if (m != SC_SLOT(SC_FM) && m != SC_SLOT(SC_GRANULAR) && m != SC_SLOT(SC_MSAMP)) return 3;
  if (!pl_rec[t].have || core_block - pl_rec[t].at > PL_CHORD_BLOCKS || pl_rec[t].pat != core_current_pattern()) return 1;
  *step = pl_rec[t].step;
  room = core_lock_room(t, PL_CHORD_LEV, 0);   /* less LEV's row, if the track has none yet */
  if (room <= -1000 || core_track_edit(t, &e)) return 3;
  for (k = 0; k < 4; k++) {
    const uint8_t *w = e.locks + 2 * (PL_CHORD_WORD + k);
    for (s = has[k] = 0; s < 64 && !has[k]; s++) has[k] = !(w[88 * s] & 0x80);
    if (!has[k]) { e.locks[0x1600 + PL_CHORD_WORD + k] = 0; need++; }   /* whole values: a row each, not stock's two for STA and END */
  }
  if (!has[3]) room++;
  if (need > room) { core_track_edit_done(&e, 0); return 2; }
  e.data[0x80 + *step] = b[1];
  for (k = 0; k < 4; k++) {
    uint8_t *w = e.locks + 88 * *step + 2 * (PL_CHORD_WORD + k);
    w[0] = b[2 + k];
    w[1] = 0;
  }
  return core_track_edit_done(&e, 1) ? 1 : 0;           /* -1: another pattern since */
}
static void pl_chord(const uint8_t *b) {
  uint8_t m[5] = { 0x28, 2, b[0], PL_NONE, 0 };
  m[4] = (uint8_t)pl_chord_write(b, &m[3]);
  pl_send(m, 5);
}

static int pl_msg(uint16_t inst, const uint8_t *packed, int len) {
  uint8_t b[48];
  int n, k;
  if (inst != pl.inst) return 0;
  n = xw_unpack78(packed, len, b, sizeof b);
  if (n < 2 || b[1] != 1) return 1;
  switch (b[0]) {
  case 0x45:                            /* the SEQ page set a track's arpeggiator: into its sound */
    if (n >= 5 && b[2] < 12) {
      void *pat = core_current_pattern_item(), *snd = pat ? core_pattern_sound(pat, b[2]) : 0;
      if (snd) PL_ARP_SET(snd, (unsigned)(b[3] | b[4] << 7) & 0x3ff);
    }
    break;
  case 0x28:
    if (n >= 8) pl_chord(b + 2);
    break;
  case 0x61:                            /* a pattern with edits has no item */
    if (n >= 3 && b[2] < 128 && !pl.name_due) { pl.name_due = b[2] + 1; pl.name_wait = 0; }
    break;
  case SC_SONG:
    if (n >= 6 && b[2] == 3) pl_fx_set(b[3], b[4], b[5]);
    if (n >= 39 && b[2] == 2) for (k = 0; k < 36; k++) pl_fx_set(k >= 24, k < 24 ? k : k - 24, b[3 + k]);
    break;
  case SC_VOICES:                       /* how many instances each track plays: a chord's notes at once */
    if (n >= 14) {
      unsigned hand = 0;
      for (k = 0; k < 12; k++) {
        sc_xr.voices[k] = b[2 + k] > 8 ? 8 : b[2 + k];
        if (b[2 + k] > 1) hand |= 1u << k;
      }
      pl.hand = (uint16_t)hand;
      pl_take();
    }
    break;
  default:
    pp_msg(b, n);
    break;
  }
  return 1;
}

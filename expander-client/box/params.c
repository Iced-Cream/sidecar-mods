/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/params.c - the Rytm's own sound parameters, moved by Modulation (MIDI learn, the XY pad, MORPH). Included by
 * sidecar.c after play.c and before modulation.c.
 *
 * Replaces 0026's "pm" (sidecar-mods a24720d mods/0026-remote-ui/rui.c pmo_*, design.md "pm" and "pm morph"): the
 * messages, the arithmetic, the ramps and the limits are upstream's. Its two detours are core-ar2's ev_param_block and
 * ev_trig_vel here. services/modulation/rytm.h has the messages (5A 01, then 02..06, 09, 0A) and sends them.
 *
 * Stock rebuilds the words the voices read every block, from its smoother, and its LFOs add to them. So what is moved is
 * laid on them every block: words 1..8, which the LFO pass reads, before it, the others after it. Nothing of the kit,
 * the sound or the pattern is written. For a track and a word there is one entry of 128: an offset, and an override with a
 * mix between it and the word's own value, which MORPH drives from its two values and the fader. Words: 1..41 but 4 (the FX
 * track, 12, has no 29 and 38..41), 48..51 the amounts of VELOCITY MOD 1..4 and 52..55 of AFTERTOUCH 1..4 (offsets
 * only), 56 the velocity of the sequencer's trigs.
 *
 * What is different from upstream: a step lock of Play's (62, play.c) is the word's own value here while it lasts, as a
 * stock lock is; upstream's sequencer sent its locks as overrides, in the same entry. And 07 (the counts) has no reader.
 *
 * Contexts: the MIDI task checks a message and queues its records (one writer, one reader); the audio interrupt owns the
 * entries. Everything is let go at once at another kit or a reload, and over 21 ms when the link goes or nothing came for
 * 250 ms. With nothing moved a block costs one look at `awake`.
 */
#define PRM_SLOTS 128
#define PRM_RING 256u
#define PRM_TIMEOUT 375u                /* blocks: 250 ms */
#define PRM_FADE 32
#define PRM_DRAIN 64                    /* records a block at most */
#define PRM_JOIN 8                      /* blocks in which a MORPH part's mix comes in, and goes */
#define PRM_ONE (1 << 23)               /* a mix of all */
#define PRM_G0 26u                      /* the words' index g: 26 + 42 a track + the word */
#define PRM_NG 572u

/* Stock's own, RAM and code of OS 1.74 (0026's addresses of 1.73 through re/os/1.74.toml) */
#ifndef SC_HOST
#define PRM_WORDS ((volatile uint16_t *)0x8000f774u)                  /* [g] what the voices read, 8.8 */
#define PRM_BASE ((const volatile uint32_t *)0x8000ee84u)             /* [g] the smoother's state, value << 16 */
#define PRM_SCENE_G ((const volatile uint16_t *)0x8000ecacu)          /* the active scene's 48 locks' g */
#define PRM_SCENE_ON (*(const volatile uint32_t *)0x8000fce8u)
#define PRM_AT ((const volatile int16_t *)0x800067deu)                /* a track's aftertouch */
#define PRM_FLAGS ((const volatile uint32_t *)0x8000e53cu)            /* a track's: bit 3, the accent (word 39) counts */
#define PRM_MODS(t) ((const volatile uint32_t *)(0x8000ea3cu + 32u * (t)))   /* VELOCITY MOD 1..4, AFTERTOUCH 1..4: amount, g */
#define PRM_ADD_MODS ((void (*)(int32_t, const uint32_t *))0x4011de2au)      /* a source by four of them, onto the words */
/* stock returns a pointer in d0 and GCC here looks for one in a0, so each is called as a number's */
#define PRM_APP() ((uint8_t *)((uint32_t (*)(void))0x4017fa0au)())
#define PRM_SET_SCENE(n) (((void (*)(void *, int32_t, int32_t))0x400a7d70u)(PRM_APP() + 352, (n), 0))   /* 0..11, -1 none */
#define PRM_SET_PERF(n, v) (((void (*)(void *, int32_t, int32_t))0x400b9110u)((void *)((uint32_t (*)(void))0x40194a54u)(), (n), (v) << 8))
#endif

struct prm_rec { uint8_t t, w, op, ramp; uint16_t v; uint8_t mix, kit; };   /* 06: v the tracks. 09: v is a | flags << 14,
                                                                 ramp and mix b's upper and lower 7 bits. 0A: v the fader */
struct prm_part { int32_t a, b; uint8_t has, join; };       /* MORPH's: 1/128 step; has 1 a, 2 b, 0 no part; blocks to join */
struct prm_ent {                                            /* off and ovr 8.8 << 8 */
  uint8_t t1, w, n_off, n_mix;                              /* the track + 1, 0 free; blocks of a ramp left */
  int32_t off, off_step, off_to, ovr, ovr_step, ovr_to, mix, mix_step, mix_to;
  uint32_t lock;                                            /* Play's lock on it this block, | 1 << 16; 0 none */
  struct prm_part m;
};
static struct {
  volatile uint8_t awake;               /* the audio interrupt has something to do */
  volatile uint32_t head, last, lost, reload;   /* the ring's, the block of the last message, counts of what ended it all */
  uint32_t tail, last_seen, lost_seen, reload_seen;         /* the audio interrupt's from here */
  int32_t kit;
  int used, top, parts, nfree;
  int32_t fader, fader_step, fader_to;  /* 0..PRM_ONE */
  uint8_t fader_n, vel_on;
  uint16_t mods;                        /* tracks with an amount moved this block */
  int32_t src[2][12];                   /* their velocity and aftertouch */
  int16_t amount[12][8];
  uint32_t mod_to[12][2][2][4];         /* [track][into words 1..8, the others][velocity, aftertouch][4] amount << 16 | g */
  uint8_t mod_any[12];
  volatile uint32_t vel[12];            /* for ev_trig_vel: the offset (16), the override (7) << 16, the mix (8) << 24 */
  uint32_t scene[PRM_NG / 32 + 1];      /* the g the scene locks */
  uint8_t ix[13][57];                   /* an entry + 1 */
  uint8_t free[PRM_SLOTS];
  struct prm_ent e[PRM_SLOTS];
  struct prm_rec ring[PRM_RING];
} prm;

static int prm_word_ok(unsigned t, unsigned w, int op) {
  if (t > 12) return 0;
  if (w >= 1 && w <= 41) return w != 4 && !(t == 12 && (w == 29 || w >= 38));
  if (w >= 48 && w <= 55) return t < 12 && op == 4;
  return w == 56 && t < 12;
}

/* --- the MIDI task ------------------------------------------------------------------------------------------------------- */

static void prm_wake(void) {
  __asm__ volatile("" ::: "memory");                        /* what it wakes for is written first */
  prm.awake = 1;
}
static void prm_put(struct prm_rec r) {
  uint32_t h = prm.head;
  if (h - *(volatile uint32_t *)&prm.tail >= PRM_RING) return;   /* it comes again within 100 ms, 09 within a second */
  prm.ring[h % PRM_RING] = r;
  __asm__ volatile("" ::: "memory");
  prm.head = h + 1;
}
/* what follows 5A 01 */
static void prm_msg(const uint8_t *b, int n) {
  static const uint8_t head[3] = { 4, 4, 3 }, size[3] = { 4, 5, 7 }, most[3] = { 28, 22, 20 };
  struct prm_rec r;
  int k, op = n ? b[0] : 0, i = op == 4 ? 0 : op == 5 ? 1 : 2, count;
  for (k = 0; k < n; k++) if (b[k] > 0x7f) return;
  if (op == 2) { if (n == 2 && b[1] <= 12) PRM_SET_SCENE(b[1] - 1); return; }
  if (op == 3) { if (n == 3 && b[1] >= 1 && b[1] <= 12) PRM_SET_PERF(b[1] - 1, b[2]); return; }
  if (op == 6 || op == 10) {
    if (n != 5) return;
    count = 1;
  } else if (op == 4 || op == 5 || op == 9) {
    if (n <= head[i]) return;
    count = b[head[i] - 1];
    if (count < 1 || count > most[i] || n != head[i] + size[i] * count) return;
    for (k = 0; k < count; k++) {
      const uint8_t *q = b + head[i] + size[i] * k;
      if (!prm_word_ok(q[0], q[1], op) || (op == 9 && q[2] > 3)) return;
    }
  } else return;
  if (b[1] != (TRK_AUDIO_KIT() & 127)) return;              /* for the kit before */
  prm.last = core_block;
  r.op = (uint8_t)op; r.kit = b[1]; r.t = r.w = r.mix = 0;
  for (k = 0; k < count; k++) {
    const uint8_t *q = b + head[i] + size[i] * k;
    if (op == 6) { r.ramp = b[2]; r.v = (uint16_t)(b[3] | b[4] << 7); }
    else if (op == 10) { r.ramp = b[4]; r.v = (uint16_t)(b[2] << 7 | b[3]); }
    else {
      r.t = q[0]; r.w = q[1];
      if (op == 9) { r.v = (uint16_t)(q[2] << 14 | q[3] << 7 | q[4]); r.ramp = q[5]; r.mix = q[6]; }
      else { r.ramp = b[2]; r.v = (uint16_t)(q[2] << 7 | q[3]); r.mix = op == 5 ? q[4] : 0; }
    }
    prm_put(r);
  }
  prm_wake();
}
/* the UI task: the link went, or Modulation is another; and the kit is its saved copy again */
static void prm_lost(void) { prm.lost++; prm_wake(); }
static void prm_reloaded(void) { prm.reload++; prm_wake(); }

/* --- the audio interrupt ------------------------------------------------------------------------------------------------- */

/* A ramp's step without a divide, some 35 cycles here: |d| < 2^25, so the product stays under 2^31. The last step lands on
   the target itself. */
static const uint16_t prm_recip[128] = {
#define R4(i) 32768u / ((i) ? (i) : 1), 32768u / ((i) + 1), 32768u / ((i) + 2), 32768u / ((i) + 3)
#define R16(i) R4(i), R4((i) + 4), R4((i) + 8), R4((i) + 12)
  R16(0), R16(16), R16(32), R16(48), R16(64), R16(80), R16(96), R16(112)
#undef R16
#undef R4
};
static inline int32_t prm_step(int32_t d, unsigned blocks) { return ((d >> 9) * (int32_t)prm_recip[blocks & 127]) >> 6; }

static void prm_offset(struct prm_ent *e, int32_t to, unsigned ramp) {
  e->off_to = to;
  e->n_off = (uint8_t)ramp;
  if (ramp) e->off_step = prm_step(to - e->off, ramp);
  else e->off = to;
}
static void prm_mix(struct prm_ent *e, int32_t to, unsigned ramp) {   /* the override's value goes along */
  e->mix_to = to;
  e->n_mix = (uint8_t)ramp;
  if (ramp) {
    e->ovr_step = prm_step(e->ovr_to - e->ovr, ramp);
    e->mix_step = prm_step(to - e->mix, ramp);
  } else { e->ovr = e->ovr_to; e->mix = to; }
}
static void prm_part_ends(struct prm_ent *e) {              /* its last value stays, as an override whose mix the caller ends */
  if (e->m.has) { e->m.has = 0; prm.parts--; }
}
static void prm_fade(unsigned tracks, unsigned ramp) {
  int i;
  for (i = 0; i < prm.top; i++) {
    struct prm_ent *e = &prm.e[i];
    if (!e->t1 || !(tracks >> (e->t1 - 1) & 1)) continue;
    prm_offset(e, 0, ramp);
    prm_part_ends(e);
    prm_mix(e, 0, ramp);
  }
}
static void prm_free_all(void) {
  int i;
  for (i = 0; i < prm.top; i++) {
    struct prm_ent *e = &prm.e[i];
    if (e->t1) prm.ix[e->t1 - 1][e->w] = 0;
    e->t1 = 0;
  }
  prm.used = prm.top = prm.nfree = prm.parts = 0;
}
static struct prm_ent *prm_get(unsigned t, unsigned w) {
  struct prm_ent *e;
  int i;
  if (prm.ix[t][w]) return &prm.e[prm.ix[t][w] - 1];
  while (prm.nfree && prm.free[prm.nfree - 1] >= prm.top) prm.nfree--;   /* the top came down past them */
  if (prm.nfree) i = prm.free[--prm.nfree];
  else if (prm.top < PRM_SLOTS) i = prm.top;
  else return 0;
  e = &prm.e[i];
  e->t1 = (uint8_t)(t + 1); e->w = (uint8_t)w; e->n_off = e->n_mix = 0;
  e->off = e->off_to = e->ovr = e->ovr_to = e->mix = e->mix_to = 0;
  e->lock = 0;
  e->m.has = 0;
  prm.ix[t][w] = (uint8_t)(i + 1);
  prm.used++;
  if (i >= prm.top) prm.top = i + 1;
  return e;
}
static void prm_take(const struct prm_rec *r) {
  struct prm_ent *e;
  if (r->op == 10) {                                        /* 16383 is exactly one */
    uint32_t x = (uint32_t)r->v << 9;
    prm.fader_to = (int32_t)(x + (x + 8191u) / 16383u);
    prm.fader_n = r->ramp;
    if (r->ramp) prm.fader_step = prm_step(prm.fader_to - prm.fader, r->ramp);
    else prm.fader = prm.fader_to;
  } else if (r->op == 4) {
    int32_t v = (int32_t)((r->v ^ 0x2000) - 0x2000);        /* 14 bits, signed */
    if ((!v && !prm.ix[r->t][r->w]) || !(e = prm_get(r->t, r->w))) return;
    prm_offset(e, v * 1024, r->ramp);
  } else if (r->op == 5) {
    int32_t mix = r->mix >= 127 ? PRM_ONE : r->mix * 66052;
    if ((!mix && !prm.ix[r->t][r->w]) || !(e = prm_get(r->t, r->w))) return;
    e->ovr_to = r->v << 9;
    if (!e->mix && !e->n_mix) e->ovr = e->ovr_to;           /* a new one: its value at once, the mix ramps */
    prm_mix(e, mix, r->ramp);
  } else {
    unsigned has = r->v >> 14;
    if (!has) {
      if (!prm.ix[r->t][r->w] || !(e = prm_get(r->t, r->w))->m.has) return;
      prm_part_ends(e);
      prm_mix(e, 0, PRM_JOIN);
      return;
    }
    if (!(e = prm_get(r->t, r->w))) return;
    if (!e->m.has) { prm.parts++; e->m.join = PRM_JOIN; }
    e->m.has = (uint8_t)has; e->m.a = r->v & 0x3fff; e->m.b = r->ramp << 7 | r->mix;
  }
}
/* MORPH's part is its entry's override this block */
static void prm_morph(struct prm_ent *e, int32_t f) {       /* f the fader, 0..65536 */
  struct prm_part *m = &e->m;
  int32_t o, x;
  if (m->has == 3) { o = 2 * m->a + (((m->b - m->a) * f + (1 << 14)) >> 15); x = PRM_ONE; }
  else if (m->has == 1) { o = 2 * m->a; x = PRM_ONE - prm.fader; }
  else { o = 2 * m->b; x = prm.fader; }
  if (m->join) {
    if (m->join > 1) x = e->mix + prm_step(x - e->mix, m->join);
    m->join--;
  }
  e->ovr = e->ovr_to = o * 256; e->mix = e->mix_to = x; e->n_mix = 0;
}
static void prm_lay(struct prm_ent *e) {
  uint32_t g = PRM_G0 + 42u * (e->t1 - 1u) + e->w;
  int32_t v = PRM_WORDS[g];
  if (e->mix && !(PRM_SCENE_ON && (prm.scene[g >> 5] >> (g & 31) & 1))) {   /* the Rytm's own scene stays above it */
    int32_t base = e->lock ? (int32_t)(e->lock & 0xffff) : (int32_t)(PRM_BASE[g] >> 16);
    v += ((e->mix >> 8) * ((e->ovr >> 8) - base)) >> 15;
  }
  v += e->off >> 8;
  e->lock = 0;
  PRM_WORDS[g] = (uint16_t)(v < 0 ? 0 : v > 0x7fff ? 0x7fff : v);
}
/* The amounts' changes: stock has added the four modulations of a source to the words already, so what is added here is the
   source by the change, into words 1..8 before the LFO pass and into the others after it */
static void prm_amounts(void) {
  int t, k, j;
  for (t = 0; prm.mods >> t; t++) {
    const volatile uint32_t *m = PRM_MODS(t);
    uint32_t base = PRM_G0 + 42u * (uint32_t)t;
    unsigned any = 0;
    int32_t s;
    if (!(prm.mods >> t & 1)) continue;
    s = (int32_t)PL_VEL[t] + (PRM_FLAGS[t] & 8 ? (int16_t)PRM_WORDS[base + 39] : 0);
    prm.src[0][t] = s < -32768 ? -32768 : s > 32767 ? 32767 : s;
    prm.src[1][t] = PRM_AT[t];
    for (k = 0; k < 2; k++)
      for (j = 0; j < 4; j++) {
        uint32_t g = m[4 * k + j] & 0xffff, w = g - base, d = (uint16_t)prm.amount[t][4 * k + j];
        int late = w > 8;
        if (w < 1 || w > 41) d = 0;
        prm.mod_to[t][late][k][j] = d << 16 | g;
        prm.mod_to[t][!late][k][j] = g;
        if (d) any |= 1u << (2 * late + k);
      }
    prm.mod_any[t] = (uint8_t)any;
  }
}
static void prm_add_amounts(int late) {
  int t, k;
  for (t = 0; prm.mods >> t; t++)
    for (k = 0; k < 2; k++)
      if ((prm.mods >> t & 1) && (prm.mod_any[t] >> (2 * late + k) & 1)) PRM_ADD_MODS(prm.src[k][t], prm.mod_to[t][late][k]);
}

static void prm_before(void) {
  int32_t kit = TRK_AUDIO_KIT() & 127, f;
  uint32_t h = prm.head;
  unsigned clear = 0, ramp = 0;
  int i, k, faded = 0;
  __asm__ volatile("" ::: "memory");
  if (kit != prm.kit || prm.reload != prm.reload_seen) {
    prm.kit = kit; prm.reload_seen = prm.reload;
    prm_free_all();
  }
  if (prm.lost != prm.lost_seen) {                          /* and what the old link still had waiting goes */
    prm.lost_seen = prm.lost;
    prm.tail = h;
    prm_fade(0x1fff, PRM_FADE);
    faded = 1;
  }
  for (k = 0; prm.tail != h && k < PRM_DRAIN; k++, prm.tail++) {
    const struct prm_rec *r = &prm.ring[prm.tail % PRM_RING];
    if (r->kit != kit) continue;
    if (r->op == 6) { clear |= r->v; ramp = r->ramp; continue; }
    if (clear) break;                                       /* one fade a block: what follows it waits for the next */
    prm_take(r);
  }
  if (clear) { prm_fade(clear, ramp); faded = 1; }
  if (prm.fader_n) prm.fader = --prm.fader_n ? prm.fader + prm.fader_step : prm.fader_to;
  prm.mods = 0;
  if (!prm.used) return;
  if (!faded && prm.last != prm.last_seen && core_block - prm.last > PRM_TIMEOUT) {
    prm.last_seen = prm.last;
    prm_fade(0x1fff, PRM_FADE);
  }
  if (PRM_SCENE_ON) {
    for (i = 0; i < (int)(PRM_NG / 32 + 1); i++) prm.scene[i] = 0;
    for (i = 0; i < 48; i++) {
      uint32_t g = PRM_SCENE_G[i];
      if (g < PRM_NG) prm.scene[g >> 5] |= 1u << (g & 31);
    }
  }
  for (i = 0; i < pl_nlk; i++)
    if ((k = prm.ix[pl_lk[i].t][pl_lk[i].w]) != 0) prm.e[k - 1].lock = 0x10000u | pl_lk[i].v;
  f = prm.fader >> 7;
  for (i = 0; i < prm.top; i++) {
    struct prm_ent *e = &prm.e[i];
    if (!e->t1) continue;
    if (e->n_off) e->off = --e->n_off ? e->off + e->off_step : e->off_to;
    if (e->m.has) prm_morph(e, f);
    else if (e->n_mix) {
      if (--e->n_mix) { e->ovr += e->ovr_step; e->mix += e->mix_step; }
      else { e->ovr = e->ovr_to; e->mix = e->mix_to; }
    }
    if (!e->off && !e->n_off && !e->mix && !e->n_mix && !e->m.has) {
      prm.ix[e->t1 - 1][e->w] = 0;
      e->t1 = 0;
      prm.used--;
      prm.free[prm.nfree++] = (uint8_t)i;
    } else if (e->w <= 8) prm_lay(e);
    else if (e->w >= 48 && e->w <= 55) {
      int32_t d = e->off >> 8;
      int t = e->t1 - 1;
      if (!(prm.mods >> t & 1)) { prm.mods |= (uint16_t)(1u << t); for (k = 0; k < 8; k++) prm.amount[t][k] = 0; }
      prm.amount[t][e->w - 48] = (int16_t)(d < -32768 ? -32768 : d > 32767 ? 32767 : d);
    }
  }
  while (prm.top && !prm.e[prm.top - 1].t1) prm.top--;
  if (prm.mods) { prm_amounts(); prm_add_amounts(0); }
}
static void prm_after(void) {
  uint32_t vel[12];
  int i;
  if (prm.used || prm.vel_on) {
    for (i = 0; i < 12; i++) vel[i] = 0;
    prm.vel_on = 0;
    for (i = 0; i < prm.top; i++) {
      struct prm_ent *e = &prm.e[i];
      if (!e->t1) continue;
      if (e->w >= 9 && e->w <= 41) prm_lay(e);
      else if (e->w == 56) {
        int32_t o = e->off >> 8;
        o = o < -32768 ? -32768 : o > 32767 ? 32767 : o;
        vel[e->t1 - 1] = (uint32_t)(o & 0xffff) | (uint32_t)(e->ovr >> 16 & 0x7f) << 16 | (uint32_t)(e->mix >> 16) << 24;
        prm.vel_on = 1;
      }
    }
    for (i = 0; i < 12; i++) prm.vel[i] = vel[i];
    prm_add_amounts(1);
  }
  if (!prm.used && !prm.fader_n) {
    prm.awake = 0;
    __asm__ volatile("" ::: "memory");                      /* first, then what a task may have written meanwhile */
    if (prm.tail != prm.head || prm.lost != prm.lost_seen || prm.reload != prm.reload_seen) prm.awake = 1;
  }
}
/* ev_param_block, after play.c's: around the LFO pass */
void prm_block(uint32_t pre);
void prm_block(uint32_t pre) {
  if (!prm.awake) return;
  if (pre) prm_before();
  else prm_after();
}
/* ev_trig_vel (the sequencer clock's interrupt): never 0, which would be no trig */
int32_t prm_trig_vel(int32_t t, int32_t vel);
int32_t prm_trig_vel(int32_t t, int32_t vel) {
  uint32_t w = t >= 0 && t < 12 ? prm.vel[t] : 0;
  int32_t v;
  if (!w) return vel;
  v = vel + (((int32_t)(w >> 24) * ((int32_t)(w >> 16 & 0x7f) - vel) + 64) >> 7) + (((int32_t)(int16_t)w + 128) >> 8);
  return v < 1 ? 1 : v > 127 ? 127 : v;
}

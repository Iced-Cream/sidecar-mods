/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/midi.c - the MIDI machine on the Rytm (port plan WP3.2a), included by sidecar.c after play.c.
 *
 * Upstream 0.5.3's machine 50 (sidecar-mods a24720d, 0021 and 0026 "7o"): a track that sends MIDI in place of playing.
 * It has no instance on the expander. Its trigs and its sixteen values go to Play (services/play/midi.cpp), which sends the
 * notes and controllers and hands the ones for the Rytm's MIDI OUT back (4F, play.c). To Play:
 *
 *   33 ... <hi> <lo>                                        the tracks on this machine, after the 33's twelve bytes
 *   43 01 <track> <P1..P16, two bytes each>                 the values, when one changed
 *   44 01 <track> <note> <velocity> <0, 1 a pad> <P1..P16>  a trig with its values, in place of the 04
 *
 * P1..P8 are the SRC page's DST CHAN BANK SBNK PROG PB AT MW, P9..P16 the SMPL page's VAL1..4 and SEL1..4, in the sound's
 * sample words (17..24), as in 0.5.3. The SMPL page keeps stock's records with faces of this file's, and the sample layer
 * those words would play is muted.
 */
#include <analog-rytm-mk2/voice.h>

#define MI_SLOT 50
#define MI_P 16
#define MI_REC 39                       /* stock's SMPL page records 39..46: the sound's words 17..24 in order */
#define MI_GAP 16                       /* blocks between two 43s of a voice (10.7 ms) */
#define MI_SETTLE 4                     /* ticks a track just put on the machine stays quiet, until its words are its own */
#ifndef MI_DISABLE                      /* the host test gives its own */
#define MI_DISABLE CORE_ENGINE_DISABLE
#endif

static struct {
  volatile uint16_t on;                 /* the tracks Play has as MIDI */
  volatile uint8_t due[12];             /* all of a track's values are to be sent */
  uint16_t is, was;                     /* the tracks on the machine; those that were before a machine is set */
  uint8_t settle[12];
  struct { uint16_t sent[MI_P]; uint8_t track, hold, trig, rel, note, vel, seq; } v[8];   /* audio interrupt */
} mi;

/* P(k + 1)'s word in the track's block, whose first is the sound's index 9: MW is there, DST..AT at 10..16 (sidecar.c's
   order), VAL1..SEL4 at 17..24 */
static int mi_word(int k) { return k < 7 ? k + 1 : k == 7 ? 0 : k; }

static int mi_send(const uint16_t *p, int t, const struct xr_trig *g) {
  uint8_t m[6 + 2 * MI_P];
  int k, n = 3;
  m[0] = g ? 0x44 : 0x43; m[1] = 1; m[2] = (uint8_t)t;
  if (g) { m[3] = g->note; m[4] = g->velocity; m[5] = !g->seq; n = 6; }
  for (k = 0; k < MI_P; k++) { m[n++] = pl_hi(p[k]); m[n++] = pl_lo(p[k]); }
  return pl_send(m, n);
}
/* a trig or release: a pad on a track that Play sequences goes as a note, as on any machine */
static int mi_trig(const uint16_t *p, int t, const struct xr_trig *g) {
  uint8_t off[3] = { 0x11, 1, (uint8_t)t };
  if (!g->seq && ((pl.mask | (pl.pin & ~pl.arp) | pl.hand) >> t & 1)) return pl_trig(t, g) == XR_TRIG_TAKEN;
  return g->velocity ? mi_send(p, t, g) : pl_send(off, 3);
}
void mi_engine(int32_t voice, void *frame, uint16_t *blk, int32_t pitch);
void mi_engine(int32_t voice, void *frame, uint16_t *blk, int32_t pitch) {
  uint16_t p[MI_P];
  struct core_trig_step step;
  struct xr_trig g;
  int t, k, change;
  MI_DISABLE(voice, frame, blk, pitch);
  if ((uint32_t)voice >= 8) return;
  core_sample_mute[voice] = 1;
  t = PL_OWNER(voice);
  if (t >= 12) return;
  if (core_voice_trigged(voice)) {
    mi.v[voice].trig = 1;
    mi.v[voice].rel = 0;
    mi.v[voice].note = (uint8_t)(pitch >> 16 & 0x7f);
    mi.v[voice].vel = (uint8_t)(core_voice_velocity(voice) & 0x7f);
    if (!mi.v[voice].vel) mi.v[voice].vel = 1;
    mi.v[voice].seq = (uint8_t)(core_trig_step(t, &step) && step.known);
  } else if (core_voice_released(voice)) mi.v[voice].rel = 1;
  if (mi.v[voice].hold) mi.v[voice].hold--;
  if (!pl.on || !(mi.on >> t & 1)) { mi.v[voice].trig = mi.v[voice].rel = 0; return; }
  change = mi.due[t] || mi.v[voice].track != t + 1;
  for (k = 0; k < MI_P; k++) {
    p[k] = (uint16_t)(blk[mi_word(k)] >> 1 & 0x3fff);
    change |= p[k] != mi.v[voice].sent[k];
  }
  g.note = mi.v[voice].note; g.seq = mi.v[voice].seq; g.velocity = mi.v[voice].vel;
  if (change && (mi.v[voice].trig || !mi.v[voice].hold)) {
    if (!mi_send(p, t, 0)) return;
    for (k = 0; k < MI_P; k++) mi.v[voice].sent[k] = p[k];
    mi.v[voice].track = (uint8_t)(t + 1);
    mi.v[voice].hold = MI_GAP;
    mi.due[t] = 0;
  }
  if (mi.v[voice].trig) {
    if (!mi_trig(p, t, &g)) return;
    mi.v[voice].trig = 0;
  }
  g.velocity = 0;
  if (mi.v[voice].rel && mi_trig(p, t, &g)) mi.v[voice].rel = 0;
}

/* --- which tracks ------------------------------------------------------------------------------------------------------- */

static int mi_is(const void *snd) { return snd && ((const uint8_t *)snd)[SC_LIVE_MACHINE] == MI_SLOT; }
static int mi_on(int t) {
  void *pat = core_current_pattern_item();
  return pat && mi_is(core_pattern_sound(pat, t));
}
static unsigned mi_tracks(void) {       /* UI task, each time a 33 is made */
  unsigned is = 0;
  int t;
  for (t = 0; t < 12; t++) is |= (unsigned)mi_on(t) << t;
  mi.is = (uint16_t)is;
  return is;
}
static void mi_told(int again) {        /* Play has the 33 */
  unsigned on = mi.is, fresh;
  int t;
  for (t = 0; t < 12; t++) if (mi.settle[t]) { mi.settle[t]--; on &= ~(1u << t); }
  fresh = again ? on : on & ~(unsigned)mi.on;
  for (t = 0; t < 12; t++) if (fresh >> t & 1) mi.due[t] = 1;
  mi.on = (uint16_t)on;
}
/* What VAL1..SEL4's words held before the track went on the machine, given back when it leaves. Kept with the sound's
   address and name, so that another sound's are never given: that one, or a sound loaded with the machine on it, gets
   stock's defaults (8.8). RAM only */
#define MI_NAME 4                       /* a live sound's name, 16 bytes */
static struct { const uint8_t *snd; uint8_t name[16]; uint16_t v[8]; } mi_old[12];
static const uint16_t mi_stock[8] = { 64 << 8, 64 << 8, 0, 0, 0, 120 << 8, 0, 100 << 8 };   /* TUN FIN SMP BR STA END LOP LEV */
static uint8_t *mi_sound(int t) {
  void *pat = core_current_pattern_item();
  return pat ? core_pattern_sound(pat, t) : 0;
}
static void mi_keep(int t) {
  const uint8_t *snd = mi_sound(t);
  int k;
  for (k = 0; k < 16; k++) mi_old[t].name[k] = snd[MI_NAME + k];
  for (k = 0; k < 8; k++) mi_old[t].v[k] = *(const uint16_t *)(snd + SC_LIVE_WORD(17 + k));
  mi_old[t].snd = snd;
}
static void mi_give_back(int t) {
  const uint8_t *snd = mi_sound(t);
  int k, mine = snd && mi_old[t].snd == snd;
  for (k = 0; k < 16 && mine; k++) mine = mi_old[t].name[k] == snd[MI_NAME + k];
  for (k = 0; k < 8; k++) core_param_set(t, 17 + k, mine ? mi_old[t].v[k] : mi_stock[k], 0);
  mi_old[t].snd = 0;
}
void mi_project(int32_t how);
void mi_project(int32_t how) {          /* ev_project: every sound is another */
  int t;
  (void)how;
  for (t = 0; t < 12; t++) mi_old[t].snd = 0;
}
/* ev_machine_set: a track newly on the machine starts with VAL1..SEL4 at 0. Stock gives the SRC knobs their defaults, but
   the sample words would keep the sample's: LEV 100 would send CC 99. The machine list sets every machine its cursor passes
   and the first one again on NO, so a track that leaves gets its sample's words back. sound is stock's object, not the live
   item, so the machine is read from the track's */
void mi_machine(uint32_t pre, void *sound, int32_t machine, int32_t track);
void mi_machine(uint32_t pre, void *sound, int32_t machine, int32_t track) {
  int k, was, on;
  (void)sound; (void)machine;
  if (track < 0 || track > 11) return;
  on = mi_on(track);                    /* stock can return without writing */
  if (pre) {
    mi.was = (uint16_t)((mi.was & ~(1u << track)) | (unsigned)on << track);
    return;
  }
  was = mi.was >> track & 1;
  if (on == was) return;
  if (!on) { mi_give_back(track); return; }
  mi_keep(track);
  mi.settle[track] = MI_SETTLE;
  mi.on &= (uint16_t)~(1u << track);
  for (k = 0; k < 8; k++) core_param_set(track, 17 + k, 0, 0);
}

/* --- the SMPL page: stock's records under this machine's names and range ------------------------------------------------ */

static const char *const mi_label[8] = { "VAL1", "VAL2", "VAL3", "VAL4", "SEL1", "SEL2", "SEL3", "SEL4" };
static const char *const mi_name[8] = { "CC 1 Value", "CC 2 Value", "CC 3 Value", "CC 4 Value", "CC 1 Select",
                                        "CC 2 Select", "CC 3 Select", "CC 4 Select" };
static const struct core_knob_face *mi_face(int32_t id, void *sound) {
  static struct core_knob_face f[8];
  int k = id - MI_REC, t = core_current_track();
  if (k < 0 || k > 7 || !(sound ? mi_is(sound) : t >= 0 && t < 12 && mi_on(t))) return 0;
  f[k].label = mi_label[k];
  f[k].name = mi_name[k];
  f[k].look = LOOK_DIAL;
  f[k].max = 127 << 8;
  return &f[k];
}
const struct core_knob_faces mi_faces = { MI_REC, MI_REC + 7, mi_face };
static int mi_here(void) { int t = core_current_track(); return t >= 0 && t < 12 && mi_on(t); }
/* stock's page has BR (VAL4's record) on knob C and SMP (VAL3's) on D: this one goes by the words */
static const struct core_page *mi_info(int32_t page) {
  static const struct core_page p = { 4, "MIDI", { MI_REC, MI_REC + 1, MI_REC + 2, MI_REC + 3, MI_REC + 4, MI_REC + 5, MI_REC + 6, MI_REC + 7 } };
  (void)page;
  return mi_here() ? &p : 0;
}
const struct core_page_fn mi_page = { 4, mi_info }, mi_page2 = { 5, mi_info };  /* the SAMPLE view's two pages, of one layout */
/* VAL3's record is SMP's, whose knob opens the sample list: here it is a value */
int mi_no_list(int32_t id) { return id == MI_REC + 2 && mi_here(); }
/* VAL3's word is the sample slot's, and stock would move it with the sample as the sound is loaded */
int mi_no_sample(const void *snd) { return mi_is(snd); }
static int mi_text(struct core_text *c) {
  int v = c->value >> 8;
  if (!mi_here()) return CORE_TEXT_PASS;
  if (v < 0) v = 0;
  if (c->id < MI_REC + 4) return sc_num(c->buf, 0, v, 1);
  return v ? sc_num(c->buf, 0, v - 1, 1) : sc_put(c->buf, "OFF");      /* the CC's number */
}
const struct core_param mi_params = { MI_REC, MI_REC + 7, 0, 0, mi_text };

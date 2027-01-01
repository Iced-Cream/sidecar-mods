/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/midi.c - the MIDI machine on the Rytm (port plan WP3.2a), included by sidecar.c after play.c.
 *
 * Upstream 0.5.3's machine 50 (sidecar-mods a24720d, 0021 and 0026 "7o"): a track that sends MIDI in place of playing.
 * It has no instance on the expander. Its trigs and its sixteen values go to Play (services/play/midi.cpp), which sends the
 * notes and controllers and hands the ones for the Rytm's MIDI OUT back (4F, play.c). To Play:
 *
 *   33 ... <hi> <lo>                                        the tracks on this machine, after the 33's twelve bytes
 *   43 01 <track> <P1..P16, two bytes each> [1]             the values, when one changed; 1: from the coming pattern's start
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
#define MI_QUIET 4                      /* blocks without a call of the voice's code until it counts as not running */
#ifndef MI_DISABLE                      /* the host test gives its own */
#define MI_DISABLE CORE_ENGINE_DISABLE
#endif

static struct {
  volatile uint16_t on;                 /* the tracks Play has as MIDI */
  volatile uint8_t due[12];             /* all of a track's values are to be sent */
  uint16_t is;                          /* the tracks on the machine */
  uint8_t was[12];                      /* what each track's sample words were before a machine is set (MI_SAMPLE ..) */
  uint8_t settle[12];
  struct { uint16_t sent[MI_P]; uint8_t track, hold, trig, rel, note, vel, seq; } v[8];   /* audio interrupt */
  struct { uint16_t p[MI_P]; volatile uint8_t ok; } set[12];    /* a track's values as last set (UI task), for mi_give */
  struct { uint16_t p[MI_P]; volatile uint8_t ok; } gave[12];   /* what mi_give sent, until the voice's code sends again */
  uint8_t quiet[12];                    /* blocks since the voice's code ran for the track */
  uint16_t still;                       /* the tracks whose voice's code has not run for more than MI_QUIET blocks */
  uint8_t stale[12], trigd[12];         /* its words are the kit's before; blocks since a trig in which that is not news */
  volatile uint8_t moved[12];           /* the values changed while a pattern change is under way: the coming kit's */
} mi;

/* P(k + 1)'s word in the track's block, whose first is the sound's index 9: MW is there, DST..AT at 10..16 (sidecar.c's
   order), VAL1..SEL4 at 17..24 */
static int mi_word(int k) { return k < 7 ? k + 1 : k == 7 ? 0 : k; }

static int mi_send(const uint16_t *p, int t, const struct xr_trig *g, int coming) {
  uint8_t m[7 + 2 * MI_P];
  int k, n = 3;
  m[0] = g ? 0x44 : 0x43; m[1] = 1; m[2] = (uint8_t)t;
  if (g) { m[3] = g->note; m[4] = g->velocity; m[5] = !g->seq; n = 6; }
  for (k = 0; k < MI_P; k++) { m[n++] = pl_hi(p[k]); m[n++] = pl_lo(p[k]); }
  if (coming) m[n++] = 1;
  return pl_send(m, n);
}
/* a trig or release: a pad on a track that Play sequences goes as a note, as on any machine */
static int mi_trig(const uint16_t *p, int t, const struct xr_trig *g) {
  uint8_t off[3] = { 0x11, 1, (uint8_t)t };
  if (!g->seq && ((pl.mask | (pl.pin & ~pl.arp) | pl.hand) >> t & 1)) return pl_trig(t, g) == XR_TRIG_TAKEN;
  return g->velocity ? mi_send(p, t, g, 0) : pl_send(off, 3);
}
/* Stock runs a voice's code from its first trig after power-on, and a new kit's words reach a track at its first trig there.
   A track Play plays may never have either, so its values go from here as they were last set: each block, before the voices'
   code (pl_words). Stock takes the new kit a step before it sounds: until then they go as the coming pattern's */
static int mi_plays(int t) { return (pl.mask | pl.pin) >> t & 1; }
static struct { int32_t kit; uint8_t old; } mi_at = { -1, 1 };   /* old: since the audio side's kit changed, until no track is on the kit before */
static int mi_rests(void) {             /* mi_give would find nothing */
  return !mi_at.old && !pl.from && !mi.on && !(uint16_t)(~mi.still & 0xfff) && mi_at.kit == TRK_AUDIO_KIT();
}
static void mi_give(void) {
  unsigned look = (unsigned)mi.on | (uint16_t)~mi.still;
  int t, k, olds = 0;
  if (mi_at.kit != TRK_AUDIO_KIT()) { mi_at.kit = TRK_AUDIO_KIT(); mi_at.old = 1; }
  if (mi_at.old || pl.from) look = 0xfff;     /* a track may go on the machine with the next kit */
  for (t = 0, look &= 0xfff; look; t++, look >>= 1) {
    int before = mi_at.old && xr_old_kit(t);
    if (!(look & 1)) continue;
    olds |= before;
    if (mi.quiet[t] <= MI_QUIET) mi.quiet[t]++; else mi.still |= (uint16_t)(1u << t);
    if (before || (pl.from && mi.moved[t])) { if (mi.trigd[t]) mi.trigd[t]--; else mi.stale[t] = 1; }
    if (mi.quiet[t] <= MI_QUIET && !mi.stale[t]) { mi.gave[t].ok = 0; continue; }
    if (!(mi.on >> t & 1) || !mi_plays(t) || !mi.set[t].ok) continue;
    for (k = 0; k < MI_P && mi.gave[t].ok && mi.gave[t].p[k] == mi.set[t].p[k]; k++) {}
    if (k == MI_P) continue;
    if (!mi_send(mi.set[t].p, t, 0, pl.from != 0)) return;
    for (k = 0; k < MI_P; k++) mi.gave[t].p[k] = mi.set[t].p[k];
    mi.gave[t].ok = 1;
    mi.due[t] = 1;                      /* the voice's code says all of its own when it runs again */
  }
  mi_at.old = (uint8_t)olds;
}
void mi_engine(int32_t voice, void *frame, uint16_t *blk, int32_t pitch);
void mi_engine(int32_t voice, void *frame, uint16_t *blk, int32_t pitch) {
  uint16_t p[MI_P];
  struct core_trig_step step;
  struct xr_trig g;
  int t, k, change, same = 1;
  MI_DISABLE(voice, frame, blk, pitch);
  if ((uint32_t)voice >= 8) return;
  core_sample_mute[voice] = 1;
  t = PL_OWNER(voice);
  if (t >= 12) return;
  mi.quiet[t] = 0;
  mi.still &= (uint16_t)~(1u << t);
  if (core_voice_trigged(voice)) {
    mi.stale[t] = 0;
    mi.trigd[t] = MI_QUIET;
    mi.v[voice].trig = 1;
    mi.v[voice].rel = 0;
    mi.v[voice].note = (uint8_t)(pitch >> 16 & 0x7f);
    mi.v[voice].vel = (uint8_t)(core_voice_velocity(voice) >> 8 & 0x7f);   /* the track's word is velocity << 8 */
    if (!mi.v[voice].vel) mi.v[voice].vel = 1;
    mi.v[voice].seq = (uint8_t)(core_trig_step(t, &step) && step.known);
  } else if (core_voice_released(voice)) mi.v[voice].rel = 1;
  if (mi.v[voice].hold) mi.v[voice].hold--;
  if (!hot.on || !(mi.on >> t & 1)) { mi.v[voice].trig = mi.v[voice].rel = 0; return; }
  change = mi.due[t] || mi.v[voice].track != t + 1;
  for (k = 0; k < MI_P; k++) {
    p[k] = (uint16_t)(blk[mi_word(k)] >> 1 & 0x3fff);
    change |= p[k] != mi.v[voice].sent[k];
    same &= p[k] == mi.set[t].p[k];
  }
  /* the words are the new kit's from the track's first trig there, or once they are what was set. xr_old_kit alone can end
     before */
  if (same && mi.set[t].ok && !pl.from && !xr_old_kit(t)) mi.stale[t] = 0;
  if (mi.stale[t] && !mi.v[voice].trig && (mi_plays(t) || mi.gave[t].ok)) change = 0;                     /* mi_give's */
  g.note = mi.v[voice].note; g.seq = mi.v[voice].seq; g.velocity = mi.v[voice].vel;
  if (change && (mi.v[voice].trig || !mi.v[voice].hold)) {
    if (!mi_send(p, t, 0, 0)) return;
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
static int mi_any(void) { return mi.is != 0; }
static void mi_told(int again) {        /* Play has the 33 */
  unsigned on = mi.is, fresh;
  int t, k, w = 0, was, differs;
  for (t = 0; t < 12; t++) if (mi.settle[t]) { mi.settle[t]--; on &= ~(1u << t); }
  fresh = again ? on : on & ~(unsigned)mi.on;
  for (t = 0; t < 12; t++) {
    if (fresh >> t & 1) { mi.due[t] = 1; mi.gave[t].ok = 0; }
    was = mi.set[t].ok;
    differs = 0;
    mi.set[t].ok = 0;                   /* the audio interrupt reads none half written */
    if (!pl.from) mi.moved[t] = 0;
    if (!(on >> t & 1) || !mi_plays(t)) continue;
    for (k = 0; k < MI_P && (w = core_param_word(t, 9 + mi_word(k))) >= 0; k++) {
      differs |= mi.set[t].p[k] != (w >> 1 & 0x3fff);
      mi.set[t].p[k] = (uint16_t)(w >> 1 & 0x3fff);
    }
    if (was && differs && pl.from) mi.moved[t] = 1;
    mi.set[t].ok = k == MI_P;
  }
  mi.on = (uint16_t)on;
}
/* A track's eight sample words change hands with the machine: they are a sample's, this machine's VAL1..SEL4, or DSP SAMPLE's
   and SAMPLER's P9..P16 (samples.c; one kind, so their sample stays from one to the other, as in 0.5.3), or those of one of
   samples.c's others, a kind each. What a side had
   is kept as the track leaves it and given back as it returns. Kept with the sound's address and name, and dropped as its kit
   is loaded again, so that another sound's are never given. With nothing kept the sample gets stock's defaults (8.8),
   VAL1..SEL4 0, and P9..P16 0.5.3's, with SMP OFF. RAM only */
#define MI_NAME 4                       /* a live sound's name, 16 bytes */
enum { MI_SAMPLE, MI_VALS, MI_ROWS, MI_GRANULAR, MI_LIVEIN, MI_CHOP, MI_MSAMP, MI_FM, MI_PLAITS, MI_WAVETABLE,
       MI_MD, MI_U1, MI_KINDS = MI_U1 + USR_MACHINES };      /* U1..U5's plugins, a kind a slot */
static struct { const uint8_t *snd; uint8_t name[16]; uint16_t has, v[MI_KINDS][8]; } mi_old[12];      /* has: a bit a kind */
_Static_assert(MI_KINDS <= 16, "mi_old's has");
static const uint16_t mi_new[MI_ROWS + 1][8] = { { 64 << 8, 64 << 8, 0, 0, 0, 120 << 8, 0, 100 << 8 },   /* TUN FIN SMP BR STA END LOP LEV */
                                              { 0 }, { 64 << 8, 64 << 8, 0, 0, 0, 120 << 8, 0, 100 << 8 } };   /* TUN FIN SMP MOD STA END LOP LEV; the others' are in samples.c's tables */
static int pk_fresh(uint8_t *snd, int machine);          /* knobs.c */
static int mi_kind(int machine) {
  switch (machine) {
  case MI_SLOT: return MI_VALS;
  case SM_DSPS: case SM_SAMPLER: return MI_ROWS;
  case SM_GRANULAR: return MI_GRANULAR;
  case SM_LIVEIN: return MI_LIVEIN;
  case SM_CHOP: return MI_CHOP;
  case SM_MSAMP: return MI_MSAMP;
  case SM_FM: return MI_FM;
  case SM_PLAITS: return MI_PLAITS;
  case SM_WAVETABLE: return MI_WAVETABLE;
  case SM_MD: return MI_MD;
  }
  return MI_SAMPLE;
}
static int mi_kind_of(const uint8_t *snd) {
  int k = usr_machine_of(snd);
  return k < 0 ? mi_kind(sm_machine(snd)) : USR_PAGE2(snd) ? MI_U1 + k : MI_SAMPLE;
}
static int mi_kind_on(int t) { return mi_kind_of(sm_sound(t)); }
static void mi_swap(int t, int keep, int give) {
  void *pat = core_current_pattern_item();
  const uint8_t *snd = pat ? core_pattern_sound(pat, t) : 0;
  uint16_t w[8];
  int k, same = mi_old[t].snd == snd;
  const struct sm_knob *second;
  if (!snd) return;
  for (k = 0; k < 16; k++) {
    same &= mi_old[t].name[k] == snd[MI_NAME + k];
    mi_old[t].name[k] = snd[MI_NAME + k];
  }
  if (!same) mi_old[t].has = 0;
  mi_old[t].snd = snd;
  /* what was set last: the sound's own words follow up to a second later, and the machine list is faster */
  for (k = 0; k < 8; k++) mi_old[t].v[keep][k] = (uint16_t)core_param_word(t, 17 + k);
  second = give == mi_kind_of(snd) ? sm_second(snd[SC_LIVE_MACHINE]) : 0;
  for (k = 0; k < 8; k++)
    w[k] = mi_old[t].has >> give & 1 ? mi_old[t].v[give][k] : second ? (uint16_t)(second[k].def << 8) : mi_new[give <= MI_ROWS ? give : MI_SAMPLE][k];
  mi_old[t].has |= (uint16_t)(1u << keep);
  for (k = 0; k < 8; k++) core_param_set(t, 17 + k, w[k], 0);
}
static void pk_loaded(void);
static void jn_drop(void);              /* juno.c */
static void mi_drop(int32_t kit) {      /* -1: every kit */
  const uint8_t *item = kit < 0 ? 0 : core_kit_item(kit);
  int t;
  for (t = 0; t < 12; t++)
    if (kit < 0 || mi_old[t].snd == item + 42 + 152 * t) mi_old[t].has = 0;
  pk_loaded();
  jn_drop();
}
void mi_project(int32_t how);
void mi_project(int32_t how) { (void)how; mi_drop(-1); }                       /* ev_project */
/* ev_kit: a select of the kit that was selected already is a load over it; one of another is a pattern change too, and the
   kit left keeps its sounds */
void mi_kit(int32_t kit, int32_t how);
void mi_kit(int32_t kit, int32_t how) {
  static int32_t last = -1;
  if (how == CORE_KIT_RELOADED || how == CORE_KIT_PUSHED || (how == CORE_KIT_SELECTED && kit == last)) mi_drop(kit);
  if (how == CORE_KIT_SELECTED) last = kit;
}
/* ev_machine_set: a track newly on the machine starts with VAL1..SEL4 at 0, or as they were. Stock gives the SRC
   knobs their defaults, but the sample words would keep the sample's: LEV 100 would send CC 99. The machine list sets every
   machine its cursor passes and the first one again on NO: neither may cost a track its words. sound is stock's object, not
   the live item, so the machine is read from the track's */
void mi_machine(uint32_t pre, void *sound, int32_t machine, int32_t track);
void mi_machine(uint32_t pre, void *sound, int32_t machine, int32_t track) {
  int was, is;
  (void)sound;
  if (track < 0 || track > 11) return;
  if (!pre && usr_sound(track)) usr_mark(usr_sound(track), machine);
  is = mi_kind_on(track);               /* stock can return without writing */
  if (pre) {
    /* the sample list, left open, would write its slot into word 19: NO first, so that the sample's slot is what is kept */
    if (is == MI_SAMPLE && (mi_kind(machine) != MI_SAMPLE || (machine >= USR_SLOT0 && machine < USR_SLOT0 + USR_MACHINES && pk_params(machine - USR_SLOT0))))
      core_sample_list_close(track, 1);
    mi.was[track] = (uint8_t)is;
    return;
  }
  was = mi.was[track];
  if (is == was) return;
  if (is == MI_VALS) {
    mi.settle[track] = MI_SETTLE;
    mi.on &= (uint16_t)~(1u << track);
  }
  mi_swap(track, was, is);
}

/* ev_sound_init (core-ar2 0.38): stock gave a sound its defaults for a machine it keeps (CLEAR TRACK SOUND), the sample words
   the sample's. Those of a machine with words of its own there are its own again; DSP SAMPLE's and SAMPLER's are the sample's */
void mi_fresh(void *sound, int32_t machine);
void mi_fresh(void *sound, int32_t machine) {
  const struct sm_knob *second = sm_second(machine);
  int k;
  if (sound && pk_fresh(sound, machine)) return;
  if (!sound || (!second && machine != MI_SLOT)) return;
  for (k = 0; k < 8; k++) *(uint16_t *)((uint8_t *)sound + SC_LIVE_WORD(17 + k)) = second ? (uint16_t)(second[k].def << 8) : 0;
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
/* VAL3's record is SMP's, whose knob opens the project's sample list: here it is a value, and on samples.c's machines a row */
int mi_no_list(int32_t id) { return id == MI_REC + 2 && (mi_here() || sm_here()); }
/* ev_tick: a sample list still open over a sound of these machines that came with a kit or a pattern goes, and writes nothing */
void mi_tick(void *ctrl);
void mi_tick(void *ctrl) { (void)ctrl; sm_pages(); sm_fine(); sm_md_row(); if (mi_here() || sm_here()) core_sample_list_close(core_current_track(), 0); }
/* The word is not a sample slot's here, and stock would move it with the sample as the sound is loaded */
int mi_no_sample(const void *snd) { int m = sm_machine(snd); return mi_is(snd) || sm_slot(m) || sm_own(snd, m); }
static int mi_text(struct core_text *c) {
  int v = c->value >> 8;
  if (!mi_here()) return CORE_TEXT_PASS;
  if (v < 0) v = 0;
  if (c->id < MI_REC + 4) return sc_num(c->buf, 0, v, 1);
  return v ? sc_num(c->buf, 0, v - 1, 1) : sc_put(c->buf, "OFF");      /* the CC's number */
}
const struct core_param mi_params = { MI_REC, MI_REC + 7, 0, 0, mi_text };

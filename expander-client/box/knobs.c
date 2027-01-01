/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/knobs.c - the knobs of the plugins in the user slots, included by sidecar.c after midi.c.
 *
 * Upstream 0.5.3's sidecar-mods a24720d mods/0021-ext, "us": its Pi sent each slot's manifest to the Rytm, message 1A. Here a plugin's
 * service has its manifest in itself (plugins/README.md, "The page"), and Library reads it from an instance that runs:
 *
 *   'U' 'D' slot, u14 instance       what are its knobs -> 'U' 'K', a head and four pieces; an effect's: 'U' 'Z' (sendfx.c's sfx_told)
 *   'U' 'N' slot, u14 instance       the names its lists have -> 'U' 'N', and one with knob 255 after the last
 *   'U' 'L' slot, u14 instance, t, d the labels that follow a TYPE knob at value t, in the list that the knob it depends on picks at
 *                                    d -> 'U' 'L' with the values for which they hold, and 'U' 'N' with that list
 *   'U' 'Q' slot, from               the names of its presets -> 'U' 'F' slot, list, all, from, n, the names (services/library/user_presets.h)
 *
 * (the answers' bytes: services/library/user_knobs.cpp). What a slot's knobs are stays here for all nine; the names and the labels that follow,
 * which are long, for one slot at a time, the selected track's.
 *
 *   - SRC, A..H: P1..P8 with the plugin's names, looks, ranges and value texts. A P it has no knob for is an empty place.
 *   - SMPL: P9..P16 where its manifest says "page2": "params", in the sound's sample words as the sample machines have them
 *     (samples.c, midi.c). Any other plugin has the voice's sample there, which plays along. Whose the words are is kept in the
 *     sound (sc_page2), since a project loads before the Pi can say.
 *   - Presets: the preset knob reads as the preset's name. The mod says to a track's instances what the sound's own knob is, 'R' 'H',
 *     since what a voice gets may be a step's lock. The plugin's service loads what it picks and says what the other knobs are then,
 *     'U' 'W' track, slot, entry, all, n, n times knob and value: they are set, if the track is still on that preset.
 *   - A track put on a slot gets the plugin's defaults, at once or when they are known: at most a minute later, and not once a kit or a
 *     project was loaded. Never as a plugin is installed or put in a slot, nor as a sound is loaded.
 *
 * All of it is UI task work: in ev_tick nothing but comparisons once all is known. In the audio interrupt a plugin with a second page
 * costs what PLAITS does, its sixteen words compared in place of eight (xr.c).
 */
#define PK_P 16
#define PK_NAMES 128                    /* the names of a slot's lists, in all */
#define PK_NAME 8
#define PK_PRESETS 127
#define PK_PRESET_NAME 12               /* as much as a knob's text has room for; 0.5.3's are 13 long */
#define PK_ALL 31                       /* pk[].got: the head and the four pieces */
#define PK_AGAIN 40                     /* ticks until an unanswered question is asked again */
#define PK_WAIT 1200                    /* ticks a track waits for its defaults: a minute */
#define PK_WORD(p) ((p) < 7 ? 10 + (p) : (p) == 7 ? 9 : 9 + (p))      /* P(p + 1)'s sound index */
enum { PK_NUMBER, PK_BIPOLAR, PK_ENUM, PK_LIST, PK_NOTE, PK_TIME, PK_PRESET, PK_POOL };     /* plugins/describe.py's TEXTS */

static struct {
  uint8_t got, wait;
  uint8_t page2;                        /* P9..P16 are knobs of its own */
  uint8_t type, dep;                    /* the knob whose value renames others, and the one that picks its list: 1..16, 0 none */
  char title[13];
  uint8_t min[PK_P], names[PK_P];       /* a knob's lowest value, and how many names it has */
  struct sm_knob k[PK_P];               /* .text: PK_NUMBER .. */
} pk[USR_SLOTS];
static struct {                         /* the lists' names of one slot */
  uint8_t slot, done, wait;             /* slot: k + 1, 0 none */
  uint8_t at[PK_P], n[PK_P];
  char s[PK_NAMES][PK_NAME];
} pkn;
static struct {                         /* the labels that follow its TYPE */
  uint8_t slot, wait, n;
  uint8_t lo[2], hi[2];                 /* for TYPE, and for the knob that picks its list */
  struct { uint8_t p; char label[5], name[13]; } l[8];
} pkl;
static struct {                         /* the presets' names, of one slot */
  uint8_t slot, list, known, wait;      /* list: which one of the folder's, 0 none yet; known: that many names of `all` */
  uint8_t all;
  char s[PK_PRESETS][PK_PRESET_NAME];
} pkf;
static struct { uint8_t slot, entry, all, n, kv[2 * PK_P]; } pkw[XR_TRACKS];   /* a loaded preset's values for a track; slot: k + 1, 0 none */
static struct { uint16_t inst; uint8_t pre; } pkh[XR_TRACKS];      /* what the track's instances were told; inst: the first + 1, 0 none */
static struct { uint8_t *snd; uint32_t project; uint16_t left; uint8_t slot, other; } pkd[XR_TRACKS];    /* defaults a track waits for */

static int pk_value(const uint8_t *snd, int p) { return p ? sm_word(snd, PK_WORD(p - 1)) >> 8 & 127 : 0; }   /* p: 1..16, 0 none */
static int pk_known(int k) { return pk[k].got == PK_ALL; }
static int pk_params(int k) { return pk_known(k) && pk[k].page2; }
static void pk_drop(int k) {
  int t;
  pk[k].got = pk[k].wait = 0;
  if (k >= USR_MACHINES) sfx_plug_on &= (uint8_t)~(1u << (k - USR_MACHINES));
  if (pkn.slot == k + 1) pkn.slot = 0;
  if (pkl.slot == k + 1) pkl.slot = 0;
  if (pkf.slot == k + 1) pkf.slot = 0;
  for (t = 0; k < USR_MACHINES && t < XR_TRACKS; t++) mi_old[t].has &= (uint16_t)~(1u << (MI_U1 + k));
}

/* --- what Library says ---------------------------------------------------------------------------------------------------- */

static int pk_str(const uint8_t *b, int n, int *at, char *to, int cap) {      /* a length and its bytes; 0: not right */
  int i, len = *at < n ? b[*at] : 255;
  if (len >= cap || *at + 1 + len > n) return 0;
  for (i = 0; i < len; i++) to[i] = (char)b[*at + 1 + i];
  to[len] = 0;
  *at += 1 + len;
  return 1;
}
static void pk_say_knobs(int k, const uint8_t *b, int n) {
  static const uint16_t look[4] = { LOOK_DIAL, SM_LOOK_BI, SM_LOOK_LEVEL, SM_LOOK_NAME };
  int i, at = 6, first = b[4], num = b[5];
  if (first > PK_P - 4 || first & 3 || num != 4) return;
  for (i = first; i < first + 4; i++) {
    struct sm_knob *q = &pk[k].k[i];
    const uint8_t *d = b + at;
    at += 6;
    if (at > n || d[0] > 3 || d[1] > PK_POOL || d[3] > 127 || d[4] > 127 || d[3] >= d[4] || !pk_str(b, n, &at, q->label, sizeof q->label) ||
        !pk_str(b, n, &at, q->name, sizeof q->name)) return;
    q->look = look[d[0]]; q->text = d[1]; pk[k].names[i] = d[2];
    pk[k].min[i] = d[3]; q->max = d[4];
    q->def = d[5] < d[3] ? d[3] : d[5] > d[4] ? d[4] : d[5];
  }
  pk[k].got |= (uint8_t)(2u << (first >> 2));
}
static void pk_say_names(int k, const uint8_t *b, int n) {     /* slot, knob, all, place, from, these, the names */
  int i, p = b[3], at = 8;
  if (pkn.slot != k + 1) return;
  if (p == 255) { pkn.done = 1; return; }
  if (n < 8 || p >= PK_P || b[5] + b[4] > PK_NAMES || b[6] + b[7] > b[4]) return;
  for (i = 0; i < b[7]; i++) if (!pk_str(b, n, &at, pkn.s[b[5] + b[6] + i], PK_NAME)) return;
  pkn.at[p] = b[5];
  if (b[6] + b[7] == b[4]) pkn.n[p] = b[4];
}
static void pk_say_labels(int k, const uint8_t *b, int n) {    /* slot, TYPE's first and last value, the other's, how many, each */
  int i, at = 8;
  if (n < 8 || b[7] > 8 || pkn.slot != k + 1) return;
  pkl.slot = 0;
  for (i = 0; i < b[7]; i++) {
    if (at >= n) return;
    pkl.l[i].p = b[at++];
    if (!pk_str(b, n, &at, pkl.l[i].label, sizeof pkl.l[i].label) || !pk_str(b, n, &at, pkl.l[i].name, sizeof pkl.l[i].name)) return;
  }
  for (i = 0; i < 2; i++) { pkl.lo[i] = b[3 + 2 * i]; pkl.hi[i] = b[4 + 2 * i]; }
  pkl.n = b[7];
  pkl.wait = 0;
  pkl.slot = (uint8_t)(k + 1);
}
static void pk_set(int t, int p, int v) {
  if (core_param_word(t, PK_WORD(p)) != v << 8) core_param_set(t, PK_WORD(p), v << 8, 0);
}
static int pk_preset(int k) {                           /* the knob that picks one, 0..15, -1 none */
  int p;
  for (p = 0; p < PK_P; p++) if (pk[k].k[p].text == PK_PRESET) return p;
  return -1;
}
static void pk_told_preset(const uint8_t *b, int n) {   /* track, slot, entry, all, n, the knobs and their values */
  int t = n < 7 ? XR_TRACKS : b[2], i;
  if (t >= XR_TRACKS || b[3] >= USR_MACHINES || !b[5] || b[6] > PK_P || n < 7 + 2 * b[6]) return;
  pkw[t].slot = (uint8_t)(b[3] + 1); pkw[t].entry = b[4]; pkw[t].all = b[5]; pkw[t].n = b[6];
  for (i = 0; i < 2 * b[6]; i++) pkw[t].kv[i] = b[7 + i] & 127;
}
static void pk_write_back(int t) {                      /* once the plugin is known and the track has its defaults */
  int k = pkw[t].slot - 1, i, p, v;
  if (k < 0) return;
  if (usr_machine_of(usr_sound(t)) != k) { pkw[t].slot = 0; return; }
  if (!pk_known(k) || pkd[t].snd) return;
  pkw[t].slot = 0;
  if ((p = pk_preset(k)) < 0) return;
  v = pk_value(usr_sound(t), p + 1);
  if ((v < pkw[t].all ? v : pkw[t].all - 1) != pkw[t].entry) return;      /* turned since: that one's are to come */
  for (i = 0; i < pkw[t].n; i++) if ((p = pkw[t].kv[2 * i]) < (pk[k].page2 ? PK_P : 8)) pk_set(t, p, pkw[t].kv[2 * i + 1]);
}
static void pk_say_pre(int t, int k, const uint8_t *snd) {
  const struct xl_req *r = &sc_reqs[t];
  int p = pk_known(k) ? pk_preset(k) : -1, j, i;
  uint16_t first = p < 0 ? XW_NONE14 : smp_inst(t, SC_USER1 + k);
  uint8_t d[3] = { 'R', 'H', 0 };
  if (first == XW_NONE14) { pkh[t].inst = 0; return; }
  d[2] = (uint8_t)pk_value(snd, p + 1);
  if (pkh[t].inst == first + 1 && pkh[t].pre == d[2]) return;
  for (j = 0; j < r->nparts && !(r->parts[j].item == sc_machines[SC_USER1 + k].item && r->g_count[j]); j++) {}
  for (i = 0; j < r->nparts && i < r->g_count[j]; i++) {
    uint8_t out[16];
    struct xw_box_msg m = { (uint16_t)(first + i), XW_NONE14, d, 3 };
    if (!xl_send(&xb_link, out, xw_enc_box_msg(out, sizeof out, &m))) return;      /* all of them again, the next tick */
  }
  pkh[t].inst = (uint16_t)(first + 1); pkh[t].pre = d[2];
}
static void pk_say_presets(int k, const uint8_t *b, int n) {  /* slot, list, all, from, these, the names */
  int i, j, at = 7;
  if (n < 7 || pkf.slot != k + 1 || !b[3] || b[4] > PK_PRESETS) return;
  if (pkf.list != b[3]) { pkf.list = b[3]; pkf.known = pkf.wait = 0; }
  pkf.all = b[4];
  if (b[5] != pkf.known || b[5] + b[6] > b[4]) return;
  for (i = 0; i < b[6]; i++) {
    int len = at < n ? b[at++] : 255;
    if (at + len > n) return;
    for (j = 0; j < len && j < PK_PRESET_NAME - 1; j++) pkf.s[pkf.known][j] = (char)b[at + j];
    pkf.s[pkf.known++][j] = 0;
    at += len;
  }
  pkf.wait = 0;
}
static int pk_msg(const uint8_t *b, int n) {
  int k, at = 7;
  if (n >= 2 && b[0] == 'U' && b[1] == 'F') { if (n > 2 && b[2] < USR_MACHINES) pk_say_presets(b[2], b, n); return 1; }
  if (n >= 2 && b[0] == 'U' && b[1] == 'W') { pk_told_preset(b, n); return 1; }
  if (n < 4 || b[0] != 'U' || (b[1] != 'K' && b[1] != 'N' && b[1] != 'L' && b[1] != 'Z')) return 0;
  if ((k = b[2]) >= USR_SLOTS) return 1;
  if (b[1] == 'Z') { if (k >= USR_MACHINES) pk[k].got = sfx_told(k - USR_MACHINES, b, n) ? PK_ALL : 0; }
  else if (k >= USR_MACHINES) {}
  else if (b[1] == 'N') pk_say_names(k, b, n);
  else if (b[1] == 'L') pk_say_labels(k, b, n);
  else if (b[3] == 1 && n >= 7 && b[5] <= PK_P && b[6] <= PK_P && pk_str(b, n, &at, pk[k].title, sizeof pk[k].title)) {
    pk[k].page2 = b[4] & 1; pk[k].type = b[5]; pk[k].dep = b[6];
    pk[k].got = 1;
  } else if (b[3] == 2 && n >= 6 && pk[k].got) pk_say_knobs(k, b, n);
  return 1;
}

/* --- a knob ----------------------------------------------------------------------------------------------------------------- */

static void pk_label(int k, int p, const char **label, const char **name) {   /* both empty: the plugin has no such knob */
  int i;
  *label = pk[k].k[p].label; *name = pk[k].k[p].name;
  if (pkl.slot != k + 1) return;
  for (i = 0; i < pkl.n; i++) if (pkl.l[i].p == p + 1) { *label = pkl.l[i].label; *name = pkl.l[i].name; }
}
static int pk_used(int k, int p) {
  const char *label, *name;
  if (!pk_known(k)) return 1;
  pk_label(k, p, &label, &name);
  return label[0] || name[0];
}
static const struct core_knob_face *pk_face(int k, int p) {
  static struct core_knob_face f[PK_P];
  static const char *const plain[8] = { "P9", "P10", "P11", "P12", "P13", "P14", "P15", "P16" };
  struct core_knob_face *o = &f[p];
  if (!pk_known(k)) {                                   /* the entry's P1..P8; the sample words of a sound made with a plugin */
    if (p < 8) return 0;
    o->label = o->name = plain[p - 8];
    o->look = LOOK_DIAL; o->min = 0; o->max = 127 << 8; o->def = 64 << 8;
    return o;
  }
  pk_label(k, p, &o->label, &o->name);
  if (!o->label[0]) o->label = o->name[0] ? o->name : "-";
  if (!o->name[0]) o->name = o->label;
  o->look = pk[k].k[p].look;
  o->min = pk[k].min[p] << 8; o->max = pk[k].k[p].max << 8; o->def = pk[k].k[p].def << 8;
  return o;
}
/* as 0.5.3's us_text. 0: the look's own, a number */
static int pk_text(int k, int p, int32_t v, char *buf) {
  static const char notes[12][3] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
  int n, i;
  if (!pk_known(k)) return sm_value(V_NUM, v, buf);
  v = v < 0 ? 0 : v >> 8 > 127 ? 127 : v >> 8;
  switch (pk[k].k[p].text) {
  case PK_BIPOLAR: return sm_value(V_BI, v << 8, buf);
  case PK_ENUM:                                         /* equal zones over 0..127 */
    n = pk[k].names[p];
    if (pkn.slot == k + 1 && pkn.n[p]) n = pkn.n[p];    /* TYPE's, in the list it has now */
    if (!n) break;
    if (pkn.slot != k + 1 || !pkn.n[p] || !pkn.s[pkn.at[p] + (v * n >> 7)][0]) return sc_put(buf, "---");
    return sc_put(buf, pkn.s[pkn.at[p] + (v * n >> 7)]);
  case PK_PRESET:                                       /* past the last one it is the last */
    if (pkf.slot != k + 1 || !pkf.list) break;
    if (!pkf.all) return sc_put(buf, "---");
    n = v < pkf.all ? v : pkf.all - 1;
    if (n < pkf.known) return sc_put(buf, pkf.s[n]);
    break;
  case PK_NOTE:                                         /* C-1 to G9 */
    sc_put(buf, notes[v % 12]);
    for (i = 0; buf[i]; i++) {}
    return v < 12 ? sc_put(buf + i, "-1") : sc_num(buf, i, v / 12 - 1, 1);
  case PK_POOL: return sm_value(V_ROW, v << 8, buf);    /* a row of SAMPLES' bank A, as SMP reads */
  }
  return sc_num(buf, 0, v, 1);
}
static const struct sm_knob *pk_second(int k) { return &pk[k].k[8]; }
static const struct core_page *pk_page(int k) {
  static struct core_page p = { .page = 4 };
  int i;
  p.name = pk_known(k) && pk[k].title[0] ? pk[k].title : usr[k].name[0] ? usr[k].name : usr_base[k];
  for (i = 0; i < 8; i++) p.ids[i] = pk_used(k, 8 + i) ? SM_REC + i : 0;
  return &p;
}

/* --- defaults --------------------------------------------------------------------------------------------------------------- */

static void pk_loaded(void) {                           /* a kit or a project: its values stay */
  int t;
  for (t = 0; t < XR_TRACKS; t++) { pkd[t].snd = 0; pkw[t].slot = 0; }
}
static void pk_chosen(int t, uint8_t *snd, int other) { /* other: the sound was another plugin's, on the same slot */
  int k = usr_machine_of(snd);
  if (t < 0 || t >= XR_TRACKS) return;
  pkd[t].snd = k < 0 ? 0 : snd;
  pkd[t].project = xb_link.project;
  pkd[t].left = PK_WAIT;
  pkd[t].slot = (uint8_t)k;
  pkd[t].other = (uint8_t)other;
}
static void pk_defaults(int t) {
  uint8_t *snd = pkd[t].snd;
  int k = pkd[t].slot, p;
  if (!snd) return;
  if (pkd[t].project != xb_link.project || usr_sound(t) != snd || usr_machine_of(snd) != k || !pkd[t].left--) { pkd[t].snd = 0; return; }
  if (!pk_known(k)) return;
  pkd[t].snd = 0;
  if (USR_TAG(snd) == 0 || usr_other(k, snd)) USR_TAG_SET(snd, usr[k].tag);    /* the plugin came after the choice */
  for (p = 0; p < 8; p++) pk_set(t, p, pk[k].k[p].def);
  if (pk[k].page2 && !USR_PAGE2(snd)) {
    USR_PAGE2_SET(snd, 1);
    mi_swap(t, MI_SAMPLE, MI_U1 + k);
  } else if (pk[k].page2 && pkd[t].other) {
    for (p = 8; p < PK_P; p++) pk_set(t, p, pk[k].k[p].def);
  } else if (!pk[k].page2 && USR_PAGE2(snd)) {          /* the plugin before had words there */
    USR_PAGE2_SET(snd, 0);
    mi_swap(t, MI_U1 + k, MI_SAMPLE);
    mi_old[t].has &= (uint16_t)~(1u << (MI_U1 + k));
  }
}
/* stock gave a sound a machine's defaults, the records' own: 1 when it is a slot's, whose plugin has others */
static int pk_fresh(uint8_t *snd, int machine) {
  int k = machine - USR_SLOT0, p;
  if (k < 0 || k >= USR_MACHINES) return 0;
  for (p = 0; pk_known(k) && p < (pk[k].page2 ? PK_P : 8); p++) *(uint16_t *)(snd + SC_LIVE_WORD(PK_WORD(p))) = (uint16_t)(pk[k].k[p].def << 8);
  return 1;
}

/* --- a tick ------------------------------------------------------------------------------------------------------------------- */

static uint16_t pk_inst(int k) {                        /* an instance of slot k's plugin, as it is now */
  uint16_t inst = XW_NONE14;
  int t;
  if (usr[k].state != USR_PLAYS || usr[k].due || usr[k].ask || usr_item(k)->state != XL_IT_HAVE) return inst;
  for (t = 0; k >= USR_MACHINES && t < SFX_SLOTS; t++)
    if (sfx[t].user != XW_NONE14 && sfx_user_part[t].item == sc_decl.first + SC_ITEMS_U1 + k) return sfx[t].user;
  if (k >= USR_MACHINES) return inst;
  for (t = 0; t < XR_TRACKS && inst == XW_NONE14; t++) inst = smp_inst(t, SC_USER1 + k);
  return inst;
}
static int pk_ask(int what, int k, uint16_t inst, int a, int b) {
  uint8_t m[7] = { 'U', (uint8_t)what, (uint8_t)k, (uint8_t)(inst & 0x7f), (uint8_t)(inst >> 7), (uint8_t)a, (uint8_t)b };
  return inst != XW_NONE14 && usr_send(m, what == 'L' ? 7 : 5);
}
static void pk_names(int k) {                           /* its presets' names: asked for until all are here */
  uint8_t m[4] = { 'U', 'Q', (uint8_t)k, 0 };
  if (pk_preset(k) < 0) return;
  if (pkf.slot != k + 1) { pkf.slot = (uint8_t)(k + 1); pkf.list = pkf.known = pkf.all = pkf.wait = 0; }
  if (pkf.wait) pkf.wait--;
  else if (!pkf.list || pkf.known < pkf.all) {
    m[3] = pkf.known;
    if (usr_send(m, 4)) pkf.wait = PK_AGAIN;
  }
}
static void pk_shown(int k, const uint8_t *snd) {       /* the selected track is on slot k: its names and labels */
  int p, lists = pk[k].type != 0, t, d;
  pk_names(k);
  if (pkn.slot != k + 1) {
    for (p = 0; p < PK_P; p++) { lists |= pk[k].names[p]; pkn.n[p] = 0; }
    pkl.slot = 0;
    pkn.slot = (uint8_t)(k + 1);
    pkn.done = !lists;
    pkn.wait = pkl.wait = 0;
  }
  if (!pkn.done) {
    if (pkn.wait) pkn.wait--;
    else if (pk_ask('N', k, pk_inst(k), 0, 0)) pkn.wait = PK_AGAIN;
    return;
  }
  if (!pk[k].type) return;
  t = pk_value(snd, pk[k].type); d = pk_value(snd, pk[k].dep);
  if (pkl.slot == k + 1 && t >= pkl.lo[0] && t <= pkl.hi[0] && d >= pkl.lo[1] && d <= pkl.hi[1]) return;
  if (pkl.wait) pkl.wait--;
  else if (pk_ask('L', k, pk_inst(k), t, d)) pkl.wait = 3;      /* the ones before stay until then */
}
static void pk_rows(int k) {                            /* A..H of its SRC page: an empty place where it has no knob */
  static int32_t ids[USR_MACHINES][8];
  static uint8_t have;
  int32_t *on = SM_SRC_IDS(USR_SLOT0 + k);
  int p;
  if (!(have >> k & 1)) { for (p = 0; p < 8; p++) ids[k][p] = on[p]; have |= (uint8_t)(1u << k); }
  for (p = 0; p < 8; p++) {
    int32_t id = pk_used(k, p) ? ids[k][p] : 0;
    if (on[p] != id) on[p] = id;
  }
}
static void pk_tick(void) {
  const uint8_t *here = sm_sound(core_current_track());
  unsigned words = 0;                                   /* the slots a sound of this kit has P9..P16 for */
  int k, t;
  for (k = 0; k < USR_SLOTS; k++) {
    if (pk_known(k) || usr[k].state != USR_PLAYS) continue;
    if (pk[k].wait) pk[k].wait--;
    else if (pk_ask('D', k, pk_inst(k), 0, 0)) pk[k].wait = PK_AGAIN;
  }
  for (t = 0; t < XR_TRACKS; t++) {
    uint8_t *snd = usr_sound(t);
    pk_defaults(t);
    pk_write_back(t);
    if ((k = usr_machine_of(snd)) < 0) { pkh[t].inst = 0; continue; }
    if (!pkd[t].snd) pk_say_pre(t, k, snd);
    /* a sound of 0.5.3's, or one made before its plugin had a second page, or still had one: the words are as they were */
    if (pk_known(k) && !pkd[t].snd && !usr_other(k, snd) && (int)USR_PAGE2(snd) != pk[k].page2) USR_PAGE2_SET(snd, pk[k].page2);
    words |= (unsigned)USR_PAGE2(snd) << k;
  }
  for (k = 0; k < USR_MACHINES; k++) {                  /* until the plugin is known its words are no sample's either */
    uint8_t np = (pk_known(k) ? pk[k].page2 : words >> k & 1) ? 16 : 8;
    if (sc_machines[SC_USER1 + k].nparam != np) sc_machines[SC_USER1 + k].nparam = np;
  }
  if ((k = usr_machine_of(here)) < 0) return;
  if (pk_known(k)) pk_shown(k, here);
  pk_rows(k);
}

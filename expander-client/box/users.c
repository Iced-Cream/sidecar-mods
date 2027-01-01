/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/users.c - the user slots on the Rytm, U1..U5 and UFX1..UFX4 (port plan D7), included by sidecar.c before sendfx.c.
 *
 * Replaces, for the expander, the Rytm's half of upstream 0.5.3's user slots: sidecar-mods a24720d mods/0021-ext's machines
 * 35..39 with their names, sound tags and SLOT PRINTS, and 0029's user TYPEs (the effects themselves: sendfx.c). Upstream's
 * Pi loaded the plugins. Here each is a render service in the card's library, and this mod offers it by its hash alone:
 *
 *   - Library (services/library, the control service of request 14) says what each slot plays, 'U' 'S'. The mod puts that
 *     hash into the slot's item and offers it; what came of the offer goes back, 'U' 'R', for the page;
 *   - U1..U5 are machines at 0.5.3's numbers, UFX1..UFX4 are TYPEs 64..67 of the send FX;
 *   - a sound keeps the fingerprint of the plugin it was made with. In a project whose slot holds another plugin the sound
 *     is silent, never the wrong instrument;
 *   - a plugin's knobs, their names, looks, ranges and defaults: knobs.c;
 *   - which fingerprints the project's sounds have goes to Library, 'U' 'P': it finds the plugins of a project that comes
 *     without a map by them.
 *
 * The messages are listed at the head of services/library/library_svc.cpp. All of this runs in the UI task.
 */
#include <analog-rytm-mk2/fx.h>
#include <analog-rytm-mk2/keys.h>
#include <analog-rytm-mk2/moments.h>
#include <analog-rytm-mk2/screen.h>
#include <analog-rytm-mk2/ui.h>
#include <analog-rytm-mk2/voice.h>                      /* the sample skip */
#include <std1.h>

#define USR_MACHINES 5
#define USR_FX 4
#define USR_SLOTS (USR_MACHINES + USR_FX)
#define USR_SLOT0 35                                    /* U1's machine number */
#define PK_MSG 200                                      /* Library's longest message here, unpacked */

#ifndef SC_HOST
STORE_FIELD(sc_tag);                                    /* 14 bits, 0: untagged, which plays on any plugin */
STORE_FIELD(sc_page2);                                  /* its sample words are the plugin's P9..P16 (knobs.c) */
#define USR_TAG(snd) core_store_get(STORE(sc_tag), (snd), 0)
#define USR_TAG_SET(snd, v) core_store_set(STORE(sc_tag), (snd), 0, (v))
#define USR_PAGE2(snd) core_store_get(STORE(sc_page2), (void *)(snd), 0)
#define USR_PAGE2_SET(snd, v) core_store_set(STORE(sc_page2), (snd), 0, (v))
static uint8_t *usr_audio_sound(int t);                 /* trackout.c */
#define USR_AUDIO_SOUND(t) usr_audio_sound(t)
#define USR_POOL(i) ((void *)(0x41313c47u + 0x98u * (uint32_t)(i)))   /* the pool's sounds, core-ar2's sound.c */
#endif
#define USR_KIT_SOUND(kit, t) ((uint8_t *)(kit) + 42 + 152 * (t))     /* a live kit's, as expander-core's xr.c */

#define LIB_REQ 14
#define LIB_RANK 5                                      /* Q33: shed after the send FX, before Play */
static const uint8_t lib_inv[1] = { XW_INV_BYTES };     /* the box sample pool's answers come as bytes (Q37) */
#define LIB_REQ_INIT { .st = XL_REQ_ON | XL_REQ_DUE, .rank = LIB_RANK, .control = SC_ITEMS_LIBRARY, .g_group = XW_NONE14, \
                       .inv = lib_inv }

/* sidecar.c's */
static struct xl_req sc_reqs[SC_NREQS];
static struct xr_machine sc_machines[SC_NMACH];
extern struct xb_decl sc_decl;
/* knobs.c's: the plugins' knobs */
static int pk_msg(const uint8_t *b, int n);             /* Library's message about them, unpacked; 0: another */
static void pk_tick(void);
static void pk_drop(int k);                             /* slot k has another plugin */
static int pk_params(int k);                            /* P9..P16 of U(k + 1)'s plugin are knobs on the SMPL page */
static void pk_chosen(int t, uint8_t *snd, int other);  /* track t was put on a slot: the plugin's defaults */

enum { USR_EMPTY, USR_PLAYS, USR_MISSING };             /* 'U' 'S' state */
enum { USR_R_NONE, USR_R_RUNS, USR_R_ABSENT, USR_R_REFUSED };   /* 'U' 'R' state */
#define USR_UNTOLD 0xff

static struct {
  uint8_t heard;                                        /* Library has said what it plays */
  uint8_t state;
  uint8_t due;                                          /* the item is to be made what state and hash say */
  uint8_t ask;                                          /* the requests that use it are to be sent again once it is there */
  uint8_t clash;                                        /* its name was taken: 1 waits for the replay, 2 offered after it */
  uint8_t told;                                         /* the last 'U' 'R', USR_UNTOLD: say it */
  uint16_t version, tag;
  uint32_t replays;                                     /* the link's count when the name was found taken */
  uint8_t hash[32];
  struct xw_name label;
  char name[11];
} usr[USR_SLOTS];

static struct {
  uint16_t inst;                                        /* Library's instance */
  uint8_t init, get;                                    /* the items are marked empty; 'U' 'G' is due */
} lib = { .inst = XW_NONE14 };

/* the machines' names as the core shows them: "USER 1", "USER 1 ---" while empty, else the plugin's, "!NAME" while it can't
   play */
static char usr_base[USR_MACHINES][12] = { "USER 1", "USER 2", "USER 3", "USER 4", "USER 5" };
static char usr_label[USR_MACHINES][5] = { "U1", "U2", "U3", "U4", "U5" };

static struct xl_item *usr_item(int k) { return &xb_link.t->items[sc_decl.first + SC_ITEMS_U1 + k]; }
static int usr_dead(const struct xl_item *it) { return it->state == XL_IT_REFUSED || it->state == XL_IT_FAILED; }
/* 1 while slot k can't play: empty, not installed, or its offer refused. An offer under way, or a replay, is neither */
static int usr_missing(int k) { return usr[k].state != USR_PLAYS || (!usr[k].due && usr_dead(usr_item(k))); }

static int usr_send(const uint8_t *d, int n) {
  uint8_t out[100];
  struct xw_box_msg m = { lib.inst, XW_NONE14, d, (uint16_t)n };
  return lib.inst != XW_NONE14 && xl_send(&xb_link, out, xw_enc_box_msg(out, sizeof out, &m));
}

#include "names.c"

/* --- what Library says -------------------------------------------------------------------------------------------------- */

/* 'U' 'S' slot, state, u16 version, u16 tag, 32 bytes, label, name. 1: it was Library's message */
static int usr_msg(uint16_t inst, const uint8_t *packed, int len) {
  uint8_t b[PK_MSG];
  int n, k, i, ln, nn, same = 1;
  if (inst == XW_NONE14 || inst != lib.inst) return 0;
  n = xw_unpack78(packed, len, b, sizeof b);
  if (n >= 2 && b[0] == 'I' && b[1] == 'G') { nm_msg(b, n); return 1; }
  if (n >= 3 && b[0] == 'I' && b[1] == 'K') { nm_kit_msg(b, n); return 1; }
  if (pk_msg(b, n)) return 1;
  if (n < 42 || b[0] != 'U' || b[1] != 'S' || (k = b[2]) >= USR_SLOTS || b[3] > USR_MISSING) return 1;
  ln = b[40];
  if (ln > (int)sizeof usr[k].label.s || 42 + ln > n) return 1;
  nn = b[41 + ln];
  if (nn > (int)sizeof usr[k].name - 1 || 42 + ln + nn > n) return 1;
  usr[k].heard = 1;
  usr[k].state = b[3];
  usr[k].version = (uint16_t)(b[4] | b[5] << 8);
  usr[k].tag = (uint16_t)((b[6] | b[7] << 8) & 0x3fff);
  for (i = 0; i < 32; i++) { same &= usr[k].hash[i] == b[8 + i]; usr[k].hash[i] = b[8 + i]; }
  if (!same) pk_drop(k);
  usr[k].label.len = (uint8_t)ln;
  for (i = 0; i < ln; i++) usr[k].label.s[i] = (char)b[41 + i];
  for (i = 0; i < nn; i++) usr[k].name[i] = (char)b[42 + ln + i];
  usr[k].name[nn] = 0;
  usr[k].due = 1;
  usr[k].told = USR_UNTOLD;
  return 1;
}

/* --- the items: one a slot, whose hash is only known now ------------------------------------------------------------------ */

static int usr_same(int k, const struct xl_item *it) {
  int i, same = it->version == usr[k].version && it->label.len == usr[k].label.len;
  for (i = 0; same && i < 32; i++) same = it->hash[i] == usr[k].hash[i];
  for (i = 0; same && i < it->label.len; i++) same = it->label.s[i] == usr[k].label.s[i];
  return same;
}
/* Slot k lets go of its name: another slot's plugin that was refused for it may have its turn */
static void usr_freed(int k) {
  int i;
  for (i = 0; i < USR_SLOTS; i++) if (i != k && usr[i].clash == 2) { usr[i].clash = 0; usr[i].told = USR_UNTOLD; }
}
/* Slot k's item as Library has it. Not while an offer of it is out, whose answer would be taken for the new one's */
static void usr_apply(int k) {
  struct xl_item *it = usr_item(k);
  int i;
  if (it->state == XL_IT_OFFERED) return;
  usr[k].due = 0;
  if (usr[k].state != USR_PLAYS) {                      /* never offered while it is that */
    if (it->state != XL_IT_FAILED) usr_freed(k);
    it->state = XL_IT_FAILED;
    usr[k].clash = 0;
    return;
  }
  if (usr_same(k, it) && (!usr_dead(it) || (it->state == XL_IT_REFUSED && it->code == XW_CODE_CLASH && usr[k].clash))) return;
                                                        /* (a taken name: Library says every slot again at each replay,
                                                           and another try would ask for the next one, without end) */
  if (!usr_same(k, it)) usr_freed(k);
  for (i = 0; i < 32; i++) it->hash[i] = usr[k].hash[i];
  it->size = 0;                                         /* hash-only: the runtime takes it from the card's library */
  it->version = usr[k].version;
  it->label.len = usr[k].label.len;
  for (i = 0; i < (int)sizeof it->label.s; i++) it->label.s[i] = usr[k].label.s[i];
  it->code = 0;
  usr[k].clash = 0;
  usr[k].ask = 1;
  xl_offer(&xb_link, (uint16_t)(sc_decl.first + SC_ITEMS_U1 + k));
}
/* The runtime keeps a name for the contents it first came with, until a replay no longer names those. So a plugin's new
   version is refused CLASH: ask for a replay, which leaves what plays alone, and offer it again after it. Once: the
   name is then another slot's, and this one's turn comes when that slot changes (usr_freed). */
static void usr_clash(int k) {
  uint32_t now = xb_link.stats.replays;
  int i, asked = 0;
  if (!usr[k].clash) {
    for (i = 0; i < USR_SLOTS; i++) asked |= usr[i].clash == 1 && usr[i].replays == now;
    usr[k].clash = 1;
    usr[k].replays = now;
    if (!asked) { xb_link.flags |= XL_F_MISSED; xl_hello(&xb_link); }
  } else if (usr[k].clash == 1 && usr[k].replays != now) {
    usr[k].clash = 2;
    usr[k].ask = 1;
    xl_offer(&xb_link, (uint16_t)(sc_decl.first + SC_ITEMS_U1 + k));
  }
}

static void usr_ask(int q) {
  sc_reqs[q].st &= (uint8_t)~XL_REQ_NOITEM;             /* the link core takes it back in a replay only */
  xl_request(&xb_link, sc_decl.place, (uint8_t)q);
}
static void usr_there(int k) {                          /* slot k's service came, or another did in its place */
  int q, p;
  for (q = 0; q < SC_NREQS; q++) {
    int uses = 0;
    for (p = 0; p < sc_reqs[q].nparts; p++) uses |= sc_reqs[q].parts[p].item == sc_decl.first + SC_ITEMS_U1 + k;
    if (uses && (sc_reqs[q].st & XL_REQ_ON)) usr_ask(q);
  }
}
static void usr_report(int k) {
  const struct xl_item *it = usr_item(k);
  uint8_t m[8] = { 'U', 'R', (uint8_t)k, USR_R_NONE }, i;
  if (usr[k].state != USR_PLAYS || usr[k].due) return;
  if (it->state == XL_IT_HAVE) m[3] = USR_R_RUNS;
  else if (it->state == XL_IT_REFUSED && it->code == XW_CODE_ABSENT) m[3] = USR_R_ABSENT;
  else if (usr_dead(it) && !(it->code == XW_CODE_CLASH && usr[k].clash != 2)) m[3] = USR_R_REFUSED;
  if (m[3] == usr[k].told) return;
  for (i = 0; i < 4; i++) m[4 + i] = usr[k].hash[i];
  if (usr_send(m, 8)) usr[k].told = m[3];
}

/* --- the sounds' fingerprints --------------------------------------------------------------------------------------------- */

static int usr_machine_of(const uint8_t *snd) {         /* 0..4, or -1 */
  int k = snd ? snd[SC_LIVE_MACHINE] - USR_SLOT0 : -1;
  return k >= 0 && k < USR_MACHINES ? k : -1;
}
static int usr_other(int k, const uint8_t *snd) {       /* the sound was made with another plugin than slot k's */
  unsigned tag = USR_TAG((void *)snd);
  return usr[k].state != USR_EMPTY && tag && usr[k].tag && tag != usr[k].tag;
}
/* Stock's machine list (MachineListView) sets the machine under its cursor on the track at every move, to be heard. YES keeps
   it, with no further call; any other way out puts the first one back, some ticks after the key, when the list has gone
   (GLOBAL leaves the last one). So from the first move on the sound's own machine and fingerprint are kept here, and the
   sound has that fingerprint whenever it is on that machine: only YES, or a change outside the list, is a choice. */
#define USL_LINGER 40                                   /* ticks to wait for stock to put the machine back: 2 s */
static struct {
  uint8_t *snd;                                         /* 0: nothing kept */
  uint32_t project;
  uint16_t tag;
  uint8_t machine, page2;
  uint8_t open;                                         /* the list was open at the last tick */
  uint8_t held;                                         /* NO is held */
  uint8_t left;                                         /* ticks to wait, from the list's end */
} usl;

static uint8_t *usr_sound(int32_t track) {
  void *pat = core_current_pattern_item();
  return pat && track >= 0 && track < XR_TRACKS ? core_pattern_sound(pat, track) : 0;
}
static void usr_take(uint8_t *snd) {                    /* the fingerprint of the plugin that is in the sound's slot */
  int k = usr_machine_of(snd);
  if (k >= 0) USR_TAG_SET(snd, usr[k].tag);
}
#ifndef SC_HOST
static int usr_list_up(void) {                          /* by the class's name, as core-ar2 tells the overlays apart */
  static const char want[] = "15MachineListView";
  const uint32_t *v = core_top_view(), *info;
  const char *s;
  int i;
  if (!v || !(core_stock_overlay() & CORE_OVERLAY_VIEW)) return 0;
  info = (const uint32_t *)((const uint32_t *)v[0])[-1];
  s = info ? (const char *)info[1] : 0;
  for (i = 0; s && want[i]; i++) if (s[i] != want[i]) return 0;
  return s && !s[i];
}
#endif

/* ev_machine_set: a track put on a slot takes the fingerprint of the plugin that is in it */
void usr_machine(uint32_t pre, void *sound, int32_t machine, int32_t track);
void usr_machine(uint32_t pre, void *sound, int32_t machine, int32_t track) {
  uint8_t *snd = usr_sound(track);
  (void)sound;
  if (!snd) return;
  if (pre) {
    if (usl.snd == snd || !(usl.open || usr_list_up())) return;
    usl.snd = snd;
    usl.project = xb_link.project;
    usl.machine = snd[SC_LIVE_MACHINE];
    usl.tag = (uint16_t)USR_TAG(snd);
    usl.page2 = (uint8_t)USR_PAGE2(snd);
    usl.left = USL_LINGER;
    return;
  }
  if (snd[SC_LIVE_MACHINE] != (uint8_t)machine) return;  /* stock did not take it */
  if (snd == usl.snd && machine == usl.machine) USR_TAG_SET(snd, usl.tag);
  else { usr_take(snd); pk_chosen(track, snd, 0); }
}
/* whose its sample words are from now on, a sample's or the plugin's: midi.c's mi_machine, before it changes them over */
static void usr_mark(uint8_t *snd, int machine) {
  int k = usr_machine_of(snd);
  if (snd[SC_LIVE_MACHINE] != (uint8_t)machine) return;
  USR_PAGE2_SET(snd, k < 0 ? 0u : snd == usl.snd && machine == usl.machine ? usl.page2 : (unsigned)pk_params(k));
}
/* ev_key, which leaves every key to stock. YES in the list: what the track is on now is chosen, moved or not */
int32_t usr_key(void *brain, void *ev);
int32_t usr_key(void *brain, void *ev) {
  const uint32_t *e = (const uint32_t *)ev;
  unsigned code = e[3] & 0xff;
  (void)brain;
  if (code == KEYID_NO) usl.held = !(e[4] & KEY_RELEASE);
  if (code != KEYID_YES || !(e[4] & KEY_PRESS) || (e[4] & KEY_REPEAT) || !usr_list_up()) return 0;
  {
    uint8_t *snd = usr_sound(core_current_track());
    unsigned tag = snd ? USR_TAG(snd) : 0;
    usl.snd = 0;
    if (snd) usr_take(snd);
    if (usr_machine_of(snd) >= 0 && tag != USR_TAG(snd)) pk_chosen(core_current_track(), snd, 1);   /* it was another plugin's */
  }
  return 0;
}
static void usr_list(void) {                            /* a tick */
  usl.open = usr_list_up() || (usl.open && (core_stock_overlay() & CORE_OVERLAY_VIEW));   /* a popup may cover it */
  if (!usl.snd) return;
  if (usl.project != xb_link.project) usl.snd = 0;
  else if (usl.open) usl.left = USL_LINGER;
  else if (usl.snd[SC_LIVE_MACHINE] == usl.machine || (!usl.held && !--usl.left)) usl.snd = 0;
}
static int usr_mute(const uint8_t *snd) {               /* on a slot that has nothing to play for it */
  int k = usr_machine_of(snd);
  return k >= 0 && (usr_missing(k) || usr_other(k, snd));
}
/* 1 while track t is silent for that, also while the core still keeps the machine it was on before (trackout.c). The UI's
   kit, and the audio side's, which a pattern change moves on up to half a second sooner. */
static int usr_quiet(int t) {
  const uint8_t *kit = core_current_kit_item();
  return kit && usr_mute(USR_KIT_SOUND(kit, t));
}
static int usr_quiet_heard(int t) { return usr_mute(USR_AUDIO_SOUND(t)); }

static void usr_names(void) {
  const uint8_t *kit = core_current_kit_item();
  int t = core_current_track(), k, i, n;
  for (k = 0; k < USR_MACHINES; k++) {
    struct xr_machine *mc = &sc_machines[SC_USER1 + k];
    char s[12], l[5] = { 'U', (char)('1' + k), 0, 0, 0 };
    const char *from = usr[k].name;
    static const char user[] = "USER ", dashes[] = " ---";
    int same = 1;
    n = 0;
    if (usr[k].state != USR_EMPTY && *from) {
      const uint8_t *snd = kit && t >= 0 && t < XR_TRACKS ? USR_KIT_SOUND(kit, t) : 0;
      if (usr_missing(k) || (usr_machine_of(snd) == k && usr_other(k, snd))) {
        s[n++] = '!';
        l[0] = '!'; l[1] = 'U'; l[2] = (char)('1' + k);
      }
      while (*from && n < 10) s[n++] = *from++;         /* what the core takes of a name */
    } else {
      while (user[n]) { s[n] = user[n]; n++; }
      s[n++] = (char)('1' + k);
      if (usr[k].heard) { for (i = 0; dashes[i]; i++) s[n++] = dashes[i]; l[2] = l[3] = '-'; }
    }
    s[n] = 0;
    for (i = 0; i <= n; i++) same &= usr_base[k][i] == s[i];
    for (i = 0; i < 5; i++) same &= usr_label[k][i] == l[i];
    if (same) continue;
    for (i = 0; i <= n; i++) usr_base[k][i] = mc->name[i] = s[i];
    for (i = 0; i < 5; i++) usr_label[k][i] = mc->label[i] = l[i];   /* the core's own mark comes at its next pass */
  }
}

/* 'U' 'P': the tagged sounds on U1..U5, one entry a slot and fingerprint with its count, in that order. Upstream read all
   1664 sounds at once, every second; here some at a tick, and only what two readings in a row agree on is said: when it is
   new, and every five seconds. Not while a project loads. */
#define USP_MAX 16                                      /* entries */
#define USP_KITS 16                                     /* a tick */
#define USP_STEPS (128 / USP_KITS + 1)
#define USP_SETTLE 10                                   /* ticks after a project change */
#define USP_REPEAT 100                                  /* ticks between two of the same */
struct usp_list { uint8_t n, more; struct { uint8_t slot, count; uint16_t tag; } e[USP_MAX]; };
static struct {
  struct usp_list now, was, said;
  uint32_t project;
  uint8_t epoch, settle, step, whole, seq, due;         /* whole: `was` is a whole reading of this project */
  uint8_t since;                                        /* ticks since it was said */
} usp = { .settle = USP_SETTLE, .due = 1 };

static void usp_add(struct usp_list *l, const uint8_t *snd) {
  int k = usr_machine_of(snd), i, j;
  unsigned tag = k < 0 ? 0 : USR_TAG((void *)snd);
  if (!tag) return;
  for (i = 0; i < l->n && (l->e[i].slot < k + 1 || (l->e[i].slot == k + 1 && l->e[i].tag < tag)); i++) {}
  if (i < l->n && l->e[i].slot == k + 1 && l->e[i].tag == tag) {
    if (l->e[i].count < 127) l->e[i].count++;
    return;
  }
  if (l->n == USP_MAX) l->more = 1;
  else l->n++;
  if (i == USP_MAX) return;
  for (j = l->n - 1; j > i; j--) l->e[j] = l->e[j - 1];
  l->e[i].slot = (uint8_t)(k + 1); l->e[i].count = 1; l->e[i].tag = (uint16_t)tag;
}
static int usp_same(const struct usp_list *a, const struct usp_list *b) {
  int i, same = a->n == b->n && a->more == b->more;
  for (i = 0; same && i < a->n; i++)
    same = a->e[i].slot == b->e[i].slot && a->e[i].count == b->e[i].count && a->e[i].tag == b->e[i].tag;
  return same;
}
static void usp_copy(struct usp_list *to, const struct usp_list *from) {   /* by hand: the box has no memcpy */
  int i;
  to->n = from->n;
  to->more = from->more;
  for (i = 0; i < from->n; i++) {
    to->e[i].slot = from->e[i].slot; to->e[i].count = from->e[i].count; to->e[i].tag = from->e[i].tag;
  }
}
static int usp_say(void) {
  uint8_t m[5 + 4 * USP_MAX];
  int i, n = 5;
  m[0] = 'U'; m[1] = 'P'; m[2] = usp.seq; m[3] = usp.now.more; m[4] = usp.now.n;
  for (i = 0; i < usp.now.n; i++) {
    m[n++] = usp.now.e[i].slot;
    m[n++] = (uint8_t)(usp.now.e[i].tag >> 7);
    m[n++] = (uint8_t)(usp.now.e[i].tag & 0x7f);
    m[n++] = usp.now.e[i].count;
  }
  return usr_send(m, n);
}
static void usp_tick(void) {
  int i, t;
  if (usp.since < USP_REPEAT) usp.since++;
  if (usp.project != xb_link.project || usp.epoch != xb_link.epoch) {
    usp.project = xb_link.project;
    usp.epoch = xb_link.epoch;
    usp.settle = USP_SETTLE;
    usp.whole = usp.step = 0;
    usp.due = 1;                                        /* the same list is news about another project */
  }
  if (usl.snd) { usp.whole = usp.step = 0; return; }    /* a machine under the list's cursor is not the project's */
  if (usp.settle) { usp.settle--; return; }
  if (!usp.step) usp.now.n = usp.now.more = 0;
  if (usp.step < USP_STEPS - 1) {
    for (i = 0; i < USP_KITS; i++) {
      const uint8_t *kit = core_kit_item(USP_KITS * usp.step + i);
      for (t = 0; kit && t < XR_TRACKS; t++) usp_add(&usp.now, USR_KIT_SOUND(kit, t));
    }
    usp.step++;
    return;
  }
  for (i = 0; i < 128; i++) usp_add(&usp.now, USR_POOL(i));
  usp.step = 0;
  if (usp.whole && usp_same(&usp.now, &usp.was)) {
    if (!usp_same(&usp.now, &usp.said)) { usp_copy(&usp.said, &usp.now); usp.seq = (uint8_t)((usp.seq + 1) & 0x7f); usp.due = 1; }
    if ((usp.due || usp.since >= USP_REPEAT) && usp_say()) usp.due = usp.since = 0;
  }
  usp_copy(&usp.was, &usp.now);
  usp.whole = 1;
}

/* --- the link --------------------------------------------------------------------------------------------------------------- */

static void usr_again(void) {                           /* Library is new, or a replay is over: both say everything again */
  int k;
  lib.get = usp.due = 1;
  for (k = 0; k < USR_SLOTS; k++) usr[k].told = USR_UNTOLD;
}
static void usr_grant(void) {
  const struct xl_req *r = &sc_reqs[LIB_REQ];
  uint16_t inst = r->st & XL_REQ_GRANTED ? r->g_control : XW_NONE14;
  if (inst == lib.inst && (r->g_flags & 1)) return;
  lib.inst = inst;
  usr_again();
}
static void usr_closed(int fresh) { nm.due = nm.kit = 0; if (fresh) lib.inst = XW_NONE14; }

/* core-ar2's skips that change neither the sound nor the screen (its SKIPS.md): the sample player's work for silent voices, the
   delay's and the sends' while nothing feeds them, and the UI's repeated casts. On from the first tick, and again as each
   project opens: analoghealth has them as settings kept with the project, off unless ticked, and writes those at ev_project;
   this comes after it (order 60). Not the voice skip and the two clears, which change the sound a little. */
void usr_skip(int32_t how);
void usr_skip(int32_t how) {                            /* ev_project */
  (void)how;
  core_sample_skip_want = core_fx_skip_want = core_ui_skip_want = 1;
}

/* ev_tick */
void usr_tick(void *ctrl);
void usr_tick(void *ctrl) {
  static const uint8_t get[2] = { 'U', 'G' };
  int k;
  (void)ctrl;
  if (!sc_decl.on) return;
  if (!lib.init) {                                      /* before the link opens: an item with no hash is not offered */
    for (k = 0; k < USR_SLOTS; k++) usr_item(k)->state = XL_IT_FAILED;
    lib.init = 1;
    usr_skip(0);
  }
  usr_list();
  if (xl_state(&xb_link) == XL_OPEN) {                  /* a replay names the items itself */
    for (k = 0; k < USR_SLOTS; k++) {
      const struct xl_item *it = usr_item(k);
      if (usr[k].due) usr_apply(k);
      if (it->state == XL_IT_REFUSED && it->code == XW_CODE_CLASH) usr_clash(k);
      if (it->state == XL_IT_HAVE && usr[k].ask) { usr[k].ask = 0; usr_there(k); }
      usr_report(k);
    }
    if (lib.get && usr_send(get, 2)) lib.get = 0;
    usp_tick();
    nm_tick();
  }
  usr_names();
  pk_tick();
}

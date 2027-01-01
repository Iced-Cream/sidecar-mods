/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The client mod on a PC, for test_client.py: sidecar.c as the box builds it, with slots named here (35 + i, as
 * the linker would give them by count with nothing else linked), the item table filled by the test, the two
 * collections the linker would make, and reads of the mod's tables. */
#include <string.h>
#define SC_PAYLOAD 0x5c1d0001u
static int sc_marks;
#define SC_MARK(live) ((void)(live), sc_marks++)

/* sendfx.c's side of core-ar2 and stock: ids by hand (the linker's, 555 up and 12 up, don't fit a 64-bit pointer's
 * constants) and the kit's fields as an array. */
#define SC_HOST
#include <analog-rytm-mk2/pages.h>
#include <analog-rytm-mk2/obsend.h>
#undef CORE_KNOBS
#undef CORE_KNOB
#define CORE_KNOBS struct sc_unused
#define CORE_KNOB(k) (555 + (k))
enum { sfx1_type, sfx1_rout, sfx1_base, sfx1_wid, sfx1_p2, sfx1_p3, sfx1_p4, sfx1_p5,
       sfx2_type, sfx2_rout, sfx2_base, sfx2_wid, sfx2_p2, sfx2_p3, sfx2_p4, sfx2_p5, SFX_HOST_FIELDS };
#define SFX_FIELD(sym) (0x20000000u | (sym))
static uint8_t sc_fields[SFX_HOST_FIELDS] = { [sfx1_wid] = 127, [sfx2_wid] = 127 };
#define SFX_GET(field, kit) ((void)(kit), (unsigned)sc_fields[(field) & 0xff])
#define SFX_SET(field, kit, v) ((void)(kit), (void)(sc_fields[(field) & 0xff] = (uint8_t)(v)))
#define SFX_AUDIO_KIT() core_current_kit_item()
/* trackout.c's fields, eight voices each */
enum { trk_out, trk_lev, trk_pan, trk_wid, TRK_HOST_FIELDS };
#define TRK_FIELD(sym) (0x20000100u | (sym))
/* a set a kit: the box's core has one live kit in the test, so a kit here is its place in sc_kits, and stock's own pointer
 * the kit the UI has (sc_ui_kit) */
#define SC_KITS 128
static uint8_t sc_outs[SC_KITS][TRK_HOST_FIELDS][8], sc_outs_set;
static char sc_kits[SC_KITS];
static int sc_ui;
extern int32_t fc_audio_kit;
#define TRK_AUDIO_KIT() fc_audio_kit
#define TRK_KIT(k) ((void *)&sc_kits[(k) & 127])
#define TRK_HEARD(kit) ((void)(kit), sc_ui == fc_audio_kit)
static uint8_t *sc_out_at(void *kit, unsigned field, int voice) {
  uintptr_t at = (uintptr_t)kit - (uintptr_t)sc_kits;
  int k, v;
  if (!sc_outs_set)
    for (sc_outs_set = 1, k = 0; k < SC_KITS; k++)
      for (v = 0; v < 8; v++) { sc_outs[k][trk_lev][v] = 100; sc_outs[k][trk_pan][v] = sc_outs[k][trk_wid][v] = 64; }
  return &sc_outs[at < SC_KITS ? (int)at : sc_ui][field & 0xff][voice];
}
/* BOX RETURN gone from one moment to the next, as the audio interrupt sees it when the runtime takes it back */
#include "ar2/xr.h"
static int sc_return_gone;
static uint16_t sc_return(void) { return sc_return_gone ? XW_NONE14 : xr_return(); }
#define xr_return sc_return
static unsigned sc_out_reads;
#define TRK_GET(field, kit, v) (sc_out_reads++, (unsigned)*sc_out_at((kit), (field), (v)))
/* a kit's record: another one whenever the kit gets other contents, as the core's copy at a write */
static unsigned sc_out_handle[SC_KITS], sc_out_next;
#define TRK_HANDLE(kit) sc_out_handle[(char *)(kit) - sc_kits]
#define TRK_SET(field, kit, v, x) ((void)(*sc_out_at((kit), (field), (v)) = (uint8_t)(x)))
static int sc_edits;
void core_project_edited(void) { sc_edits++; }
static int sc_resting;                                  /* ev_ob_send handlers that rest, as core counts them */
void core_ob_send_rest(int on) { sc_resting += on ? 1 : -1; }
int sc_ob_resting(void) { return sc_resting; }
static int32_t sc_gain[4], sc_delay[64], sc_reverb[64];
#define FX_GAIN_PRE sc_gain
#define FX_GAIN_POST (sc_gain + 2)
#define FX_DELAY sc_delay
#define FX_REVERB sc_reverb
/* the box's EMAC loop in C: signed fractional products, saturated at the end */
static int32_t sc_sat(int64_t v) { return v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : (int32_t)v; }
static void fxin_mix(int32_t *to, const int32_t *delay, const int32_t *reverb, int32_t gd, int32_t gr, int32_t n) {
  int32_t k;
  for (k = 0; k < 2 * n; k++) {
    int64_t d = ((int64_t)delay[k] * gd) >> 31, r = ((int64_t)reverb[k] * gr) >> 31;
    to[CORE_OB_WORDS * (k >> 1) + (k & 1)] = sc_sat(d + 2 * r);
  }
}
/* play.c's: stock's own RAM and tables, the tracks' effective words, the pattern's bytes, and the arpeggiator's field in
 * two bytes of the sound the tests leave alone */
static uint8_t sc_solo[2], sc_owner[8] = { 12, 12, 12, 12, 12, 12, 12, 12 }, sc_pattern[86016], sc_pattern2[86016];
static int sc_second = -1;                              /* the live pattern whose bytes are sc_pattern2 */
static uint16_t sc_vel[12], sc_words[13][42];
#define PL_SOLOS sc_solo
#define PL_OWNER(v) sc_owner[v]
#define PL_VEL sc_vel
#define PL_DEC_40 0x12345u
#define PL_ATK_0 0x54321u
#define PL_WORDS(t) sc_words[t]
/* names.c's kits: the stand-in's handles are by the place in its items, a kit's 1 + its number */
#define NM_KIT_DATA(k) TRK_KIT(k)
#define NM_KIT(k) ((k) == core_current_kit() ? core_current_kit_item() : (void *)((char *)core_pattern_item(0) - 200 + 1 + (k)))
#define PL_DATA(item) ((const volatile uint8_t *)(sc_second >= 0 && (const void *)(item) == (const void *)core_pattern_item(sc_second) ? sc_pattern2 : sc_pattern))
#define PL_KEPT() ((void *)((char *)core_pattern_item(0) + 128))   /* item 328 of the stand-in's */
#define PL_ARP(snd) ((unsigned)(((uint8_t *)(snd))[140] << 8 | ((uint8_t *)(snd))[141]))
#define PL_ARP_SET(snd, v) ((void)(((uint8_t *)(snd))[140] = (uint8_t)((v) >> 8)), (void)(((uint8_t *)(snd))[141] = (uint8_t)(v)))
/* users.c's: a sound's fingerprint where 0.5.3 had it in the live sound, and the pool */
static uint8_t sc_pool[128][152];
#define USR_TAG(snd) ((unsigned)(((uint8_t *)(snd))[110] << 8 | ((uint8_t *)(snd))[111]))
#define USR_TAG_SET(snd, v) ((void)(((uint8_t *)(snd))[110] = (uint8_t)((v) >> 8)), (void)(((uint8_t *)(snd))[111] = (uint8_t)(v)))
#define USR_PAGE2(snd) ((unsigned)((const uint8_t *)(snd))[109])
#define USR_PAGE2_SET(snd, v) ((void)(((uint8_t *)(snd))[109] = (uint8_t)(v)))
#define USR_POOL(i) ((void *)sc_pool[i])
/* the sound the audio side has for track t: the UI's kit, or, while the UI is still at another, one made for the test */
static uint8_t sc_heard[12][152];
#define USR_AUDIO_SOUND(t) (sc_ui == fc_audio_kit ? USR_KIT_SOUND(core_current_kit_item(), t) : sc_heard[t])
/* browse.c's: stock's heap */
static int sc_heap_out;
static uint64_t sc_heap[4096];
static unsigned sc_heap_used;                           /* of its words: nothing is given back */
static uintptr_t sc_new(unsigned n) {
  if (sc_heap_out || sc_heap_used + (n + 7) / 8 > sizeof sc_heap / 8) return 0;
  sc_heap_used += (n + 7) / 8;
  return (uintptr_t)(sc_heap + sc_heap_used - (n + 7) / 8);
}
#define BW_NEW(n) sc_new(n)
/* play_pages.c's: the LEDs a frame sets, and a font whose characters are 4 pixels and one between (W 9 and one), column k of
 * c the bits (c + k) & 31 */
#include <analog-rytm-mk2/screen.h>
static int sc_leds[128];
/* modulation.c's: the QUICK PERF knob */
static uint32_t sc_qp_pos, sc_qp_stamp, sc_qp_muted;
#define MD_QP_POS sc_qp_pos
#define MD_QP_STAMP sc_qp_stamp
#define MD_QP_MUTED sc_qp_muted
extern int32_t fc_trig_state[12];
#define MD_TRIG(t) (fc_trig_state[t] == 1)
/* the Rytm's mix (master.c): each track's pan as its voice reads it, and the voices off the main bus */
static int16_t sc_pans[12] = { [0 ... 11] = 64 << 8 };
static uint8_t sc_off_main;
#define MST_PAN(t) (sc_pans[t])
static const uint8_t sc_pan_owner[8] = { 0, 4, 1, 5, 9, 7, 10, 3 };   /* BD BT SD LT OH HT CY CP */
#define MST_OWNER(v) sc_pan_owner[v]
#define MST_OFF_MAIN sc_off_main
void sc_mix(int t, int pan, int off) { sc_pans[t] = (int16_t)pan; sc_off_main = (uint8_t)off; }
/* scene_lock.c's: a parameter's word is its id here but for the SRC records the tests turn, and what the view's kit has */
static int sc_codes[1024], sc_view_value, sc_knob_id;
static int sl_code(int id) { return sc_codes[id] ? sc_codes[id] - 1 : id; }
static int32_t sl_value(void *view, int32_t id) { (void)view; (void)id; return sc_view_value; }
static int32_t sl_knob(int k) { (void)k; return sc_knob_id; }
#define SL_CODE(id) sl_code(id)
/* src_view.c's: stock's SRC page is up, a BANK key held, the step whose trig is, and what a knob of the page shows (-1: the word) */
static int sc_src_up, sc_bank, sc_heldstep = -1, sc_src_knob[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
#define SV_SRC_PAGE() (sc_src_up ? (void *)&sc_src_up : 0)
static int sc_smpl_up;
static uint32_t sc_held[2];
static void *sc_smpl_page(void) { return sc_smpl_up ? (void *)&sc_smpl_up : 0; }
#define SV_SMPL_PAGE() sc_smpl_page()
void sc_smpl(int up) { sc_smpl_up = up; }
void sc_hold(uint32_t lo, uint32_t hi) { sc_held[0] = lo; sc_held[1] = hi; }
static int bl_held(uint32_t *to) { to[0] = sc_held[0]; to[1] = sc_held[1]; return sc_held[0] || sc_held[1]; }
static int sv_covered(void) { return sc_bank; }
static int sv_step(void) { return sc_heldstep; }
static int32_t sv_knob(void *view, int k, int step) { (void)view; (void)step; return sc_src_knob[k]; }
void sc_src(int up, int bank, int step) { sc_src_up = up; sc_bank = bank; sc_heldstep = step; }
void sc_src_shows(int k, int v) { sc_src_knob[k] = v; }
static char sc_line[20];
static int sc_redraws;
void core_redraw(void) { sc_redraws++; }
void core_fill(void *fb, int x, int y, int w, int h, int on) { (void)fb; (void)x; (void)y; (void)w; (void)h; (void)on; }
static uint8_t *sc_bits;
static int sc_text_width(int font, const char *s) {
  int w = 0;
  for (; *s; s++) w += *s == 'W' ? 10 : 5;
  return font == CORE_FONT_MAIN && w ? w - 1 : 0;
}
static void sc_bitmap_init(void *bmp, int w, int h, void *bits, void *mask) {
  (void)bmp;
  sc_bits = w == 16 && h == 64 && !mask ? bits : 0;
}
static void sc_text_draw(void *bmp, int font, int x, int y, int align, const char *s) {
  int k;
  if (align == (CORE_ALIGN_LEFT | CORE_TEXT_INVERT) && x == 2 && font == CORE_FONT_MAIN) { strncpy(sc_line, s, sizeof sc_line - 1); return; }
  if (!sc_bits) { core_text_draw(bmp, font, x, y, align, s); return; }  /* trackout.c's: the stand-in core's log */
  if (font != CORE_FONT_MAIN || x || y != 59 || align) return;
  for (k = 0; k < sc_text_width(font, s); k++) sc_bits[8 * k + 7] = (uint8_t)((*s + k) & 31);
}
static int sc_led_set(int led, int colour) { sc_leds[led] = colour; return 0; }
#define core_text_width sc_text_width
#define core_bitmap_init sc_bitmap_init
#define core_text_draw sc_text_draw
#define core_font_height(f) ((void)(f), 5)
#define core_led sc_led_set
/* up_map.c's: stock's number 100 is the panel's LED 55, and the others none */
static int32_t um_panel[193];
#define UM_PANEL um_panel
/* samples.c's: the SRC page table's ids, as core-ar2 leaves them for DSP SAMPLE (ENG first) and stock for 43 */
static int32_t sc_src_ids[53][8] = { [47] = { 32 }, [35] = { 451, 452, 453, 454, 455, 456, 457, 458 }, [36] = { 459, 460, 461, 462, 463, 464, 465, 466 }, [49] = { 441, 442, 443, 444, 445, 446, 447, 448 }, [45] = { 416, 417, 418, 419, 439, 440, 420, 421 }, [46] = { 430, 431, 432, 433, 434, 435, 436, 437 }, [43] = { 400, 401, 402, 403, 404, 0, 0, 0 }, [42] = { 390, 391, 392, 393, 394, 395, 396, 397 } };
#define SM_SRC_IDS(m) sc_src_ids[m]
static int32_t sc_fine_flag[469];
#define SM_FINE(id) sc_fine_flag[id]
/* params.c's: every word from the first (track 0's word 0 is number 26), the smoother's state, the scene in use, and what
 * the Rytm was told */
static uint16_t sc_eff[572], sc_scene_g[48];
static uint32_t sc_base[572], sc_scene_on, sc_flags[12], sc_mods[12][8];
static int16_t sc_touch[12];
static int sc_scene_set = -2, sc_perf_set[2], sc_perf_sets;
#define PRM_WORDS sc_eff
#define PRM_BASE sc_base
#define PRM_SCENE_G sc_scene_g
#define PRM_SCENE_ON sc_scene_on
#define PRM_AT sc_touch
#define PRM_FLAGS sc_flags
#define PRM_MODS(t) sc_mods[t]
static void sc_add_mods(int32_t src, const uint32_t *m) {   /* stock's: the word and twice the product's upper half */
  int k;
  for (k = 0; k < 4; k++) {
    uint32_t g = m[k] & 0xffff;
    int v = sc_eff[g] + (int)(((int64_t)src * (int16_t)(m[k] >> 16) * 2) >> 16);
    sc_eff[g] = (uint16_t)(v < 0 ? 0 : v > 0x7fff ? 0x7fff : v);
  }
}
#define PRM_ADD_MODS sc_add_mods
#define PRM_SET_SCENE(n) ((void)(sc_scene_set = (n)))
#define PRM_SET_PERF(n, v) ((void)(sc_perf_set[0] = (n), sc_perf_set[1] = (v), sc_perf_sets++))
/* midi.c's */
#define MI_DISABLE fc_disable
#include <analog-rytm-mk2/machines.h>
static int sc_v_trig, sc_v_vel, sc_v_rel;
#define core_voice_trigged(v) ((void)(v), sc_v_trig)
#define core_voice_velocity(v) ((void)(v), sc_v_vel << 8)
#define core_voice_released(v) ((void)(v), sc_v_rel)
void fc_machine(int track, int machine);
void fc_disable(int32_t voice, void *frame, uint16_t *blk, int32_t pitch);
static int sc_list_up;                                  /* stock's machine list is on top */
static int usr_list_up(void) { return sc_list_up; }
void sc_machine_list(int up) { sc_list_up = up; }
#include "../sidecar.c"

struct xb_item sc_items[SC_ITEMS_COUNT];
/* the core's own item, BOX RETURN, in the same test payload */
extern struct xl_mod xr_core;
static struct xb_item sc_core_items[2];              /* BOX RETURN, and BOX POOL where a test has it */
struct xb_decl xr_core_decl = { .mod = &xr_core, .items = sc_core_items, .nitems = 1, .payload = SC_PAYLOAD };
struct xb_decl *const xb_decls[] = { &sc_decl, 0 };
struct xr_mod *const xr_mods[] = { &sc_xr, 0 };
const struct core_machine *const sc_entries[SC_NMACH] = { &sc_machine_plaits, &sc_machine_juno,
  &sc_machine_daisysp, &sc_machine_fm, &sc_machine_md, &sc_machine_wavetable, &sc_machine_dsps, &sc_machine_sampler,
  &sc_machine_granular, &sc_machine_livein, &sc_machine_chop, &sc_machine_msamp,
  &sc_machine_u1, &sc_machine_u2, &sc_machine_u3, &sc_machine_u4, &sc_machine_u5 };

void sc_setup(int i, const uint8_t *hash, uint32_t size, uint32_t at, const char *label) {   /* -1 BOX RETURN, -2 BOX POOL */
  struct xb_item *it = i < SC_ITEMS_COUNT && i >= 0 ? &sc_items[i] : &sc_core_items[-1 - i];
  if (i == -2) xr_core_decl.nitems = 2;
  it->kind = i == SC_ITEMS_SIDECAR_PAGE ? XW_KIND_WEB : XW_KIND_BLOB;
  memcpy(it->hash, hash, 32);
  it->size = size;
  it->version = 1;
  it->label.len = (uint8_t)strlen(label);
  memcpy(it->label.s, label, it->label.len);
  it->at = at;
}
void sc_item_version(int i, int v) { (i < SC_ITEMS_COUNT ? &sc_items[i] : &sc_core_items[0])->version = (uint16_t)v; }
int sc_pool_inst(void) { return xr_pool(); }
int sc_place(void) { return sc_decl.on ? sc_decl.place : -1; }
int sc_session_state(void) { return sc_state; }
int sc_req(int t, int what) {
  const struct xl_req *r = &sc_reqs[t];
  return what == 0 ? r->st : what == 1 ? r->g_group : what == 2 ? r->rank : what == 3 ? r->nparts
       : what == 4 ? r->parts[0].item : r->g_first[0];
}
int sc_route(int t, int what) {
  const struct xl_route *r = &sc_routes[t];
  return what == 0 ? r->st : what == 1 ? r->src.id : what == 2 ? r->dst.id : what == 3 ? r->gain
       : what == 4 ? r->flags : r->hold_kind;
}
const char *sc_name(int m) { return sc_machines[m].name; }
const char *sc_knob(int m, int k) { return sc_entries[m]->knobs[k].label; }
int sc_entry(int m, int what) {
  const struct core_machine *e = sc_entries[m];
  return what == 0 ? e->slot : what == 1 ? e->home : what == 2 ? e->voices : what == 4 ? e->flags
       : e->name == sc_machines[m].name;
}
int sc_item_of(int m) { return sc_machines[m].item; }
int sc_marked(void) { return sc_marks; }

/* core-ar2 0.38's pattern calls, as stand-ins: the pattern's kit sounds the test sets, and the maps asked for */
static uint8_t *sc_kit_sounds[12];
static uint8_t sc_maps[13][42];
static int sc_mapped[13];
void sc_kit_sound(int t, uint8_t *snd) { sc_kit_sounds[t] = snd; }
void *core_pattern_sound(void *pattern, int track) {
  (void)pattern;
  return (unsigned)track < 12 ? sc_kit_sounds[track] : 0;
}
int core_pattern_locks_map(void *pattern, int track, const unsigned char *map) {
  (void)pattern;
  if ((unsigned)track >= 13) return -1;
  memcpy(sc_maps[track], map, 42);
  sc_mapped[track]++;
  return 1;
}
int sc_map_calls(int t) { return sc_mapped[t]; }
int sc_map_to(int t, int c) { return sc_maps[t][c]; }

/* core-ar2 0.34's track edit and lock room, as stand-ins: one track's data and lock block, the rows the pattern has left
 * for a one-row lock on a track that has none of it yet, and what became of the last edit */
static uint8_t sc_te_data[CORE_TRACK_DATA], sc_te_locks[CORE_TRACK_LOCKS], sc_te_copy[CORE_TRACK_DATA + CORE_TRACK_LOCKS];
static int sc_te_room = 71, sc_te_open, sc_te_track = -1, sc_te_puts, sc_te_moved;
int core_track_edit(int track, struct core_track_edit *e) {
  if ((unsigned)track > 12 || sc_te_open) return -1;
  sc_te_open = 1;
  memcpy(sc_te_copy, sc_te_data, sizeof sc_te_data);
  memcpy(sc_te_copy + sizeof sc_te_data, sc_te_locks, sizeof sc_te_locks);
  *e = (struct core_track_edit){ sc_te_copy, sc_te_copy + sizeof sc_te_data, track, 0 };
  return 0;
}
int core_track_edit_done(struct core_track_edit *e, int commit) {
  sc_te_open = 0;
  if (!commit) return 0;
  if (sc_te_moved) return -1;
  memcpy(sc_te_data, e->data, sizeof sc_te_data);
  memcpy(sc_te_locks, e->locks, sizeof sc_te_locks);
  sc_te_track = e->track;
  sc_te_puts++;
  return 0;
}
int core_lock_room(int track, int id, int cleared) {    /* id: a sample word's record, 39..46 for the words 17..24 */
  int s, has = 0;
  if ((unsigned)track > 12 || cleared) return -1000;
  for (s = 0; s < 64; s++) has |= !(sc_te_locks[88 * s + 2 * (id - 22)] & 0x80);
  return sc_te_room - !has;
}
void sc_edit_start(int room, int moved) {               /* a track with no locks; room: the rows free; moved: another pattern */
  memset(sc_te_data, 0, sizeof sc_te_data);
  memset(sc_te_locks, 0xff, sizeof sc_te_locks);
  sc_te_room = room; sc_te_moved = moved; sc_te_track = -1; sc_te_puts = 0;
}
uint8_t *sc_edit_data(void) { return sc_te_data; }
uint8_t *sc_edit_locks(void) { return sc_te_locks; }
int sc_edit(int what) { return what == 0 ? sc_te_puts : what == 1 ? sc_te_track : sc_te_open; }

/* core-ar2 0.15's looks and 0.38's texts, as core asks them: knob k (knobs[]' index), value 8.8 */
int sc_look(int m, int k) {
  const struct core_machine *e = sc_entries[m];
  return (e->flags & CORE_MACHINE_LOOKS) && e->looks ? e->looks[k].look : -1;
}
static char sc_buf[16];
const char *sc_text(int m, int k, int value) {
  const struct core_machine *e = sc_entries[m];
  if (!(e->flags & CORE_MACHINE_FNS) || !e->fns || !e->fns->text) return 0;
  sc_buf[0] = 0;
  return e->fns->text(k, value, sc_buf) == 1 ? sc_buf : 0;
}

/* --- sendfx.c ------------------------------------------------------------------------------------------------------- */
int core_param_handle(unsigned field) { return (int)(field & 0xff) + 1; }
static int sc_locks_now[SFX_HOST_FIELDS];               /* the playing trig's lock + 1, 0 none */
void core_param_values(int track, const int *handles, int n, unsigned flags, int *out) {
  int k;
  (void)flags;
  for (k = 0; k < n; k++) {
    int f = handles[k] - 1;
    out[k] = track != 12 ? CORE_PARAM_NONE : (sc_locks_now[f] ? sc_locks_now[f] - 1 : sc_fields[f]) << 8;
  }
}
void sc_field_lock(int f, int v) { sc_locks_now[f] = v + 1; }
int sc_field(int f) { return sc_fields[f]; }
void sc_field_set(int f, int v) { sc_fields[f] = (uint8_t)v; }
static const int16_t *sc_old;                           /* [8][64]: the old rows of codes 42..49 */
static int16_t sc_put_rows[SFX_HOST_FIELDS][64];
static int sc_puts;
void sc_old_rows(const int16_t *rows) { sc_old = rows; sc_puts = 0; }
int core_pattern_old_locks(void *pattern, int track, int code, short *out) {
  int k, n = 0;
  (void)pattern;
  if (track != 12 || code < 42 || code > 49 || !sc_old) return 0;
  for (k = 0; k < 64; k++) n += (out[k] = sc_old[64 * (code - 42) + k]) >= 0;
  return n;
}
int core_pattern_locks_put(void *pattern, int track, unsigned field, const short *v) {
  (void)pattern;
  if (track != 12) return -1;
  memcpy(sc_put_rows[field & 0xff], v, sizeof sc_put_rows[0]);
  sc_puts++;
  return 1;
}
int sc_put_count(void) { return sc_puts; }
int sc_put_at(int f, int step) { return sc_put_rows[f][step]; }

int sc_page_id(int p, int knob) {
  return (p == 0 ? &sfx_page_1 : &sfx_page_2)->ids[knob];
}
const char *sc_page_name(int p) { return p == 0 ? sfx_page_1.name : sfx_page_2.name; }
int sc_page_view(int p) { return p == 0 ? sfx_view_1.view : sfx_view_2.view; }
extern const struct core_view_page xr_send_view;        /* expander-core's AMPLITUDE 2 */
int sc_sends_shown(void) { return xr_send_view.shown(0); }
int sc_knob_value(int id) { int32_t v = -1; return sfx_params.get(id, &v) ? v : -1; }
int sc_turn_knob(int id, int delta) { return sfx_params.delta(0, id, delta, 0); }
const char *sc_knob_text(int id, int value) {
  struct core_text t = { 0, id, value, sc_buf };
  sc_buf[0] = 0;
  return sfx_params.text(&t) == CORE_TEXT_DONE ? sc_buf : 0;
}
const char *sc_face_label(int id) { return sfx_faces.face(id, 0)->label; }
int sc_face_look(int id) { return sfx_faces.face(id, 0)->look; }
int sc_face_max(int id) { return sfx_faces.face(id, 0)->max; }
int sc_scale(int id, int v, int back) { return back ? sfx_scale.unshow(id, v) : sfx_scale.show(id, v); }
int sc_no_lock(int id) {                                /* the mod's own entry has it, and gives no lock */
  const struct core_param_lock *l = &sfx_locks_own;
  return id >= l->first && id <= l->last && !l->get && !l->turn && !l->set && !l->clear;
}
int sc_sfx(int s, int what) { return what == 0 ? sfx[s].inst : sc_reqs[SFX_REQ + s].st; }
int sc_ret_inst(void) { return xr_return(); }
void sc_fxin(int32_t gd_pre, int32_t gr_pre, int32_t gd_post, int32_t gr_post, const int32_t *d, const int32_t *r,
             int32_t *frames) {
  sc_gain[0] = gd_pre; sc_gain[1] = gr_pre; sc_gain[2] = gd_post; sc_gain[3] = gr_post;
  memcpy(sc_delay, d, sizeof sc_delay);
  memcpy(sc_reverb, r, sizeof sc_reverb);
  sfx_ob_send(frames, 32);
}

/* --- play.c: the clock, the patterns and the Rytm's MIDI OUT as the test sets them ------------------------------------- */
static int sc_now = -1, sc_next = -1, sc_shown, sc_step[13], sc_din_n;
static uint8_t sc_din_b[4096];
int core_pattern_now(void) { return sc_now; }
int core_pattern_next(void) { return sc_next; }
int core_current_pattern(void) { return sc_shown; }
int core_current_kit(void) { return 0; }                /* (fc_live is only given kit 0) */
static uint8_t sc_spd[13] = { 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2 };
void sc_speed(int t, int s) { sc_spd[t] = (uint8_t)s; }
int core_track_speed(int t) { return sc_spd[t]; }
int core_track_step(int t) { return sc_step[t]; }
static int sc_len = 16;
void sc_length(int n) { sc_len = n; }
int core_track_length(int t) { (void)t; return sc_len; }
void *core_pattern_item(int p) { return (char *)core_current_pattern_item() + (p - sc_shown); }
static int sc_keep_n, sc_keep[2];         /* core_ext_keep: how often, the last one's scope and item (pattern p, -1 the kit) */
void core_ext_keep(unsigned scope, void *item) {
  sc_keep_n++;
  sc_keep[0] = (int)scope;
  sc_keep[1] = item == core_current_kit_item() ? -1 : (int)((char *)item - (char *)core_pattern_item(0));
}
int sc_kept(int k) { return k < 0 ? sc_keep_n : sc_keep[k]; }
int sc_dump(const uint8_t *d, int len) { return pl_dump_in(d, len, 0); }
int core_midi_din_try_send(int len, const unsigned char *msg) {
  if (sc_din_n + len > (int)sizeof sc_din_b) return 0;
  memcpy(sc_din_b + sc_din_n, msg, (size_t)len);
  sc_din_n += len;
  return 1;
}
int sc_din(int k) { return k < sc_din_n ? sc_din_b[k] : -1; }
void fc_live(int kit, int pattern, int sounds);
void sc_patterns(int now, int next, int shown) { sc_now = now; sc_next = next; sc_shown = shown; fc_live(0, shown, 1); }
void sc_track_at(int t, int step) { sc_step[t] = step; }
/* a tick of the clock: the tracks at a step (steps), each now at step `step` */
void sc_clock(unsigned steps, int step) {
  int t;
  for (t = 0; t < 13; t++) if (step >= 0 && steps >> t & 1) sc_step[t] = step;   /* -1: as sc_track_at set them */
  if (steps) pl_step(steps, steps);
  pl_clock();
}
void sc_block(uint16_t *words, int lfo) {               /* a block: stock's words, its LFO's move, what stock then plays */
  int k;
  memcpy(sc_words, words, sizeof sc_words);
  sc_param_block(1);
  for (k = 0; k < 13 * 42; k++) sc_words[k / 42][k % 42] = (uint16_t)(sc_words[k / 42][k % 42] + lfo);
  sc_param_block(0);
  memcpy(words, sc_words, sizeof sc_words);
}
/* the same with params.c's part: n blocks of the stand-in's clock, each rebuilt from `base` (8.8) as stock does, its LFO
 * adding lfo; eff what the voices then read */
static int sc_low[13 * 42];                             /* the words as the LFO pass saw them */
void sc_param_blocks(int n, const uint16_t *base, int lfo, uint16_t *eff) {
  void fc_blocks(int n);
  int k, v;
  while (n-- > 0) {
    for (k = 0; k < 13 * 42; k++) {
      sc_words[k / 42][k % 42] = base[k];
      sc_base[26 + k] = (uint32_t)base[k] << 16;
    }
    pl_words(1);
    memcpy(sc_eff + 26, sc_words, sizeof sc_words);
    prm_block(1);
    memcpy(sc_words, sc_eff + 26, sizeof sc_words);
    for (k = 0; k < 13 * 42; k++) {
      v = sc_low[k] = sc_words[k / 42][k % 42];
      sc_words[k / 42][k % 42] = (uint16_t)(k % 42 > 8 ? v + lfo : v);
    }
    pl_words(0);
    memcpy(sc_eff + 26, sc_words, sizeof sc_words);
    prm_block(0);
    fc_blocks(1);
  }
  memcpy(eff, sc_eff + 26, sizeof sc_words);
}
int sc_lfo_saw(int t, int w) { return sc_low[42 * t + w]; }
int sc_prm(int what) { return what == 0 ? prm.used : what == 1 ? hot.awake : what == 2 ? prm.parts : what == 3 ? sc_scene_set : what == 4 ? sc_perf_set[0] : what == 5 ? sc_perf_set[1] : sc_perf_sets; }
int sc_kit_event(int kit, int how) { md_kit(kit, how); return md.anew; }
void sc_scene(int on, const uint16_t *g) { sc_scene_on = (uint32_t)on; memcpy(sc_scene_g, g, sizeof sc_scene_g); }
void sc_mod_route(int t, int k, int amount, int g) { sc_mods[t][k] = (uint32_t)(amount & 0xffff) << 16 | (uint32_t)g; }
void sc_source(int t, int vel, int touch, int accent) { sc_vel[t] = (uint16_t)vel; sc_touch[t] = (int16_t)touch; sc_flags[t] = accent ? 8 : 0; }
int sc_trig_vel(int t, int vel) { return prm_trig_vel(t, vel); }
void sc_frame(uint32_t *frame) { pl_frame(frame); }
void sc_voice(int v, int t, int vel) { sc_owner[v] = (uint8_t)t; if (t < 12) sc_vel[t] = (uint16_t)vel; }
int sc_velocity(int t) { return sc_vel[t]; }
uint8_t *sc_pattern_bytes(void) { return sc_pattern; }
uint8_t *sc_second_pattern(int p) { sc_second = p; return sc_pattern2; }
void sc_solos(int m) { sc_solo[0] = (uint8_t)(m >> 8); sc_solo[1] = (uint8_t)m; }
void sc_mode(int mode, int on) { pl_mode((uint32_t)mode, 0, (uint32_t)on); }
void sc_fill(int down) {
  uint32_t ev[6] = { 0, 0, 0, PL_FILL_KEY, down ? KEY_PRESS : KEY_RELEASE, 0 };
  pl_key(0, ev);
}
int sc_clip(int pre, int kind, int op, int track, int undo) {
  struct core_clip c = { (uint8_t)kind, (uint8_t)op, (uint8_t)track, 0xff, (uint8_t)undo, 0 };
  return pl_clip((uint32_t)pre, &c);
}
int sc_play(int what) {
  return what == 0 ? hot.on : what == 1 ? pl.inst : what == 2 ? (int)sc_xr.taken : what == 3 ? pl.pinned : pl.silent;
}
/* modulation.c: its service's instance, and a console line to it */
int sc_md(void) { return md.inst; }
int sc_display(void) { return dsp.inst; }
int sc_md_page(void) { return md_page.in ? xb_page_on_top(&md_page) ? 2 : 1 : 0; }
/* the QUICK PERF knob as stock has it, then n blocks */
void sc_qp(unsigned pos, unsigned stamp, unsigned muted, int n) {
  sc_qp_pos = pos; sc_qp_stamp = stamp; sc_qp_muted = muted;
  while (n-- > 0) { sc_param_block(1); sc_param_block(0); }
}
/* a block in which the tracks of `mask` trig, then one in which none does */
void sc_md_trig(unsigned mask) {
  int t;
  for (t = 0; t < 12; t++) fc_trig_state[t] = (int32_t)(mask >> t & 1);
  sc_param_block(1); sc_param_block(0);
  for (t = 0; t < 12; t++) fc_trig_state[t] = 0;
  sc_param_block(1); sc_param_block(0);
}
int sc_md_notes(void) { return hot.notes; }
int sc_md_send(const uint8_t *d, int n) { return md_send(d, n); }
int sc_md_line(const char *text) {
  uint8_t d[66] = { 0x60, 1 }, out[100];
  int n = 2;
  while (*text && n < 66) d[n++] = (uint8_t)*text++;
  struct xw_box_msg m = { md.inst, XW_NONE14, d, (uint16_t)n };
  return xl_send(&xb_link, out, xw_enc_box_msg(out, sizeof out, &m));
}
/* scene_lock.c: a knob of a page of the Rytm's turned (delta 8.8) or pushed, whose parameter `id` has word `code` and the value
 * `v` in the kit: 1 the mod took it. Then the header's line as a frame shows it */
int sc_page_turn(int id, int code, int v, int delta) {
  if (id > 0 && id < 1024) sc_codes[id] = code + 1;
  sc_view_value = v;
  int32_t ev[6] = { 0, 0, 0, 0, delta / 256, 0 };
  sc_knob_id = id;
  if (sl_enc(0, ev)) return 1;
  return id > PARAM_STOCK_LAST ? 0 : sl_turn(0, id, delta, 0);   /* a mod's own: its core_params entry's */
}
int sc_push(int id, int code, int knob, int flags) {
  if (id > 0 && id < 1024) sc_codes[id] = code + 1;
  return sl_push(0, id, knob, 0x70 + knob, (uint32_t)flags, 0) || st_push(0, id, knob, 0x70 + knob, (uint32_t)flags, 0);
}
int sc_push_held(int id, int knob, int held) { return st_push(0, id, knob, 0x70 + knob, KEY_PRESS, (uint32_t)held); }
int sc_picture(void) { return !xb_picture_is_open(&sv_pic) ? 0 : xb_picture_shows(&sv_pic) ? 2 : 1; }
const char *sc_frame_line(const char *say) {             /* say: a line for the header. What a whole frame has there, the picture on it */
  static uint8_t out[1024];
  extern void fc_draw(uint8_t *out, int under);
  sl_say(say);
  sc_line[0] = 0;
  fc_draw(out, 0);
  return sc_line;
}
const char *sc_header(void) { sc_line[0] = 0; sl_draw(0, 0); return sc_line; }
int sc_frames_asked(void) { return sc_redraws; }
int sc_track_voices(int t) { return sc_xr.voices[t]; }

/* --- play_pages.c: keys and turns through the mod's handler, then the screen stack's, as the box runs them; 1 taken ------- */
int fc_key(uint32_t code, uint32_t down);
int fc_enc(int32_t idx, int32_t delta);
int sc_key(int code, int down) {
  uint32_t ev[6] = { 0, 0, 0, (uint32_t)code, down ? KEY_PRESS : KEY_RELEASE, 0 };
  um_key(0, ev);
  if (bl_key(0, ev) || sl_key(0, ev)) return 1;
  usr_key(0, ev);
  return pl_key(0, ev) ? 1 : fc_key((uint32_t)code, (uint32_t)down) ? 2 : 0;
}
int sc_key_again(int code) {                            /* it repeats while it is held */
  uint32_t ev[6] = { 0, 0, 0, (uint32_t)code, KEY_PRESS | KEY_REPEAT, 0 };
  return bl_key(0, ev) || sl_key(0, ev) || pl_key(0, ev);
}
int sc_enc(int i, int d) {
  int32_t ev[6] = { 0, 0, 0, i, d, 0 };
  return bl_enc(0, ev) || pl_enc(0, ev) ? 1 : fc_enc(i, d) ? 2 : 0;
}
int sc_led(int led) {                                   /* the colour the mod shows on it now, -1 stock's */
  int k;
  for (k = 0; k < 128; k++) sc_leds[k] = -1;
  pl_leds();
  rec_leds();
  md_leds();
  sl_leds();
  for (k = 0; k < 193; k++) um_panel[k] = k == 100 ? 55 : -1;
  um_leds();
  return sc_leds[led];
}
/* the TRACK menu: core builds the mod's row, and YES on it. A popup's text, "closed" once the menu closed itself, or nothing */
static const char *sc_menu_did;
static const char *sc_popup_text = "";
static void pp_popup(void *menu, const char *text) { if (menu) sc_menu_did = text; }
static void pp_popup_on(void *ctrl, const char *text) { (void)ctrl; sc_popup_text = text; }
const char *sc_popup(void) { const char *t = sc_popup_text; sc_popup_text = ""; return t; }   /* the last one since the last call */
static void sc_menu_close(void *menu) { if (menu) sc_menu_did = "closed"; }
const char *sc_track_menu(void) {
  extern int fc_settings_rows(void);
  static void (*vt[33])(void *) = { [32] = sc_menu_close };
  static void *menu[26] = { (void *)vt }, *row[1] = { menu };
  static int at = -1;
  if (at < 0) { at = fc_settings_rows(); if (pl_track_row(menu) || fc_settings_rows() != at + 1) return "no row"; }
  sc_menu_did = "";
  pp_poly_pick(row);
  return sc_menu_did;
}
int sc_page_in(void) { return pl_page.in ? xb_page_on_top(&pl_page) ? 2 : 1 : 0; }

/* --- midi.c: a block of voice v playing track t; words are the sound's 9..24 ------------------------------------------- */
void sc_midi(int v, int t, int note, int vel, int seq, int rel, const uint16_t *words) {
  extern void fc_seq_trig(int on);
  uint16_t b[MI_P];
  memcpy(b, words, sizeof b);
  sc_owner[v] = (uint8_t)t;
  fc_seq_trig(seq);
  sc_v_trig = vel > 0; sc_v_vel = vel; sc_v_rel = rel;
  mi_engine(v, 0, b, note << 16);
  sc_v_trig = sc_v_rel = 0;
}
void sc_blocks_midi(int n) { while (n-- > 0) mi_give(); }   /* as pl_words does each block */
volatile uint8_t core_sample_skip_want, core_fx_skip_want, core_ui_skip_want;         /* core-ar2 sample.s, fx.s, cast.s */
int sc_muted(int v) { int m = core_sample_mute[v]; core_sample_mute[v] = 0; return m; }
/* the sample list, open for a track on a slot: NO puts the slot back */
static struct { int track, slot; } sc_slist = { -1, 0 };
void sc_list_open(int t, int slot) { sc_slist.track = t; sc_slist.slot = slot; }
int sc_list_track(void) { return sc_slist.track; }
int core_sample_list_close(int32_t t, int32_t put_back) {
  if (sc_slist.track != t || t < 0) return 0;
  sc_slist.track = -1;
  if (put_back) core_param_set(t, 19, sc_slist.slot << 8, 1);
  return 1;
}
/* a set reaches the sound's own words later (here never): only this gives it */
int core_param_word(int32_t t, int32_t i) { return core_param_value(t, (unsigned)i) & 0xffff; }
static void sc_first_default(int t, int m) {            /* and stock's defaults: P1's, for a machine whose face has it */
  const struct core_knob_face *f;
  int k;
  for (k = 0; k < SC_NMACH; k++)
    if (SC_SLOT(k) == m && sc_entries[k] && sc_entries[k]->fns && sc_entries[k]->fns->face && (f = sc_entries[k]->fns->face(1, 0)) != 0)
      core_param_set(t, 10, f->def, 0);
}
void sc_set_machine(int t, int m) {                     /* stock's setter with its event */
  sc_kit_sounds[t] = (uint8_t *)core_current_kit_item() + 42 + 152 * t;
  mi_machine(1, 0, m, t);
  usr_machine(1, 0, m, t);
  fc_machine(t, m);
  sc_first_default(t, m);
  mi_machine(0, 0, m, t);
  usr_machine(0, 0, m, t);
  jn_machine(0, 0, m, t);
}
void *sc_track_sound(int t) { return (uint8_t *)core_current_kit_item() + 42 + 152 * t; }
const char *sc_midi_text(int smpl, int k, int value) {
  static char buf[16];
  struct core_text c = { 0, MI_REC + k, value, buf };
  buf[0] = 0;
  return (smpl ? mi_text(&c) : mi_src_text(k, value, buf)) ? buf : "";
}
/* the record on knob k of stock's page (4 or 5) as this mod gives it, 0 where stock's stays; whether id keeps its list */
int sc_midi_knob(int page, int k) {
  const struct core_page *p = (page == mi_page.page ? mi_page : mi_page2).info(page);
  return p ? p->ids[k] : 0;
}
int sc_midi_no_list(int id) { return mi_no_list(id); }
const char *sc_midi_face(int k) { const struct core_knob_face *f = mi_face(MI_REC + k, 0); return f ? f->label : ""; }

/* --- samples.c --- */
int sc_fine(int id) { return sc_fine_flag[id]; }
void sc_told_again(void) { smp_src_again(); }
int sc_src_id(int m, int k) { return sc_src_ids[m][k]; }
int sc_smpl_id(int page, int k) {                       /* knob k of SMPL page 4 or 5, -1 where stock's page stays */
  const struct core_page *p = (page == sm_page.page ? sm_page : sm_page2).info(page);
  return p ? p->ids[k] : -1;
}
/* record id's label for a sound (0: the current track's), its look, range and default; a destination list's with dst */
const char *sc_smpl_label(int id, void *sound, int dst) {
  const struct core_knob_face *f;
  core_face_dst = dst;
  f = sm_faces.face(id, sound);
  core_face_dst = 0;
  return f ? f->label : 0;
}
int sc_mach_face(int m, int k, int what) {              /* the machine's own face of knobs[k]: its range */
  const struct core_knob_face *f = sc_entries[m]->fns->face ? sc_entries[m]->fns->face(k, 0) : 0;
  return !f ? -1 : what ? f->max : f->min;
}
const char *sc_mach_face_text(int m, int k, int name) { /* its label or long name for the current track's sound */
  const struct core_knob_face *f = sc_entries[m]->fns->face(k, 0);
  return !f ? 0 : name ? f->name : f->label;              /* 0: the entry's own */
}
/* the machine's knobs[k] as its entry has them: the long name; its default, look and flags; value's text, 0 for the look's own */
const char *sc_mach_name(int m, int k) { return sc_entries[m]->knobs[k].name; }
int sc_mach_knob(int m, int k, int what) {
  const struct core_machine *e = sc_entries[m];
  return what == 0 ? e->knobs[k].def : what == 1 ? e->looks[k].look : what == 2 ? e->knobs[k].centred : e->knobs[k].max;
}
const char *sc_mach_text(int m, int k, int value) {
  static char buf[16];
  buf[0] = 0;
  return sc_entries[m]->fns && sc_entries[m]->fns->text && sc_entries[m]->fns->text(k, value, buf) ? buf : 0;
}
const char *sc_smpl_name(int id) { const struct core_knob_face *f = sm_faces.face(id, 0); return f ? f->name : 0; }
int sc_smpl_face(int id, int what) {
  const struct core_knob_face *f = sm_faces.face(id, 0);
  return !f ? -1 : what == 0 ? f->look : what == 1 ? f->max : what == 2 ? f->def : f->min;
}
const char *sc_smpl_text(int id, int value) {
  static char buf[16];
  struct core_text c = { 0, id, value, buf };
  buf[0] = 0;
  return sm_params.text(&c) == CORE_TEXT_DONE ? buf : 0;
}
int sc_samples(void) { return sc_decl.samples; }
int sc_lib_inv(void) { return sc_reqs[LIB_REQ].inv ? sc_reqs[LIB_REQ].inv[0] : 0; }

/* --- users.c ---------------------------------------------------------------------------------------------------------- */
int sc_library(void) { return lib.inst; }
/* browse.c: the folder as core-ar2 asks for it, and what the browser was told to read again */
static int sc_refills, sc_refilled;
void core_drive_refill(const struct core_drive_folder *f, int32_t folder) { if (f == &bw_folder) { sc_refills++; sc_refilled = folder; } }
static const char *sc_say;
void core_drive_say(const char *text) { sc_say = text; }
const char *sc_drive_said(void) { const char *s = sc_say; sc_say = 0; return s; }   /* since the last call */
int sc_drive_refills(int last) { return last ? sc_refilled : sc_refills; }
const char *sc_drive_name(void) { return bw_folder.name; }
int sc_drive_list(int folder) { return bw_folder.list((uint32_t)folder); }
int sc_drive_parent(int folder) { return bw_folder.parent((uint32_t)folder); }
int sc_drive_load(int folder, int i) { return bw_folder.load((uint32_t)folder, (uint32_t)i); }
const char *sc_drive_entry(int folder, int i, uint32_t *size, int *to) {   /* 0: none */
  struct core_drive_entry e = { 0, 0, -1 };
  if (bw_folder.entry((uint32_t)folder, (uint32_t)i, &e)) return 0;
  *size = e.size;
  *to = e.folder;
  return e.name;
}
void sc_no_heap(int on) { sc_heap_out = on; }
int sc_tag(int t) { return (int)USR_TAG(USR_KIT_SOUND(core_current_kit_item(), t)); }
void sc_tag_set(int t, int v) { USR_TAG_SET(USR_KIT_SOUND(core_current_kit_item(), t), v); }
void sc_heard_sound(int t, int machine, int tag) { sc_heard[t][104] = (uint8_t)machine; USR_TAG_SET(sc_heard[t], tag); }
void sc_pool_sound(int i, int machine, int tag) { sc_pool[i][104] = (uint8_t)machine; USR_TAG_SET(sc_pool[i], tag); }
int sc_page2(int t, int set) {                          /* whose the track's sample words are; set: as a saved sound has it, -1 none */
  uint8_t *snd = USR_KIT_SOUND(core_current_kit_item(), t);
  if (set >= 0) USR_PAGE2_SET(snd, set);
  return (int)USR_PAGE2(snd);
}
int sc_nparam(int m) { return sc_machines[m].nparam; }
void sc_fresh(int t) { uint8_t *snd = USR_KIT_SOUND(core_current_kit_item(), t); mi_fresh(snd, snd[SC_LIVE_MACHINE]); }   /* CLEAR TRACK SOUND */
int sc_live_word(int t, int i) { return *(uint16_t *)(USR_KIT_SOUND(core_current_kit_item(), t) + SC_LIVE_WORD(i)); }
int sc_user_item(int k) { return usr_item(k)->state; }
int sc_label_is(int m, const char *s) { return !strcmp(sc_machines[m].label, s); }

/* --- recorder.c ------------------------------------------------------------------------------------------------------- */
int sc_rec(void) { return rec.inst; }
int sc_rec_page(void) { return rec_page.in ? xb_page_on_top(&rec_page) ? 2 : 1 : 0; }

/* --- trackout.c ----------------------------------------------------------------------------------------------------- */
int sc_out(int f, int voice) { return *sc_out_at(0, (unsigned)f, voice); }
void sc_out_set(int f, int voice, int v) { *sc_out_at(0, (unsigned)f, voice) = (uint8_t)v; sc_out_handle[sc_ui] = ++sc_out_next; }
void sc_out_kit(int kit, int f, int voice, int v) { *sc_out_at(&sc_kits[kit], (unsigned)f, voice) = (uint8_t)v; sc_out_handle[kit] = ++sc_out_next; }
/* inside its record, with nobody told: what a project's load leaves where a handle comes to mean another record */
void sc_out_inside(int kit, int f, int voice, int v) { *sc_out_at(&sc_kits[kit], (unsigned)f, voice) = (uint8_t)v; }
/* a bundle's 32 values of a kit, taken as Library's message has them */
void sc_out_carry(int kit, uint8_t *v, int set) { trk_carry(&sc_kits[kit], v, set); }
unsigned sc_out_nreads(void) { return sc_out_reads; }
void sc_return_goes(int gone) { sc_return_gone = gone; }
void sc_ui_kit(int kit) { sc_ui = kit; }
int sc_edited(void) { return sc_edits; }
int sc_trk(int t, int what) { return what == 0 ? trk[t].inst : what == 1 ? (uint16_t)trk[t].member : what == 2 ? trk[t].group : trk[t].out; }
int sc_page_top(void) { return xb_page_on_top(&trk_page); }
int sc_ins(int t, int what) { return what == 2 ? ins_part[t].item - sc_decl.first : what ? ins_t[t].dropped : ins_t[t].inst; }
int sc_mst(int what) { return what == 0 ? mst.inst : what == 1 ? mst.dropped : what == 2 ? mst.open : mst_part.item - sc_decl.first; }
int sc_bus(void) { return bus.inst; }
int sc_ext(int what) { return what == 0 ? ext.port : what == 1 ? EXT_ROUTE : SC_NROUTES; }
int sc_sfx_item(int s) { return sfx_part[s].item == sc_decl.first + SC_ITEMS_SEND_FX_INS; }
/* the machine entry core-ar2 reads: its slot, its flags, or whether knob k (LEV's index first) is named */
int sc_midi_entry(int what) {
  const struct core_machine *m = &sc_machine_midi;
  return what < 8 ? m->knobs[what].name != 0 : what == 8 ? m->slot : m->flags;
}

/* to Library, as its page's commands come from the box ('P' 'C') */
int sc_to_library(const uint8_t *d, int n) {
  uint8_t out[400];
  struct xw_box_msg m = { lib.inst, XW_NONE14, d, (uint16_t)n };
  return lib.inst != XW_NONE14 && xl_send(&xb_link, out, xw_enc_box_msg(out, sizeof out, &m));
}
int sc_track_machine(int t) { return sm_machine(USR_AUDIO_SOUND(t)); }

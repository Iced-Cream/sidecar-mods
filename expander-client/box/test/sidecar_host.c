/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The client mod on a PC, for test_client.py: sidecar.c as the box builds it, with slots named here (35 + i, as
 * the linker would give them by count with nothing else linked), the item table filled by the test, the two
 * collections the linker would make, and reads of the mod's tables. */
#include <string.h>
#define SC_PAYLOAD 0x5c1d0001u
static int sc_marks;
#define SC_MARK(live) ((void)(live), sc_marks++)
#include "../sidecar.c"

struct xb_item sc_items[SC_ITEMS_COUNT];
struct xb_decl *const xb_decls[] = { &sc_decl, 0 };
struct xr_mod *const xr_mods[] = { &sc_xr, 0 };
const struct core_machine *const sc_entries[SC_NMACH] = { &sc_machine_plaits, &sc_machine_juno,
  &sc_machine_daisysp, &sc_machine_fm, &sc_machine_md, &sc_machine_wavetable };

void sc_setup(int i, const uint8_t *hash, uint32_t size, uint32_t at, const char *label) {
  struct xb_item *it = &sc_items[i];
  it->kind = XW_KIND_BLOB;
  memcpy(it->hash, hash, 32);
  it->size = size;
  it->version = 1;
  it->label.len = (uint8_t)strlen(label);
  memcpy(it->label.s, label, it->label.len);
  it->at = at;
}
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

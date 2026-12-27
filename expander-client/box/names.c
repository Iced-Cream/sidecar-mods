/* SPDX-License-Identifier: GPL-3.0-or-later
 * names.c - included by users.c: which of core's records belong to which pattern and kit. The runtime keys a
 * pattern's and a kit's records by core's handle for it, and only the box knows whose handle that is. Library asks for them
 * when a project bundle is written or read, eight at a time:
 *   'I' 'G' kind, from, make low 4 bits, make high 4 bits     kind 0 patterns, 1 kits; from 0..120; make: a bit for each of the
 *                                       eight that is to have a handle of its own from now on, because records come for it
 *   'I' 'N' kind, from, 8 times u14     the handles, low 7 bits first, 0x3FFF for one that has none
 * One made here is told to the runtime by the box layer first (a GIVEN, or a SPLIT of one it shared), so the answer waits
 * for that: what is written under a handle before its GIVEN would be dropped. Eight at once is half of what the link holds
 * of those.
 *   'I' 'K' kit                         what the kit itself has of 0.5.3's INSERT settings, which a bundle carries as one file
 *   'I' 'K' kit, 36 values              ... and what it is to have
 *   'I' 'K' kit, 36 values              the answer to both, as the kit has them now: OUT LEV PAN WID of V1..V8 in upstream's order
 *                                       (ins_voice), then BASE and WID of bus 1 and 2. The rest is in Modulation's records */

#define NM_EACH 8
#define NM_WAIT 3                                       /* ticks from a make to the answer, as play.c's name_wait */
#ifndef NM_KIT
#define NM_KIT(k) core_kit_item(k)
#endif
#ifndef NM_KIT_DATA
#define NM_KIT_DATA(k) core_kit_item(k)
#endif

static struct {
  uint8_t due, kind, from, make, wait;
  uint8_t kit;                                          /* 'I' 'K' to answer: the kit's number + 1 */
} nm;
static void trk_carry(void *kit, uint8_t *v, int set);  /* trackout.c */
static void sfx_carry(void *kit, uint8_t *v, int set);  /* sendfx.c */
#define NM_OUTS 32
#define NM_VALUES (NM_OUTS + 4)

static void nm_msg(const uint8_t *b, int n) {           /* Library's message, unpacked */
  if (n != 6 || b[2] > 1 || b[3] > 128 - NM_EACH) return;
  nm.due = 1;
  nm.wait = 0;
  nm.kind = b[2];
  nm.from = b[3];
  nm.make = (uint8_t)((b[4] & 15) | (b[5] & 15) << 4);
}
static void nm_kit_msg(uint8_t *b, int n) {
  void *kit = b[2] < 128 ? NM_KIT_DATA(b[2]) : 0;
  if (!kit || (n != 3 && n != 3 + NM_VALUES)) return;
  if (n > 3) {
    trk_carry(kit, b + 3, 1);
    sfx_carry(kit, b + 3 + NM_OUTS, 1);
    core_project_edited();
  }
  nm.kit = (uint8_t)(b[2] + 1);
}
static void nm_kit_tick(void) {
  uint8_t m[3 + NM_VALUES];
  void *kit = nm.kit ? NM_KIT_DATA(nm.kit - 1) : 0;
  if (!kit) return;
  m[0] = 'I', m[1] = 'K', m[2] = (uint8_t)(nm.kit - 1);
  trk_carry(kit, m + 3, 0);
  sfx_carry(kit, m + 3 + NM_OUTS, 0);
  if (usr_send(m, sizeof m)) nm.kit = 0;
}
/* The pattern and the kit on the screen are the box layer's to name (LIVE): made by it, and told before it says them */
static int nm_shown(int i) { return i == (nm.kind ? core_current_kit() : core_current_pattern()); }
static unsigned nm_handle(int i, int make) {
  void *item = nm.kind ? NM_KIT(i) : core_pattern_item(i);
  return item ? core_ext_handle(nm.kind ? STORE_KIT : STORE_PATTERN, item, make) : 0;
}
static void nm_tick(void) {
  uint8_t m[4 + 2 * NM_EACH];
  int k;
  nm_kit_tick();
  if (!nm.due) return;
  if (nm.make) {
    for (k = 0; k < NM_EACH; k++) {
      if (nm.make >> k & 1 && !nm_shown(nm.from + k)) nm_handle(nm.from + k, 1);
    }
    nm.make = 0;
    nm.wait = NM_WAIT;
    return;
  }
  if (nm.wait && --nm.wait) return;
  m[0] = 'I'; m[1] = 'N'; m[2] = nm.kind; m[3] = nm.from;
  for (k = 0; k < NM_EACH; k++) {
    unsigned h = nm_handle(nm.from + k, 0);
    if (!h || h >= XW_NONE14) h = XW_NONE14;
    m[4 + 2 * k] = (uint8_t)(h & 0x7f);
    m[5 + 2 * k] = (uint8_t)(h >> 7);
  }
  if (usr_send(m, sizeof m)) nm.due = 0;
}

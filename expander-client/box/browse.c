/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/browse.c - the Expander's card in the Rytm's own sample browser (port plan WP5.3), included by sidecar.c after users.c.
 *
 * Replaces, for the expander, sidecar-mods a24720d mods/0023-teensy-drive: the folder SIDECAR in GLOBAL > SETTINGS > SAMPLES. That
 * patched stock's filesystem calls; here it is one of core-ar2's mod folders (analog-rytm-mk2/drive.h), which has no patch of
 * its own. The folder is read-only, and the +Drive's USB transfer does not see it.
 *
 *   - Library (services/library/box_browser.h, which has the messages) says what is in a folder. One folder is kept here, the one
 *     that shows: core-ar2 asks for it while the browser reads or draws, and must not wait, so a folder that is not here yet is
 *     empty until its listing is in, a moment later;
 *   - a folder looked at again after BW_VISIT is asked for again, with the sum of what is here: Library sends it only if it is
 *     another by now;
 *   - LOAD TO PROJ counts a file as loaded and passes it to Library, some a tick. Nothing goes into the Rytm's sample memory.
 *
 * All of this runs in the UI task.
 */
#include <analog-rytm-mk2/drive.h>

#define BW_MOST 512                                     /* Library's, a folder */
#define BW_LOADS 128
#define BW_PIECE 400                                    /* bytes of a message, Library's most */
#define BW_VISIT 40                                     /* ticks: 2 s */
#define BW_RETRY 60                                     /* ticks without an answer or its next piece: 3 s */
#define BW_SENDS 4                                      /* loads a tick */
#define BW_NONE 0xffffu
#ifndef SC_HOST
#define BW_NEW(n) (((uint32_t (*)(uint32_t))0x40082a40u)(n))    /* stock's operator new: the pointer comes in d0 */
#endif

struct bw_entry { uint32_t size; uint16_t id, check; char name[24]; };   /* id: bit 15 a folder's number, else Library's for the file */
struct bw_load { uint16_t folder, id, check; };
/* 18 KB, from stock's heap when the browser first shows the +Drive's root: too much of the RAM that mods share */
struct bw_mem { struct bw_entry e[BW_MOST]; struct bw_load q[BW_LOADS]; uint8_t b[BW_PIECE]; };

static struct {
  struct bw_mem *m;
  uint32_t sum;                                         /* of the folder that is here, or is coming in */
  uint32_t now, seen, asked;                            /* ticks: the clock; the folder was last looked at; the last message of its question */
  uint16_t inst;                                        /* the Library all of this is from */
  uint16_t folder, parent, n, got;                      /* got: entries in. The folder is here when have is set */
  uint16_t want;                                        /* the folder the browser looks at, BW_NONE none yet */
  uint8_t have, due, wait;                              /* due: the question is to be sent; wait: it was, and is not answered */
  uint8_t head, loads;                                  /* the queue */
} bw = { .inst = XW_NONE14, .folder = BW_NONE, .want = BW_NONE };

static int32_t bw_list(uint32_t folder);
static int32_t bw_entry(uint32_t folder, uint32_t i, struct core_drive_entry *e);
static int32_t bw_parent(uint32_t folder);
static int32_t bw_load(uint32_t folder, uint32_t i);
extern const struct core_drive_folder bw_folder;
const struct core_drive_folder bw_folder = { "SIDECAR", bw_list, bw_entry, bw_parent, bw_load };

static unsigned bw_16(const uint8_t *b) { return b[0] | (unsigned)b[1] << 8; }
static uint32_t bw_32(const uint8_t *b) { return bw_16(b) | (uint32_t)bw_16(b + 2) << 16; }
static void bw_put(uint8_t *b, unsigned v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); }

static int bw_open(void) { return sc_decl.on && xl_state(&xb_link) == XL_OPEN && lib.inst != XW_NONE14 && lib.inst == bw.inst; }
static int bw_here(uint32_t folder) { return bw.have && folder == bw.folder && lib.inst == bw.inst; }

static void bw_ask(void) {
  uint8_t d[8] = { 'P', 'D' };
  uint32_t sum = bw_here(bw.want) ? bw.sum : 0;
  if (!bw_open()) return;
  bw_put(d + 2, bw.want);
  bw_put(d + 4, sum & 0xffff);
  bw_put(d + 6, sum >> 16);
  if (!usr_send(d, 8)) return;
  bw.due = 0;
  bw.wait = 1;
  bw.asked = bw.now;
}

/* --- what core-ar2 asks ------------------------------------------------------------------------------------------------- */

static int32_t bw_list(uint32_t folder) {
  int again = bw.now - bw.seen > BW_VISIT;
  if (!bw.m) bw.m = (struct bw_mem *)(uintptr_t)BW_NEW(sizeof *bw.m);
  if (!bw.m) return -1;
  bw.seen = bw.now;
  if (folder != bw.want || (again && !bw.wait)) {
    bw.want = (uint16_t)folder;
    bw.due = 1;
    bw_ask();                                           /* now, or at a tick */
  }
  return bw_here(folder) ? bw.n : -1;
}
static int32_t bw_entry(uint32_t folder, uint32_t i, struct core_drive_entry *e) {
  const struct bw_entry *f;
  if (!bw_here(folder) || i >= bw.n) return 1;
  f = &bw.m->e[i];
  e->name = f->name;
  e->size = f->size;
  e->folder = f->id & 0x8000 ? f->id & 0x7fff : -1;
  return 0;
}
static int32_t bw_parent(uint32_t folder) {             /* not known yet: SIDECAR itself, until the listing is in */
  return !folder ? -1 : bw_here(folder) && bw.parent != BW_NONE ? bw.parent : 0;
}
static int32_t bw_load(uint32_t folder, uint32_t i) {
  struct bw_load *q;
  const struct bw_entry *f;
  if (!bw_here(folder) || i >= bw.n || !bw_open() || bw.loads == BW_LOADS) return 0;
  f = &bw.m->e[i];
  if (f->id & 0x8000) return 0;
  q = &bw.m->q[(bw.head + bw.loads++) % BW_LOADS];
  q->folder = bw.folder;
  q->id = f->id;
  q->check = f->check;
  return 1;
}

/* --- what Library says ------------------------------------------------------------------------------------------------------ */

/* 1: it was a piece of a folder */
static int bw_msg(uint16_t inst, const uint8_t *packed, int len) {
  const uint8_t *b;
  unsigned folder, total, first;
  int n, k, i;
  if (inst == XW_NONE14 || inst != lib.inst || len < 3 || packed[1] != 'P' || packed[2] != 'D' || (packed[0] & 3)) return 0;
  if (!bw.m || inst != bw.inst) return 1;
  b = bw.m->b;
  n = xw_unpack78(packed, len, bw.m->b, BW_PIECE);
  if (n < 14 || (folder = bw_16(b + 2)) != bw.want) return 1;
  total = bw_16(b + 8);
  first = bw_16(b + 12);
  if (total == BW_NONE) {                               /* what is here is right still */
    bw.wait = 0;
    if (!bw_here(folder)) bw.due = 1;
    return 1;
  }
  if (total > BW_MOST) return 1;
  if (!first) {
    bw.have = 0;
    bw.folder = (uint16_t)folder;
    bw.sum = bw_32(b + 4);
    bw.n = (uint16_t)total;
    bw.parent = (uint16_t)bw_16(b + 10);
    bw.got = 0;
  } else if (bw.have || folder != bw.folder || first != bw.got || bw_32(b + 4) != bw.sum) return 1;   /* a piece was lost: asked again */
  for (k = 14; k + 9 <= n && bw.got < bw.n; k += 9 + b[k + 8]) {
    struct bw_entry *e = &bw.m->e[bw.got];
    int z = b[k + 8];
    if (k + 9 + z > n) return 1;
    e->id = (uint16_t)bw_16(b + k);
    e->check = (uint16_t)bw_16(b + k + 2);
    e->size = bw_32(b + k + 4);
    for (i = 0; i < z && i < (int)sizeof e->name - 1; i++) e->name[i] = (char)b[k + 9 + i];
    e->name[i] = 0;
    bw.got++;
  }
  bw.asked = bw.now;
  if (bw.got < bw.n) return 1;
  bw.have = 1;
  bw.wait = 0;
  bw.seen = bw.now;                                     /* the browser reads it at once: no new visit */
  core_drive_refill(&bw_folder, (int32_t)folder);
  return 1;
}

/* --- the ticks -------------------------------------------------------------------------------------------------------------- */

void bw_tick(void *ctrl);
void bw_tick(void *ctrl) {
  int k;
  (void)ctrl;
  bw.now++;
  if (bw.inst != lib.inst) {                            /* another Library, or none: its numbers are its own */
    int had = bw.have;
    bw.inst = lib.inst;
    bw.have = bw.wait = bw.loads = 0;
    bw.due = bw.want != BW_NONE;
    if (had) core_drive_refill(&bw_folder, -1);
  }
  if (bw.wait && bw.now - bw.asked > BW_RETRY) bw.due = 1;
  if (bw.due) bw_ask();
  for (k = 0; k < BW_SENDS && bw.loads && bw_open(); k++) {
    const struct bw_load *q = &bw.m->q[bw.head];
    uint8_t d[8] = { 'P', 'L' };
    bw_put(d + 2, q->folder);
    bw_put(d + 4, q->id);
    bw_put(d + 6, q->check);
    if (!usr_send(d, 8)) return;
    bw.head = (uint8_t)((bw.head + 1) % BW_LOADS);
    bw.loads--;
  }
}

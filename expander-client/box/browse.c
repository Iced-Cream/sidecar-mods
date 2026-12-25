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
 *   - without the Expander the list stays. It may be another Library that comes back, with its own numbers for folders and
 *     files. So nothing is loaded from the old list, and a question has the folder's key, which is every Library's: the open
 *     folder is asked for again by itself, and what comes takes the old list's place. A folder that is gone comes as the
 *     first one;
 *   - a folder looked at again after BW_VISIT is asked for again, with the sum of what is here: Library sends it only if it is
 *     another by now;
 *   - LOAD TO PROJ counts a file as loaded and passes it to Library, some a tick. Nothing goes into the Rytm's sample memory.
 *
 * All of this runs in the UI task but bw_load, which stock's job calls from a task of its own: it only adds to the queue, and a
 * tick only takes from it.
 */
#include <analog-rytm-mk2/drive.h>

#define BW_MOST 512                                     /* Library's, a folder */
#define BW_LOADS 128                                    /* a power of two, 128 at most: the queue's ends count on */
#define BW_PIECE 400                                    /* bytes of a message, Library's most */
#define BW_VISIT 40                                     /* ticks: 2 s */
#define BW_RETRY 60                                     /* ticks without an answer or its next piece: 3 s */
#define BW_SENDS 4                                      /* loads a tick */
#define BW_NONE 0xffffu
#define BW_HEAD 18                                      /* bytes of a piece before its entries */
#ifndef SC_HOST
#define BW_NEW(n) (((uint32_t (*)(uint32_t))0x40082a40u)(n))    /* stock's operator new: the pointer comes in d0 */
#endif

struct bw_entry { uint32_t size; uint16_t id, check; char name[24]; };   /* id: bit 15 a folder's number, whose size is its key; else Library's for the file */
struct bw_load { uint16_t folder, id, check; };
/* 17,552 bytes, from stock's heap when SAMPLES first lists the +Drive's root. The heap has 34 KB less for it. Too much of the
   RAM that mods share */
struct bw_mem { struct bw_entry e[BW_MOST]; struct bw_load q[BW_LOADS]; uint8_t b[BW_PIECE]; };

static struct {
  struct bw_mem *m;
  uint32_t sum, key, up_key;                            /* of the folder that is here, or is coming in; up_key its parent's */
  uint32_t want_key;                                    /* the one of want, 0 not known */
  uint32_t now, seen, asked;                            /* ticks: the clock; the folder was last looked at; the last message of its question */
  uint16_t inst;                                        /* the Library all of this is from */
  uint16_t folder, parent, n, got;                      /* got: entries in. The folder is here when have is set */
  uint16_t want;                                        /* the folder the browser looks at, BW_NONE none yet */
  uint8_t old;                                          /* what is here is from a Library before this one */
  uint8_t have, due, wait;                              /* due: the question is to be sent; wait: it was, and is not answered */
  volatile uint8_t head, tail;                          /* the queue: the first one, moved by a tick alone; the next free, by bw_load alone */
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
static int bw_here(uint32_t folder) { return bw.have && folder == bw.folder; }
static uint32_t bw_key(uint32_t folder) {               /* of a folder the browser goes to: by the list it leaves */
  int i;
  if (!folder || !bw.have) return 0;
  if (folder == bw.folder) return bw.key;
  if (folder == bw.parent) return bw.up_key;
  for (i = 0; i < bw.n; i++) if (bw.m->e[i].id == (0x8000 | folder)) return bw.m->e[i].size;
  return 0;
}

static void bw_ask(void) {
  uint8_t d[12] = { 'P', 'D' };
  uint32_t sum = bw_here(bw.want) ? bw.sum : 0;
  if (!bw_open()) return;
  bw_put(d + 2, bw.want);
  bw_put(d + 4, sum & 0xffff);
  bw_put(d + 6, sum >> 16);
  bw_put(d + 8, bw.want_key & 0xffff);
  bw_put(d + 10, bw.want_key >> 16);
  if (!usr_send(d, 12)) return;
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
    if (folder != bw.want) bw.want_key = bw_key(folder);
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
  e->size = f->id & 0x8000 ? 0 : f->size;
  e->folder = f->id & 0x8000 ? f->id & 0x7fff : -1;
  return 0;
}
static int32_t bw_parent(uint32_t folder) {             /* not known yet: SIDECAR itself, until the listing is in */
  if (!folder || (bw_here(folder) && bw.parent == BW_NONE)) return -1;
  return bw_here(folder) ? bw.parent : 0;
}
static int32_t bw_load(uint32_t folder, uint32_t i) {
  struct bw_load *q;
  const struct bw_entry *f;
  uint8_t tail = bw.tail;
  const char *no = 0;                                   /* why not: the Rytm shows it if nothing else was loaded */
  if (bw_here(folder) && i < bw.n && bw.m->e[i].id & 0x8000) return 0;
  if (xl_state(&xb_link) != XL_OPEN) no = "EXPANDER NOT\nCONNECTED";
  else if (!bw_here(folder) || i >= bw.n || bw.old || !bw_open()) no = "SIDECAR\nNOT READY";
  else if ((uint8_t)(tail - bw.head) == BW_LOADS) no = "SIDECAR BUSY\nTRY AGAIN";
  if (no) return core_drive_say(no), 0;
  f = &bw.m->e[i];
  q = &bw.m->q[tail % BW_LOADS];
  q->folder = bw.folder;
  q->id = f->id;
  q->check = f->check;
  bw.tail = (uint8_t)(tail + 1);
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
  if (n < BW_HEAD || (folder = bw_16(b + 2)) != bw.want) return 1;
  total = bw_16(b + 8);
  first = bw_16(b + 12);
  if (total == BW_NONE) {                               /* what is here is right still */
    bw.wait = bw.old = 0;
    if (!bw_here(folder)) bw.due = 1;
    return 1;
  }
  if (total > BW_MOST) return 1;
  if (!first) {
    bw.have = bw.old = 0;
    bw.key = bw.want_key;
    bw.up_key = bw_32(b + 14);
    bw.folder = (uint16_t)folder;
    bw.sum = bw_32(b + 4);
    bw.n = (uint16_t)total;
    bw.parent = (uint16_t)bw_16(b + 10);
    bw.got = 0;
  } else if (bw.have || folder != bw.folder || first != bw.got || bw_32(b + 4) != bw.sum) return 1;   /* a piece was lost: asked again */
  for (k = BW_HEAD; k + 9 <= n && bw.got < bw.n; k += 9 + b[k + 8]) {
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
    bw.inst = lib.inst;
    bw.old = 1;
    bw.wait = 0;
    bw.head = bw.tail;
    bw.due = bw.want != BW_NONE;
  }
  if (bw.wait && bw.now - bw.asked > BW_RETRY) bw.due = 1;
  if (bw.due) bw_ask();
  for (k = 0; k < BW_SENDS && bw.head != bw.tail && bw_open(); k++) {
    const struct bw_load *q = &bw.m->q[bw.head % BW_LOADS];
    uint8_t d[8] = { 'P', 'L' };
    bw_put(d + 2, q->folder);
    bw_put(d + 4, q->id);
    bw_put(d + 6, q->check);
    if (!usr_send(d, 8)) return;
    bw.head = (uint8_t)(bw.head + 1);
  }
}

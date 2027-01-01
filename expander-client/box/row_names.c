/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/row_names.c - the names of the rows that the SRC page's and SMPL page's list knobs read: a sample's, a table's, an
 * instrument's, and the project's JUNO and 6-OP FM presets'. Included by sidecar.c after browse.c.
 *
 * Replaces the lists of 0.5.3 that its host sent the Rytm unasked (sidecar-mods a24720d 0021's 16 and 17, 0026's 47). Here a
 * knob's text that wants a name asks for its bank, and is the row's number until the names are in:
 *
 *   'P' 'E' list, bank                        what the rows of this bank are called. list: 0 SAMPLES, 1 WAVETABLES, 2 INSTRUMENTS,
 *                                             3 JUNO's presets, 4 6-OP FM's, which have bank 0 alone
 *   -> 'P' 'E' list, bank, total, first, n, n times {length, text}     the rows from `first` on, in order, until `total` are in.
 *                                             Length 0: nothing is in that row. total 0: the list is the built-in one, whose
 *                                             patches have no names here (JUNO's A11..B88)
 *   <- 'P' 'S' lists                          a bit each that is another now: its names are asked for again, and stay meanwhile
 *
 * Two banks are kept, the last ones a knob showed: WAVETABLE has two such knobs. They are 2.8 KB of stock's heap, taken when the
 * first name is wanted. A tick costs two compares while nothing is asked for; all of this is the UI task's.
 */
#define RN_LEN 10                                       /* 9 characters, what a knob shows (0021's JN_NAME, 0026's NM_LEN) */
#define RN_KEPT 2
#define RN_ROWS 128
#define RN_PIECE 240                                    /* bytes of a message, Library's most */
#define RN_HEAD 7
#define RN_RETRY 60                                     /* ticks without an answer or its next piece: 3 s */
enum { RN_SAMPLES, RN_TABLES, RN_INSTR, RN_JUNO, RN_FM, RN_LISTS };
#define RN_NONE 0xff

static struct {
  struct rn_mem { char name[RN_KEPT][RN_ROWS][RN_LEN]; uint8_t b[RN_PIECE]; } *m;
  struct {
    uint32_t used, asked;                               /* ticks */
    uint8_t key;                                        /* list << 3 | bank, RN_NONE none */
    uint8_t total, got;                                 /* rows; those that are in of an answer on its way */
    uint8_t have, due, wait;                            /* due: to be asked for; wait: it was, and not all is in */
  } k[RN_KEPT];
  uint32_t now;
  uint16_t inst;                                        /* the Library it was asked of */
} rn = { .k = { { .key = RN_NONE }, { .key = RN_NONE } }, .inst = XW_NONE14 };

/* The name of row `row` of a bank, 0 while there is none to show. *total: the list's rows, 0 not known or a built-in list */
static const char *rn_name(int list, int bank, int row, int *total) {
  uint8_t key = (uint8_t)(list << 3 | bank);
  int i = rn.k[0].key == key ? 0 : rn.k[1].key == key ? 1 : -1;
  if (total) *total = 0;
  if (i < 0) {                                          /* in the place of the one not shown for longest */
    i = (int32_t)(rn.k[0].used - rn.k[1].used) > 0;
    rn.k[i].key = key;
    rn.k[i].have = rn.k[i].wait = 0;
    rn.k[i].due = 1;
  }
  rn.k[i].used = rn.now;
  if (!rn.k[i].have) return 0;
  if (total) *total = rn.k[i].total;
  if (row >= rn.k[i].total) row = rn.k[i].total - 1;    /* as PAT plays */
  return row >= 0 && rn.m->name[i][row][0] ? rn.m->name[i][row] : 0;
}

static void rn_piece(const uint8_t *b, int n) {
  int i, j, at = RN_HEAD, row = b[5], rows = b[6];
  uint8_t key = (uint8_t)(b[2] << 3 | b[3]);
  i = rn.k[0].key == key ? 0 : 1;
  if (b[2] >= RN_LISTS || b[3] > 7 || rn.k[i].key != key || !rn.k[i].wait || b[4] > RN_ROWS || row + rows > b[4]) return;
  if (row && (row != rn.k[i].got || b[4] != rn.k[i].total)) return;     /* a piece was lost: asked for again */
  rn.k[i].total = b[4];
  for (; rows; rows--, row++) {
    int z = at < n ? b[at] : 99;
    char *to = rn.m->name[i][row];
    if (at + 1 + z > n) return;
    for (j = 0; j < z && j < RN_LEN - 1; j++) to[j] = (char)b[at + 1 + j];
    to[j] = 0;
    at += 1 + z;
  }
  rn.k[i].got = (uint8_t)row;
  rn.k[i].asked = rn.now;
  if (row < b[4]) return;
  rn.k[i].have = 1;
  rn.k[i].wait = 0;
  core_redraw();
}
/* 1: it was Library's, about names */
static int rn_msg(uint16_t inst, const uint8_t *packed, int len) {
  uint8_t d[3];
  int i, n;
  if (inst == XW_NONE14 || inst != lib.inst || len < 4 || packed[1] != 'P' || (packed[2] != 'E' && packed[2] != 'S')) return 0;
  if (packed[2] == 'S') {
    if (xw_unpack78(packed, len, d, 3) < 3) return 1;
    for (i = 0; i < RN_KEPT; i++)
      if (rn.k[i].key != RN_NONE && d[2] >> (rn.k[i].key >> 3) & 1) rn.k[i].due = 1;
    return 1;
  }
  if (!rn.m || inst != rn.inst) return 1;
  n = xw_unpack78(packed, len, rn.m->b, RN_PIECE);
  if (n >= RN_HEAD) rn_piece(rn.m->b, n);
  return 1;
}

void rn_tick(void *ctrl);
void rn_tick(void *ctrl) {
  int i;
  (void)ctrl;
  rn.now++;
  if (rn.inst != lib.inst) {                            /* another Library: its project may be another */
    rn.inst = lib.inst;
    for (i = 0; i < RN_KEPT; i++) { rn.k[i].due = rn.k[i].key != RN_NONE; rn.k[i].wait = 0; }
  }
  if (rn.inst == XW_NONE14) return;
  for (i = 0; i < RN_KEPT; i++) {
    uint8_t d[4] = { 'P', 'E', (uint8_t)(rn.k[i].key >> 3), (uint8_t)(rn.k[i].key & 7) };
    if (rn.k[i].wait && rn.now - rn.k[i].asked > RN_RETRY) rn.k[i].due = 1;
    if (!rn.k[i].due) continue;
    if (rn.now - rn.k[i].used > RN_RETRY) continue;     /* no knob shows it now: when one does */
    if (!rn.m) rn.m = (struct rn_mem *)(uintptr_t)BW_NEW(sizeof *rn.m);
    if (!rn.m || !usr_send(d, 4)) return;
    rn.k[i].due = 0;
    rn.k[i].wait = 1;
    rn.k[i].asked = rn.now;
  }
}

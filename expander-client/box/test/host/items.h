/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The host test's stand-in for pack.py's items.h: the same names, a table the test fills (sidecar_host.c). */
#ifndef SC_ITEMS_H
#define SC_ITEMS_H
#include "xb_decl.h"
#define SC_ITEMS_COUNT 9
#define SC_ITEMS_PLAITS 0
#define SC_ITEMS_JUNO 1
#define SC_ITEMS_DAISYSP 2
#define SC_ITEMS_6_OP_FM 3
#define SC_ITEMS_MD 4
#define SC_ITEMS_WAVETABLE 5
#define SC_ITEMS_SEND_FX 6
#define SC_ITEMS_TRACK_OUT 7
#define SC_ITEMS_PLAY 8
extern struct xb_item sc_items[SC_ITEMS_COUNT];
#endif

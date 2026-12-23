/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The host test's stand-in for pack.py's items.h: the same names, a table the test fills (sidecar_host.c). */
#ifndef SC_ITEMS_H
#define SC_ITEMS_H
#include "xb_decl.h"
#define SC_ITEMS_COUNT 20
#define SC_ITEMS_PLAITS 0
#define SC_ITEMS_JUNO 1
#define SC_ITEMS_DAISYSP 2
#define SC_ITEMS_6_OP_FM 3
#define SC_ITEMS_MD 4
#define SC_ITEMS_WAVETABLE 5
#define SC_ITEMS_SEND_FX 6
#define SC_ITEMS_TRACK_OUT 7
#define SC_ITEMS_PLAY 8
#define SC_ITEMS_LIBRARY 9
#define SC_ITEMS_RECORDER 10
#define SC_ITEMS_U1 11
#define SC_ITEMS_U2 12
#define SC_ITEMS_U3 13
#define SC_ITEMS_U4 14
#define SC_ITEMS_U5 15
#define SC_ITEMS_UFX1 16
#define SC_ITEMS_UFX2 17
#define SC_ITEMS_UFX3 18
#define SC_ITEMS_UFX4 19
extern struct xb_item sc_items[SC_ITEMS_COUNT];
#endif

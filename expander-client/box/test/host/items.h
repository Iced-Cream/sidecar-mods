/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The host test's stand-in for pack.py's items.h: the same names, a table the test fills (sidecar_host.c). */
#ifndef SC_ITEMS_H
#define SC_ITEMS_H
#include "xb_decl.h"
#define SC_ITEMS_COUNT 24
#define SC_ITEMS_PLAITS 0
#define SC_ITEMS_JUNO 1
#define SC_ITEMS_DAISYSP 2
#define SC_ITEMS_6_OP_FM 3
#define SC_ITEMS_MD 4
#define SC_ITEMS_WAVETABLE 5
#define SC_ITEMS_DSP_SAMPLE 6
#define SC_ITEMS_SAMPLER 7
#define SC_ITEMS_SEND_FX 8
#define SC_ITEMS_TRACK_OUT 9
#define SC_ITEMS_PLAY 10
#define SC_ITEMS_LIBRARY 11
#define SC_ITEMS_RECORDER 12
#define SC_ITEMS_MODULATION 13
#define SC_ITEMS_U1 14
#define SC_ITEMS_U2 15
#define SC_ITEMS_U3 16
#define SC_ITEMS_U4 17
#define SC_ITEMS_U5 18
#define SC_ITEMS_UFX1 19
#define SC_ITEMS_UFX2 20
#define SC_ITEMS_UFX3 21
#define SC_ITEMS_UFX4 22
#define SC_ITEMS_SIDECAR_PAGE 23
extern struct xb_item sc_items[SC_ITEMS_COUNT];
#endif

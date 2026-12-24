/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The host test's stand-in for pack.py's items.h: the same names, a table the test fills (sidecar_host.c). */
#ifndef SC_ITEMS_H
#define SC_ITEMS_H
#include "xb_decl.h"
#define SC_ITEMS_COUNT 28
#define SC_ITEMS_PLAITS 0
#define SC_ITEMS_JUNO 1
#define SC_ITEMS_DAISYSP 2
#define SC_ITEMS_6_OP_FM 3
#define SC_ITEMS_MD 4
#define SC_ITEMS_WAVETABLE 5
#define SC_ITEMS_DSP_SAMPLE 6
#define SC_ITEMS_SAMPLER 7
#define SC_ITEMS_GRANULAR 8
#define SC_ITEMS_LIVE_IN 9
#define SC_ITEMS_CHOP 10
#define SC_ITEMS_MULTISAMPLE 11
#define SC_ITEMS_SEND_FX 12
#define SC_ITEMS_TRACK_OUT 13
#define SC_ITEMS_PLAY 14
#define SC_ITEMS_LIBRARY 15
#define SC_ITEMS_RECORDER 16
#define SC_ITEMS_MODULATION 17
#define SC_ITEMS_U1 18
#define SC_ITEMS_U2 19
#define SC_ITEMS_U3 20
#define SC_ITEMS_U4 21
#define SC_ITEMS_U5 22
#define SC_ITEMS_UFX1 23
#define SC_ITEMS_UFX2 24
#define SC_ITEMS_UFX3 25
#define SC_ITEMS_UFX4 26
#define SC_ITEMS_SIDECAR_PAGE 27
extern struct xb_item sc_items[SC_ITEMS_COUNT];
#endif

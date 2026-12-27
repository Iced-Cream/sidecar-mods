/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The host test's stand-in for pack.py's items.h: the same names, a table the test fills (sidecar_host.c). */
#ifndef SC_ITEMS_H
#define SC_ITEMS_H
#include "xb_decl.h"
#define SC_ITEMS_COUNT 36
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
#define SC_ITEMS_DISPLAY 18
#define SC_ITEMS_INSERT 19
#define SC_ITEMS_SEND_FX_INS 20
#define SC_ITEMS_MASTER 21
#define SC_ITEMS_MASTER_FX 22
#define SC_ITEMS_INSERT_AMP 23
#define SC_ITEMS_MASTER_AMP 24
#define SC_ITEMS_INSERT_BUS 25
#define SC_ITEMS_U1 26
#define SC_ITEMS_U2 27
#define SC_ITEMS_U3 28
#define SC_ITEMS_U4 29
#define SC_ITEMS_U5 30
#define SC_ITEMS_UFX1 31
#define SC_ITEMS_UFX2 32
#define SC_ITEMS_UFX3 33
#define SC_ITEMS_UFX4 34
#define SC_ITEMS_SIDECAR_PAGE 35
extern struct xb_item sc_items[SC_ITEMS_COUNT];
#endif

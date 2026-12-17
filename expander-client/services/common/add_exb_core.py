#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Adds exb_core (decided 2026-12-17; expander-runtime WP1.4 adds it to blob/exb.h) to a copy of an exb.h that does
not have it yet, after exb_wake under CORE, so tools/exb.py lists it. Used by services/Makefile only until the
runtime's main has the import."""
import sys
p = sys.argv[1]
s = open(p, encoding="utf-8").read()
anchor = "int exb_wake(uint32_t after_us);"
i = s.index(anchor)
j = s.index("\n", i) + 1
add = ("#define EXB_CORES 16\n"
       "int exb_core(void);                                                  /* [P] the core this call runs on, "
       "0..EXB_CORES-1; -1 elsewhere */\n")
open(p, "w", encoding="utf-8").write(s[:j] + add + s[j:])

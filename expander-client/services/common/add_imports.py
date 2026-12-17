#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Adds to the services' copy of expander-runtime's blob/ and tools/ (services/Makefile's overlay) the imports the
services use that the runtime checkout does not declare yet, so tools/exb.py lists them and exbpack takes them:

- exb_core (decided 2026-12-17; expander-runtime PR 62), after exb_wake under CORE;
- exb_pool_pcm (agreed with the runtime work 2026-12-17; a guest read of expander-core's box pool, Q37; the runtime's
  WP1.4), after exb_pool_read: a render instance's read-only pointer to a wholly resident pool slot, interleaved int16 frames and a
  guard frame (a copy of the last), valid for the current process() call only; null while the slot is not wholly in.

    add_imports.py OVERLAY      (OVERLAY/blob/exb.h and OVERLAY/tools/exb.py are edited in place)
"""
import sys
from pathlib import Path

ov = Path(sys.argv[1])
h = ov / "blob" / "exb.h"
s = h.read_text(encoding="utf-8")
if "exb_core(" not in s:
    anchor = "int exb_wake(uint32_t after_us);"
    j = s.index("\n", s.index(anchor)) + 1
    s = s[:j] + ("#define EXB_CORES 16\n"
                 "int exb_core(void);                                                  /* [P] the core this call runs on, "
                 "0..EXB_CORES-1; -1 elsewhere */\n") + s[j:]
if "exb_pool_pcm(" not in s:
    anchor = "int exb_pool_read(int slot, uint32_t pos, float* buf, int n);"
    j = s.index("\n", s.index(anchor)) + 1
    s = s[:j] + ("const int16_t* exb_pool_pcm(int slot, struct exb_pool_info* info);   /* [P] resident slot: int16 "
                 "frames and a guard frame, this block only; null not wholly in */\n") + s[j:]
h.write_text(s, encoding="utf-8")
t = ov / "tools" / "exb.py"
x = t.read_text(encoding="utf-8")
if '"exb_pool_pcm"' not in x:
    x = x.replace('"exb_pool_read": 5,', '"exb_pool_read": 5, "exb_pool_pcm": 5,', 1)
    t.write_text(x, encoding="utf-8")

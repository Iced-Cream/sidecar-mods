# SPDX-License-Identifier: GPL-3.0-or-later
"""A preset picked on JUNO's SRC page sets CUT to REL, with the real JUNO and Library on expander-runtime's C runtime. Skipped without
the host builds (test/Makefile, `live`)."""
import re

from test_client import HERE, SLOTS
from test_play_live import SD, installed, w, why  # noqa: F401  (it skips the module where there is no runtime)
from test_users_live import asks

JUNO = SLOTS[1]
TEXT = (HERE.parents[1] / "upstream" / "engines" / "Juno" / "juno_patches.h").read_text()


def sliders(p):
    """CUT RES ENV ATK DEC REL of the factory's patch p"""
    b = [int(x, 0) for x in re.findall(r'\{\s*"[^"]*",\s*\{([^}]*)\}', TEXT)[p].split(",") if x.strip()]
    assert len(b) == 18
    return [b[k] & 127 for k in (5, 6, 7, 11, 12, 14)]


def put(w, *at):  # noqa: F811
    for k, v in at:
        w.lib.core_param_set(SD, 10 + k, v << 8, 0)
    w.sim.run(700)
    return [w.lib.core_param_word(SD, 10 + k) >> 8 for k in range(7)]


def test_the_knobs_are_the_presets(w):  # noqa: F811
    w.lib.fc_select(SD)
    w.lib.sc_set_machine(SD, JUNO)
    w.sim.run(2500)
    for p in (20, 3, 77):
        assert put(w, (0, p)) == [p] + sliders(p), why(w)
    turned = [77, 5] + sliders(77)[1:]
    assert put(w, (1, 5)) == turned                               # one knob turned moves that one alone
    w.sim.run(3000)
    assert put(w) == turned
    w.lib.mi_project(1)                                           # a kit loaded with another PAT and knobs of its own
    kit = [9, 1, 2, 3, 4, 5, 6]
    assert put(w, *enumerate(kit)) == kit
    for gen in range(1, 4):                                       # the project has no list yet: the card's index makes one
        asks(w, f"preset=juno:add:{gen}:2:0")
    w.sim.run(1000)
    assert put(w) == kit                                          # the same patch in its row
    asks(w, "juno=swap:9:40")
    assert put(w) == [9] + sliders(40)                            # another one

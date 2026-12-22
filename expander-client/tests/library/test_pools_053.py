# SPDX-License-Identifier: GPL-3.0-or-later
"""Random pool edits: the service answers what upstream 0.5.3's own lists did (README.md)."""
import json

import pytest

import pools_script
from lib_world import Lib, needs_c

pytestmark = needs_c


@pytest.mark.parametrize("seed", pools_script.SEEDS)
def test_edits_answer_as_053(tmp_path, seed):
    text = (pools_script.GOLDEN / f"{seed}.txt").read_text().split("\n")
    lines, answers = text[:-1:2], [a[2:] for a in text[1::2]]
    assert lines == pools_script.script(seed)
    pools_script.make_card(str(tmp_path / "Expander"))
    x = Lib(tmp_path)
    for n, (line, want) in enumerate(zip(lines, answers)):
        word, *arg = line.split(" ")
        if word == "project":
            x.project(arg[0])
            x.indexed()
        elif word == "play":
            x.play(arg[0] == "1")
        elif word == "sel":
            x.select(arg[0])
        elif word == "bank":
            assert pools_script.rows(x.bank(*arg)) == json.loads(want), (n, line, lines[max(0, n - 20):n])
        elif line == "pool":
            assert x.pool(line).split("samples ")[1] == want.split("samples ")[1].split(";")[0]
        elif want.endswith(": READING"):   # upstream reads the .sfz first; the rows that come of it are compared at "bank"
            assert x.pool(line).split(": ")[-1] in ("SET", "IN POOL"), (n, line, lines[max(0, n - 12):n])
        else:
            assert x.pool(line) == want, (n, line, lines[max(0, n - 12):n])
            if ": filling from" in want:
                x.w.run(500)

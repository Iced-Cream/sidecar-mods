# SPDX-License-Identifier: GPL-3.0-or-later
"""Calls of stock's own functions, which the host build replaces, so nothing here runs them: none is typed to return a pointer.
Stock leaves it in d0, and m68k-linux-gnu-gcc takes a pointer from a0. As a number's (uint32_t) it is read from d0."""
import pathlib
import re

BOX = pathlib.Path(__file__).parents[1]
POINTER = re.compile(r"\*\s*\(\s*\*\s*\w*\s*\)\s*\(")                    # T *(*)(..), T *(*name)(..)


def test_no_call_of_stocks_returns_a_pointer():
    assert POINTER.search("((void *(*)(void))0x40194a54u)()") and POINTER.search("typedef void *(*fn)(void *, int32_t);")
    assert not POINTER.search("((uint32_t (*)(void))0x40194a54u)()")
    files = sorted(BOX.glob("*.c")) + sorted(BOX.glob("*.h"))
    assert files
    assert [f"{f.name}:{n}" for f in files for n, line in enumerate(f.read_text().splitlines(), 1) if POINTER.search(line)] == []

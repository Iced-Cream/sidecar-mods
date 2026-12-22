# SPDX-License-Identifier: GPL-3.0-or-later
"""mod.src.json against core-ar2's own manifest: each event the mod subscribes to is a table that core declares under that
name. A few of core's tables have another name than their std1 event (ev_mode is std_mode), and only a build with the stock
OS would say so."""
import json
import os
import pathlib

MOD = pathlib.Path(__file__).parents[1] / "ar2" / "mod.src.json"
CORE = pathlib.Path(os.environ["ELEK"]).parents[2] / "mods" / "core-ar2" / "mod.json"


def test_every_event_is_a_table_of_the_cores():
    def collections(o):
        if isinstance(o, dict):
            if "collections" in o:
                return o["collections"]
            return next((c for c in map(collections, o.values()) if c), None)
    tables = collections(json.loads(CORE.read_text()))
    events = [s["event"] for s in json.loads(MOD.read_text())["subscribe"]]
    assert events and [e for e in events if e not in tables] == []

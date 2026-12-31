# SPDX-License-Identifier: GPL-3.0-or-later
"""mod.src.json against core-ar2's own manifest: each event the mod subscribes to is a table that core declares under that
name. A few of core's tables have another name than their std1 event (ev_mode is std_mode), and only a build with the stock
OS would say so."""
import json
import os
import pathlib

MOD = pathlib.Path(__file__).parents[1] / "ar2" / "mod.src.json"
CORE = pathlib.Path(os.environ["ELEK"]).parents[2] / "mods" / "core-ar2" / "mod.json"


def tables_of_core():
    def collections(o):
        if isinstance(o, dict):
            if "collections" in o:
                return o["collections"]
            return next((c for c in map(collections, o.values()) if c), None)
    return collections(json.loads(CORE.read_text()))


def test_every_event_is_a_table_of_the_cores():
    tables = tables_of_core()
    events = [s["event"] for s in json.loads(MOD.read_text())["subscribe"]]
    assert events and [e for e in events if e not in tables] == []


def test_the_track_menus_row_fits_the_cores_table_and_a_mod_from_the_drive_has_room_in_it():
    table = tables_of_core()["core_menu_rows"]
    rows = [c for c in json.loads(MOD.read_text())["contribute"] if c["to"] == "core_menu_rows"]
    assert [bytes.fromhex(r["data"]) for r in rows] == [bytes([0, 6, 0, 4, 0, 0, 0, 0])]     # the TRACK menu, after its four rows
    assert table["entry"] == 8 and table["spare"] >= 1

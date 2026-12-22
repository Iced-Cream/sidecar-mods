# SPDX-License-Identifier: GPL-3.0-or-later
"""LIBRARY's own ways, those upstream 0.5.3 has nothing to compare with (README.md): the lists in the project's records,
its messages with the mod, the voices and the page, and a 0.5.3 card."""
import wave

import pytest

from lib_world import Lib, needs_c, u14

pytestmark = needs_c
KICK, SNARE = "/shared/Samples/kick.wav", "/shared/Samples/snare.wav"
LIST, HALF = 0x100, 0x110                                         # services/library/pools.cpp
LOAD, SAVE = 2, 4                                                 # PROJECT's why
TEMPLATE = [[k + 1, "input", n] for k, n in enumerate("IN MAIN BD SD RS-CP BT LT MT-HT CH-OH CY-CB".split())] + [
    [11, "builtin", "PAD"], [12, "builtin", "BELLS"]]


def sound(card, *names, folder="Expander/shared/Samples"):
    for k, name in enumerate(names):
        f = card / folder / f"{name}.wav"
        f.parent.mkdir(parents=True, exist_ok=True)
        with wave.open(str(f), "wb") as w:
            w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000)
            w.writeframes(bytes([k + 1, 0]) * 4800)


@pytest.fixture
def x(tmp_path):
    sound(tmp_path, "kick", "snare")
    x = Lib(tmp_path)
    x.project("ONE")
    return x


def short(rows):
    return [r[:3] for r in rows]


def files(x, lst="smp", bank="A"):
    return {r[0]: r[4] for r in x.bank(lst, bank)["rows"]}


def put(x, row, path, lst="smp"):
    assert x.pool(f"pool={lst}:set:{row}:{path}") == f"pool: {lst} {row} {path}: SET"


def card(x):
    """Until the card has everything."""
    for _ in range(100):
        if x.pi.card_stat("jobs") == 0 and x.pi.card_stat("waiting") == 0:
            return
        x.w.run(50)
    raise AssertionError("the card queue did not empty")


# ---- records
def test_a_new_project_has_the_template_and_no_records(x):
    assert short(x.bank("smp", "H")["rows"]) == TEMPLATE
    assert short(x.bank("wt", "A")["rows"]) == [[k + 1, "builtin", n] for k, n in
                                                enumerate(["BASIC", "PWM", "VOCAL", "ORGAN", "FM", "SYNC"])]
    assert x.bank("inst", "H")["rows"] == x.bank("smp", "A")["rows"] == []
    card(x)
    assert not x.record(LIST).exists() and not x.record(HALF + 14).exists()


def test_the_first_edit_writes_the_list_and_a_later_one_its_half(x):
    put(x, "A001", KICK)
    x.w.run(100)
    card(x)
    assert x.record(LIST).exists() and x.record(HALF).exists() and x.record(HALF + 14).exists()   # the template's too
    before = {k: x.record(k).read_bytes() for k in (LIST, HALF, HALF + 14)}
    put(x, "A100", SNARE)
    x.w.run(100)
    card(x)
    assert x.record(HALF + 1).exists() and {k: x.record(k).read_bytes() for k in before} == before
    x.pool("pool=smp:unload:A100")
    x.w.run(100)
    card(x)
    assert len(x.record(HALF + 1).read_bytes()) == 16             # empty: the runtime's note that there is none


def test_the_lists_are_there_after_a_restart(x, tmp_path):
    put(x, "A001", KICK)
    put(x, "C127", SNARE, "wt")
    x.pool("pool=smp:unload:H012")
    x.select("A001")
    x.w.run(1500)                                                 # the used set waits a second
    card(x)
    y = Lib(tmp_path)
    y.project("ONE")
    assert files(y) == {1: KICK} and files(y, "wt", "C") == {127: SNARE}
    assert short(y.bank("smp", "H")["rows"]) == TEMPLATE[:-1]
    assert y.row("smp", "A001")[3] == 1                           # seen playing then
    assert y.pool("pool=smp:undo") == "pool: smp: nothing to undo"


def test_each_project_has_its_own(x):
    put(x, "A001", KICK)
    x.project("TWO")
    assert files(x) == {}
    put(x, "A002", SNARE)
    x.project("ONE")
    assert files(x) == {1: KICK}
    x.project("TWO")
    assert files(x) == {2: SNARE}


def test_a_reload_without_a_save_goes_back_to_the_saved_lists(x):
    put(x, "A001", KICK)
    x.w.run(100)
    x.project("ONE", count=1, why=SAVE)
    card(x)
    put(x, "A002", SNARE)
    x.pool("pool=smp:unload:A001")
    x.w.run(100)
    x.project("ONE", count=1, why=LOAD)
    card(x)
    x.w.run(500)
    assert files(x) == {1: KICK}


@pytest.mark.parametrize("damage, why", [("newer", "newer Sidecar"), ("damaged", "cannot read")])
def test_a_record_it_cannot_take_locks_its_list_and_stays_as_it_is(x, tmp_path, damage, why):
    """Written by the mod over the box's own messages, as a newer Sidecar's LIBRARY would have left it."""
    put(x, "A001", KICK)
    put(x, "B001", SNARE, "wt")
    x.w.run(100)
    card(x)
    data = b"PR\x09\x09\x00" if damage == "newer" else b"PR\x01\x01\x05\x01"
    x.w.box.send("REC_PUT", seq=1, owner=4, scope=0, item=0, key=HALF, total=len(data), offset=0, data=data)
    x.w.run(200)
    card(x)
    kept = x.record(HALF).read_bytes()
    assert kept.endswith(data)
    y = Lib(tmp_path)
    y.project("ONE")
    b = y.bank("smp", "A")
    assert b["locked"] and why in b["why"] and b["rows"] == [] and y.bank("smp", "H")["rows"] == []
    assert not y.bank("wt", "A")["locked"] and files(y, "wt", "B") == {1: SNARE}
    assert y.pool(f"pool=smp:set:A003:{SNARE}").endswith(": POOL LOCKED")
    y.w.run(1500)
    card(y)
    assert y.record(HALF).read_bytes() == kept
    y.project("TWO")                                              # another project's list is none the worse
    put(y, "A003", SNARE)


def test_a_full_half_fits_and_comes_back(x, tmp_path):
    names = [f"/shared/Samples/{'n' * 80}{k:03}.wav" for k in range(64, 128)]
    for k, name in enumerate(names):
        put(x, f"B{64 + k:03}", name)
    x.w.run(500)
    card(x)
    y = Lib(tmp_path)
    y.project("ONE")
    assert files(y, "smp", "B") == dict(zip(range(64, 128), names))


# ---- guards
def test_a_row_in_use_or_playing_is_not_taken_away_unasked(x):
    put(x, "A001", KICK)
    x.select("A001")
    assert x.pool(f"pool=smp:replace:A001:{SNARE}").endswith(": IN USE: REPLACE?")
    x.play(True)
    assert x.pool(f"pool=smp:replace:A001:{SNARE}:yes").endswith(": PLAYING: STOP FIRST")
    assert x.pool(f"pool=smp:replace:A001:{SNARE}:force").endswith(": SET")
    x.play(False)
    assert x.pool("pool=smp:undo").startswith("pool: smp: undone") and files(x) == {1: KICK}


# ---- the mod's messages
def test_the_mod_is_told_of_changes_and_asks_what_a_row_holds(x):
    got = x.tell(b"PCpool=smp:set:A001:" + KICK.encode())
    assert [m for m in got if m[:2] == b"PS"] == [b"PS\x01"]
    x.select("A001")
    x.w.run(300)
    assert x.row("smp", "A001") == (2, 1, 1, 1, "kick")           # a sample, read, one voice, seen playing
    assert x.row("smp", "H003") == (3, 0, 0, 0, "BD")
    assert x.row("smp", "A000")[0] == 1 and x.row("smp", "A002")[0] == 0
    assert x.tell(bytes([*b"PG", 3, *u14(1)])) == [] == x.tell(b"PG")   # not a list; cut short


def test_a_service_of_the_mod_gets_no_answer_to_what_is_not_the_pools(x):
    assert x.tell(b"PCseq=1") == [] == x.tell(b"XY") == x.tell(b"P")


# ---- the page
def test_the_page_edits_and_hears_of_every_change(x):
    got = x.ask(f"pool=smp:set:A001:{KICK}")
    assert {"pool": f"pool: smp A001 {KICK}: SET"} in got and {"changed": ["smp"]} in got
    x.heard()
    x.pool(f"pool=wt:set:B001:{SNARE}")                           # by the mod
    assert x.heard() == [{"changed": ["wt"]}]
    assert x.ask("pool=wt:set:B001:nothing") == [{"pool": "pool: wt B001 nothing: NO SUCH FILE"}]
    assert x.ask("pool?l=no&b=A") == x.ask("pool?l=smp&b=Z") == x.ask("poo") == []


def test_a_long_bank_comes_in_parts(x):
    names = {k: f"/shared/Samples/{'long ' * 12}{k:03}.wav" for k in range(1, 128)}
    for k, name in names.items():
        put(x, f"A{k:03}", name)
    first = x.ask("pool?l=smp&b=A&r=0")[0]
    assert 1 < first["next"] < 128
    assert files(x) == names
    assert x.ask("pool?l=smp&b=A&u=1")[0]["unused"] == list(names)


# ---- the voices and the files
def test_a_granular_is_told_what_its_row_is(x):
    """Row H003 is the Rytm's BD and is given a file: the voice is told only of what is not the template."""
    said = lambda: x.row("smp", "H003")
    x.select("H003")
    assert said()[:3] == (3, 0, 1)
    x.pool("pool=smp:unload:H003:yes")
    assert said()[0] == 0
    put(x, "H003", KICK)
    x.w.run(300)
    assert said()[:3] == (2, 1, 1)                                # loaded for it


def test_a_missing_file_says_so_and_loads_when_it_comes(x):
    late = "/shared/Samples/late.wav"
    put(x, "A001", late)
    x.select("A001")
    x.w.run(300)
    assert x.bank("smp", "A")["rows"][0][3] == "MISSING"
    sound(x.dir, "late")
    x.select("A002")
    x.select("A001")                                              # selected again
    x.w.run(300)
    row = x.bank("smp", "A")["rows"][0]
    assert row[3] == "UNVERIFIED" and row[9] == 1                 # by its path alone; one channel


def test_a_053_cards_folders_move_once(tmp_path):
    sound(tmp_path, "old", folder="Samples")
    sound(tmp_path, "rec", folder="Recordings")
    x = Lib(tmp_path)
    x.project("ONE")
    x.w.run(1000)
    shared = tmp_path / "Expander" / "shared"
    assert (shared / "Samples" / "old.wav").exists() and (shared / "Recordings" / "rec.wav").exists()
    assert not (tmp_path / "Samples").exists()
    put(x, "A001", "/shared/Samples/old.wav")
    x.select("A001")
    x.w.run(300)
    assert x.row("smp", "A001")[1] == 1                           # read
    sound(tmp_path, "new", folder="Samples")
    y = Lib(tmp_path)
    y.project("ONE")
    y.w.run(1000)
    assert (tmp_path / "Samples" / "new.wav").exists()

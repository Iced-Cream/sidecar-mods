# SPDX-License-Identifier: GPL-3.0-or-later
"""LIBRARY's JUNO and 6-OP FM presets (services/library/presets.h) where upstream 0.5.3 has nothing to compare with: the
project's records, the voices that play, the mod's messages, a card that changes, and a 0.5.3 card. That the lists, the
card's folders and the answers are upstream's own: check_presets.py."""
import hashlib

import pytest
import test_blobs_run as t

from lib_world import NONE, Lib, needs_c, u14
from test_library import LOAD, OWN, SAVE, card, fs, said, waited

pytestmark = needs_c
JUNO, FM, FM2 = 0x140, 0x150, 0x151                               # services/library/preset_lists.cpp
FACTORY, ROM = "JUNO/FACTORY", "DX7/ROM"


def dump(k):
    """A JUNO patch as a .syx file has it."""
    return bytes([0xF0, 0x41, 0x30, 0, k, *((7 * k + i) & 127 for i in range(18)), 0xF7])


def bank(k):
    """A DX7 bank's 32 voices, V<k>-0 to V<k>-31."""
    return b"".join(bytes((k * 5 + v + i) % 100 for i in range(118)) + f"V{k}-{v}".ljust(10).encode() for v in range(32))


def on_card(root):
    for path, data in {"JUNO/Pad.syx": dump(1), "JUNO/Set/Bass.syx": dump(2) + dump(3), "DX7/Mine.syx": bank(1)}.items():
        (root / path).parent.mkdir(parents=True, exist_ok=True)
        (root / path).write_bytes(data)


def opened(root, machine="JUNO", name="ONE"):
    x = Lib(root, machine)
    log = [ln for ln in said(x, lambda: (x.project(name), x.w.run(1500))) if ln.startswith("presets:")]
    x.indexed()
    return x, log


@pytest.fixture
def x(tmp_path):
    on_card(tmp_path / "Expander/shared")
    return opened(tmp_path)[0]


def view(x, kind="juno", folder=-1, n=200):
    code, got = x.get(f"/presets?k={kind}&f={folder}&n={n}")
    assert code == 200 and got["ready"]
    return got


def folder(x, kind, title):
    """A folder of the card's by its path as the page shows it: (the index's number, its number)."""
    for f in range(100):
        got = view(x, kind, f, 1)
        if got["title"] == title:
            return got["gen"], f
    raise AssertionError(title)


def names(x, kind="juno"):
    got = view(x, kind)
    return None if got["builtin"] else {k: n for k, (n, used) in enumerate(got["rows"]) if used}


def put(x, kind, title, row, at=None):
    gen, f = folder(x, kind, title)
    x.pool(f"preset={kind}:" + (f"add:{gen}:{f}:{row}" if at is None else f"set:{gen}:{f}:{row}:{at}"))
    x.w.run(300)
    return view(x, kind)["msg"]["text"]


def saved(x, project="ONE"):
    x.w.run(300)
    x.project(project, count=1, why=SAVE)
    card(x)


def play(x, pat, *knobs):
    t.param(x.w, x.voice, 0, *[k << 7 for k in (pat, *knobs)])
    x.w.run(100)


# ---- the project's records
def test_a_new_project_has_the_built_ins_and_no_records(x):
    assert names(x) is names(x, "fm") is None
    assert [view(x, k)["total"] for k in ("juno", "fm")] == [128, 96]
    got = x.get("/lists")[1]
    assert (got["juno"], got["fm"], got["project"]) == ({"total": 0, "list": []}, {"total": 96, "rom": True, "list": []}, "ONE")
    card(x)
    assert not any(x.record(k).exists() for k in (JUNO, FM, FM2))


def test_the_lists_are_there_after_a_restart(x, tmp_path):
    assert put(x, "juno", "JUNO/Set/Bass", 1, 3) == "JUNO 003 SET"
    assert put(x, "fm", "DX7/Mine", 31, 5) == "FM 005 SET"
    before = names(x), names(x, "fm")
    assert before[0][3].endswith("Bass") and before[1][5] == "V1-31" and (len(before[0]), len(before[1])) == (127, 96)
    x.w.run(300)
    card(x)
    assert all(x.record(k).exists() for k in (JUNO, FM, FM2))
    y, _ = opened(tmp_path)
    assert (names(y), names(y, "fm")) == before


def test_an_edit_writes_its_own_records(x):
    put(x, "fm", ROM, 7, 5)
    x.w.run(300)
    card(x)
    first, second = (x.record(k).read_bytes() for k in (FM, FM2))
    assert x.pool("fm=ren:5:MINE") == "fm slot 5 renamed" and x.pool("juno=del:3") == "juno: no slot 3"
    x.w.run(300)
    card(x)
    assert x.record(FM).read_bytes() != first and x.record(FM2).read_bytes() == second and not x.record(JUNO).exists()


def test_each_project_has_its_own_and_a_reload_goes_back(x):
    put(x, "juno", "JUNO", 1, 0)
    saved(x)
    one = names(x)
    x.pool("juno=del:7")
    x.w.run(300)
    assert names(x) != one
    x.project("ONE", count=1, why=LOAD)
    assert names(x) == one
    x.project("TWO")
    assert names(x) is None
    put(x, "juno", "JUNO", 1, 9)
    x.project("ONE")
    assert names(x) == one


@pytest.mark.parametrize("damage, why", [(b"PJ\x09\x09\x01\x00\x01\x00", "newer Sidecar"), (b"PJ\x01\x01\x05\x00\x05\x01", "cannot be read")])
def test_a_record_it_cannot_take_locks_its_list_and_stays_as_it_is(x, tmp_path, damage, why):
    put(x, "juno", "JUNO", 1, 0)
    put(x, "fm", ROM, 7, 5)
    saved(x)
    x.w.box.send("REC_PUT", seq=1, owner=4, scope=0, item=0, key=JUNO, total=len(damage), offset=0, data=damage)
    x.w.run(200)
    card(x)
    kept = x.record(JUNO).read_bytes()
    assert kept.endswith(damage)
    y, _ = opened(tmp_path)
    assert names(y) is None and names(y, "fm")[5] != names(y, "fm")[4]
    gen, f = folder(y, "juno", "JUNO")
    assert all(why in y.pool(c) for c in ("juno=del:0", "juno=save:0", f"preset=juno:add:{gen}:{f}:1"))
    assert y.pool("fm=del:5") == "fm slot 5 emptied"
    y.w.run(1500)
    card(y)
    assert y.record(JUNO).read_bytes() == kept


# ---- the voices
def test_a_voice_is_saved_as_it_plays(x):
    play(x, 20)
    x.w.box.send("MSG", inst=x.voice, stamp=NONE, data=b"JH" + bytes([20]))   # picked by hand: the preset's own six play
    x.w.run(100)
    put(x, "juno", "JUNO", 1, 0)
    assert x.pool("juno=save:0:MINE") == "juno slot 20 = voice 0's patch"   # the preset as it is: there already
    assert x.pool("juno=del:3") == "juno slot 3 emptied"
    t.param(x.w, x.voice, 1, *[k << 7 for k in (11, 12, 13, 14, 15, 16)])   # turned, after the preset's own six came
    x.w.run(100)
    assert x.pool("juno=save:0:MINE") == "juno slot 3 = voice 0's patch"
    x.w.run(300)
    card(x)
    row = x.record(JUNO).read_bytes().partition(b"MINE")[2][:18]
    assert [row[k] for k in (5, 6, 7, 11, 12, 14)] == [11, 12, 13, 14, 15, 16]


def test_the_page_sees_who_plays_what(x):
    play(x, 20)
    x.get("/lists")
    x.w.run(100)
    voices = x.get("/lists")[1]["voices"]
    assert (voices[0]["m"], voices[0]["pat"]) == ("JUNO", 20) and all(v["m"] == "" for v in voices[1:])


def test_saving_a_voice_that_plays_another_machine(x):
    assert x.pool("fm=save:0") == "voice 0 does not play FM" and x.pool("juno=save:3") == "voice 3 does not play JUNO"
    assert x.pool("juno=save:12").startswith("usage: juno=save:<voice 0..11>")


# ---- the mod's messages
def test_the_mod_is_told_of_a_change_and_asks_the_names(x):
    def pieces(lst):
        rows, at = {}, 0
        while at != 0x3FFF:
            m, = [m for m in x.tell(bytes([*b"PN", lst, *u14(at)])) if m[:2] == b"PN"]
            assert m[2] == lst and len(m) <= 240
            at, k = m[5] | m[6] << 7, 7
            while k < len(m):
                rows[m[k] | m[k + 1] << 7] = m[k + 4:k + 4 + m[k + 3]].decode()
                k += 4 + m[k + 3]
        return rows
    assert pieces(3) == pieces(4) == {}                           # none: the built-ins
    gen, f = folder(x, "juno", "JUNO")
    assert [m for m in x.tell(b"PC" + f"preset=juno:set:{gen}:{f}:1:9".encode()) if m[:2] == b"PS"] == [b"PS\x08"]
    gen, f = folder(x, "fm", ROM)
    assert [m for m in x.tell(b"PC" + f"preset=fm:set:{gen}:{f}:7:9".encode()) if m[:2] == b"PS"] == [b"PS\x10"]
    assert x.pool("juno=del:30") == "juno slot 30 emptied"
    for lst, kind in ((3, "juno"), (4, "fm")):
        assert pieces(lst) == names(x, kind)
    assert 30 not in pieces(3)


def test_the_pages_commands_are_answered_in_the_log(x):
    ok = (200, "")
    assert x.cmd("juno=del:200") == (ok, ["juno: no slot 200"])
    assert x.cmd("fm=save:0") == (ok, ["voice 0 does not play FM"])
    play(x, 5)
    (code, log) = x.cmd("juno=save:0:PAGE")                       # the voice is asked first: its answer comes after
    assert code == ok
    x.w.run(100)
    assert len(names(x)) == 127                                   # PAT 5's preset, there already: the list holds the factory's now


# ---- a card that changes
def test_the_cards_folders_follow_its_files(x):
    assert [r[0] for r in view(x, "juno", folder(x, "juno", "JUNO")[1])["rows"]] == ["FACTORY", "Set", "Pad"]
    gen = view(x)["gen"]
    data = dump(9)
    where = f"/_x/put?folder=/shared&path=JUNO/New.syx&sha={hashlib.sha256(data).hexdigest()}"
    assert waited(x, "PUT", where, body=data) == 201
    x.w.run(3000)
    at = folder(x, "juno", "JUNO")
    assert at[0] != gen and [r[0] for r in view(x, "juno", at[1])["rows"]] == ["FACTORY", "Set", "New", "Pad"]
    assert x.pool(f"preset=juno:add:{gen}:{at[1]}:2") == "preset: the index changed, open the folder again"
    assert fs(x, "mv", "/JUNO/New.syx", to="/JUNO/Old.syx") == "200 renamed"
    x.w.run(3000)
    assert "Old" in [r[0] for r in view(x, "juno", folder(x, "juno", "JUNO")[1])["rows"]]
    assert fs(x, "del", "/JUNO/Old.syx") == "200 deleted"
    x.w.run(3000)
    assert "Old" not in [r[0] for r in view(x, "juno", folder(x, "juno", "JUNO")[1])["rows"]]


# ---- a project's lists from 0.5.3 (old_presets.h)
def was_053(root, projects, **files):
    """{key: name} for projects.txt, and @001's lists."""
    on_card(root)
    rytm = root / ".rytm"
    for k in ("juno", "fm"):
        (rytm / k).mkdir(parents=True)
    (rytm / "projects.txt").write_text("".join(f"{k}\t{n}\t{i + 1}\t-\t-\n" for i, (k, n) in enumerate(projects.items())))
    for name, text in files.items():
        kind, _, end = name.partition("_")
        (rytm / kind / f"@001.txt{'.' + end if end else ''}").write_text(text)


def juno_rows(*rows):
    return "".join(f"{dump(k)[5:23].hex()}\t{n}\n" if n else "\n" for k, n in rows)


def test_a_053_projects_lists_are_taken_over(tmp_path):
    fm = f"{hashlib.md5(bank(1)).hexdigest()}\t4\tMINE\n"            # of before 0.4.0: its bytes are the card's
    was_053(tmp_path, {"@001": "ONE", "@002": "TWO"}, juno=juno_rows((5, "FIVE"), (0, None), (6, "SIX")), fm=fm)
    x, log = opened(tmp_path)
    assert log == ["presets: taken over from 0.5.3 (@001): JUNO 2, FM 1"]
    assert names(x) == {0: "FIVE", 2: "SIX"} and names(x, "fm") == {0: "MINE"}
    x.w.run(300)
    card(x)
    assert bank(1)[4 * 128:5 * 128] in x.record(FM).read_bytes() and (tmp_path / OWN / "juno/@001.txt").exists()
    x.pool("juno=del:0")                                           # and never again
    saved(x)
    y, log = opened(tmp_path)
    assert log == [] and names(y) == {2: "SIX"}


def test_a_053_list_cut_between_its_renames(tmp_path):
    was_053(tmp_path, {"@001": "ONE"}, juno_prev=juno_rows((5, "FIVE")))
    x, log = opened(tmp_path)
    assert log == ["presets: taken over from 0.5.3 (@001): JUNO 1"] and names(x) == {0: "FIVE"} and names(x, "fm") is None


def test_several_053_projects_of_one_name_are_asked_for(tmp_path):
    was_053(tmp_path, {"@001": "ONE", "@007": "ONE"}, juno=juno_rows((5, "FIVE")))
    x, log = opened(tmp_path)
    assert log == ["presets: several 0.5.3 projects are named ONE (@001, @007): pool=import:<key> takes one"] and names(x) is None
    log = said(x, lambda: (x.pool("pool=import:@001"), x.w.run(500)))
    assert "presets: taken over from 0.5.3 (@001): JUNO 1" in log and names(x) == {0: "FIVE"}


# ---- the names on the Rytm's own pages
def test_the_presets_names_go_to_the_rytms_pages(x):
    from test_library import bank_names
    assert x.tell(bytes([*b"PE", 3, 0]))[-1][2:] == bytes([3, 0, 0, 0, 0])   # JUNO's factory patches read as the 106's buttons
    first = bank_names(x, 4, 0)
    assert len(first) and all(len(n) <= 9 for n in first)
    gen, f = folder(x, "juno", "JUNO")
    x.tell(b"PC" + f"preset=juno:set:{gen}:{f}:1:9".encode())
    assert x.pool("juno=del:30") == "juno slot 30 emptied"
    got = bank_names(x, 3, 0)
    assert got[30] == "" and got[9] and got.count("") == 1 and all(len(n) <= 9 for n in got)

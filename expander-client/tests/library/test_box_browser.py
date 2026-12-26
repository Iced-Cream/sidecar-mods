# SPDX-License-Identifier: GPL-3.0-or-later
"""The card in the Rytm's own sample browser (services/library/box_browser.h): the folders as the mod is told them, and LOAD TO PROJ.
The test is the mod."""
import struct

import pytest

from lib_world import Lib, needs_c
from test_library import LOAD, short, sound
from test_presets import dump, on_card

pytestmark = needs_c
FOLDER, NONE16 = 0x8000, 0xFFFF


class Listing:
    def __init__(self, folder, total, parent, digest, rows):
        self.folder, self.total, self.parent, self.sum, self.rows = folder, total, parent, digest, rows   # rows: (id, check, size, name)

    names = property(lambda self: [("/" if i & FOLDER else "") + n for i, _, _, n in self.rows])

    def row(self, name):
        return next(r for r in self.rows if r[3] == name)

    def number(self, name):
        i = self.row(name)[0]
        assert i & FOLDER
        return i & ~FOLDER


def pieces(msgs):
    """The mod's half: the last whole listing of these messages, or None."""
    got, now = None, None
    for m in (m for m in msgs if m[:2] == b"PD"):
        folder, digest, total, parent, first, up = struct.unpack_from("<HIHHHI", m, 2)
        if first == 0:
            now = Listing(folder, total, parent, digest, [])
            now.up = up
        assert (now.folder, now.sum, now.total, now.parent, len(now.rows)) == (folder, digest, total, parent, first)
        k = 18
        while k < len(m):
            i, check, size, z = struct.unpack_from("<HHIB", m, k)
            now.rows.append((i, check, size, m[k + 9:k + 9 + z].decode("ascii")))
            k += 9 + z
        if total == NONE16 or len(now.rows) == total:
            got = now
    return got


def ask(x, folder=0, digest=0, ms=400, key=0):
    return pieces(x.tell(b"PD" + struct.pack("<HII", folder, digest, key), ms))


def load(x, at, *names, ms=60):
    for name in names:
        i, check, _, _ = at.row(name)
        x.tell(b"PL" + struct.pack("<HHH", at.folder, i, check), 0)
    x.w.run(ms)


def rows(x, lst="smp", b="A"):
    return short(x.bank(lst, b)["rows"])


def opened(card):
    x = Lib(card)
    x.project("ONE")
    x.indexed()
    return x


@pytest.fixture
def x(tmp_path):
    sound(tmp_path, "kick", "Snare", "b")
    sound(tmp_path, "one", folder="Expander/shared/Samples/Kits")
    sound(tmp_path, "deep", folder="Expander/shared/Samples/Kits/808")
    sound(tmp_path, "x", folder="Expander/shared/Samples/amb")
    return opened(tmp_path)


def test_a_folder_is_folders_then_files_by_name(x):
    top = ask(x)
    assert top.names == ["/amb", "/Kits", "b", "kick", "Snare"] and top.parent == NONE16
    size = (x.dir / "Expander/shared/Samples/kick.wav").stat().st_size
    assert top.row("kick")[2] == size
    kits = ask(x, top.number("Kits"))
    assert kits.names == ["/808", "one"] and kits.parent == 0
    deep = ask(x, kits.number("808"))
    assert deep.names == ["deep"] and deep.parent == kits.folder


def test_names_as_the_rytm_can_show_them(tmp_path):
    sound(tmp_path, "a very long name for a sample file", "Tür")
    (tmp_path / "Expander/shared/Samples/notes.txt").write_text("no sample")
    (tmp_path / "Expander/shared/Samples/loop.AIF").write_bytes(b"FORM")
    assert ask(opened(tmp_path)).names == ["a very long name for a ", "loop.AIF", "T??r"]


def test_what_the_mod_has_already_is_not_sent_again(x):
    top = ask(x)
    again = ask(x, 0, top.sum)
    assert (again.total, again.rows, again.sum) == (NONE16, [], top.sum)
    sound(x.dir, "late")
    x.rescan()
    new = ask(x, 0, top.sum)
    assert new.names == ["/amb", "/Kits", "b", "kick", "late", "Snare"] and new.sum != top.sum


def test_a_folder_that_is_gone_is_empty(x):
    assert ask(x, 5000).rows == []
    top = ask(x)
    kits = ask(x, top.number("Kits"))
    for f in ("808/deep.wav", "one.wav"):
        (x.dir / "Expander/shared/Samples/Kits" / f).unlink()
    (x.dir / "Expander/shared/Samples/Kits/808").rmdir(), (x.dir / "Expander/shared/Samples/Kits").rmdir()
    x.rescan()
    assert ask(x, kits.number("808")).rows == []
    assert ask(x).names == ["/amb", "b", "kick", "Snare"]


def test_a_long_folder_stops_at_512(tmp_path):
    sound(tmp_path, "z", folder="Expander/shared/Samples/zz")
    one = tmp_path / "Expander/shared/Samples/s000.wav"
    sound(tmp_path, "s000")
    for k in range(1, 600):
        (one.parent / f"s{k:03}.wav").write_bytes(one.read_bytes())
    x = opened(tmp_path)
    top = ask(x, ms=3000)
    assert top.total == 512 and top.names == ["/zz"] + [f"s{k:03}" for k in range(511)]


def test_the_last_question_counts_and_an_early_one_waits(tmp_path):
    sound(tmp_path, "kick")
    sound(tmp_path, "one", folder="Expander/shared/Samples/Kits")
    x = Lib(tmp_path)
    x.project("ONE")
    x.indexed()
    top = ask(x)
    x.pool("lib=rescan")
    got = x.tell(b"PD" + struct.pack("<HII", 0, 0, 0), 0) + x.tell(b"PD" + struct.pack("<HII", top.number("Kits"), 0, 0), 3000)
    assert pieces(got).names == ["one"]


def test_load_to_proj_fills_bank_a(x):
    top = ask(x)
    before = rows(x)
    load(x, top, "kick", "b")
    kits = ask(x, top.number("Kits"))
    load(x, kits, "one")
    new = [r for r in rows(x) if r not in before]
    assert [r[2] for r in new] == ["kick", "b", "one"]
    assert [r[0] for r in new] == list(range(new[0][0], new[0][0] + 3))
    load(x, top, "kick")                                          # it is there: nothing new
    assert len(rows(x)) == len(before) + 3


def test_a_stale_row_or_a_folder_loads_nothing(x):
    top, before = ask(x), rows(x)
    i, check, _, _ = top.row("kick")
    for f, n, c in ((0, i, check ^ 1), (top.number("Kits"), i, check), (0, 16000, check), (0, FOLDER | top.number("Kits"), 0), (999, i, check)):
        x.tell(b"PL" + struct.pack("<HHH", f, n, c), 60)
    assert rows(x) == before
    x.tell(b"PL", 60), x.tell(b"PD\0", 60)                        # cut short
    load(x, top, "kick")
    assert len(rows(x)) == len(before) + 1


def test_a_full_bank_takes_no_more(tmp_path):
    sound(tmp_path, *(f"s{k:03}" for k in range(130)))
    x = opened(tmp_path)
    top = ask(x, ms=1500)
    load(x, top, *top.names, ms=4000)
    got = rows(x)
    assert len(got) == 127 and {r[0] for r in got} == set(range(1, 128))
    assert rows(x, b="B") == []


@pytest.mark.parametrize("ms", [10, 60, 200])
def test_loads_wait_for_the_project(x, ms):
    top = ask(x)
    i, check, _, _ = top.row("kick")
    x.w.box.set_project(0x22, "TWO", count=0, why=LOAD)
    x.w.run(ms)
    x.tell(b"PL" + struct.pack("<HHH", 0, i, check), 1500)
    assert [r[2] for r in rows(x)] == ["kick"]
    x.project("ONE", why=LOAD)
    assert rows(x) == []


# ---- another instance, after a restart of the Pi: the asker has the numbers and keys of the one before
def again(x):
    return opened(x.dir)


def test_an_open_folder_is_the_same_one_after_a_restart(x):
    top = ask(x)
    kits = ask(x, top.number("Kits"), key=top.row("Kits")[2])
    deep = ask(x, kits.number("808"), key=kits.row("808")[2])
    y = again(x)
    got = ask(y, deep.folder, key=kits.row("808")[2])                 # the first question of all
    assert (got.names, got.folder) == (["deep"], deep.folder)
    up = ask(y, got.parent, key=got.up)
    assert up.names == ["/808", "one"] and up.parent == 0
    load(y, got, "deep")
    assert "deep" in [r[2] for r in rows(y)]


def test_a_number_that_was_another_folders(x):
    top = ask(x)
    key = {n: top.row(n)[2] for n in ("Kits", "amb")}
    f = top.number("amb")                                             # the asker's for Kits, this instance's for amb
    assert ask(x, f, key=key["Kits"]).names == ["/808", "one"]
    assert ask(x, f, key=key["amb"]).names == ["x"]
    assert ask(x, ask(x).number("amb"), key=key["amb"]).names == ["x"]


@pytest.mark.parametrize("key", [0, 0x12345678])
def test_a_folder_no_longer_there_after_a_restart_is_the_first_one(x, key):
    top = ask(x)
    got = ask(x, 1000, key=key)
    assert (got.names, got.parent, got.folder) == (top.names, NONE16, 1000)
    load(x, got, "kick")
    assert "kick" in [r[2] for r in rows(x)]
    assert ask(x, got.number("Kits"), key=got.row("Kits")[2]).names == ["/808", "one"]


# ---- the presets
@pytest.fixture
def p(tmp_path):
    on_card(tmp_path / "Expander/shared")
    sound(tmp_path, "kick")
    x = opened(tmp_path)
    x.w.run(1500)
    return x


def lists(x):
    code, got = x.get("/lists")
    assert code == 200
    return {k: [r["name"] for r in got[k]["list"]] for k in ("juno", "fm")}


def test_the_cards_presets_are_folders_too(p):
    top = ask(p)
    assert top.names == ["/JUNO", "/DX7", "kick"]
    juno = ask(p, top.number("JUNO"))
    assert juno.parent == 0 and "/FACTORY" not in juno.names and juno.names == ["/Set", "Pad"] and juno.row("Pad")[2] == 24
    one = ask(p, juno.number("Set"))
    assert one.names == ["/Bass"] and one.parent == juno.folder
    bass = ask(p, one.number("Bass"))
    assert len(bass.rows) == 2 and bass.parent == one.folder
    dx = ask(p, top.number("DX7"))
    mine = ask(p, dx.number(dx.names[0][1:]))
    assert len(mine.rows) == 32 and mine.names[:2] == ["V1-0", "V1-1"] and mine.rows[0][2] == 128


def test_a_preset_folder_after_a_restart(p):
    juno = ask(p, ask(p).number("JUNO"))
    y = again(p)
    y.w.run(1500)
    got = ask(y, juno.number("Set"), key=juno.row("Set")[2])
    assert got.names == ["/Bass"]
    assert ask(y, got.parent, key=got.up).names == juno.names


def test_loading_presets(p):
    top = ask(p)
    juno, dx = ask(p, top.number("JUNO")), ask(p, top.number("DX7"))
    load(p, juno, "Pad", ms=300)
    got = lists(p)["juno"]
    assert got[-1] == "Pad" and "Pad" not in got[:-1]             # the factory's fill the list: the highest of them goes
    bass = ask(p, ask(p, juno.number("Set")).number("Bass"))
    load(p, bass, *bass.names, ms=300)
    assert [n for n in lists(p)["juno"][-3:]] == [bass.names[1], bass.names[0], "Pad"]
    load(p, juno, "Pad", ms=300)
    assert lists(p)["juno"].count("Pad") == 1
    mine = ask(p, dx.number(dx.names[0][1:]))
    load(p, mine, "V1-3", "V1-4", "V1-5", ms=1500)                # each read from the card
    assert lists(p)["fm"][96:] == ["V1-3", "V1-4", "V1-5"]
    load(p, mine, *mine.names, ms=4000)
    fm = lists(p)["fm"][96:]                                      # a full list takes no more
    assert fm == ["V1-3", "V1-4", "V1-5"] + [n for n in mine.names if n not in ("V1-3", "V1-4", "V1-5")][:len(fm) - 3]
    assert len(fm) == 31


def test_no_presets_no_folders(x):
    assert not {"/JUNO", "/DX7"} & set(ask(x).names)
    (x.dir / "Expander/shared/JUNO").mkdir(exist_ok=True)
    (x.dir / "Expander/shared/JUNO/New.syx").write_bytes(dump(4))
    x.rescan(), x.w.run(3000)
    assert ask(x).names[0] == "/JUNO"

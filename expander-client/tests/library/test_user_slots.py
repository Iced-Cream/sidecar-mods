# SPDX-License-Identifier: GPL-3.0-or-later
"""LIBRARY's user slots (services/library/user_slots.h): which plugin U1..U5 and UFX1..UFX4 play, the plugins installed on
the card, what the client mod is told, the records, and a 0.5.3 project. The rules of who wins a slot are upstream's own
code (rmp_resolve.cpp, unedited); the words of the console are 0.5.3's (core/user/um.cpp)."""
import hashlib

import pytest

from lib_world import SIDECAR, Lib, needs_c
from test_library import LOAD, OWN, SAVE, card, said

pytestmark = needs_c
MACHINES, EFFECTS = 0x160, 0x161                                  # services/library/user_slots.cpp
NOTES = f"Expander/shared/mods/{SIDECAR:08x}/plugins"
NONE, PLAYS, MISSING = range(3)
NO_WORD, READY, ABSENT, REFUSED = range(4)


def sha(what):
    return hashlib.sha256(what.encode()).hexdigest()


def fp(name):
    """0.5.3's fingerprint of a plugin's id (sim/protocol.py plugin_fp)."""
    h = 2166136261
    for c in name.encode():
        h = (h ^ c) * 16777619 & 0xFFFFFFFF
    return h % 16383 + 1


def tag(name):
    """What a kit names a user effect by (core/fx/send_fx.cpp fx_tag)."""
    h = 2166136261
    for c in name.encode():
        h = (h ^ c) * 16777619 & 0xFFFFFFFF
    return (h ^ h >> 14 ^ h >> 28) & 0x3FFF or 1


def line(name, ver="1.0.0", compat="1.0.0", kind="machine", file=None, label=None, title=None):
    return "\t".join([name, ver, compat, kind, sha(file or name + ver), "3", "4096", label or f"L {name[:12]}", title or name[-10:].upper()])


def install(x, name, *a, **kw):
    got = x.pool("um=add:" + line(name, *a, **kw))
    assert got.endswith("installed"), got
    x.w.run(100)


def um(x):
    code, rows = x.get("/um")
    assert code == 200 and rows[-1]["t"] == "plugins"
    return rows


def slots(x):
    """{slot: (id, state, where from)} of the machines in use, and "UFX" ones."""
    out = {r["slot"]: (r["id"], r["state"], r["src"]) for r in um(x) if r["t"] == "slot" and (r["id"] or r["src"] == "empty")}
    return out | {f"UFX{r['ufx']}": (r["id"], r["state"]) for r in um(x) if r["t"] == "ufx"}


def offers(msgs):
    """{slot: (state, sha256, version, tag, label, name)} of the 'U' 'S' among these"""
    out = {}
    for m in msgs:
        if m[:2] != b"US":
            continue
        n = m[40]
        label, name = m[41:41 + n], m[42 + n:]
        assert m[41 + n] == len(name) and len(m) <= 80
        out[m[2]] = (m[3], m[8:40].hex() if any(m[8:40]) else "", m[4] | m[5] << 8, m[6] | m[7] << 8, label.decode(), name.decode())
    return out


def told(x, f):
    before = len(x.mod.msgs)
    f()
    x.w.run(60)
    return offers(bytes(m) for _, m in x.mod.msgs[before:])


def prints(x, *entries, seq=1):
    x.tell(bytes([*b"UP", seq, 0, len(entries), *(b for s, i, n in entries for b in (s, fp(i) >> 7, fp(i) & 127, n))]), 60)


def opened(root, name="ONE"):
    x = Lib(root)
    log = [ln for ln in said(x, lambda: (x.project(name), x.w.run(1700))) if ln.startswith("um:")]
    return x, log


@pytest.fixture
def x(tmp_path):
    return opened(tmp_path)[0]


@pytest.fixture
def two(x):
    install(x, "org.synth")
    install(x, "org.drum", "1.2.0", "1.1.0")
    install(x, "org.echo", kind="effect")
    return x


def saved(x, project="ONE"):
    x.w.run(300)
    x.project(project, count=1, why=SAVE)
    card(x)


# ---- the console, in 0.5.3's words
def test_the_words_of_the_console(two):
    x = two
    for said_, answer in (
            ("um=assign:1:org.synth", "U1 = org.synth"), ("um=assign:2:none", "none is not installed"), ("um=assign:6:org.synth", "usage: um=assign:<1..5>:<id> | um=clear:<1..5>"),
            ("um=assign:2:org.echo", "org.echo is an effect: um=fx:<1..4>:<id>"), ("um=put:3:org.gone:2.0.1:Gone", "U3 = org.gone (not installed: MISSING)"),
            ("um=put:4:org.drum:1.1.5", "U4 = org.drum"), ("um=put:4:org.drum:1.1", "usage: um=put:<1..5>:<id|->:<a.b.c>[:<name>]"), ("um=put:5:-:0.0.0", "U5 empty"),
            ("um=put:5:../x:1.0.0", "usage: um=put:<1..5>:<id|->:<a.b.c>[:<name>]"), ("um=put:5:x:1.0.256", "usage: um=put:<1..5>:<id|->:<a.b.c>[:<name>]"),
            ("um=fx:1:org.echo", "UFX1: org.echo"), ("um=fx:2:org.synth", "UFX2: org.synth is a machine: um=assign:<1..5>:<id>"), ("um=fx:2:gone", "UFX2: gone is not installed"),
            ("um=fx:2:-", "UFX2: empty"), ("um=fx:5:-", "usage: um=fx:<1..4>:<id|->"), ("um=clear:4", "U4 cleared"), ("um=clear:9", "usage: um=assign:<1..5>:<id> | um=clear:<1..5>"),
            ("um", "3 plugins: U1 org.synth SET U3 org.gone MISSING UFX1 org.echo SET")):
        assert x.pool(said_) == answer
    assert slots(x) == {1: ("org.synth", "SET", "saved"), 3: ("org.gone", "MISSING", "imported"), 4: ("", "EMPTY", "empty"), 5: ("", "EMPTY", "empty"), "UFX1": ("org.echo", "SET")}
    assert x.pool("um=empty") == "the project starts empty" and slots(x)[1] == ("", "EMPTY", "empty") and "UFX1" in slots(x)
    assert x.cmd("um=assign:2:none") == ((409, "none is not installed"), [])
    assert x.cmd("um=assign:2:org.synth") == ((200, ""), ["U2 = org.synth"])


# ---- the installed plugins
def test_what_is_installed_is_noted_on_the_card_and_there_after_a_restart(two, tmp_path):
    card(two)
    assert sorted(f.name for f in (tmp_path / NOTES).iterdir()) == sorted(f"{sha(n)[:32]}.txt" for n in ("org.synth1.0.0", "org.drum1.2.0", "org.echo1.0.0"))
    (tmp_path / NOTES / f"{'0' * 32}.txt").write_text("#sidecar plugin 1\nnot one\n")
    (tmp_path / NOTES / f"{'1' * 32}.txt").write_text(f"#sidecar plugin 2\n{line('org.newer')}\n")
    (tmp_path / NOTES / f"{'2' * 32}.txt").write_text(f"#sidecar plugin 1\r\n{line('org.hand')}")   # written by hand, nearly right
    before = [r for r in um(two) if r["t"] == "plugin"]
    y, _ = opened(tmp_path)
    after = [r for r in um(y) if r["t"] == "plugin"]
    key = lambda r: r["id"]
    assert sorted(before, key=key) == sorted(after, key=key) and len(after) == 3
    assert before[2] == {"t": "plugin", "id": "org.echo", "ver": "1.0.0", "size": 4096, "effect": True, "name": "ORG.ECHO", "slots": [], "fit": True, "older": False, "why": "",
                         "sha256": sha("org.echo1.0.0")}


def test_an_install_the_page_got_wrong_is_refused(x):
    good = line("org.synth").split("\t")
    for k, bad in ((0, "a b"), (0, ".x"), (0, "x" * 32), (1, "1.0"), (1, "1.0.0.0"), (2, "2.0.0"), (3, "thing"), (4, "12"), (4, "g" * 64), (5, "65536"), (6, ""), (7, "x" * 17), (8, "x" * 11), (8, "a\tb")):
        assert x.pool("um=add:" + "\t".join(good[:k] + [bad] + good[k + 1:])).startswith("usage: um=add"), (k, bad)
    assert [r for r in um(x) if r["t"] == "plugin"] == []
    assert x.pool("um=remove:12").startswith("usage") and x.pool("um=remove:" + "0" * 64) == "no such plugin"


def test_the_same_version_built_again_takes_the_others_place(two, tmp_path):
    two.pool("um=assign:1:org.synth")
    got = told(two, lambda: install(two, "org.synth", file="another build"))
    assert got == {0: (PLAYS, sha("another build"), 3, fp("org.synth"), "L org.synth", "ORG.SYNTH")}
    card(two)
    assert len([r for r in um(two) if r["t"] == "plugin" and r["id"] == "org.synth"]) == 1 and not (tmp_path / NOTES / f"{sha('org.synth1.0.0')[:32]}.txt").exists()


def test_as_many_as_there_is_room_for(x, tmp_path):
    for k in range(64):
        assert x.pool("um=add:" + line(f"org.p{k}")).endswith("installed")
    assert x.pool("um=add:" + line("org.more")) == "no room for another plugin: 64 are the most"
    x.w.run(3000)
    card(x)
    assert len(list((tmp_path / NOTES).iterdir())) == 64
    y, _ = opened(tmp_path)
    assert len([r for r in um(y) if r["t"] == "plugin"]) == 64
    assert y.pool("um=remove:" + sha("org.p71.0.0")) == "removed: " + sha("org.p71.0.0")
    assert y.pool("um=add:" + line("org.more")).endswith("installed")


def test_the_other_boxs_library_added_one(two, tmp_path):
    card(two)
    (tmp_path / NOTES / f"{sha('org.other1.0.0')[:32]}.txt").write_text(f"#sidecar plugin 1\n{line('org.other')}\n")
    assert two.pool("um=assign:1:org.other") == "org.other is not installed"
    assert two.pool("um=rescan") == "reading the installed plugins again"
    install(two, "org.now")                                       # while it reads
    two.w.run(500)
    assert {r["id"] for r in um(two) if r["t"] == "plugin"} == {"org.synth", "org.drum", "org.echo", "org.other", "org.now"}
    assert two.pool("um=assign:1:org.other") == "U1 = org.other"


# ---- what the mod is told
def test_the_mod_is_told_what_each_slot_offers(two):
    x = two
    assert told(x, lambda: x.pool("um=assign:2:org.drum")) == {1: (PLAYS, sha("org.drum1.2.0"), 3, fp("org.drum"), "L org.drum", "ORG.DRUM")}
    assert told(x, lambda: x.pool("um=fx:4:org.echo")) == {8: (PLAYS, sha("org.echo1.0.0"), 3, tag("ORG.ECHO"), "L org.echo", "ORG.ECHO")}
    assert told(x, lambda: x.pool("um=put:3:org.gone:1.0.0:Gone")) == {2: (MISSING, "", 0, fp("org.gone"), "", "Gone")}
    every = offers(x.tell(b"UG", 60))
    assert sorted(every) == list(range(9)) and [every[s][0] for s in range(9)] == [0, 1, 2, 0, 0, 0, 0, 0, 1]
    assert told(x, lambda: x.pool("um=clear:2")) == {1: (NONE, "", 0, 0, "", "")}
    assert sorted(told(x, lambda: x.project("TWO"))) == list(range(9))


def test_the_page_shows_what_became_of_an_offer(two):
    x = two
    x.pool("um=assign:1:org.synth")
    first = bytes.fromhex(sha("org.synth1.0.0"))[:4]
    for state, word in ((READY, "READY"), (ABSENT, "MISSING"), (REFUSED, "BAD"), (NO_WORD, "SET"), (READY, "READY")):
        x.tell(bytes([*b"UR", 0, state]) + first)
        assert slots(x)[1][1] == word
    x.tell(bytes([*b"UR", 0, ABSENT]) + b"none")                  # of another file than the slot's now
    assert slots(x)[1][1] == "READY"
    x.pool("um=assign:1:org.drum")
    assert slots(x)[1][1] == "SET"


def test_a_plugin_installed_later_fills_the_slots_that_name_it(two):
    x = two
    x.pool("um=put:1:org.late:1.0.5"), x.pool("um=put:2:org.late:0.9.0"), x.pool("um=put:3:org.late:1.2.0")
    got = told(x, lambda: install(x, "org.late", "1.1.0", "1.0.0"))
    assert {s: v[:2] for s, v in got.items()} == {0: (PLAYS, sha("org.late1.1.0"))}   # 0.9.0 is before what it takes, 1.2.0 after it
    got = told(x, lambda: install(x, "org.late", "0.9.0", "0.9.0"))
    assert {s: v[:2] for s, v in got.items()} == {1: (PLAYS, sha("org.late0.9.0"))}
    assert x.pool("um=assign:4:org.late") == "U4 = org.late"       # the newest
    assert [(r["ver"], r["older"]) for r in um(x) if r["t"] == "plugin" and r["id"] == "org.late"] == [("1.1.0", False), ("0.9.0", True)]
    got = told(x, lambda: x.pool("um=remove:" + sha("org.late1.1.0")))
    assert {s: v[0] for s, v in got.items()} == {0: MISSING, 3: MISSING}


# ---- the records
def test_the_slots_are_the_projects(two, tmp_path):
    x = two
    x.pool("um=assign:1:org.synth"), x.pool("um=put:2:org.gone:1.0.0:Gone"), x.pool("um=fx:1:org.echo")
    saved(x)
    one = slots(x)
    assert x.record(MACHINES).exists() and x.record(EFFECTS).exists()
    x.pool("um=clear:1"), x.pool("um=fx:1:-")
    x.w.run(300)
    assert slots(x) != one
    x.project("ONE", count=1, why=LOAD)                            # without a save: as it was
    assert slots(x) == one
    saved(x)
    y, _ = opened(tmp_path)
    assert slots(y) == one


def test_the_hash_is_kept_with_the_slot(two, tmp_path):
    """The mod gets it at once after a restart, also when nothing on this card says any more what was installed."""
    two.pool("um=assign:1:org.synth"), two.pool("um=put:2:org.gone:1.0.0")
    saved(two)
    for f in (tmp_path / NOTES).iterdir():
        f.unlink()
    y = Lib(tmp_path)
    got = told(y, lambda: y.project("ONE", count=1, why=LOAD))
    assert got[0] == (PLAYS, sha("org.synth1.0.0"), 3, fp("org.synth"), "L org.synth", "ORG.SYNTH") and got[1][0] == MISSING
    row = next(r for r in um(y) if r.get("slot") == 1)
    assert row["listed"] is False and row["state"] == "SET"


@pytest.mark.parametrize("damage, why", [(b"UM\x09\x09", "newer Sidecar"), (b"UM\x01\x01\x05org", "cannot be read"), (b"UM\x01\x01", "cannot be read")], ids=["newer", "cut", "empty"])
def test_a_record_it_cannot_take_stays_as_it_is(two, tmp_path, damage, why):
    two.pool("um=assign:1:org.synth"), two.pool("um=fx:1:org.echo")
    saved(two)
    two.w.box.send("REC_PUT", seq=1, owner=4, scope=0, item=0, key=MACHINES, total=len(damage), offset=0, data=damage)
    two.w.run(200)
    card(two)
    kept = two.record(MACHINES).read_bytes()
    assert kept.endswith(damage)
    y, log = opened(tmp_path)
    assert len(log) == 1 and why in log[0] and slots(y) == {"UFX1": ("org.echo", "SET")} and why in um(y)[-1]["locked"]
    answer = y.pool("um=assign:2:org.drum")
    assert answer.startswith("U2 = org.drum (until the next project load") and why in answer and slots(y)[2][0] == "org.drum"
    y.w.run(1500)
    card(y)
    assert y.record(MACHINES).read_bytes() == kept


# ---- a new project, and the sounds' fingerprints
def test_a_new_project_takes_the_slots_of_the_one_before(two):
    x = two
    x.pool("um=assign:1:org.synth"), x.pool("um=clear:2"), x.pool("um=fx:2:org.echo")
    x.w.run(1500)
    x.w.box.set_project(0x22, "TWO", count=0, why=0)
    x.w.run(500)
    assert slots(x) == {"UFX2": ("org.echo", "SET")}               # not yet: the sounds may say otherwise
    x.w.run(1500)
    assert slots(x) == {1: ("org.synth", "SET", "inherited"), "UFX2": ("org.echo", "SET")}
    card(x)
    assert x.record(MACHINES, "TWO").exists() and x.record(EFFECTS, "TWO").exists()


def test_the_sounds_say_which_machine_it_is(two):
    x = two
    x.pool("um=assign:1:org.synth"), x.pool("um=assign:2:org.synth"), x.pool("um=clear:3")
    prints(x, (1, "org.drum", 5), (2, "org.synth", 1), (2, "org.drum", 9), (3, "org.drum", 1), (4, "org.gone", 2), (5, "org.echo", 1))
    rows = {r["slot"]: r for r in um(x) if r["t"] == "slot"}
    assert (rows[1]["id"], rows[1]["src"], rows[1]["updated"]) == ("org.drum", "sounds", True)
    assert (rows[2]["id"], rows[2]["src"], rows[2]["mixed"]) == ("org.synth", "saved", True)          # one of its sounds uses it
    assert (rows[3]["id"], rows[3]["src"]) == ("", "empty")
    assert (rows[4]["id"], rows[4]["unknown"], rows[4]["want_fp"]) == ("", True, fp("org.gone"))
    assert (rows[5]["id"], rows[5]["unknown"]) == ("", True)       # an effect is no machine
    install(x, "org.gone")
    assert slots(x)[4] == ("org.gone", "SET", "sounds")


def test_a_new_project_with_sounds_of_its_own(two):
    x = two
    x.pool("um=assign:1:org.synth"), x.pool("um=assign:2:org.synth")
    x.w.run(1500)
    x.w.box.set_project(0x22, "TWO", count=0, why=0)
    x.w.run(300)
    prints(x, (1, "org.drum", 5))
    assert slots(x) == {1: ("org.drum", "SET", "sounds"), 2: ("org.synth", "SET", "inherited")}


def test_a_trigs_tag_when_the_rytm_does_not_tell_its_sounds(two):
    x = two
    x.pool("um=assign:1:org.synth")
    for s, i in ((1, "org.drum"), (2, "org.drum"), (3, "org.gone")):
        x.tell(bytes([*b"UT", s, fp(i) >> 7, fp(i) & 127]), 60)
    assert slots(x) == {1: ("org.synth", "SET", "saved"), 2: ("org.drum", "SET", "sounds")}
    install(x, "org.gone")
    assert slots(x)[3] == ("org.gone", "SET", "sounds")


# ---- a project of 0.5.3's
def was_053(root, projects, **files):
    rytm = root / ".rytm"
    for k in ("slots", "fxslots"):
        (rytm / k).mkdir(parents=True)
    (rytm / "projects.txt").write_text("".join(f"{k}\t{n}\t{i + 1}\t-\t-\n" for i, (k, n) in enumerate(projects.items())))
    for name, text in files.items():
        folder, end = {"map": ("slots", "txt"), "inf": ("slots", "inf"), "fx": ("fxslots", "txt"), "prev": ("slots", "txt.prev")}[name]
        (rytm / folder / f"@001.{end}").write_text(text)


FX = f"{tag('ECHO'):04x} ECHO\torg.echo 1.0.0\n\n0abc Kit only\n"


def test_a_053_projects_slots_are_taken_over(tmp_path):
    was_053(tmp_path, {"@001": "ONE", "@002": "TWO"}, map="U1 org.synth 1.0.0\r\nU4 org.gone 2.1.0\n", inf="U2 empty 0 0 - -\nU4 imported 0 77 org.gone 2.1.0 Gone\n", fx=FX)
    x, log = opened(tmp_path)
    assert log == ["um: the user machines are taken over from 0.5.3 (@001)"]
    want = {1: ("org.synth", "MISSING", "saved"), 2: ("", "EMPTY", "empty"), 4: ("org.gone", "MISSING", "imported"), "UFX1": ("org.echo", "MISSING")}
    assert slots(x) == want and next(r for r in um(x) if r.get("slot") == 4)["name"] == "Gone"
    install(x, "org.synth")
    assert slots(x)[1][1] == "SET"
    x.pool("um=clear:4")
    saved(x)
    assert (tmp_path / OWN / "slots/@001.txt").exists()
    y, log = opened(tmp_path)                                     # and never again
    assert log == [] and slots(y) == want | {1: ("org.synth", "SET", "saved"), 4: ("", "EMPTY", "empty")}


def test_a_053_map_cut_between_its_renames(tmp_path):
    was_053(tmp_path, {"@001": "ONE"}, prev="U1 org.synth 1.0.0\n")
    assert slots(opened(tmp_path)[0]) == {1: ("org.synth", "MISSING", "saved")}


@pytest.mark.parametrize("text", ["U1 org.synth 1.0\n", "U1 a 1.0.0\nU1 b 1.0.0\n", "U6 a 1.0.0\n", "x" * 5000], ids=["no version", "twice", "no such slot", "too long"])
def test_a_053_map_that_cannot_be_read_is_left_alone(tmp_path, text):
    was_053(tmp_path, {"@001": "ONE"}, map=text, fx=FX)
    x, log = opened(tmp_path)
    assert len(log) == 1 and "0.5.3's file cannot be read" in log[0] and slots(x) == {"UFX1": ("org.echo", "MISSING")}
    card(x)
    assert not x.record(MACHINES).exists() and (tmp_path / OWN / "slots/@001.txt").read_text() == text


def test_several_053_projects_of_one_name_are_asked_for(tmp_path):
    was_053(tmp_path, {"@001": "ONE", "@007": "ONE"}, map="U1 org.synth 1.0.0\n", fx=FX)
    x, log = opened(tmp_path)
    assert log == ["um: several 0.5.3 projects are named ONE (@001, @007): pool=import:<key> takes one"] and slots(x) == {}
    x.pool("pool=import:@001")
    x.w.run(500)
    assert slots(x) == {1: ("org.synth", "MISSING", "saved"), "UFX1": ("org.echo", "MISSING")}

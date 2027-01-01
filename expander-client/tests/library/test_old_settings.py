# SPDX-License-Identifier: GPL-3.0-or-later
"""What a 0.5.3 project has beside its lists, taken over when it is first opened (services/library/old_settings.cpp): its patterns,
kit settings, sequencer settings and songs, and the card's learned controllers. On the expander runtime's C build; the files are
test_bundle_parts.py's, laid out as 0.5.3 has them on its card, and read back through a bundle. README.md."""
import struct

import pytest

from lib_world import KIT, MODULATION, NONE, PROJECTS, SIDECAR, Lib, needs_c
from test_bundle_parts import (BOX_INS, FX, INS, INS_HEAD, KITS, MFX, OUTS, PATTERNS, SCENE, SONG, TRACKS, XY, lay, of_project, seqs, songs, sqp, to_play)
from test_bundles import bring_in, export, made, needs_053, old, post, read
from test_library import said

pytestmark = needs_c
LEARN = b"#sidecar learn 1\nQP always\nR 0 1 20 fader\nR 2 16 127 V1:P5 -40\nR 0 1 21 b\n"
SAVE, LOAD = 4, 2
ALL = {**{f"project/seq/p{k:03d}.sqp": d for k, d in PATTERNS.items()}, "project/seq/tracks.txt": TRACKS, **KITS,
       "project/songs/take-001.json": SONG, "project/songs/My Song.json": SONG[:-9]}


def card(d, files=ALL, projects={"@001": "ONE"}, key="@001", learn=None):
    """A bundle's names as 0.5.3's own on its card: project/ins.txt is ins/<key>.txt, project/ins/k001.txt ins/<key>/k001.txt."""
    r = d / ".rytm"
    r.mkdir(parents=True, exist_ok=True)
    if projects:
        (r / "projects.txt").write_text("".join(f"{k}\t{n}\t{i + 1}\t-\t-\n" for i, (k, n) in enumerate(projects.items())))
    for name, data in files.items():
        what, _, rest = name.removeprefix("project/").partition("/")
        f = r / what / key / rest if rest else r / f"{what[:-4]}/{key}.txt"
        f.parent.mkdir(parents=True, exist_ok=True)
        f.write_bytes(data)
    if learn is not None:
        (r / "learn.txt").write_bytes(learn)
    return d


def opened(d, ms=6000, **more):
    """(The controllers come before the project: they are the box's, and the Library reads them as it starts.)"""
    x = []
    log = said(None, lambda: (x.append(Lib(d, **more)), x[0].project("ONE"), x[0].w.run(ms)))
    return x[0], [ln for ln in log if ln.startswith("settings:")]


def again(x, ms=5000, **k):
    return [ln for ln in said(x, lambda: (x.project("ONE", **k), x.w.run(ms))) if ln.startswith("settings:")]


def has(x):
    x.indexed()
    return of_project(read(export(x)[0])[1])


def box_rec(x, scope, item, key, data=None):
    if data is not None:
        x.w.box.send("REC_PUT", seq=1, owner=4, scope=scope, item=item, key=key, total=len(data), offset=0, data=data)
    else:
        x.w.box.records.clear()
        x.w.box.send("REC_GET", seq=2, owner=4, scope=scope, item=item, key=key)
    x.w.run(50)
    return None if data is not None else bytes(x.w.box.records[-1].data)


@pytest.mark.parametrize("beside", [{}, {"play": True, "modulation": True}])
def test_all_of_a_053_project_is_taken_over(tmp_path, beside):
    x, log = opened(card(tmp_path), **beside)
    assert log == ["settings: taken over from 0.5.3 (@001): patterns 3, kits 5, songs 2, for every kit, sequencer"]
    assert has(x) == ALL and x.kits == {0: BOX_INS, 76: BOX_INS[:32] + KIT[32:]}
    now = tmp_path / f"Expander/shared/mods/{SIDECAR:08x}/rytm"
    assert (now / "seq/@001/p005.sqp").read_bytes() == PATTERNS[5] and (now / "songs/@001/take-001.json").read_bytes() == SONG


def test_once_it_is_saved_and_until_then_each_time(tmp_path):
    x = Lib(card(tmp_path))
    x.w.box.set_project(PROJECTS["ONE"], "ONE", count=1, why=SAVE)
    x.w.run(6000)
    assert has(x) == ALL
    assert len(again(x, count=1, why=LOAD)) == 1                  # loaded again with no save: the records went, and come again
    assert has(x) == ALL and len(songs(x)) == 2                   # (the songs are files: they stayed)
    x.project("ONE", count=2, why=SAVE)
    bring_in(x, lay(x, made(seqs({5: sqp((1, {3: [(50, 100, 24, 0)]}))}))))
    x.project("ONE", count=3, why=SAVE)
    assert again(x, count=3, why=LOAD) == []
    assert has(x)["project/seq/p005.sqp"] != PATTERNS[5]


def test_what_the_project_has_already_stays(tmp_path):
    """A project that an earlier build of the port opened, and that has been worked on since."""
    card(tmp_path)
    x = Lib(tmp_path)
    mine = {0: sqp((1, {3: [(50, 100, 24, 0)]}))}
    for f in (tmp_path / f"Expander/shared/mods/{SIDECAR:08x}").glob("rytm"):
        f.rename(tmp_path / "away")
    x.project("ONE"), x.indexed()
    ins, pad = (INS_HEAD + "SEND V1 0 0 9\n").encode(), XY.replace(b" 50", b" 51")
    bring_in(x, lay(x, made([*seqs(mine), ("project/xy/k009.txt", "project", pad, None, {}), ("project/scene.txt", "project", SCENE, None, {}),
                             ("project/ins/k001.txt", "project", ins, None, {})])))
    x.kits[76] = BOX_INS[:4] + bytes([2, 9, 9, 9]) + KIT[8:]       # the Rytm's own part, where the kit is no longer a new one's
    x.project("ONE", count=1, why=SAVE)
    (tmp_path / "away").rename(tmp_path / f"Expander/shared/mods/{SIDECAR:08x}/rytm")
    assert again(x, count=1, why=LOAD) == ["settings: taken over from 0.5.3 (@001): patterns 2, kits 4, songs 2, for every kit, sequencer"]
    here = has(x)
    assert here["project/seq/p000.sqp"] == mine[0] and here["project/seq/p127.sqp"] == PATTERNS[127]
    assert here["project/scene.txt"] == SCENE and here["project/ins/k001.txt"] == ins and here["project/xy/k009.txt"] == pad
    assert x.kits[76][4:8] == bytes([2, 9, 9, 9])


def test_what_cannot_be_read_is_left_and_counted(tmp_path):
    files = {"project/seq/p000.sqp": PATTERNS[0][:-6] + b"xx" + PATTERNS[0][-4:], "project/seq/p001.sqp": PATTERNS[0][:4] + b"\x09" + PATTERNS[0][5:],
             "project/scene/k001.txt": SCENE.replace(b"scene 2", b"scene 3"), "project/ins/k001.txt": b"i", "project/lfo/k001.txt": b"T1A V99 0\n",
             "project/xy/k002.txt": XY, "project/seq/p001.sqs": b"s", "project/seq/clip.sqp": b"c", "project/songs/.backup1.json": SONG,
             "project/songs/take-001.jsonl": b"{", "project/ins.txt": (INS_HEAD + "V1 A SAT 1 2 3 4\nOUT V1 POST 100 64 64 9\n").encode(),
             "project/ins/k003.txt": (INS_HEAD + "OUT V3 TRK 100 64 64 20\n").encode()}
    x, log = opened(card(tmp_path, files))
    assert log == ["settings: taken over from 0.5.3 (@001): patterns 0, kits 2, songs 0, for every kit; cannot be read: 5; kits with a DEC: 1; an OUT for every kit"]
    assert set(has(x)) == {"project/xy/k002.txt", "project/ins.txt", "project/ins/k003.txt"} and not songs(x)


def test_a_file_053_was_cut_in_the_middle_of_writing(tmp_path):
    card(tmp_path, {"project/seq/p005.sqp.prev": PATTERNS[5], "project/seq/p000.sqp": PATTERNS[0], "project/seq/p000.sqp.prev": PATTERNS[127],
                    "project/scene/k001.txt.prev": SCENE, "project/seq/tracks.txt.prev": TRACKS})
    (tmp_path / ".rytm/xy").mkdir()
    (tmp_path / ".rytm/xy/@001.txt.prev").write_bytes(XY)
    x, _ = opened(tmp_path)
    assert has(x) == {"project/seq/p000.sqp": PATTERNS[0], "project/seq/p005.sqp": PATTERNS[5], "project/scene/k001.txt": SCENE,
                      "project/seq/tracks.txt": TRACKS, "project/xy.txt": XY}


def test_several_projects_of_one_name_and_the_key_that_takes_one(tmp_path):
    x, log = opened(card(tmp_path, projects={"@001": "ONE", "@007": "ONE", "@000": "ONE"}, key="@007"))
    assert log == ["settings: several 0.5.3 projects are named ONE (@001, @007): pool=import:<key> takes one"]
    assert not x.items
    x.play(True)
    assert x.pool("pool=import:@007").endswith("PLAYING: STOP FIRST")
    x.play(False)
    assert x.pool("pool=import:@007") == "pool: import @007: READING"
    x.w.run(5000)
    assert has(x) == ALL


def test_a_card_of_before_the_slots_has_the_name_as_its_key(tmp_path):
    x, log = opened(card(tmp_path, {"project/xy/k009.txt": XY}, projects=None, key="ONE"))
    assert log == ["settings: taken over from 0.5.3 (ONE): patterns 0, kits 1, songs 0"] and has(x) == {"project/xy/k009.txt": XY}


def test_it_waits_until_the_rytm_stands_still(tmp_path):
    x = Lib(card(tmp_path))
    x.play(True)
    x.project("ONE")
    x.w.run(3000)
    assert not x.items
    x.play(False)
    x.w.run(5000)
    assert has(x) == ALL


def test_no_bundle_meanwhile(tmp_path):
    x = Lib(card(tmp_path))
    x.names_items = False                                         # the Rytm does not say which item is whose
    x.project("ONE")
    x.w.run(1000)
    got = post(x, "export", epoch=0)
    assert not got["ok"] and "0.5.3" in got["error"]
    log = [ln for ln in said(x, lambda: x.w.run(12000)) if ln.startswith("settings:")]
    assert log == ["settings: of 0.5.3 (@001) not all taken over: the Rytm did not say which patterns and kits it has"]
    x.names_items = True
    assert len(again(x, why=LOAD)) == 1 and has(x) == ALL


def test_another_project_in_the_middle(tmp_path):
    x = Lib(card(tmp_path))
    x.w.box.set_project(PROJECTS["ONE"], "ONE", count=0, why=0)
    x.w.run(400)
    x.w.box.set_project(PROJECTS["TWO"], "TWO")
    x.w.run(100)
    x.items.clear(), x.kits.clear()                               # (the box's are the new project's)
    x.w.run(3000)
    assert has(x) == {}
    x.project("ONE")
    x.w.run(6000)
    assert has(x) == ALL


def test_songs_keep_their_names_and_write_over_none(tmp_path):
    card(tmp_path, {"project/songs/take-001.json": b"{1}", "project/songs/take-002.json": b"{2}", "project/songs/Tune.json": b"{3}"})
    x = Lib(tmp_path)
    d = tmp_path / "Expander/boxes" / f"{x.w.box.box_id:08x}" / f"{SIDECAR:08x}" / "songs/ONE"
    d.mkdir(parents=True)
    for n, b in {"take-001": b"{9}", "take-002": b"{2}", "Tune": b"{8}"}.items():
        (d / f"{n}.json").write_bytes(b)
    x.project("ONE"), x.w.run(5000)
    assert songs(x) == {"take-001.json": b"{9}", "take-002.json": b"{2}", "Tune.json": b"{8}", "take-003.json": b"{1}", "Tune-1.json": b"{3}"}


def test_more_songs_than_one_listing_has(tmp_path):
    x, log = opened(card(tmp_path, {f"project/songs/take-{k:03d}.json": b"{%d}" % k for k in range(1, 41)}), ms=8000)
    assert len(songs(x)) == 40 and "songs 40" in log[0]


def route(port, ch, cc, what, t=0, depth=0):
    return struct.pack("<BBBBHbB", port, ch, cc, what, t, depth, 0)


def learn_rec(x):
    return box_rec(x, 1, 0, 0x21)


def asked(x):
    """What Modulation says of its learned controllers (common/learn_msg.h State)."""
    x.mod.msgs.clear()
    x.w.box.send("MSG", inst=x.mod.grants[MODULATION].control, stamp=NONE, data=b"MI\0\0")
    x.w.run(50)
    return [bytes(m[1]) for m in x.mod.msgs if bytes(m[1])[:2] == b"MI"][-1][2:]


def test_the_learned_controllers_come_with_the_first_project(tmp_path):
    x, log = opened(card(tmp_path, {}, learn=LEARN), modulation=True)
    assert log == ["settings: taken over from 0.5.3: learned controllers 3"]
    s = asked(x)
    assert s[3] == 3 and s[-1] == 2                               # all three are heard at once, and QPERF FADER is ALWAYS
    rec = learn_rec(x)
    assert rec[:4] == b"\1\3\0\0" and rec[4:12] == route(0, 0, 20, 0) and rec[20:] == route(0, 0, 21, 2)
    assert rec[12:16] == bytes([2, 15, 127, 3]) and rec[18] == 256 - 40
    x.w.box.send("MSG", inst=x.mod.grants[MODULATION].control, stamp=NONE, data=b"MI\3\0")   # all cleared: they stay so
    x.w.run(1000)
    assert again(x, why=LOAD) == [] and asked(x)[3] == 0


def test_a_learn_file_with_lines_it_cannot_read(tmp_path):
    x, log = opened(card(tmp_path, {}, learn=LEARN + b"R 0 1 22 NOSUCH\nR 9 1 1 a\n"))
    assert log == ["settings: 0.5.3's learn.txt has lines that cannot be read: 2", "settings: taken over from 0.5.3: learned controllers 3"]
    (tmp_path / "b").mkdir()
    x, log = opened(card(tmp_path / "b", {}, learn=LEARN.replace(b"learn 1", b"learn 2")))
    assert log == ["settings: 0.5.3's learn.txt cannot be read, or is a newer Sidecar's"]


@needs_053
def test_a_card_053_itself_wrote(tmp_path):
    """0.5.3's own code puts the same settings on a card, as files of its own: the names and the texts are its."""
    d = tmp_path / "card"
    (d / "Bundles").mkdir(parents=True)
    (d / "Bundles/a.sidecar.zip").write_bytes(made([(n, "seq" if n.endswith(".sqp") else "song" if "/songs/" in n else "project", b, None, {}) for n, b in ALL.items()], rytm="ONE"))
    old(d, "import", "/Bundles/a.sidecar.zip", "ONE")
    assert (d / ".rytm/seq/ONE/p005.sqp").exists() and (d / ".rytm/ins/ONE/k001.txt").exists()
    x, log = opened(d)
    assert log == ["settings: taken over from 0.5.3 (ONE): patterns 3, kits 5, songs 2, for every kit, sequencer"]
    assert has(x) == ALL and x.kits == {0: BOX_INS, 76: BOX_INS[:32] + KIT[32:]}

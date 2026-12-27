# SPDX-License-Identifier: GPL-3.0-or-later
"""A project bundle's patterns, kit settings, sequencer settings, songs and spare takes (services/library/bundle_parts.cpp) on
the expander runtime's C build, with PLAY and MODULATION beside the Library where they have a part in it, and the box's side
of the item numbers played by lib_world.py. That the texts are 0.5.3's: check_texts.cpp. README.md."""
import json
import os
import random
import struct
import sys
import zlib

import pytest

from lib_world import KIT, NONE, PLAY, PROJECTS, SIDECAR, Lib, needs_c
from test_bundles import EPOCH, FIRMWARE, bring_in, export, look, made, needs_053, old, own, post, read, refused, until
from test_library import sound

pytestmark = needs_c
HEAD = "# Sidecar LFOs: NAME TARGET PARAM WAVE RATE SYNC RETRIG DEPTH BASE DESIGN\n"
TRIANGLE = "0011012013014015016017017f1701601501401301201101"


def lfos(**set):
    names = [f"T{t}{s}" for t in range(1, 13) for s in "AB"] + ["FXA", "FXB"]
    return (HEAD + "".join(f"{n} {set.get(n, 'OFF 0 0 64 0 0 32 64')} {TRIANGLE}\n" for n in names)).encode()


def sqp(*tracks):
    """A pattern as 0.5.3 writes one with notes alone: (track, {step: [(pitch, velocity, length, micro)]})."""
    body = b""
    for t, steps in tracks:
        body += struct.pack("<BBHBBBBBH", t, 0x7F, 0, 0, 0, 60, 100, 18, len(steps))
        for i, notes in sorted(steps.items()):
            body += struct.pack("<HBbBBBB", i, 1, 0, 0, 0, 100, len(notes)) + b"".join(struct.pack("<BBHb", *n) for n in notes) + b"\0"
    body += b"END\0"
    return b"SQP1" + struct.pack("<BBHI", 2, len(tracks), 0, zlib.crc32(body)) + body


PATTERNS = {0: sqp((0, {0: [(60, 100, 72, 0)], 5: [(64, 90, 24, -3), (67, 91, 30, 4)]})),
            5: sqp((3, {k: [(40 + k % 30, 1 + k, 24, 0)] for k in range(0, 128, 2)}), (11, {127: [(36, 127, 96, 0)]})),
            127: sqp((8, {17: [(70, 33, 12, 0)]}))}
SCENE = b"#sidecar scene 2\nAB 1 12\nF 9000\nS 3\nL 1 V1:P5 100\nL 1 FX1:P2 16383\nL 12 V8:P16 0\n"
XY = b"#sidecar xy 1\nH 1\nX 1 V2:P3 50\nY 2 MORPH -100\n"
TRACKS = b"quant=1\npin=0x805\npinseq=0\npoly=2:4,1,2,64,127,1,-1,1\npoly=12:0,0,0,0,0,4,0,0\n"
SONG = json.dumps({"format": "sidecar-song", "project": "ONE", "events": [[0, "play", {}]] * 900}).encode()
INS_HEAD = ("# Sidecar inserts: CHAIN SLOT TYPE P1 P2 P3 P4 / PEQ CHAIN HPF LPF LOW HIGH / AMP CHAIN SLOT FILE / SEND Vn B1 B2 B3 / "
            "ROUTE B3 PRE|POST / OUT Vn TRK|PRE|POST LEV PAN WID DEC\n")
FX = ("V1 A FILTER 80 20 0 0\nV3 B AMP 12 64 64 100\nAMP V3 B Plexi Crunch.namb\nB2 A SPACE 50 0 80 60 40\nM1 A SAT 30 64 0 127\nPEQ V2 20 0 64 70\n"
      "PEQ B1 30 10 64 64\nSC V1 PUMP BD 90 0 20 60 40 50\nSCK V4 DUCK SD 50 70 10 50 33 20\nROUTE B3 POST\n")
OUTS = "OUT V2 PRE 90 64 64 0\nOUT V7 POST 100 0 127 0\n"
MFX = "MFX 0 MIX 101 1 2 3 4 5 -12\n"
INS = (INS_HEAD + FX + OUTS + MFX).encode()
BOX_INS = bytes([0, 100, 64, 64, 1, 90, 64, 64] + [0, 100, 64, 64] * 4 + [2, 100, 0, 127, 0, 100, 64, 64, 30, 87, 0, 127])   # what of INS is the Rytm's
KITS = {"project/ins.txt": (INS_HEAD + "V8 A TREMOLO 1 2 3 4\n").encode(), "project/ins/k001.txt": INS, "project/ins/k077.txt": (INS_HEAD + OUTS).encode(),
        "project/lfo.txt": lfos(T1A="V1 4 1 64 0 0 32 64"), "project/lfo/k001.txt": lfos(T3B="B1 17 5 18 1 2 -64 64", FXA="MFX 10 7 127 0 1 63 64"),
        "project/lfo/k128.txt": lfos(), "project/scene/k001.txt": SCENE, "project/scene/k040.txt": SCENE.replace(b"9000", b"1"), "project/xy/k009.txt": XY}


def seqs(patterns=PATTERNS):
    return [(f"project/seq/p{k:03d}.sqp", "seq", d, None, {}) for k, d in patterns.items()]


def everything():
    return (seqs() + [("project/seq/tracks.txt", "project", TRACKS, None, {})] + [(n, "project", d, None, {}) for n, d in KITS.items()]
            + [("project/songs/take-001.json", "song", SONG, None, {}), ("project/songs/My Song.json", "song", SONG[:-9], None, {})])


def of_project(data):
    return {n: d for n, d in data.items() if n.startswith(("project/seq/", "project/ins", "project/lfo", "project/scene", "project/xy", "project/songs/"))}


def lay(x, bundle, name="b.sidecar.zip"):
    d = x.dir / "Expander/shared/Bundles"
    d.mkdir(parents=True, exist_ok=True)
    (d / name).write_bytes(bundle)
    return name


def songs(x, project="ONE"):
    d = x.dir / "Expander" / "boxes" / f"{x.w.box.box_id:08x}" / f"{SIDECAR:08x}" / "songs" / project
    return {p.name: p.read_bytes() for p in d.iterdir()} if d.is_dir() else {}


def lib(d, **more):
    d.mkdir(exist_ok=True)
    x = Lib(d, **more)
    x.project("ONE")
    x.indexed()
    return x


def to_play(x, *data, ms=100):
    x.w.box.send("MSG", inst=x.mod.grants[PLAY].control, stamp=NONE, data=bytes(data))
    x.w.run(ms)


@pytest.mark.parametrize("beside", [{}, {"play": True, "modulation": True}])
def test_everything_goes_in_and_comes_out_the_same(tmp_path, beside):
    x = lib(tmp_path / "a", **beside)
    x.w.box.send("LIVE", kit=7, pattern=9, sounds=0, sound=[])
    x.items.update({(0, 0): 9, (1, 0): 7})                        # the ones on the screen have theirs already
    plan, s = bring_in(x, lay(x, made(everything(), rytm="ONE")))
    assert plan["parts"] == {"patterns": 3, "kits": 6, "songs": 2, "sequencer": True}
    assert plan["not_yet"] == {"sends": 0, "decays": 0, "outs": False, "copies": 0, "unread": 0, "old_lists": 0, "rytm": 0, "packages": 0}
    assert sorted(x.items) == [(0, 0), (0, 5), (0, 127), (1, 0), (1, 8), (1, 39), (1, 76), (1, 127)]
    assert x.kits == {0: BOX_INS, 76: BOX_INS[:32] + KIT[32:]}
    assert songs(x) == {"take-001.json": SONG, "My Song.json": SONG[:-9]} and not own(x).exists()
    m, data = read(export(x)[0])
    here = of_project(data)
    assert here == {n: d for n, _, d, _, _ in everything()}
    kinds = {e["name"]: e["kind"] for e in m["entries"]}
    assert all(kinds[n] == k for n, k, _, _, _ in everything())


def test_a_reload_takes_the_records_back_and_a_save_keeps_them(tmp_path):
    x = lib(tmp_path / "a")
    x.w.box.set_project(PROJECTS["ONE"], "ONE", count=1, why=4)
    x.w.run(500)
    bring_in(x, lay(x, made(everything(), rytm="ONE")))
    x.kits.clear()                                                # the kits themselves are the project's too
    x.project("ONE", count=1, why=2)
    assert set(of_project(read(export(x)[0])[1])) == {"project/songs/take-001.json", "project/songs/My Song.json"}
    bring_in(x, "b.sidecar.zip")                                  # the songs are there: not a second time
    assert len(songs(x)) == 2
    x.project("ONE", count=2, why=4)
    x.project("ONE", count=2, why=2)
    assert len(of_project(read(export(x)[0])[1])) == len(everything())


def test_what_the_bundle_does_not_have_stays(tmp_path):
    x = lib(tmp_path / "a")
    bring_in(x, lay(x, made(everything(), rytm="ONE")))
    new = sqp((1, {3: [(50, 100, 24, 0)]}))                       # over a longer one: none of its steps are left
    bring_in(x, lay(x, made([*seqs({5: new}), ("project/xy/k001.txt", "project", XY, None, {})], rytm="ONE"), "c.sidecar.zip"))
    here = of_project(read(export(x)[0])[1])
    assert here == {**{n: d for n, _, d, _, _ in everything()}, "project/seq/p005.sqp": new, "project/xy/k001.txt": XY}


def test_songs_never_write_over_a_take(tmp_path):
    x = lib(tmp_path / "a")
    take = lambda n, d: (f"project/songs/{n}.json", "song", d, None, {})
    bring_in(x, lay(x, made([take("take-001", b"{1}"), take("take-002", b"{2}"), take("Tune", b"{3}")])))
    bring_in(x, lay(x, made([take("take-001", b"{4}"), take("take-002", b"{2}"), take("Tune", b"{5}")]), "c.sidecar.zip"))
    assert songs(x) == {"take-001.json": b"{1}", "take-002.json": b"{2}", "Tune.json": b"{3}", "take-003.json": b"{4}", "Tune-1.json": b"{5}"}


def test_what_does_not_go_in_is_counted(tmp_path):
    x = lib(tmp_path / "a")
    ruined = PATTERNS[0][:-6] + b"xx" + PATTERNS[0][-4:]
    entries = [("project/seq/p000.sqp", "seq", ruined, None, {}), ("project/seq/p128.sqp", "seq", PATTERNS[5], None, {}),
               ("project/seq/p001.sqs", "seq", b"s", None, {}), ("project/kits/k001.sks", "project", b"k", None, {}),
               ("project/ins.txt", "project", b"i", None, {}), ("project/ins/k001.txt", "project", b"i", None, {}),
               ("project/scene/k001.txt", "project", SCENE.replace(b"scene 2", b"scene 3"), None, {}),
               ("project/lfo/k001.txt", "project", HEAD.encode() + b"T1A V99 0 0 0 0 0 0 0\n", None, {}),
               ("project/songs/sub/a.json", "song", b"{}", None, {}), ("project/later.txt", "project", b"?", None, {}),
               ("project/xy/k002.txt", "project", XY, None, {})]
    plan, _ = bring_in(x, lay(x, made(entries)))
    assert plan["not_yet"] == {"sends": 0, "decays": 0, "outs": False, "copies": 2, "unread": 8, "old_lists": 0, "rytm": 0, "packages": 0}
    assert plan["parts"] == {"patterns": 0, "kits": 1, "songs": 0, "sequencer": False}
    assert of_project(read(export(x)[0])[1]) == {"project/xy/k002.txt": XY}


def test_insert_settings_the_port_has_no_place_for_are_counted(tmp_path):
    x = lib(tmp_path / "a")
    ins = lambda s: (INS_HEAD + s).encode()
    plan, _ = bring_in(x, lay(x, made([("project/ins.txt", "project", ins("V1 A SAT 1 2 3 4\nOUT V1 POST 100 64 64 9\n"), None, {}),
                                       ("project/ins/k001.txt", "project", ins("SEND V1 0 0 90\nSEND V8 1 2 3\nPEQ B1 100 90 64 64\n"), None, {}),
                                       ("project/ins/k002.txt", "project", ins("SEND V1 0 5 0\nOUT V3 TRK 100 64 64 20\n"), None, {}),
                                       ("project/ins/k003.txt", "project", ins("SEND V1 0 0 0\n"), None, {})])))
    assert plan["parts"]["kits"] == 4
    assert plan["not_yet"] == {"sends": 2, "decays": 2, "outs": True, "copies": 0, "unread": 0, "old_lists": 0, "rytm": 0, "packages": 0}
    here = of_project(read(export(x)[0])[1])
    assert here["project/ins.txt"] == ins("V1 A SAT 1 2 3 4\n")
    assert here["project/ins/k001.txt"] == ins("PEQ B1 100 27 64 64\n")   # an LPF that crosses the HPF opens as far as it takes
    assert here["project/ins/k002.txt"] == here["project/ins/k003.txt"] == ins("")


def test_what_only_the_rytms_kit_has_goes_out(tmp_path):
    """OUT and the buses' filters are the kit's own: one that has them and no record is written with the project's inserts, as it plays."""
    x = lib(tmp_path / "a")
    x.items.update({(1, 0): 21, (1, 4): 22, (1, 5): 23})
    x.kits.update({0: BOX_INS, 5: KIT[:32] + bytes([0, 127, 9, 100])})
    ins = lambda s: (INS_HEAD + s).encode()
    assert of_project(read(export(x)[0])[1]) == {"project/ins/k001.txt": ins("PEQ B1 30 10 64 64\n" + OUTS), "project/ins/k006.txt": ins("PEQ B2 9 18 64 64\n")}
    default = "V8 A TREMOLO 1 2 3 4\n"
    bring_in(x, lay(x, made([("project/ins.txt", "project", ins(default), None, {})])))
    assert of_project(read(export(x)[0])[1]) == {"project/ins.txt": ins(default), "project/ins/k001.txt": ins(default + "PEQ B1 30 10 64 64\n" + OUTS),
                                                 "project/ins/k006.txt": ins(default + "PEQ B2 9 18 64 64\n")}


@pytest.mark.parametrize("job", ["export", "import"])
def test_a_box_that_does_not_say_what_a_kit_has(tmp_path, job):
    x = lib(tmp_path / "a")
    x.items[1, 0], x.names_kits = 21, False
    if job == "import":
        look(x, lay(x, made([("project/ins/k001.txt", "project", INS, None, {})])))
    assert post(x, job, **({"epoch": 0} if job == "export" else {}))["ok"]
    for _ in range(300):
        s = x.get("/bundle/status")[1]
        if s["phase"] == "FAILED":
            break
        x.w.run(100)
    assert "did not answer for a kit's OUT settings" in s["msg"]


def test_a_newer_sidecars_records_stay_as_they_are(tmp_path):
    x = lib(tmp_path / "a")
    x.items.update({(0, 5): 20, (1, 0): 21})
    newer = {(4, 20, 0x200): b"SQP1\x09" + bytes(40), (3, 21, 0x20): b"\x09" + bytes(100)}
    for (scope, item, key), d in newer.items():
        x.w.box.send("REC_PUT", seq=1, owner=4, scope=scope, item=item, key=key, total=len(d), offset=0, data=d)
        x.w.run(50)
    f, s = export(x)
    assert not of_project(read(f)[1]) and "a newer Sidecar" in s["msg"]
    _, s = bring_in(x, lay(x, made(seqs(), rytm="ONE")))
    assert "1 patterns or kit settings did not go in" in s["msg"]
    assert set(of_project(read(export(x)[0])[1])) == {"project/seq/p000.sqp", "project/seq/p127.sqp"}
    x.w.box.records.clear()
    x.w.box.send("REC_GET", seq=2, owner=4, scope=4, item=20, key=0x200)
    x.w.run(50)
    assert bytes(x.w.box.records[-1].data) == newer[4, 20, 0x200]


def test_a_box_that_has_no_item_left(tmp_path):
    x = lib(tmp_path / "a")
    x.most_items = 2
    _, s = bring_in(x, lay(x, made(everything())))
    assert "patterns or kit settings did not go in" in s["msg"] and len(x.items) == 2


def test_a_box_that_does_not_answer(tmp_path):
    x = lib(tmp_path / "a")
    x.names_items = False
    assert post(x, "export", epoch=0)["ok"]
    for _ in range(300):
        s = x.get("/bundle/status")[1]
        if s["phase"] == "FAILED":
            break
        x.w.run(100)
    assert "did not say which patterns and kits" in s["msg"] and not own(x).exists()


def test_the_project_loaded_again_while_it_goes_in(tmp_path):
    """Its records are read again: the import starts them over, and the songs are there once."""
    for ms in range(20, 1500, 170):
        x = lib(tmp_path / f"a{ms}")
        look(x, lay(x, made(everything(), rytm="ONE")))
        assert post(x, "import")["ok"]
        x.w.run(ms)
        x.w.box.set_project(PROJECTS["ONE"], "ONE", count=0, why=2)
        s = until(x, "DONE")
        x.w.run(500)
        assert songs(x) == {"take-001.json": SONG, "My Song.json": SONG[:-9]}, ms
        if s["phase"] == "DONE":
            here = of_project(read(export(x)[0])[1])
            assert len(here) in (2, len(everything())), ms       # reloaded after it was done, or before


def test_the_samplers_spare_takes_go_along_unless_they_are_not_wanted(tmp_path):
    d = tmp_path / "a"
    d.mkdir()
    sound(d, "ONE/SMP_001", "ONE/deep/er/SMP_002", "TWO/SMP_003", "kick", "ONE/.hidden/x")
    x = lib(d)
    m, data = read(export(x)[0])
    assert {n for n in data if n.startswith("files/")} == {"files/Samples/ONE/SMP_001.wav", "files/Samples/ONE/deep/er/SMP_002.wav"}
    assert {e["kind"] for e in m["entries"] if e["name"].startswith("files/")} == {"take"}
    assert post(x, "export", takes=0)["ok"]
    s = until(x, "DONE")
    _, data = read(x.dir / "Expander" / "shared" / s["file"][1:])
    assert not [n for n in data if n.startswith("files/")]


def test_edits_just_made_in_play_are_in_it_and_an_import_is_what_plays(tmp_path):
    x = lib(tmp_path / "a", play=True)
    x.w.box.send("LIVE", kit=7, pattern=9, sounds=0, sound=[])
    x.items[0, 0] = 9
    line = lambda text, ms=30: to_play(x, 0x60, 1, *text.encode(), ms=ms)
    to_play(x, 0x35, 1, ms=300)
    to_play(x, 0x2D, 1, 2, 0, 127, 0, 9, 127, 127, ms=300)     # pattern 1 plays, item 9; none queued
    line("seq=track:1:on"), line("seq=step:1:5:50:90")
    f, _ = export(x)                                              # its edits are saved 200 ms later by themselves
    _, data = read(f)
    one = data["project/seq/p000.sqp"]
    line("seq=step:1:9:51:90", 500)
    assert of_project(read(export(x)[0])[1])["project/seq/p000.sqp"] != one
    bring_in(x, f.name)
    line("seq=step:1:12:52:90", 500)                              # an edit in Play goes onto what was brought in, not onto what it had
    now = of_project(read(export(x)[0])[1])["project/seq/p000.sqp"]
    assert len(now) == len(one) + 14                              # a step with one note


@pytest.mark.skipif(not FIRMWARE, reason="needs 0.5.3's sources (SIDECAR_FIRMWARE)")
@pytest.mark.parametrize("seed", range(6))
def test_patterns_of_every_kind_stay_whole(tmp_path, seed):
    """Random patterns as 0.5.3's own tool packs them: locks, conditions, seeds, poly configs, speeds and directions."""
    sys.path.insert(0, f"{FIRMWARE}/sim")
    try:
        import protocol
    finally:
        sys.path.pop(0)
    r, files = random.Random(seed), {}
    for p in r.sample(range(128), 10):
        tracks = []
        for t in sorted(r.sample(range(12), r.randrange(1, 5))):
            steps = {i: dict(flags=1, strum=r.randrange(4), chd=r.randrange(4), inv=0, prob=r.randrange(1, 101),
                             notes=[(r.randrange(128), r.randrange(1, 128), r.randrange(1, 400), r.randrange(-11, 12)) for _ in range(r.randrange(1, 5))],
                             locks=[(k, r.randrange(16384)) for k in sorted(r.sample(range(16), r.randrange(4)))])
                     for i in r.sample(range(128), r.choice([1, 8, 40, 128]))}
            tracks.append(dict(track=t, length=r.choice([0, 16, 100]), steps=steps, speed=r.randrange(3), dir=r.randrange(3),
                               poly=(r.randrange(9), 1, r.randrange(1, 5), r.randrange(128), 5, 2)))
        files[p] = protocol.sqp_pack(tracks, seed=(1, r.randrange(65536)), scale=(r.randrange(12), r.randrange(4), 1))
    x = lib(tmp_path / "a")
    plan, _ = bring_in(x, lay(x, made(seqs(files), rytm="ONE")))
    assert plan["parts"]["patterns"] == len(files), plan["not_yet"]
    here = of_project(read(export(x)[0])[1])
    for p, d in files.items():
        assert protocol.sqp_unpack(here[f"project/seq/p{p:03d}.sqp"]) == protocol.sqp_unpack(d), p
    assert len(here) == len(files)


@needs_053
def test_0_5_3_reads_it_and_writes_it_again(tmp_path):
    x = lib(tmp_path / "a")
    bring_in(x, lay(x, made(everything(), rytm="ONE")))
    f, _ = export(x)
    d = tmp_path / "old"
    (d / "Bundles").mkdir(parents=True)
    (d / "Bundles/a.sidecar.zip").write_bytes(f.read_bytes())
    old(d, "import", "/Bundles/a.sidecar.zip", "FROM HERE")
    m, there = read(d / old(d, "export", "FROM HERE", EPOCH)[1:])
    _, here = read(f)
    assert of_project(there) == of_project(here)
    kinds = lambda man: {e["name"]: (e["kind"], e.get("format")) for e in man["entries"] if of_project({e["name"]: 0})}
    assert kinds(m) == kinds(read(f)[0])

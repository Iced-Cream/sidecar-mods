# SPDX-License-Identifier: GPL-3.0-or-later
"""Project bundles (services/library/bundles.h) on the expander runtime's C build: a project exported to the card, the
archive read with Python's zipfile and with 0.5.3's own bundle.py where it is there (SIDECAR_FIRMWARE), and imported into
an empty project on another card and on the same one. README.md."""
import hashlib
import io
import json
import os
import random
import subprocess
import sys
import urllib.parse
import wave
import zipfile
import zlib
from pathlib import Path

import pytest

from lib_world import LIBRARY, PROJECTS, SIDECAR, Lib, needs_c
from test_library import card, files, put, sound

pytestmark = needs_c
EPOCH = 1766484000                                                # 2025-12-23 10:00:00 UTC
FIRMWARE = os.environ.get("SIDECAR_FIRMWARE")


def post(x, what, **form):
    code, got = 0, x.to("q", f"POST /bundle/{what}\n{urllib.parse.urlencode(form)}")
    text = b"".join(m[12:] for m in got)
    assert got and got[0][3:4] == b"d", got
    return json.loads(text)


def status(x):
    return x.get("/bundle/status")[1]


def until(x, *phases, steps=400):
    for _ in range(steps):
        s = status(x)
        if s["phase"] in phases:
            x.w.run(100)
            return s
        assert s["phase"] not in ("FAILED", "CANCELLED", "DONE", "READY"), (s["phase"], s["msg"])
        x.w.run(100)
    raise AssertionError(s)


def export(x, epoch=EPOCH):
    s = post(x, "export", **({"epoch": epoch} if epoch else {}))
    assert s["ok"] and s["job"] == "export", s
    s = until(x, "DONE")
    f = x.dir / "Expander" / "shared" / s["file"][1:]
    assert f.stat().st_size == s["bytes"]
    return f, s


def look(x, name):
    s = post(x, "verify", path=f"/Bundles/{name}")
    assert s["ok"], s
    until(x, "READY")
    return x.get("/bundle/plan")[1]


def bring_in(x, name):
    plan = look(x, name)
    assert post(x, "import")["ok"]
    return plan, until(x, "DONE")


def refused(x, name):
    s = post(x, "verify", path=f"/Bundles/{name}")
    assert s["ok"], s
    return until(x, "FAILED")["msg"]


def own(x):
    """The mod's folder of a bundle under way: gone when it is over."""
    return x.dir / "Expander" / "boxes" / f"{x.w.box.box_id:08x}" / f"{SIDECAR:08x}" / "library" / "bundle"


def read(f):
    """A bundle as Python's zipfile and 0.5.3's tool read it: its manifest and its entries."""
    with zipfile.ZipFile(f) as z:
        assert z.testzip() is None
        names, data = z.namelist(), {i.filename: z.read(i) for i in z.infolist()}
        at = {i.filename: i.header_offset for i in z.infolist()}
    assert names[0] == "manifest.json"
    m = json.loads(data.pop("manifest.json"))
    assert [e["name"] for e in m["entries"]] == names[1:]
    for e in m["entries"]:
        assert e["sha256"] == hashlib.sha256(data[e["name"]]).hexdigest() and e["size"] == len(data[e["name"]])
    if FIRMWARE:
        got = subprocess.run([sys.executable, "-I", f"{FIRMWARE}/tools/bundle.py", "verify", str(f)], capture_output=True, text=True)
        assert got.returncode == 0, got.stdout + got.stderr
    assert at[names[0]] == 0
    return m, data


def rows(x, lst, *banks):
    """What the lists hold, without what a voice did with it."""
    return {(b, r[0]): (r[1], r[2], r[4]) for b in banks for r in x.bank(lst, b)["rows"]}


def sfz(x, name, text):
    f = x.dir / "Expander" / "shared" / "Samples" / name
    f.parent.mkdir(parents=True, exist_ok=True)
    f.write_text(text)


def inst(x, row, path):
    assert x.pool(f"pool=inst:set:{row}:{path}").endswith("READING")
    x.w.run(400)
    assert x.row("inst", row)[0]


@pytest.fixture
def x(tmp_path):
    sound(tmp_path, "kick", "snare", "Drums/one", "Drums/Deep/two", "far")
    x = Lib(tmp_path / ".")
    x.project("ONE")
    x.indexed()
    return x


@pytest.fixture
def full(x):
    """A project with something of everything a bundle carries here."""
    sfz(x, "Drums/kit.sfz", "<group>\n<region> sample=one.wav key=36\n<region> sample=Deep/two.wav key=38\n"
                            "<region> sample=/Samples/far.wav key=40 volume=-3\n")
    x.rescan()
    put(x, "A001", "/shared/Samples/kick.wav")
    put(x, "C127", "/shared/Samples/snare.wav", "wt")
    inst(x, "B003", "/Samples/Drums/kit.sfz")
    x.select("A001")
    x.w.run(300)
    assert x.cmd("juno=load:3")[0][0] in (200, 400)
    return x


def other(tmp_path, bundle, *names, name="here.sidecar.zip"):
    """Another card with this bundle on it."""
    d = tmp_path / "other"
    (d / "Expander/shared/Bundles").mkdir(parents=True, exist_ok=True)
    (d / "Expander/shared/Bundles" / name).write_bytes(bundle if isinstance(bundle, bytes) else bundle.read_bytes())
    sound(d, *names)
    y = Lib(d)
    y.project("TWO")
    y.indexed()
    return y


def made(entries, rytm="TWO", missing=(), **more):
    """A bundle as another Sidecar might write it: [(name, kind, bytes, paths, more)]."""
    man = {"format": "sidecar-bundle", "version": 1, "min_reader": 1, "created": "", "clock": "none",
           "sidecar": {"version": "0.5.3", "board": "pi4"}, "project": {"rytm_name": rytm, "key": "@007"}, "formats": {}, "entries": [
               {"name": n, "kind": k, "size": len(d), "sha256": hashlib.sha256(d).hexdigest(), **({"paths": p} if p else {}), **m}
               for n, k, d, p, m in entries], "missing": list(missing), **more}
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as z:
        z.writestr("manifest.json", json.dumps(man))
        for n, _, d, _, _ in entries:
            z.writestr(n, d)
    return out.getvalue()


def ref(d, path, name=""):
    return f"{hashlib.sha256(d).hexdigest()} {len(d)} {path}\t{name}"


def wav(n, k=1):
    out = io.BytesIO()
    with wave.open(out, "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000), w.writeframes(random.Random(k).randbytes(2 * n))
    return out.getvalue()


def sample(path, d, kind="sample", **m):
    return (f"files{path}", kind, d, [path], m)


def pool(text, which="samples", fmt="samplepool"):
    return (f"project/{which}.pool.txt", "pool", f"#sidecar {fmt} 1\n{text}".encode(), None, {"format": {"name": fmt, "version": 1}})


# ---- export
def test_a_project_and_its_files_are_a_bundle_that_0_5_3_reads(full):
    f, s = export(full)
    assert f.name == "ONE 20251223-1000.sidecar.zip" and "is on the card" in s["msg"]
    m, data = read(f)
    assert m["project"] == {"rytm_name": "ONE", "key": "ONE"} and m["created"] == "2025-12-23T10:00:00Z" and m["clock"] == "browser"
    assert m["missing"] == [] and m["formats"]["samplepool"] == m["formats"]["instpool"] == 1
    kinds = {e["name"]: e["kind"] for e in m["entries"]}
    assert {n for n, k in kinds.items() if k in ("sample", "sfz")} == {f"files/Samples/{n}" for n in (
        "kick.wav", "snare.wav", "far.wav", "Drums/kit.sfz", "Drums/one.wav", "Drums/Deep/two.wav")}
    assert [e["abs_refs"] for e in m["entries"] if e["kind"] == "sfz"] == [True]
    for n, k in kinds.items():
        if n.startswith("files/"):
            assert data[n] == (full.dir / "Expander/shared" / n[6:]).read_bytes()
    text = data["project/samples.pool.txt"].decode().split("\n")
    assert text[0] == "#sidecar samplepool 1" and text[1].startswith("A001 sample " + hashlib.sha256(data["files/Samples/kick.wav"]).hexdigest())
    assert "H003 input BD" in text and "H011 builtin PAD" in text
    text = data["project/instruments.pool.txt"].decode().split("\n")
    assert text[1].startswith("B003 instrument ") and [t.split(" ")[-1] for t in text[2:5]] == [
        "/Samples/Drums/one.wav", "/Samples/Drums/Deep/two.wav", "/Samples/far.wav"]
    assert "smp A001 " in data["project/pool-used.txt"].decode()
    assert not own(full).exists()


def test_several_instruments_that_share_samples(x):
    for k in range(5):
        sfz(x, f"I{k}.sfz", f"<region> sample=kick.wav key={k}\n<region> sample=Drums/{'one' if k & 1 else 'Deep/two'}.wav key=60\n")
    x.rescan()
    for k in range(5):
        inst(x, f"A00{k + 1}", f"/Samples/I{k}.sfz")
    m, data = read(export(x)[0])
    text = data["project/instruments.pool.txt"].decode()
    assert text.count(" instrument ") == 5 and text.count("\n m ") == 10 and len([n for n in data if n.startswith("files/")]) == 8


def test_two_of_one_minute_and_one_without_a_clock(x):
    put(x, "A001", "/shared/Samples/kick.wav")
    assert [export(x)[0].name for _ in range(3)] == [f"ONE 20251223-1000{n}.sidecar.zip" for n in ("", " 2", " 3")]
    f = export(x, 0)[0]
    assert f.name == "ONE 001.sidecar.zip" and read(f)[0]["clock"] == "none"


def test_a_project_with_the_template_only_is_a_bundle_too(x):
    m, _ = read(export(x)[0])
    assert {e["name"] for e in m["entries"]} <= {"project/pool-used.txt"} and m["missing"] == []


def test_what_is_not_on_the_card_is_named(full):
    (full.dir / "Expander/shared/Samples/kick.wav").unlink()
    (full.dir / "Expander/shared/Samples/Drums/one.wav").unlink()
    full.rescan()
    f, s = export(full)
    m, data = read(f)
    assert sorted(m["missing"]) == ["/Samples/Drums/one.wav", "/Samples/kick.wav"] and "not in it: 2" in s["msg"]
    assert b"/Samples/kick.wav\tkick" in data["project/samples.pool.txt"] and "files/Samples/kick.wav" not in data


def test_a_file_longer_than_a_read(x):
    (x.dir / "Expander/shared/Samples/long.wav").write_bytes(wav(700000))
    x.rescan()
    put(x, "A001", "/shared/Samples/long.wav")
    m, data = read(export(x)[0])
    assert len(data["files/Samples/long.wav"]) == 1400044


def test_only_one_at_a_time_and_a_cancel_leaves_nothing(x):
    (x.dir / "Expander/shared/Samples/long.wav").write_bytes(wav(3000000))
    x.rescan()
    put(x, "A001", "/shared/Samples/long.wav")
    assert post(x, "export", epoch=EPOCH)["ok"]
    assert "busy" in post(x, "export", epoch=EPOCH)["error"]
    assert post(x, "cancel")["phase"] == "CANCELLED"
    x.w.run(500)
    assert not own(x).exists() and not (x.dir / "Expander/shared/Bundles").exists()
    export(x)


def test_another_project_ends_an_export(x):
    (x.dir / "Expander/shared/Samples/long.wav").write_bytes(wav(3000000))
    x.rescan()
    put(x, "A001", "/shared/Samples/long.wav")
    assert post(x, "export", epoch=EPOCH)["ok"]
    x.w.box.set_project(PROJECTS["TWO"], "TWO", count=0, why=0)
    x.w.run(500)
    s = status(x)
    assert s["phase"] == "FAILED" and "another project" in s["msg"]


# ---- import
def test_a_bundle_into_an_empty_project_of_another_card(full, tmp_path):
    f, _ = export(full)
    want = {k: rows(full, *k) for k in (("smp", "A", "H"), ("wt", "A", "C"), ("inst", "B"))}
    y = other(tmp_path, f)
    before = {p: p.stat().st_mtime for p in y.dir.rglob("*")}
    plan = look(y, "here.sidecar.zip")
    assert plan["from"]["name"] == "ONE" and plan["into"] == "TWO" and plan["files"] == {
        "all": 6, "write": 6, "reuse": 0, "relocated": 0, "left_out": 0}
    assert plan["lists"][:3] == [["SAMPLES", 13, 0], ["WAVETABLES", 7, 0], ["INSTRUMENTS", 1, 0]]
    assert not [p for p in y.dir.rglob("*.wav")] and not own(y).exists() and before    # nothing yet
    assert post(y, "import")["ok"]
    s = until(y, "DONE")
    assert "6 files written, 0 already on the card" in s["msg"]
    y.indexed()
    for k, v in want.items():
        assert v and rows(y, *k) == v
    for p in ("kick.wav", "Drums/kit.sfz", "Drums/Deep/two.wav"):
        assert (y.dir / "Expander/shared/Samples" / p).read_bytes() == (full.dir / "Expander/shared/Samples" / p).read_bytes()
    y.rescan()
    assert y.row("smp", "A001")[1] == 1 == y.row("inst", "B003")[1]                    # EXACT
    assert not own(y).exists()
    card(y)
    z = Lib(y.dir)                                                                     # they are the project's records
    z.project("TWO")
    for k, v in want.items():
        assert rows(z, *k) == v


def test_an_export_of_what_was_imported_is_the_same_bundle(full, tmp_path):
    f, _ = export(full)
    y = other(tmp_path, f)
    bring_in(y, "here.sidecar.zip")
    y.rescan()
    a, b = read(f)[1], read(export(y)[0])[1]
    a.pop("project/pool-used.txt"), b.pop("project/pool-used.txt")                     # its counts go on
    assert a == b


def test_the_same_card_has_all_of_it_already(full):
    f, _ = export(full)
    want = rows(full, "smp", "A")
    full.project("TWO")
    plan, s = bring_in(full, f.name)
    assert plan["files"] == {"all": 6, "write": 0, "reuse": 6, "relocated": 0, "left_out": 0} and rows(full, "smp", "A") == want
    full.project("ONE")
    assert rows(full, "smp", "A") == want


def test_other_files_of_these_names_send_them_to_the_projects_own_folder(full, tmp_path):
    """kick.wav alone; the instrument with all it names, and what it names from the card's root on is named anew."""
    f, _ = export(full)
    y = other(tmp_path, f, "nothing")
    for n in ("kick", "far", "Drums/one"):
        p = y.dir / f"Expander/shared/Samples/{n}.wav"
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(wav(500, len(n)))
    y.rescan()
    plan, _ = bring_in(y, "here.sidecar.zip")
    assert plan["files"] == {"all": 6, "write": 6, "reuse": 0, "relocated": 5, "left_out": 0}
    top = y.dir / "Expander/shared/Samples/Projects/TWO/Samples"
    assert sorted(str(p.relative_to(top)) for p in top.rglob("*.*")) == ["Drums/Deep/two.wav", "Drums/kit.sfz", "Drums/one.wav", "far.wav", "kick.wav"]
    assert "sample=/Samples/Projects/TWO/Samples/far.wav key=40 volume=-3" in (top / "Drums/kit.sfz").read_text()
    y.rescan()
    assert files(y)[1] == "/shared/Samples/Projects/TWO/Samples/kick.wav" and y.row("smp", "A001")[1] == 1
    assert files(y, "inst", "B")[3] == "/shared/Samples/Projects/TWO/Samples/Drums/kit.sfz" and y.row("inst", "B003")[1] == 1
    assert (y.dir / "Expander/shared/Samples/kick.wav").read_bytes() == wav(500, 4)     # theirs stay


def test_contents_the_card_has_by_another_name_are_not_written_again(full, tmp_path):
    f, _ = export(full)
    y = other(tmp_path, f)
    (y.dir / "Expander/shared/Samples").mkdir()
    (y.dir / "Expander/shared/Samples/boom.wav").write_bytes((full.dir / "Expander/shared/Samples/kick.wav").read_bytes())
    y.rescan()
    plan, _ = bring_in(y, "here.sidecar.zip")
    assert plan["files"]["reuse"] == 1 and files(y)[1] == "/shared/Samples/boom.wav"
    assert not (y.dir / "Expander/shared/Samples/kick.wav").exists()


def test_samples_outside_an_instruments_folder_move_with_it(x, tmp_path):
    """0.5.3 leaves them behind when the instrument moves, which then does not find them."""
    sfz(x, "Set/i.sfz", "<region> sample=../Drums/one.wav key=36\n")
    x.rescan()
    inst(x, "A001", "/Samples/Set/i.sfz")
    y = other(tmp_path, export(x)[0], "Drums/two", "nothing")
    (y.dir / "Expander/shared/Samples/Set").mkdir()
    (y.dir / "Expander/shared/Samples/Set/i.sfz").write_text("<region> sample=x.wav\n")
    y.rescan()
    bring_in(y, "here.sidecar.zip")
    y.rescan()
    top = y.dir / "Expander/shared/Samples/Projects/TWO/Samples"
    assert (top / "Set/i.sfz").exists() and (top / "Drums/one.wav").exists() and y.row("inst", "A001")[1] == 1


def test_an_instrument_the_card_has_is_copied_when_a_sample_it_names_goes_elsewhere(full, tmp_path):
    """Its own file stays as it is: others may use it. 0.5.3 takes it, and it does not find the sample."""
    f, _ = export(full)
    y = other(tmp_path, f, "Drums/one", "Drums/Deep/two", "nothing")
    top = y.dir / "Expander/shared/Samples"
    text = (full.dir / "Expander/shared/Samples/Drums/kit.sfz").read_text()
    for n in ("Drums/one.wav", "Drums/Deep/two.wav"):
        (top / n).write_bytes((full.dir / "Expander/shared/Samples" / n).read_bytes())
    (top / "Drums/kit.sfz").write_text(text)
    (top / "far.wav").write_bytes(wav(500))
    y.rescan()
    for k in range(2):                                               # again: what it wrote is found, or written beside it
        bring_in(y, "here.sidecar.zip")
        y.rescan()
        at = y.dir / "Expander" / files(y, "inst", "B")[3][1:]
        assert "/Projects/TWO" in str(at) and y.row("inst", "B003")[1] == 1
        assert "sample=/Samples/Projects/TWO" in at.read_text() and read(export(y)[0])[0]["missing"] == []
        assert (top / "Drums/kit.sfz").read_text() == text and (top / "far.wav").read_bytes() == wav(500)


def test_a_list_that_is_not_in_the_bundle_stays(x):
    d = wav(100)
    put(x, "B001", "/shared/Samples/snare.wav", "wt")
    put(x, "A009", "/shared/Samples/kick.wav")
    b = x.dir / "Expander/shared/Bundles"
    b.mkdir()
    (b / "a.sidecar.zip").write_bytes(made([pool(f"A001 sample {ref(d, '/Samples/new.wav')}\n"), sample("/Samples/new.wav", d)]))
    bring_in(x, "a.sidecar.zip")
    assert files(x) == {1: "/shared/Samples/new.wav"} and files(x, "wt", "B") == {1: "/shared/Samples/snare.wav"}
    assert x.bank("smp", "H")["rows"] == []


def test_loading_the_project_again_takes_an_import_back(x):
    put(x, "A009", "/shared/Samples/kick.wav")
    x.w.run(100)
    x.project("ONE", count=1, why=4)
    card(x)
    d = wav(100)
    b = x.dir / "Expander/shared/Bundles"
    b.mkdir()
    (b / "a.sidecar.zip").write_bytes(made([pool(f"A001 sample {ref(d, '/Samples/new.wav')}\n"), sample("/Samples/new.wav", d)]))
    bring_in(x, "a.sidecar.zip")
    x.w.run(300)
    x.project("ONE", count=1, why=2)
    card(x)
    x.w.run(500)
    assert files(x) == {9: "/shared/Samples/kick.wav"}


def test_what_is_always_in_ram_comes_along(full, tmp_path):
    full.pool("pool=inst:ram:B003:on"), full.pool("pool=wt:ram:all:on")
    f, _ = export(full)
    used = read(f)[1]["project/pool-used.txt"].decode().splitlines()
    assert [u for u in used if u.startswith("ram ")] == ["ram wt *", "ram inst B003"]
    y = other(tmp_path, f)
    y.pool("pool=smp:ram:all:on")                                                      # of the project that the bundle replaces
    bring_in(y, "here.sidecar.zip")
    marks = lambda lst, b: {r[10] for r in y.bank(lst, b)["rows"]}
    assert (marks("smp", "A"), marks("wt", "C"), marks("inst", "B")) == ({0}, {1}, {1})


def test_presets_come_along(full, tmp_path):
    juno = bytes(range(18)).hex() + "\tMINE\n\n" + bytes(18).hex() + "\tQUIET\n"
    fm = "00" * 16 + "\t7\tVOICE\t" + bytes(k % 100 for k in range(128)).hex() + "\n"
    y = other(tmp_path, made([("project/juno.txt", "project", juno.encode(), None, {}), ("project/fm.txt", "project", fm.encode(), None, {})]))
    plan, _ = bring_in(y, "here.sidecar.zip")
    assert plan["lists"] == [["JUNO presets", 2, 0], ["6-OP FM presets", 1, 0]]
    y.w.run(300)
    _, data = read(export(y)[0])
    assert data["project/juno.txt"].decode() == juno and data["project/fm.txt"].decode() == fm


def test_user_slots_come_along(full, tmp_path):
    from test_user_slots import install, slots, tag
    install(full, "org.synth", "1.1.0"), install(full, "org.echo", kind="effect", title="ECHO")
    for c in ("um=assign:1:org.synth", "um=clear:3", "um=put:5:org.gone:2.0.0:Gone", "um=fx:2:org.echo"):
        full.pool(c)
    m, data = read(export(full)[0])
    assert data["project/slots.txt"] == b"U1 org.synth 1.1.0\nU5 org.gone 2.0.0\n" and b"U3 empty 0 0 - -\n" in data["project/slots.inf"]
    assert data["project/fxslots.txt"].decode() == f"\n{tag('ECHO'):04x} ECHO\torg.echo 1.0.0\n\n\n" and m["formats"]["slots"] == 1
    assert [(s["slot"], s["id"], s["ver"], s["name"], s["packages"]) for s in m["slots"]] == [(1, "org.synth", "1.1.0", "ORG.SYNTH", {}), (5, "org.gone", "2.0.0", "Gone", {})]
    y = other(tmp_path, export(full)[0].read_bytes())
    install(y, "org.synth", "1.1.0"), y.pool("um=assign:2:org.synth")
    plan, _ = bring_in(y, "here.sidecar.zip")
    assert plan["slots"] == [["U1", "org.synth", "1.1.0", True], ["U5", "org.gone", "2.0.0", False], ["UFX2", "org.echo", "1.0.0", False]] and plan["slots_now"] == 1
    assert slots(y) == {1: ("org.synth", "SET", "saved"), 3: ("", "EMPTY", "empty"), 5: ("org.gone", "MISSING", "imported"), "UFX2": ("org.echo", "MISSING")}


def test_what_it_does_not_bring_is_counted(x):
    d = b"x" * 10
    b = x.dir / "Expander/shared/Bundles"
    b.mkdir()
    (b / "a.sidecar.zip").write_bytes(made(
        [("project/seq/p000.sqp", "seq", d, None, {}), ("project/seq/p001.sqp", "seq", d, None, {}), ("project/songs/a.json", "song", d, None, {}),
         ("project/lfo.txt", "project", d, None, {}), ("project/slots.txt", "project", b"U1 synth 1.0.0\n", None, {}), ("plugins/synth-1.0.0-a64.rmp", "package", d, None, {}), ("rytm/a.arprj", "rytm", d, None, {})],
        missing=["/Samples/gone.wav"], slots=[{"slot": 1, "id": "synth", "ver": "1.0.0"}]))
    plan = look(x, "a.sidecar.zip")
    assert plan["not_yet"] == {"decays": 0, "outs": False, "copies": 0, "unread": 3, "old_lists": 0, "rytm": 1, "packages": 1}
    assert plan["parts"] == {"patterns": 0, "kits": 0, "songs": 1, "sequencer": False}
    assert plan["slots"] == [["U1", "synth", "1.0.0", False]] and plan["slots_now"] == 0
    assert plan["missing"] == ["/Samples/gone.wav"] and plan["n_missing"] == 1
    assert post(x, "cancel")["phase"] == "CANCELLED"


def test_paths_too_long_for_the_card(x):
    """0.5.3 has 159 characters, the runtime 120 with /shared: a sample on its own gets a short name, an instrument stays out."""
    a, b, i = wav(100, 1), wav(100, 2), b"<region> sample=b.wav key=1\n"
    deep = "/Samples/" + "d" * 110
    d = x.dir / "Expander/shared/Bundles"
    d.mkdir()
    (d / "a.sidecar.zip").write_bytes(made([
        pool(f"A001 sample {ref(a, deep + '/a.wav')}\n"),
        pool(f"A001 instrument {ref(i, deep + '/i.sfz')}\n m {ref(b, deep + '/b.wav').strip()}\nA002 instrument - 0 /Samples/x.sfz\n", "instruments", "instpool"),
        sample(deep + "/a.wav", a), sample(deep + "/i.sfz", i, "sfz", abs_refs=False), sample(deep + "/b.wav", b)]))
    plan, _ = bring_in(x, "a.sidecar.zip")
    assert plan["files"]["left_out"] == 1 or plan["files"]["left_out"] == 2
    path = files(x)[1]
    assert path.startswith("/shared/Samples/Projects/ONE/") and (x.dir / "Expander" / path[1:]).read_bytes() == a
    assert list(files(x, "inst")) == [2]


def test_not_while_the_rytm_plays_nor_another_project_nor_unasked(x):
    d = wav(100)
    b = x.dir / "Expander/shared/Bundles"
    b.mkdir()
    (b / "a.sidecar.zip").write_bytes(made([pool(f"A001 sample {ref(d, '/Samples/new.wav')}\n"), sample("/Samples/new.wav", d)]))
    assert "look through" in post(x, "import")["error"]
    assert "expected" in post(x, "verify", path="/Samples/kick.wav")["error"]
    assert "expected" in post(x, "verify", path="/Bundles/../a.sidecar.zip")["error"]
    assert refused(x, "none.sidecar.zip") == "no such bundle on the card"
    look(x, "a.sidecar.zip")
    x.play(True)
    assert "stop the Rytm" in post(x, "import")["error"]
    x.play(False)
    x.project("TWO")
    assert status(x)["phase"] == "FAILED" and "look through" in post(x, "import")["error"]
    assert not (x.dir / "Expander/shared/Samples/new.wav").exists()


def damaged():
    d = wav(300)
    good = made([pool(f"A001 sample {ref(d, '/Samples/new.wav')}\n"), sample("/Samples/new.wav", d)])
    at = good.index(d) + 100
    bad = bytearray(good)
    bad[at] ^= 1
    yield "a changed byte", bytes(bad), "damaged"
    yield "cut", good[:-30], "not a bundle"
    yield "a text", b"hello" * 20, "not a bundle"
    yield "newer", made([], min_reader=2), "newer Sidecar"
    yield "a damaged list", made([pool("A001 smple x\n")]), "SAMPLES"
    yield "a damaged slot map", made([("project/slots.txt", "project", b"U1 synth\n", None, {})]), "user slots cannot be read"
    yield "a newer list", made([("project/samples.pool.txt", "pool", b"#sidecar samplepool 2\n", None, {})]), "newer"
    yield "outside", made([("files/../x.wav", "sample", d, ["/Samples/x.wav"], {})]), "unsafe"
    yield "twice", made([sample("/Samples/a.wav", d), ("files/b", "sample", d, ["/SAMPLES/A.wav"], {})]), "twice"
    lies = made([sample("/Samples/new.wav", d)]).replace(hashlib.sha256(d).hexdigest().encode(), b"0" * 64)
    yield "another's sha256", lies, "damaged"


def test_a_damaged_bundle_changes_nothing(x):
    b = x.dir / "Expander/shared/Bundles"
    b.mkdir()
    put(x, "A009", "/shared/Samples/kick.wav")
    before = sorted(p.name for p in (x.dir / "Expander/shared/Samples").rglob("*"))
    for k, (what, data, why) in enumerate(damaged()):
        (b / f"{k}.sidecar.zip").write_bytes(data)
        assert why in refused(x, f"{k}.sidecar.zip"), (what, status(x)["msg"])
        x.w.run(100)
    assert sorted(p.name for p in (x.dir / "Expander/shared/Samples").rglob("*")) == before and files(x) == {9: "/shared/Samples/kick.wav"}
    assert not own(x).exists()


def test_a_wrong_sha256_is_found_before_a_file_is_in_place(x):
    """Its CRC is right, so only the staged file shows it."""
    d = wav(300)
    data = made([sample("/Samples/new.wav", d)])
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        man = json.loads(z.read("manifest.json"))
    man["entries"][0]["sha256"] = "11" * 32
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as z:
        z.writestr("manifest.json", json.dumps(man)), z.writestr("files/Samples/new.wav", d)
    b = x.dir / "Expander/shared/Bundles"
    b.mkdir()
    (b / "a.sidecar.zip").write_bytes(out.getvalue())
    look(x, "a.sidecar.zip")
    assert post(x, "import")["ok"]
    assert "not what the manifest says" in until(x, "FAILED")["msg"]
    x.w.run(100)
    assert not (x.dir / "Expander/shared/Samples/new.wav").exists() and not own(x).exists()


def test_what_a_power_cut_left_goes_at_the_next_start(x):
    f = own(x)
    f.mkdir(parents=True)
    (f / "part").write_bytes(b"x" * 1000)
    y = Lib(x.dir)
    y.project("ONE")
    y.w.run(500)
    assert not f.exists()


# ---- against 0.5.3's own bundle job (oracle.mk bundle_oracle, README.md)
ORACLE = os.environ.get("BUNDLE_ORACLE")
needs_053 = pytest.mark.skipif(not ORACLE, reason="needs 0.5.3's bundle job (BUNDLE_ORACLE)")
TEXTS = ("project/samples.pool.txt", "project/wavetables.pool.txt", "project/instruments.pool.txt")


def old(card, *args):
    got = subprocess.run([ORACLE, str(card), *map(str, args)], capture_output=True, text=True)
    assert got.returncode == 0, got.stderr
    return got.stdout.strip()


def reference(data, path):
    return f"{hashlib.sha256(data).hexdigest()} {len(data)} {path}"


def old_project(card, key, lists):
    d = card / ".rytm" / "projects" / key
    d.mkdir(parents=True)
    for f, text in lists.items():
        (d / f).write_text(text, newline="\n")


def tree(card):
    """The files of a card a person sees."""
    return {str(p.relative_to(card)): p.read_bytes() for p in card.rglob("*") if p.is_file() and p.relative_to(card).parts[0] not in (".rytm", "Bundles")}


def contents_of(rows):
    return {r: " ".join(what[0].split(" ")[:3]) for r, what in rows.items()}


def listed(text):
    """A list's rows: row -> its line and its samples' lines."""
    out, row = {}, None
    for line in text.decode().split("\n")[1:]:
        if line.startswith(" m "):
            out[row].append(line)
        elif line:
            row = line[:4]
            out[row] = [line[5:]]
    return out


@needs_053
def test_0_5_3_reads_what_is_written_here(full, tmp_path):
    f, _ = export(full)
    d = tmp_path / "old"
    (d / "Bundles").mkdir(parents=True)
    (d / "Bundles/a.sidecar.zip").write_bytes(f.read_bytes())
    old(d, "import", "/Bundles/a.sidecar.zip", "FROM HERE")
    back = d / old(d, "export", "FROM HERE", EPOCH)[1:]
    (_, here), (_, there) = read(f), read(back)
    assert {n: here[n] for n in here if n.startswith("files/")} == {n: there[n] for n in there if n.startswith("files/")}
    for t in TEXTS:
        assert listed(here[t]) == listed(there[t]), t


@needs_053
def test_user_slots_go_to_0_5_3_and_back(full, tmp_path):
    from test_user_slots import install, slots
    install(full, "org.synth", "1.1.0"), install(full, "org.echo", kind="effect", title="ECHO")
    for c in ("um=assign:1:org.synth", "um=clear:3", "um=put:5:org.gone:2.0.0:Gone", "um=fx:2:org.echo"):
        full.pool(c)
    f, _ = export(full)
    d = tmp_path / "old"
    (d / "Bundles").mkdir(parents=True)
    (d / "Bundles/a.sidecar.zip").write_bytes(f.read_bytes())
    old(d, "import", "/Bundles/a.sidecar.zip", "FROM HERE")
    back = d / old(d, "export", "FROM HERE", EPOCH)[1:]
    (_, here), (_, there) = read(f), read(back)
    for t in ("project/slots.txt", "project/slots.inf", "project/fxslots.txt"):
        assert here[t] == there[t], t
    y = other(tmp_path, back)
    plan, _ = bring_in(y, "here.sidecar.zip")
    assert [s[:3] for s in plan["slots"]] == [["U1", "org.synth", "1.1.0"], ["U5", "org.gone", "2.0.0"], ["UFX2", "org.echo", "1.0.0"]]
    assert slots(y) == {1: ("org.synth", "MISSING", "saved"), 3: ("", "EMPTY", "empty"), 5: ("org.gone", "MISSING", "imported"), "UFX2": ("org.echo", "MISSING")}


@needs_053
def test_what_0_5_3_wrote_is_read_here(tmp_path):
    """Upstream's own fixture: a project of every kind."""
    d = tmp_path / "old"
    subprocess.run([sys.executable, "-I", f"{FIRMWARE}/tools/make_bundle_fixture.py", str(d)], check=True, capture_output=True)
    f = d / old(d, "export", "DEMO PERC", EPOCH)[1:]
    y = other(tmp_path, f)
    plan, s = bring_in(y, "here.sidecar.zip")
    print(plan["parts"], plan["not_yet"])
    assert plan["not_yet"]["rytm"] == 1
    assert plan["missing"] == ["/Samples/Drums/missing.wav"]
    _, there = read(f)
    for n, data in there.items():
        if n.startswith("files/"):
            to = n[6:] if n.startswith("files/Samples/") else "Samples/Projects/TWO/" + n[6:]
            assert (y.dir / "Expander/shared" / to).read_bytes() == data, n
    y.rescan()
    _, here = read(export(y)[0])
    for t in TEXTS:
        assert contents_of(listed(here[t])) == contents_of(listed(there[t])), t
    assert here["project/juno.txt"] == there["project/juno.txt"]


@needs_053
@pytest.mark.parametrize("seed", range(40))
def test_random_cards_come_out_as_0_5_3_leaves_them(tmp_path, seed):
    """One bundle into a card of random files, by 0.5.3 and here: the same rows, and every file at the same place. Left out,
    for they differ on purpose: contents the card has by another name, samples outside their instrument's folder, and an
    instrument the card has whose samples go elsewhere: the tests above."""
    r = random.Random(seed)
    src, a, b = tmp_path / "src", tmp_path / "a", tmp_path / "other"
    contents = [wav(r.randrange(50, 900), 100 * seed + k) for k in range(14)]
    names = [f"/{r.choice(['Samples', 'Samples/Drums', 'Samples/Deep/er', 'GRANULAR', 'WAVETABLES'])}/{r.choice('abcdef')}{k}.wav" for k in range(14)]
    for n, c in zip(names, contents):
        (src / n[1:]).parent.mkdir(parents=True, exist_ok=True)
        (src / n[1:]).write_bytes(c)
    inst_text = {}
    for k in range(r.randrange(3)):
        folder = r.choice(["Samples", "Samples/Drums", "MULTISAMPLE/Set"])
        used = r.sample(range(14), 3)
        text = "".join(f"<region> sample={names[u] if r.random() < .4 or not names[u].startswith(f'/{folder}/') else os.path.relpath(names[u], '/' + folder)} key={40 + u}\n" for u in used)
        n = f"/{folder}/inst{k}.sfz"
        (src / n[1:]).parent.mkdir(parents=True, exist_ok=True)
        (src / n[1:]).write_text(text, newline="\n")
        inst_text[n] = text.encode()
    at = r.sample(range(1, 128), 6)
    old_project(src, "RANDOM", {
        "samples.pool.txt": "#sidecar samplepool 1\n" + "".join(f"A{c:03} sample {reference(contents[k], names[k])}\n" for c, k in zip(sorted(at), r.sample(range(14), 6))),
        "wavetables.pool.txt": "#sidecar wtpool 1\nA001 builtin BASIC\n" + "".join(f"B00{c} sample {reference(contents[k], names[k])}\n" for c, k in enumerate(r.sample(range(14), 3), 1)),
        **({"instruments.pool.txt": "#sidecar instpool 1\n" + "".join(f"A00{c} instrument {reference(d, n)}\n" for c, (n, d) in enumerate(inst_text.items(), 1))} if inst_text else {})})
    f = src / old(src, "export", "RANDOM", EPOCH)[1:]
    for n, c in [*zip(names, contents), *inst_text.items()]:
        what = r.random()                                            # not there, there, another file at its place
        if what < .5 or (what >= .75 and b"sample=/" in c):          # (test_an_instrument_the_card_has_...)
            continue
        data = wav(77, 9000 + r.randrange(10**6)) if what < .75 else c
        for q in (a / n[1:], b / "Expander/shared" / n[1:]):
            q.parent.mkdir(parents=True, exist_ok=True)
            q.write_bytes(data)
    (a / "Bundles").mkdir(parents=True)
    (a / "Bundles/x.sidecar.zip").write_bytes(f.read_bytes())
    said = json.loads(old(a, "import", "/Bundles/x.sidecar.zip", "TWO").split("\n")[-1])
    y = other(tmp_path, f)
    plan, _ = bring_in(y, "here.sidecar.zip")
    y.rescan()
    _, there = read(a / old(a, "export", "TWO", EPOCH)[1:])
    m, here = read(export(y)[0])
    rows_ = [[contents_of(listed(d.get(t, b""))) for t in TEXTS] for d in (here, there)]
    assert rows_[0][:2] == rows_[1][:2], (said, plan)                # (0.5.3 leaves a row's old path as a hint, and the sum
    assert set(rows_[0][2]) == set(rows_[1][2])                      # of an .sfz it changed until the list's next save)
    near = [w for d in inst_text.values() for w in d.decode().split() if w.startswith("sample=") and w[7] != "/"]
    assert plan["n_missing"] == 0
    if len(set(near)) == len(near):                                  # (as in 0.5.3, a sample two instruments name from where
        assert m["missing"] == []                                    # they are goes with the first)
    a, b = tree(a), tree(b / "Expander/shared")
    assert (sorted(set(a) - set(b)), sorted(set(b) - set(a))) == ([], []), (names, inst_text, said)
    assert a == b

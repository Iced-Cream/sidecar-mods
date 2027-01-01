# SPDX-License-Identifier: GPL-3.0-or-later
"""The presets of a user slot's plugin (services/library/user_presets.h), with upstream's V2 TEST as the voice: what the mod hears of
them. What the knobs and the sound do: ../../box/test/test_plugin_knobs_live.py and ../../plugins/tests/check_shim.py."""
import pytest
import test_blobs_run as t

import lib_world
from lib_world import SERVICES, Lib, needs_c
from test_user_slots import install

V2 = SERVICES.parents[2] / "plugins" / "build" / "host" / "v2_test.exb"
pytestmark = [needs_c, pytest.mark.skipif(not V2.exists(), reason="make -C ../plugins v2_test")]
ID = "rytm.v2_test"


@pytest.fixture
def x(tmp_path, monkeypatch):
    monkeypatch.setitem(lib_world.BLOB, "V2 TEST", str(V2.with_suffix("")))
    folder(tmp_path)
    return opens(tmp_path)


def folder(root, **files):
    d = root / "Expander" / "shared" / "PRESETS" / ID
    d.mkdir(parents=True, exist_ok=True)
    for name, data in files.items():
        (d / name.replace("_", ".")).write_bytes(data)
    return d


def opens(root):
    x = Lib(root, machine="V2 TEST")
    x.project("ONE")
    x.w.run(1000)
    install(x, ID)
    x.pool(f"um=assign:1:{ID}")
    return x


def names(x, slot=0):
    """as the mod asks: until it has them all"""
    got, all_ = [], None
    while all_ is None or len(got) < all_:
        said = [m for m in x.tell(bytes([*b"UQ", slot, len(got)]), 400) if m[:2] == b"UF" and m[2] == slot and (m[6] or not m[4])]
        assert said and said[-1][5] == len(got), said
        m, at = said[-1], 7
        all_ = m[4]
        for _ in range(m[6]):
            got.append(m[at + 1:at + 1 + m[at]].decode())
            at += 1 + m[at]
        assert at == len(m)
    return got


def told(x, f, what=b"UW"):
    before = len(x.mod.msgs)
    f()
    x.w.run(500)
    return [bytes(m[2:]) for _, m in x.mod.msgs[before:] if m[:2] == what]


def own(x, pre):
    """the sound's preset knob, as box/knobs.c says it"""
    return lambda: (t.param(x.w, x.voice, 0, pre << 7), x.w.box.send("MSG", inst=x.voice, stamp=lib_world.NONE, data=bytes([*b"RH", pre])))


def test_the_folder_is_the_list(x, tmp_path):
    assert names(x) == [] and names(x, 3) == []
    d = folder(tmp_path, b_txt=b"P2 1", a_TXT=b"P2 2", c_v2p=b"V2P 1 2 3", c_txt=b"P2 9", no_wav=b"", z_name_that_is_long_txt=b"")
    (d / ".hidden.txt").write_bytes(b"P2 1"), (d / "x.txt").mkdir()
    assert names(x) == []                                          # nobody said that they came
    assert len(told(x, lambda: x.pool("um=presets"), b"UF")) == 1  # the mod hears that the list is another
    got = names(x)
    assert got == ["a", "b", "c", "z.name.that.i"]                 # a cut name, no folder, one c: the plugin's own
    assert told(x, lambda: x.pool("um=presets"), b"UF") == []       # the same again


def test_as_many_as_0_5_3_has(x, tmp_path):
    folder(tmp_path, **{f"p{k:03}_txt": b"P2 %d" % (k % 128) for k in range(140)})
    x.pool("um=presets"), x.w.run(3000)
    assert names(x) == [f"p{k:03}" for k in range(127)]
    assert told(x, own(x, 100)) == [bytes([0, 0, 100, 127, 1, 1, 100])]
    assert told(x, own(x, 127)) == [bytes([0, 0, 126, 127, 1, 1, 126])]


def test_a_native_file(x, tmp_path):
    folder(tmp_path, a_v2p=b"V2P 10 20 30" + b" " * 4000, b_v2p=b"V2P 1 2 3" + b" " * 4096, c_v2p=b"nope", d_txt=b"P2 77\nP4 3")
    x.pool("um=presets"), x.w.run(500)
    assert told(x, own(x, 0)) == [bytes([0, 0, 0, 4, 2, 1, 10, 2, 20])]
    assert told(x, own(x, 1)) == [] and told(x, own(x, 2)) == []    # too long; refused by the plugin
    assert told(x, own(x, 3)) == [bytes([0, 0, 3, 4, 1, 1, 77])]
    (tmp_path / "Expander/shared/PRESETS" / ID / "a.v2p").write_bytes(b"V2P 11 20 30")
    x.pool("um=presets"), x.w.run(500)
    assert told(x, own(x, 0)) == [bytes([0, 0, 0, 4, 2, 1, 11, 2, 20])]


def test_what_plays_is_saved(x, tmp_path):
    t.param(x.w, x.voice, 1, 55 << 7)
    assert x.pool("um=save:1:My/one ") == "U1 preset My_one: saving"
    x.w.run(500)
    assert (folder(tmp_path) / "My_one.txt").read_text() == "P2 55\nP3 64\nP4 64\n" and names(x) == ["My_one"]
    assert x.pool("um=save:2:A") == "U2 plays no plugin with presets" and x.pool("um=save:9:A").startswith("usage")
    x.pool("um=clear:1")
    assert x.pool("um=save:1:A") == "U1 plays no plugin with presets" and names(x) == []

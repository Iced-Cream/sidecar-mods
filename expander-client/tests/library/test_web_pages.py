# SPDX-License-Identifier: GPL-3.0-or-later
"""What the web page's Tracks, Voices, Mix and Seq sections read and say, over the page's own channel (../../web/README.md):
each service's part of upstream's status, its topics, and the lines the sections send."""
import json
import re

import pytest

import test_blobs_run as t
from lib_world import LIBRARY, MODULATION, NONE, PLAY, Lib, needs_c

pytestmark = needs_c


@pytest.fixture
def x(tmp_path):
    x = Lib(tmp_path, modulation=True, play=True, effects=True)
    x.project("ONE")
    before = x.w.pi.inst()["calls_refused"]                       # (Library's, as it starts)
    yield x
    pi = x.w.pi.inst()
    assert pi["calls_refused"] == before and pi["steps_muted"] == 0


def status(x, to, ms=1200):
    x.w.run(ms)
    return x.status(to)


def ok(x, line, to=MODULATION):
    (code, why), log = x.cmd(line, to)
    assert (code, why) == (200, ""), line
    return "\n".join(log)


def no(x, line, to=MODULATION):
    assert x.cmd(line, to)[0][0] == 409, line


def test_the_sections_are_named_by_who_serves_them(x):
    hello = {m[0]: json.loads(m[4:]) for m in x.hello}
    assert {"/voices/modulation", "/mix/mixer", "/mix/master", "/mix/sends", "/mix/sidechain"} <= set(hello[MODULATION]["sections"])


def test_the_lfos(x):
    l = status(x, MODULATION)["lfo"]
    assert (l["n"], l["pt"], len(l["l"])) == (26, 1, 26) and l["l"][0]["tgt"] == "OFF"
    ok(x, "lfo=1:tgt:v1")
    a = status(x, MODULATION)["lfo"]["l"][0]
    assert (a["tgt"], a["par"], a["np"], len(a["pns"])) == ("V1", 1, 16, 16) and a["pns"][1] == a["pn"] == "POS"
    ok(x, "lfo=1:sync:0"), ok(x, "lfo=1:sync:1")
    assert status(x, MODULATION)["lfo"]["l"][0]["rn"] == "1/4"
    for line in ("rate:5", "wav:7", "trig:1", "dep:-99", "par:3", "des:" + "401" * 15 + "7f2"):
        ok(x, f"lfo=1:{line}")
    a = status(x, MODULATION)["lfo"]["l"][0]
    assert (a["rate"], a["rn"], a["wav"], a["trig"], a["dep"], a["par"], a["des"]) == (5, "1/8", 7, 1, -64, 3, "401" * 15 + "7f2")
    ok(x, "lfo=FXB:tgt:x8"), ok(x, "lfo=26:pre:ramp")
    b = status(x, MODULATION)["lfo"]["l"][25]
    assert (b["tgt"], b["pns"], b["wav"]) == ("X8", ["B1", "B2", "B3"], 7)
    assert "T1A V1" in ok(x, "lfo") and ok(x, "lfo=1:off") == "lfo: T1A OFF"
    for line in ("lfo=27:off", "lfo=1:tgt:RT1", "lfo=1:des:40", "lfo=1:par:1", "lfo=1:pre:x"):
        no(x, line)


def test_an_lfo_s_phase_goes_on_while_it_has_a_target(x):
    status(x, MODULATION, 1500)
    x.w.run(3000)
    assert not x.topics(MODULATION)                               # nothing changes, nothing comes
    ok(x, "lfo=1:tgt:V1"), ok(x, "lfo=1:sync:0")
    seen = {status(x, MODULATION, 1000)["lfo"]["l"][0]["ph"] for _ in range(4)}
    assert len(seen) > 2


def test_the_chains_and_the_master(x):
    i = status(x, MODULATION)["ins"]
    assert [c["n"] for c in i["c"]] == [*(f"V{k}" for k in range(1, 9)), "B1", "B2", "B3"]
    assert i["c"][0]["peq"] == [0, 0, 64, 64] and i["c"][0]["send"] == [0, 0, 0] and len(i["out"]) == 8 and len(i["mfx"]["s"]) == 4
    for line in ("ins=V1:A:type:FILTER", "ins=V1:A:p1:99", "ins=B3:B:type:SPACE", "ins=B3:B:mix:70", "ins=V2:send:3:44", "ins=B3:route:post", "ins=B1:eq:base:30", "ins=B1:eq:width:50",
                 "mfx=2:type:SAT", "mfx=byp:1", "mfx=src:mix", "mfx=lev:90", "mfx=trim:-9"):
        ok(x, line)
    i = status(x, MODULATION)["ins"]
    a, b = i["c"][0]["s"][0], i["c"][10]["s"][1]
    assert (a["t"], a["p"][0], a["l"][0], a["n4"]) == ("FILTER", 99, 99, ["CUT", "RES", "MODE", "DRV"]) and (b["t"], b["mix"]) == ("SPACE", 70)
    assert i["c"][1]["send"] == [0, 0, 44] and i["route3"] == 1 and i["c"][8]["bw"] == [30, 50] and i["c"][8]["peq"][:2] == [30, 47]
    m = i["mfx"]
    assert (m["byp"], m["src"], m["lev"], m["trim"], m["on"], m["fxcap"], m["fxused"]) == (1, "mix", 90, -9, 1, 4, 1)
    assert m["s"][1]["t"] == "SAT" and m["s"][1]["l"][1] == "DRV" and all(m["s"][1]["v"])
    assert [bytes(d) for _, d in x.mod.msgs if bytes(d[:3]) == b"IB\0"][-1] == bytes([*b"IB", 0, 30, 50])   # the box is told its knobs
    ok(x, "mfx=reset"), ok(x, "mfx=stats")
    m = status(x, MODULATION)["ins"]["mfx"]
    assert (m["byp"], m["src"], m["lev"], m["trim"], m["on"], m["s"][1]["t"], m["fxused"]) == (0, "ret", 100, -6, 0, "OFF", 1)
    for line in ("mfx=trim:3", "ins=V1:eq:base:3", "out=V2:lev:3"):
        no(x, line)


def test_the_sidechains(x):
    for line in ("ins=V1:sc:mode:duck", "ins=V1:sc:src:ainlr", "ins=V1:sc:p5:20", "ins=M2:sc:mode:pump", "ins=B1:sc:mode:pump"):
        ok(x, line)
    sc = status(x, MODULATION)["ins"]["sc"]
    assert len(sc) == 13 and sc[1] == {"m": "OFF"} and sc[12]["m"] == "PUMP" and sc[8]["st"] == "SEND FX OFF"
    assert (sc[0]["m"], sc[0]["s"], sc[0]["p"][4], sc[0]["n"][0], sc[0]["st"], sc[0]["mon"]) == ("DUCK", "AINLR", 20, "THR", "OK", 0)
    mon = lambda: status(x, MODULATION)["ins"]["sc"][0]["mon"]   # noqa: E731
    ok(x, "ins=V1:sc:mon:renew")
    assert not mon()                                              # it starts none
    ok(x, "ins=V1:sc:mon:on")
    assert mon()
    for _ in range(4):
        x.w.run(1000), ok(x, "ins=V1:sc:mon:renew")
    assert mon()
    x.w.run(4500)
    assert not mon()                                              # the page went away
    for line in ("ins=V1:sc:mode:x", "ins=V1:sc:src:x", "ins=V1:sc:p7:1", "ins=V1:sc:mon:x"):
        no(x, line)


def test_the_send_fx(x):
    f = status(x, MODULATION)["fx"]
    assert [v["type"] for v in f] == ["OFF", "OFF"] and len(f[0]["send"]) == 12
    x.w.box.send("MSG", inst=x.mod.grants[MODULATION].control, stamp=NONE, data=bytes([*b"IB", 1, 5, 1, 0, 127]))
    x.w.run(1500)
    assert (x.status(MODULATION)["fx"][1]["type"], x.status(MODULATION)["fx"][1]["post"]) == ("SPACE", 1)
    assert "all sound off" in ok(x, "killfx")


def levels(x):
    return [v for n, v in x.topics(MODULATION) if n == "levels"]


def test_the_levels_come_as_often_as_a_page_asks_and_only_then(tmp_path):
    x = Lib(tmp_path, machine="JUNO", modulation=True, effects=True)
    x.project("ONE")
    assert not levels(x)
    x.to("s", "levels 40", wait=20, to=MODULATION)
    x.w.run(200)
    first = levels(x)
    assert first and first[0]["strips"] == [0] * 12 and first[0]["master"] == [0, 0]
    for _ in range(4):
        t.trig(x.w, x.voice), x.w.run(250)
    got = levels(x)
    assert 5 < len(got) <= 26
    top = [max(v["strips"][k] for v in got) for k in range(12)]
    assert 0.01 < top[0] <= 1 and top[1:8] == [0] * 7 and max(v["master"][0] for v in got) >= top[0]
    ok(x, "mfx=byp:1"), ok(x, "ins=V1:A:type:FILTER")
    x.to("u", "levels", wait=20, to=MODULATION)
    levels(x), x.w.run(300)
    assert not levels(x)


def spectra(x, strip, ms, notes=0):
    """What comes for `strip` in `ms` with `notes` notes on V1: each one's bands."""
    x.topics(MODULATION)
    x.to("s", f"spectrum 50 {strip}", wait=20, to=MODULATION)
    for _ in range(notes):
        t.trig(x.w, x.voice), x.w.run(ms // notes)
    if not notes:
        x.w.run(ms)
    got = [v for n, v in x.topics(MODULATION) if n == "spectrum"]
    assert all((v["strip"], v["hz"], v["db"], len(v["b"])) == (strip, [20, 20000], [-90, 0], 40) for v in got)
    return [v["b"] for v in got]


def test_the_spectrum_is_of_the_strip_a_page_shows_and_only_while_it_does(tmp_path):
    x = Lib(tmp_path, machine="JUNO", modulation=True, effects=True)
    x.project("ONE")
    assert not [n for n, _ in x.topics(MODULATION) if n == "spectrum"]
    got = spectra(x, "V1", 1000, notes=2)
    assert 8 < len(got) <= 21                                     # 20 a second at most
    loud = [max(v) for v in zip(*got)]
    assert 120 < max(loud) < 255 and loud.index(max(loud)) < 25   # a note's low partials over -48 dB; bands go up in pitch
    x.w.run(6000)                                                 # (its tail)
    assert spectra(x, "V2", 400) == [[0] * 40]                    # no track of it here: silence, said once
    assert not any(map(any, spectra(x, "M", 1000, notes=2)))      # TRACK OUT's pair reaches MASTER's PRE side here: POST is silent
    ok(x, "mfx=1:type:SAT"), x.w.run(500)                      # with a chain on, MASTER takes PRE over to POST
    main = spectra(x, "M", 1000, notes=2)
    top = [max(v) for v in zip(*main)]
    assert max(top) > 100 and abs(top.index(max(top)) - loud.index(max(loud))) <= 1   # the same sound, on its way out
    spectra(x, "V1", 200)
    x.to("s", "spectrum 50 V9", wait=20, to=MODULATION)           # no strip: the last one stays
    assert {v["strip"] for n, v in x.topics(MODULATION) if n == "spectrum"} <= {"V1"}
    x.to("u", "spectrum", wait=20, to=MODULATION)
    x.topics(MODULATION), t.trig(x.w, x.voice), x.w.run(400)
    assert not [n for n, _ in x.topics(MODULATION) if n == "spectrum"]
    pi = x.w.pi.inst()
    assert pi["steps_muted"] == 0


def test_an_effect_s_knobs_go_by_its_type(x):
    ok(x, "lfo=1:tgt:FX2"), ok(x, "lfo=2:tgt:I1"), ok(x, "lfo=3:tgt:M2")
    names = lambda: [v["pns"] for v in status(x, MODULATION)["lfo"]["l"][:3]]   # noqa: E731
    fx, ins, m2 = names()
    assert fx == ["-"] * 4 and ins == ["A-"] * 4 + ["B-"] * 4 + ["QHPF", "QLPF", "QLOW", "QHIG"] + ["S-"] * 6 and m2 == ins
    x.w.box.send("MSG", inst=x.mod.grants[MODULATION].control, stamp=NONE, data=bytes([*b"IB", 1, 16, 1, 0, 127]))
    for line in ("ins=V1:A:type:FILTER", "ins=V1:sc:mode:duck", "mfx=4:type:SPACE"):
        ok(x, line)
    fx, ins, m2 = names()
    assert fx == ["RATE", "BITS", "DRV", "TONE"] and ins[:5] == ["ACUT", "ARES", "AMODE", "ADRV", "B-"]
    assert ins[12:] == ["STHR", "SRAT", "SATT", "SREL", "SKBA", "SKWI"] and m2[:4] == ["A-"] * 4 and "-" not in "".join(m2[4:8])


def test_the_fullest_kit_fits(x):
    for k in range(1, 27):
        ok(x, f"lfo={k}:tgt:B{k % 3 + 1}"), ok(x, f"lfo={k}:dep:-64")
    for c in [*(f"V{k}" for k in range(1, 9)), "B1", "B2", "B3", "M1", "M2"]:
        ok(x, f"ins={c}:A:type:TREMOLO"), ok(x, f"ins={c}:B:type:RINGMOD"), ok(x, f"ins={c}:sc:mode:duck"), ok(x, f"ins={c}:sc:src:ainlr")
    x.w.run(1500)
    s = x.status(MODULATION)
    assert all(v["tgt"][0] == "B" and len(v["pns"]) == 18 for v in s["lfo"]["l"]) and all(c["st"] in ("OK", "SEND FX OFF") for c in s["ins"]["sc"])
    print(len(json.dumps(s["lfo"], separators=(",", ":"))), len(json.dumps(s["ins"], separators=(",", ":"))))


# ---- Library: Tracks and Voice

RYTM, WAVE = 0x7F, 0x28


def machines(x, voices, tracks):
    x.tell(bytes([*b"PT", *voices, 0, 0, 0, 0, 0, 0, 0, 0, 0, *tracks]))


def test_the_tracks_machines(x):
    assert status(x, LIBRARY)["src"][0] == {"m": "?", "vb": -1}
    machines(x, [0, RYTM, 0x38, 0x01, RYTM, RYTM, RYTM, RYTM], [0, RYTM, 0x38, RYTM, 0x01] + [RYTM] * 7)
    s = status(x, LIBRARY)
    assert s["machines"] == ["PLAITS", "MIDI", "RYTM", "RYTM", "RYTM", "RYTM", "RYTM", "GRAN"]   # BD BT SD LT CH MT CY RS, upstream's voices
    assert [v["m"] for v in s["src"][:5]] == ["PLAITS", "RYTM", "GRAN", "RYTM", "MIDI"] and s["src"][1]["vb"] == 127


def voices(x):
    return [v for n, v in x.topics(LIBRARY) if n == "voices"]


def test_the_voice_page_without_a_touchscreen(x):
    asked = lambda: [bytes(d)[2] for _, d in x.mod.msgs if bytes(d[:2]) == b"PY"]   # noqa: E731
    x.to("s", "voices 200", wait=20)
    x.w.run(400)
    assert voices(x) == [{"valid": False}] and asked() == [1]
    machines(x, [0x38] + [RYTM] * 7, [0x38] + [RYTM] * 11)
    x.tell(b"LK\0"), x.tell(bytes([*b"PK", 0, 0x38, 0, *range(8)]))
    x.w.run(400)
    v = voices(x)[-1]
    assert (v["valid"], v["track"], v["sidecar"], v["name"], v["mode"], v["label"][1]) == (True, 0, True, "GRANULAR", "plain", "POS")
    x.tell(b"LK\1"), x.tell(bytes([*b"PK", 1, RYTM, 2, *range(10, 18)]))
    x.w.run(400)
    v = voices(x)[-1]
    assert (v["track"], v["sidecar"], v["machine"], v["val"], v["label"][:2]) == (1, False, 2, [*range(10, 18)], ["LEV", "TUN"])
    ok(x, "voicepick=0", LIBRARY)
    x.w.run(400)
    assert voices(x)[-1]["track"] == 0
    ok(x, "voicepick=-1", LIBRARY)
    x.w.run(400)
    assert voices(x)[-1]["track"] == 1
    x.w.run(1000)
    assert not voices(x)                                          # nothing moved
    x.to("u", "voices", wait=20)
    x.w.run(300)
    assert asked()[-1] == 0


# ---- Play: Seq

def play(x, topic):
    return [v for n, v in x.topics(PLAY) if n == topic]


def test_the_seq_page(x):
    x.to("s", "seq 0", wait=20, to=PLAY)
    x.w.run(600)
    assert play(x, "seq")[-1]["valid"] in (True, False)
    for line in ("seq=track:1:on", "seq=step:1:5:50:90", "seq=step:1:9:51:80", "seqed=show:0"):
        ok(x, line, PLAY)
    x.w.run(600)
    got = x.topics(PLAY)
    v = [v for n, v in got if n == "seq"][-1]
    assert (v["valid"], v["track"], len(v["chords"])) == (True, 0, 16)
    assert [n[0] for n in v["notes"]] == [4, 8] and [n[2:4] for n in v["notes"]] == [[50, 90], [51, 80]] and v["steps"] == []
    s = [v for n, v in got if n == "status"][-1]
    assert s["seqx"]["t"][0]["t"] == 1 and s["seqx"]["t"][0]["x"] == [] and s["poly"][0]["t"] == 1
    ok(x, "seq=rtrg:1:5:cnt=3,rate=1,vcrv=up,pcrv=-2,mode=up,oct=2,gate=80", PLAY)
    x.w.run(600)
    got = x.topics(PLAY)
    extras = [v for n, v in got if n == "status"][-1]["seqx"]["t"][0]["x"]
    assert [e["s"] for e in extras] == [5] and extras[0]["rt"] == [3, 2, 1, -2, 2, 2, 80] and [v for n, v in got if n == "seq"][-1]["steps"][0][0] == 4
    x.w.run(1500)
    assert not x.topics(PLAY)


def test_the_play_head(x):
    ok(x, "seq=track:1:on", PLAY), ok(x, "seq=step:1:1:60:100", PLAY)
    x.to("s", "seqpos 50", wait=20, to=PLAY)
    x.w.run(300)
    assert play(x, "seqpos")[-1]["pos"] == -1
    x.w.box.send("TRANSPORT", stamp=NONE, state=1, starts=1, tempo=1200)
    for step in range(8):
        x.w.box.send("CLOCK", stamp=NONE, step=step), x.w.run(125)
    got = play(x, "seqpos")
    assert 10 < len(got) <= 21 and got[-1]["transport"] == 1 and got[-1]["bpm10"] == 1200
    at = [v["pos"] for v in got if v["pos"] >= 0]
    assert at == sorted(at) and at[-1] > 5000
    x.w.box.send("TRANSPORT", stamp=NONE, state=0, starts=1, tempo=1200)
    x.w.run(300)
    assert play(x, "seqpos")[-1]["pos"] == -1


def test_a_full_track_fits(x):
    ok(x, "seq=track:1:on", PLAY), ok(x, "seq=len:1:128", PLAY)
    for s in range(1, 129, 4):
        for n in range(4):
            x.cmd(f"seq=step:1:{s}:{100 + n}:127", PLAY)
    x.to("s", "seq 0", wait=20, to=PLAY)
    x.w.run(1500)
    assert len(play(x, "seq")[-1]["notes"]) == 128


def test_the_expanders_figures_once_a_second_while_a_page_is_open(x):
    x.w.pi.board(0, load=(-1, 415, 330, 192), cores=4, pass_us=260, block_us=291, block_max_us=210, underruns=3, card_free_mb=2048, card_mb=30000)
    s = status(x, LIBRARY)
    assert s["engine"] == {"cores": [None, 41.5, 33.0, 19.2], "blockMax": 210, "passMax": 260, "budget": 291}
    assert s["underruns"] == 3 and s["sd"] == {"freeMB": 2048, "totalMB": 30000}
    x.w.pi.board(0, load=(-1, 995), cores=2)
    s = status(x, LIBRARY)
    assert s["engine"]["cores"] == [None, 99.5] and s["underruns"] == 0

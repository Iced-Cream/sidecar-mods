# SPDX-License-Identifier: GPL-3.0-or-later
"""LIBRARY's own ways, those upstream 0.5.3 has nothing to compare with (README.md): the lists in the project's records,
its messages with the mod, the voices and the page, and a 0.5.3 card."""
import hashlib
import json
import os
import tempfile
import urllib.parse
import wave
import zlib

import pytest
import test_pages

from lib_world import LIBRARY, PROJECTS, SIDECAR, Lib, needs_c, u14

pytestmark = needs_c
KICK, SNARE = "/shared/Samples/kick.wav", "/shared/Samples/snare.wav"
LIST, HALF = 0x100, 0x110                                         # services/library/pools.cpp
COMMANDS = ["voicepick", "pool", "lib", "juno", "fm", "preset", "um", "rec", "play", "samp", "asamp", "mac", "a4", "a4ch", "a4att", "fxin", "sdtest"]
PATHS = ["/pool", "/fs/ls", "/fs/del", "/fs/mkdir", "/fs/mv", "/lists", "/presets", "/um",
         *(f"/bundle/{n}" for n in ("status", "plan", "export", "verify", "import", "cancel")), "/time"]
SECTIONS = ["/tracks", "/voices/voice", "/library/pool", "/library/files", "/library/projects", "/voices/presets", "/voices/machines", "/rec/recorder", "/rec/takes", "/rec/sample", "/settings/audio"]
LOAD, SAVE = 2, 4                                                 # PROJECT's why
TEMPLATE = [[k + 1, "input", n] for k, n in enumerate("IN MAIN BD SD RS-CP BT LT MT-HT CH-OH CY-CB".split())] + [
    [11, "builtin", "PAD"], [12, "builtin", "BELLS"]]


def sound(card, *names, folder="Expander/shared/Samples"):
    """Short sounds, each name its own."""
    for name in names:
        f = card / folder / f"{name}.wav"
        f.parent.mkdir(parents=True, exist_ok=True)
        with wave.open(str(f), "wb") as w:
            w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000)
            w.writeframes(zlib.crc32(name.encode()).to_bytes(4, "little") * 2400)


@pytest.fixture
def x(tmp_path):
    sound(tmp_path, "kick", "snare")
    x = Lib(tmp_path)
    x.project("ONE")
    x.indexed()
    return x


def short(rows):
    return [r[:3] for r in rows]


def waited(x, method, target, **kw):
    """A page's request that takes the card a while: its code."""
    slot, out, waiting = x.page(method, target, x.token, x.secret, keep=True, **kw)
    for _ in range(100):
        if not waiting:
            break
        x.w.run(10)
        more, waiting = x.pi.http_pump(slot)
        out += more
    return test_pages.Answer(out).status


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
    sound(x.dir, *(n[len("/shared/Samples/"):-4] for n in names))
    x.rescan()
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
def test_the_ram_mark_goes_with_its_row(x):
    put(x, "A010", KICK)
    marks = lambda: [r[10] for r in x.bank("smp", "A")["rows"]]
    assert x.pool("pool=smp:ram:A010:on") == "pool: smp A010 always in RAM: SET" and marks() == [1]
    for line in ("ram:A010", "ram:A010:maybe", "ram:Z1:on", "ram:all", "ram:"):
        assert x.pool(f"pool=smp:{line}") == "pool: ram:ROW|all:on|off"
    x.pool("pool=smp:unload:A010"), put(x, "A010", SNARE)
    assert marks() == [0]
    x.pool("pool=smp:undo")
    x.pool("pool=smp:ram:all:on")
    assert x.pool("pool=smp:ram:all:off") == "pool: smp: every row streamed as the budget allows"


def test_the_list_goes_to_the_log_row_by_row(x):
    put(x, "A010", KICK), put(x, "B127", SNARE)
    def rows(line, n):
        got = []
        log = said(x, lambda: (got.append(x.pool(line)), x.w.run(200)))
        assert got == [f"pool: smp: {n} rows (the list in the log)"]
        return log
    log = rows("pool=smp:list", 14)
    assert log[:3] == ["pool: smp A010 EXACT kick /Samples/kick.wav", "pool: smp B127 EXACT snare /Samples/snare.wav", "pool: smp H001 INPUT IN"]
    assert len(log) == 14 and log[-1] == "pool: smp H012 BUILT-IN BELLS"
    assert rows("pool=smp:list:B", 1) == log[1:2] and rows("pool=smp:list:C", 0) == []
    assert x.pool("pool=smp:list:Z") == "pool: list:BANK, A..H"


def test_the_mod_is_told_of_changes_and_asks_what_a_row_holds(x):
    got = x.tell(b"PCpool=smp:set:A001:" + KICK.encode())
    assert [m for m in got if m[:2] == b"PS"] == [b"PS\x01"]
    x.select("A001")
    x.w.run(300)
    assert x.row("smp", "A001") == (2, 1, 1, 1, "kick")           # a sample, read, one voice, seen playing
    assert x.row("smp", "H003") == (3, 0, 0, 0, "BD")
    assert x.row("smp", "A000")[0] == 1 and x.row("smp", "A002")[0] == 0
    assert x.tell(bytes([*b"PG", 3, *u14(1)])) == [] == x.tell(b"PG")   # not a list; cut short


def test_the_names_of_a_list_come_in_pieces(x):
    def names(lst):
        rows, at = {}, 0
        while at != 0x3FFF:
            got = [m for m in x.tell(bytes([*b"PN", lst, *u14(at)])) if m[:2] == b"PN"]
            assert len(got) == 1 and got[0][2:5] == bytes([lst, *u14(at)]) and len(got[0]) <= 240
            m, k, first = got[0], 7, at
            at = m[5] | m[6] << 7
            while k < len(m):
                c, n = m[k] | m[k + 1] << 7, m[k + 3]
                assert first <= c < at and c not in rows
                rows[c] = (m[k + 2], m[k + 4:k + 4 + n].decode())
                k += 4 + n
        return rows
    template = {7 * 128 + r: (3 if kind == "input" else 4, name) for r, kind, name in TEMPLATE}
    assert names(0) == template and names(2) == {}
    put(x, "A001", KICK)
    put(x, "C127", SNARE)
    assert names(0) == {1: (2, "kick"), 2 * 128 + 127: (2, "snare"), **template}
    for k in range(1, 40):                                        # inputs, whose names a list may have often
        assert x.pool(f"pool=smp:input:B{k:03}:MT-HT").endswith(": SET")
    assert len(names(0)) == len(template) + 2 + 39
    assert x.tell(bytes([*b"PN", 5, *u14(0)])) == [] == x.tell(b"PN") == x.tell(bytes([*b"PN", 0, *u14(1024)]))


def bank_names(x, lst, bank):
    """'P' 'E', as the Rytm's own pages ask: every row's name, '' for none"""
    got, rows, total = [m for m in x.tell(bytes([*b"PE", lst, bank]), 400) if m[:2] == b"PE"], [], None
    for m in got:
        assert m[2:4] == bytes([lst, bank]) and m[5] == len(rows) and total in (None, m[4]) and len(m) <= 240
        total, k = m[4], 7
        for _ in range(m[6]):
            rows.append(m[k + 1:k + 1 + m[k]].decode())
            k += 1 + m[k]
        assert k == len(m)
    assert got and len(rows) == total
    return rows


def test_a_banks_names_go_to_the_rytms_pages(x):
    put(x, "A001", KICK)
    put(x, "C127", SNARE)
    a, c, h = (bank_names(x, 0, b) for b in (0, 2, 7))
    assert len(a) == 128 and (a[0], a[1], a[2], c[127], h[3]) == ("", "KICK", "", "SNARE", "BD")
    assert a.count("") == 127 == c.count("")
    assert all(len(n) <= 9 and n == n.upper() for n in h)
    assert bank_names(x, 1, 0)[1:4] == ["BASIC", "PWM", "VOCAL"]    # WAVETABLES: the built-in tables
    assert set(bank_names(x, 2, 0)) == {""}
    assert x.tell(bytes([*b"PE", 5, 0])) == [] == x.tell(b"PE\0") == x.tell(bytes([*b"PE", 0, 8])) == x.tell(bytes([*b"PE", 3, 1]))


def test_a_missing_file_has_its_mark_there(x, tmp_path):
    put(x, "A001", KICK)
    next(tmp_path.rglob("kick.wav")).unlink()
    x.rescan()
    assert bank_names(x, 0, 0)[1] == "!KICK"


def test_a_service_of_the_mod_gets_no_answer_to_what_is_not_the_pools(x):
    assert x.tell(b"PCseq=1") == [] == x.tell(b"XY") == x.tell(b"P")


# ---- the page (../../web/README.md, "The channel")
def test_the_page_hears_what_the_library_serves(x):
    want = {"name": "Library", "topics": ["voices"], "commands": COMMANDS, "paths": PATHS, "sections": SECTIONS}
    mine = [m for m in x.hello if m[0] == LIBRARY]
    assert [(m[3:4], json.loads(m[4:])) for m in mine] == [(b"h", want)]
    assert [json.loads(m[4:]) for m in x.to("q", "")] == [want]
    assert x.to("q", "GET /pool", to=15) == [] == x.to("s", "pool 250")   # another service's; no topics


def test_the_pages_commands_are_answered_in_the_log(x):
    ok = (200, "")
    assert x.cmd("pool=smp:set:A001:/Samples/kick.wav") == (ok, ["pool: smp A001 /Samples/kick.wav: SET"])
    assert files(x) == {1: KICK}
    assert x.cmd("pool=wt:set:B001:nothing") == (ok, ["pool: wt B001 nothing: NO SUCH FILE"])
    assert x.cmd("seq=1") == ((400, "not a command of the Library's"), [])
    assert x.cmd("pool=smp:set:A002:/Samples/" + "x" * 400)[0][0] == 413
    code, log = x.cmd("pool=smp:set:A002:/Samples/" + "x" * 140 + ".wav")   # the runtime's log has 159 characters a line
    assert code == ok and len(log[0]) == 159 and log[0].startswith("pool: smp A002 /Samples/xx") and log[0].endswith("x.wav: NO SUCH FILE")


def test_every_answer_fits_a_line_of_the_log(x):
    longest = "/shared/Samples/" + "n" * 100 + ".sfz"
    assert len(longest) == 120
    (x.dir / "Expander" / longest[1:]).write_text("<region>sample=kick.wav")
    x.rescan()
    log = said(x, lambda: (x.to("c", f"pool=inst:set:A001:{longest}"), x.w.run(300)))
    assert log == [f"pool: inst A001 {longest}: READING", f"pools: {longest[7:]}: 1 regions, 1 samples (SET)"]


def test_paths_are_the_pages_own(x):
    """Upstream's page has 0.5.3's folders, and its Replace box puts /Samples/ before what the row shows."""
    sound(x.dir, "take", folder="Expander/shared/Recordings")
    x.rescan()
    x.cmd("pool=smp:add:A:/Samples/kick.wav")
    x.cmd("pool=smp:add:A:/Recordings/take.wav")
    assert [r[4] for r in x.get("/pool?l=smp&b=0")[1]["bank"]["rows"]] == ["kick.wav", "/Recordings/take.wav"]
    assert x.cmd("pool=smp:replace:A001:/Samples//Recordings/take.wav")[1][0].startswith("pool: smp A002 ")
    assert files(x) == {1: KICK, 2: "/shared/Recordings/take.wav"}


def test_a_bank_as_upstreams_page_reads_it(x):
    put(x, "A005", KICK)
    x.select("A005")
    x.w.run(300)
    x.get("/pool")                                                # BOX POOL is asked for its figures with each
    code, got = x.get("/pool?l=smp&b=0")
    assert code == 200 and list(got) == ["st", "ram", "bank"]
    assert got["st"]["smp"] == {"n": 13, "locked": False, "ro": False, "why": ""} and got["st"]["ready"]
    assert got["ram"]["budget"] > got["ram"]["used"] >= 9216 and got["ram"]["entries"] == 1 and 0 <= got["ram"]["pct"] < 100
    assert got["bank"]["rows"][0][5] > 0                          # seen playing
    got["bank"]["rows"][0][5] = 1
    assert got["bank"] == {"list": "smp", "bank": 0, "locked": False, "ro": False, "count": 13,
                           "rows": [[5, "sample", "kick", "EXACT", "kick.wav", 1, 1, 9644, 0, 1, 0]]}
    other = x.get("/pool?l=no&b=Z")[1]["bank"]                    # upstream: SAMPLES, bank A
    assert (other["list"], other["bank"], len(other["rows"])) == ("smp", 0, 1)
    assert x.get("/pool?b=H")[1]["bank"]["bank"] == 7
    assert x.get("/list") == (404, "not in the Library")


def test_the_longest_bank_and_the_unused_rows(x):
    """Names of quotes only, each two characters in JSON: the longest answer there is, unless rows are counted in more."""
    names = {k: f"/shared/{'\"' * 105}{k:03}.wav" for k in range(1, 128)}
    sound(x.dir, *(n[len("/shared/"):-4] for n in names.values()), folder="Expander/shared")
    x.rescan()
    for k, name in names.items():
        put(x, f"A{k:03}", name)
    assert files(x) == names
    put(x, "B001", KICK)
    x.select("B001")
    code, got = x.get("/pool?l=smp&b=A&u=1")
    assert code == 200 and got["unused"] == list(names) and "MAY STILL USE IT" in got["warn"]


def test_many_questions_at_once_are_all_answered(x):
    sound(x.dir, *map(str, range(20)))
    x.rescan()
    for k in range(20):
        put(x, f"A{k + 1:03}", f"/shared/Samples/{k}.wav")
    want = x.get("/pool?l=smp&b=A")[1]
    data = [bytes([LIBRARY, k, 9, ord("q")]) + b"GET /pool?l=smp&b=A" for k in range(6)]
    for d in data:
        assert test_pages.send(x, x.token, x.secret, d, client=x.client).status == 200
    x.w.run(1000)
    got = {}
    for m in x.heard():
        got[m[1]] = got.get(m[1], b"") + m[12:]
    assert {k: json.loads(v) for k, v in got.items()} == {k: want for k in range(6)}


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
    put(x, "A001", KICK)
    (x.dir / "Expander" / KICK[1:]).unlink()
    x.rescan()
    x.select("A001")
    x.w.run(300)
    assert x.row("smp", "A001")[1] == MISSING and x.bank("smp", "A")["rows"][0][3] == "MISSING"
    assert x.pool(f"pool=smp:set:A002:{KICK}").endswith(": NO SUCH FILE")
    sound(x.dir, "kick")
    x.rescan()                                                    # (not selected again)
    x.w.run(300)
    assert x.bank("smp", "A")["rows"][0][3] == "EXACT" and loaded(x) == 1


# ---- the card's index
EXACT, MOVED, CHANGED, MISSING = 1, 2, 4, 5                                 # services/library/index.h


def loaded(x):
    x.get("/pool")
    return x.get("/pool")[1]["ram"]["entries"]


def on_card(x, name):
    return x.dir / "Expander" / "shared" / "Samples" / f"{name}.wav"


def hashes(x):
    """The shards, as they are on the card: {path: sha256}."""
    out = {}
    for f in (x.dir / "Expander" / "boxes").rglob("library/*"):
        d, at = f.read_bytes(), 4
        for _ in range(d[3]):
            n = d[at + 45]
            out[d[at + 46:at + 46 + n].decode()] = d[at:at + 32]
            at += 46 + n
        assert at == len(d)
    return out


def test_a_file_that_moved_is_found_by_its_content(x, tmp_path):
    put(x, "A001", KICK)
    x.w.run(300)
    (on_card(x, "kick").parent / "Drums").mkdir()
    on_card(x, "kick").rename(on_card(x, "Drums/boom"))
    x.rescan()
    assert files(x) == {1: "/shared/Samples/Drums/boom.wav"} and x.row("smp", "A001")[1] == MOVED
    x.w.run(500)
    card(x)
    y = Lib(tmp_path)                                             # and it is written so
    y.project("ONE")
    y.indexed()
    assert files(y) == {1: "/shared/Samples/Drums/boom.wav"} and y.row("smp", "A001")[1] == EXACT


def test_a_file_that_moved_while_the_expander_was_off(x, tmp_path):
    put(x, "A001", KICK)
    x.select("A001")
    x.w.run(500)
    card(x)
    on_card(x, "kick").rename(on_card(x, "boom"))
    y = Lib(tmp_path)
    y.project("ONE")
    y.select("A001")
    y.indexed()
    y.w.run(300)
    assert files(y) == {1: "/shared/Samples/boom.wav"} and loaded(y) == 1


def test_another_content_under_the_same_name(x):
    put(x, "A001", KICK)
    x.w.run(300)
    data = on_card(x, "snare").read_bytes()                       # as long as the other, and written at another time
    on_card(x, "kick").write_bytes(data)
    os.utime(on_card(x, "kick"), (1.7e9, 1.7e9))
    x.rescan()
    assert x.row("smp", "A001")[1] == CHANGED
    assert x.pool("pool=smp:accept:A001") == "pool: smp A001 EXACT: SET" and x.row("smp", "A001")[1] == EXACT
    assert x.pool(f"pool=smp:set:A002:{SNARE}").endswith(": IN POOL")      # one content, one row


def test_hashes_are_kept_and_a_damaged_file_of_them_is_made_again(x, tmp_path):
    want = {n: hashlib.sha256(on_card(x, n[16:-4]).read_bytes()).digest() for n in (KICK, SNARE)}
    x.w.run(500)
    card(x)
    assert hashes(x) == want
    shard = next((x.dir / "Expander" / "boxes").rglob("library/000"))
    kept = shard.read_bytes()
    swapped = bytes(32).join(kept.split(want[KICK]))              # what it says is believed: nothing is hashed again
    shard.write_bytes(swapped)
    y = Lib(tmp_path)
    y.project("ONE")
    y.indexed()
    y.w.run(500)
    card(y)
    assert shard.read_bytes() == swapped
    shard.write_bytes(kept[:60])
    z = Lib(tmp_path)
    z.project("ONE")
    z.indexed()
    z.w.run(500)
    card(z)
    assert hashes(z) == want


def test_while_it_plays_only_what_a_row_needs_is_hashed(x):
    x.play(True)
    sound(x.dir, *(f"n{k}" for k in range(8)))
    assert x.pool("lib=rescan") == "lib: reading the card again"
    x.w.run(3000)
    assert x.pool("lib") == "lib: HASHING, 10 files, 8 to hash; samples: 0 ms of silence from a late card"
    put(x, "A001", "/shared/Samples/n5.wav")
    x.w.run(500)
    assert x.pool("lib") == "lib: HASHING, 10 files, 7 to hash; samples: 0 ms of silence from a late card" and x.row("smp", "A001")[1] == EXACT
    x.play(False)
    x.indexed()


def test_a_file_the_page_puts_is_there_at_once_and_gone_when_removed(x):
    f = x.dir / "other.wav"
    sound(x.dir, "other", folder=".")
    data = f.read_bytes()
    put_it = f"/_x/put?folder=/shared&path=Samples/new.wav&sha={hashlib.sha256(data).hexdigest()}"
    assert waited(x, "PUT", put_it, body=data) == 201
    x.w.run(100)
    put(x, "A001", "/shared/Samples/new.wav")
    x.w.run(300)
    assert x.row("smp", "A001")[1] == EXACT
    x.indexed()
    assert x.bank("smp", "A")["rows"][0][7] == len(data)
    assert waited(x, "DELETE", "/_x/rm?folder=/shared&path=Samples/new.wav") == 200
    x.w.run(100)
    assert x.row("smp", "A001")[1] == MISSING


# ---- the page's Files section
def fs(x, op, path, **more):
    """What upstream's page asks (web-next src/lib/fs.ts): "<code> <words>"."""
    got = x.to("q", f"POST /fs/{op}?" + urllib.parse.urlencode({"path": path, **more}))
    assert got and all(m[3:4] == b"d" for m in got), got
    return b"".join(m[12:] for m in got).decode()


def ls(x, path):
    code, got = x.get("/fs/ls?" + urllib.parse.urlencode({"path": path}))
    assert code == 200 and got["path"] == path and got["more"] == 0
    return {e["n"]: e for e in got["entries"]}


def test_a_folder_as_upstreams_page_reads_it(x):
    os.utime(on_card(x, "kick"), (1.7e9, 1.7e9))
    root = x.dir / "Expander" / "shared"
    (root / "mods" / "0badcafe").mkdir(parents=True)
    (root / "Samples" / "Drums & 100%").mkdir()
    assert ls(x, "/") == {"Samples": {"n": "Samples", "d": 1, "s": 0, "t": ls(x, "/")["Samples"]["t"], "ro": 2}}
    got = ls(x, "/Samples")
    assert set(got) == {"kick.wav", "snare.wav", "Drums & 100%"}
    kick = got["kick.wav"]
    assert kick["s"] == 9644 and kick["t"].startswith("2023-11-14 ") and kick["d"] == kick["ro"] == 0
    assert ls(x, "/Samples/Drums & 100%") == {}
    for bad in ("/None", "/mods", "/mods/0badcafe", "/Samples/kick.wav"):
        assert b"".join(m[12:] for m in x.to("q", f"GET /fs/ls?path={bad}")).startswith(b"404 "), bad
    for bad in ("/Samples/../mods", "Samples", "/Samples//a", "/a%zz", "/" + "x" * 130):
        assert b"".join(m[12:] for m in x.to("q", f"GET /fs/ls?path={bad}")) == b"400 bad path", bad


def test_a_long_folder(x):
    names = [f"a file with quite a long name of its own {k:04}.wav" for k in range(1100)]
    for n in names:
        (x.dir / "Expander" / "shared" / "Samples" / n).touch()
    code, got = x.get("/fs/ls?path=/Samples", 3000)   # (138 steps, which the simulator takes 10 ms each for)
    assert code == 200 and got["more"] == 1 and len({e["n"] for e in got["entries"]}) == 1024


def upload(x, path, data):
    sha = hashlib.sha256(data).hexdigest()
    return waited(x, "PUT", f"/_x/put?folder=/shared&path={urllib.parse.quote(path)}&sha={sha}", body=data)


def test_files_are_renamed_deleted_and_folders_made(x):
    data = on_card(x, "kick").read_bytes() + b"other"
    root = x.dir / "Expander" / "shared"
    assert upload(x, "Samples/New Folder/one.wav", data) == 201
    x.indexed()
    put(x, "A001", "/shared/Samples/New Folder/one.wav")
    assert fs(x, "mv", "/Samples/New Folder/one.wav", to="/Samples/New Folder/two.wav") == "200 renamed"
    x.w.run(100)
    assert files(x) == {1: "/shared/Samples/New Folder/two.wav"} and x.row("smp", "A001")[1] in (EXACT, MOVED)
    assert fs(x, "mv", "/Samples/New Folder", to="/Samples/B") == "200 renamed"           # a folder: found by reading the card
    x.w.run(1100)
    x.indexed()
    assert files(x) == {1: "/shared/Samples/B/two.wav"} and x.row("smp", "A001")[1] in (EXACT, MOVED)
    assert (root / "Samples" / "B" / "two.wav").read_bytes() == data
    assert fs(x, "del", "/Samples/B") == "409 the folder is not empty" and (root / "Samples" / "B" / "two.wav").exists()
    assert fs(x, "mkdir", "/Samples/B/C") == "200 made" and list((root / "Samples" / "B" / "C").iterdir()) == []
    assert fs(x, "mkdir", "/Samples/B/C") == "409 exists" and fs(x, "mkdir", "/Samples/B/C", p=1) == "200 exists"
    assert fs(x, "mv", "/Samples/B/two.wav", to="/Samples/kick.wav") == "409 the new name exists"
    assert fs(x, "del", "/Samples/B/C") == "200 deleted" and fs(x, "del", "/Samples/B/two.wav") == "200 deleted"
    x.w.run(100)
    assert x.row("smp", "A001")[1] == MISSING
    assert fs(x, "del", "/Samples/B") == "200 deleted" and not (root / "Samples" / "B").exists()
    assert fs(x, "del", "/Samples/B") == "404 no such file"


def test_what_the_files_section_may_not_do(x):
    root = x.dir / "Expander" / "shared"
    assert fs(x, "del", "/Samples").startswith("403 kept") and fs(x, "mv", "/Samples", to="/S").startswith("403 kept")
    assert fs(x, "del", "/").startswith("403 kept") and fs(x, "del", "/mods/0badcafe").startswith("404 ")
    assert fs(x, "del", "/Samples/kick.wav").startswith("403 not Sidecar's") and on_card(x, "kick").exists()   # from a computer
    assert fs(x, "mv", "/Samples/kick.wav", to="/Samples/a.wav").startswith("403 not Sidecar's")
    assert fs(x, "mkdir", "/Samples/kick.wav")[:3] in ("409", "400", "403", "500") and on_card(x, "kick").is_file()
    assert (root / "Samples").exists()


def test_two_questions_at_once_and_a_page_that_closes(x):
    data = [bytes([LIBRARY, k, 9, ord("q")]) + b"GET /fs/ls?path=/Samples" for k in range(4)]
    for d in data:
        assert test_pages.send(x, x.token, x.secret, d, client=x.client).status == 200
    x.w.run(1000)
    got = {m[1]: json.loads(m[12:]) for m in x.heard()}
    assert set(got) == {0, 1, 2, 3} and all(v == got[0] for v in got.values())
    assert test_pages.send(x, x.token, x.secret, data[0], client=x.client).status == 200
    x.pi.http_end(6)
    x.w.run(500)
    assert x.pool("pool").startswith("pool: samples ")


def test_a_list_an_older_library_wrote_is_read(x, tmp_path):
    """Version 1 had no sizes and hashes."""
    put(x, "A001", KICK)
    x.w.run(500)
    card(x)
    row = bytes([1, 2, 0, 1]) + (4800).to_bytes(4, "little") + (48000).to_bytes(4, "little") + b"\0" + bytes([len(KICK)]) + KICK.encode()
    data = b"PR\x01\x01\x01" + row
    now = x.record(HALF).read_bytes()
    assert now[now.index(b"PR"):][5] == 1
    x.w.box.send("REC_PUT", seq=1, owner=4, scope=0, item=0, key=HALF, total=len(data), offset=0, data=data)
    x.w.run(200)
    card(x)
    y = Lib(tmp_path)
    y.project("ONE")
    y.indexed()
    assert files(y) == {1: KICK} and y.row("smp", "A001")[1] == EXACT and y.bank("smp", "A")["rows"][0][7] == 9644


def test_a_053_cards_folders_move_once(tmp_path):
    sound(tmp_path, "old", folder="Samples")
    sound(tmp_path, "rec", folder="Recordings")
    x = Lib(tmp_path)
    x.project("ONE")
    x.w.run(1000)
    shared = tmp_path / "Expander" / "shared"
    assert (shared / "Samples" / "old.wav").exists() and (shared / "Recordings" / "rec.wav").exists()
    assert not (tmp_path / "Samples").exists()
    x.indexed()
    put(x, "A001", "/shared/Samples/old.wav")
    x.select("A001")
    x.w.run(300)
    assert x.row("smp", "A001")[1] == 1                           # its content is known
    sound(tmp_path, "new", folder="Samples")
    y = Lib(tmp_path)
    y.project("ONE")
    y.w.run(1000)
    assert (tmp_path / "Samples" / "new.wav").exists()


# ---- instruments
SET = "/shared/Samples/Set"


def instruments(card, **more):
    """a.sfz of two samples in a folder of their own, and what else is asked for."""
    sound(card, "low", "high", folder=f"Expander{SET}")
    files = dict(a="<region> sample=low.wav hikey=59\n<region> sample=high.wav lokey=60\n<region> sample=low.wav key=1\n", **more)
    for name, text in files.items():
        (card / "Expander" / SET[1:] / f"{name}.sfz").write_text(text)


@pytest.fixture
def m(tmp_path):
    instruments(tmp_path, b="<region> sample=high.wav\n", empty="<region> key=60\n", none="no opcodes here\n")
    m = Lib(tmp_path, "MULTISAMPLE")
    m.project("ONE")
    m.indexed()
    return m


def said(x, what):
    """What the runtime's log says of the pools while `what` is done."""
    os.environ["PLAT_HOST_LOG"], err = "1", os.dup(2)
    with tempfile.TemporaryFile() as f:
        os.dup2(f.fileno(), 2)
        try:
            what()
        finally:
            os.dup2(err, 2), os.close(err), os.environ.pop("PLAT_HOST_LOG")
        f.seek(0)
        log = [ln.partition("] ")[2] for ln in f.read().decode().split("\n")]
    return [ln for ln in log if ln.startswith(("pool", "msamp:", "presets:", "um:", "settings:")) and not ln.endswith("on the card and built in")]


def read(x, line):
    """An edit that reads an .sfz: its answer at once, and the log's word when it is read."""
    got = []
    log = [ln for ln in said(x, lambda: (got.append(x.pool(line)), x.w.run(300))) if ln.startswith("pools:")]
    assert len(log) == 1
    return got[0].split(": ")[-1], log[0]


def test_an_instruments_row_is_set_once_its_sfz_is_read(m, tmp_path):
    assert read(m, f"pool=inst:set:A003:{SET}/a.sfz") == ("READING", "pools: /Samples/Set/a.sfz: 3 regions, 2 samples (SET)")
    assert m.bank("inst", "A")["rows"] == [[3, "instrument", "a", "EXACT", f"{SET}/a.sfz", 0, 0, *m.bank("inst", "A")["rows"][0][7:8], 2, 0, 0]]
    assert read(m, f"pool=inst:add:B:{SET}/a.sfz")[1].endswith("(IN POOL)")
    assert read(m, f"pool=inst:take:{SET}/b.sfz")[1].endswith("1 regions, 1 samples (SET)")   # the bank shown
    assert read(m, f"pool=inst:set:C001:{SET}/empty.sfz")[1].startswith("pools: /Samples/Set/empty.sfz: not an instrument this reads (no playable region")
    assert "not an instrument" in read(m, f"pool=inst:set:C001:{SET}/none.sfz")[1]
    assert read(m, f"pool=inst:set:C001:{SET}/gone.sfz") == \
        ("READING", "pools: /Samples/Set/gone.sfz: not an instrument this reads (it cannot be read)")
    assert m.bank("inst", "C")["rows"] == []
    m.project("ONE", 1, SAVE)
    y = Lib(tmp_path, "MULTISAMPLE")
    y.project("ONE", 1)
    y.indexed()
    assert sorted((r[2], r[8]) for r in y.bank("inst", "A")["rows"]) == [("a", 2), ("b", 1)]


def test_too_many_edits_at_once_are_told_so(m):
    before = len(m.mod.msgs)
    for k in range(12):
        m.w.box.send("MSG", inst=m.library, stamp=0x3FFF, data=f"PCpool=inst:set:A{k + 1:03}:{SET}/{'ab'[k % 2]}.sfz".encode())
    m.w.run(1000)
    got = [bytes(d).decode().split(": ")[-1] for _, d in m.mod.msgs[before:] if bytes(d[:2]) == b"PA"]
    assert len(got) == 12 and set(got) == {"READING", "BUSY"} and got[:9] == ["READING"] * 9
    assert [r[0] for r in m.bank("inst", "A")["rows"]] == [1, 2]   # (the others had what is in the pool)


def test_an_instrument_in_use_is_asked_for_first_and_its_samples_load(m):
    read(m, f"pool=inst:set:A003:{SET}/a.sfz")
    log = said(m, lambda: (m.select("A003"), m.w.run(1000)))
    assert log == ["msamp: a: 3 regions, 2 samples"] and loaded(m) == 2
    assert m.row("inst", "A003")[2:4] == (1, 1)                     # a voice has it, seen playing
    assert m.pool(f"pool=inst:replace:A003:{SET}/b.sfz").endswith(": IN USE: REPLACE?")
    m.play(1)
    assert m.pool(f"pool=inst:replace:A003:{SET}/b.sfz:yes").endswith(": PLAYING: STOP FIRST")
    m.play(0)
    assert read(m, f"pool=inst:replace:A003:{SET}/b.sfz:yes")[1].endswith("(SET)")
    m.select("-")
    assert m.row("inst", "A003")[2] == 0


def test_a_row_always_in_ram_is_held_whole(tmp_path):
    instruments(tmp_path, long="<control> sidecar_load=stream\n<region> sample=long.wav\n")
    with wave.open(str(tmp_path / "Expander" / SET[1:] / "long.wav"), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000), w.writeframes(b"\1\2" * 96000)
    m = Lib(tmp_path, "MULTISAMPLE")
    m.project("ONE"), m.indexed()
    read(m, f"pool=inst:set:A003:{SET}/long.sfz")
    assert said(m, lambda: (m.select("A003"), m.w.run(1000))) == ["msamp: long: 1 regions, 1 samples, 1 from the card"]
    assert m.pool("pool=inst:ram:A003:on") == "pool: inst A003 always in RAM: SET"
    assert m.bank("inst", "A")["rows"][0][10] == 1
    m.w.run(1500)
    m.project("ONE", 1, SAVE), card(m)
    y = Lib(tmp_path, "MULTISAMPLE")                                # kept with the project; from the next load on
    y.project("ONE", 1), y.indexed()
    assert said(y, lambda: (y.select("A003"), y.w.run(1000))) == ["msamp: long: 1 regions, 1 samples"]
    assert y.pool("pool=inst:ram:A003:0") == "pool: inst A003 streamed as the budget allows: SET"
    assert y.bank("inst", "A")["rows"][0][10] == 0
    assert y.pool("pool=inst:ram:all:1") == "pool: inst: every row always in RAM" and y.bank("inst", "A")["rows"][0][10] == 1


def test_a_member_that_moved_is_found_by_its_content(m, tmp_path):
    read(m, f"pool=inst:set:A003:{SET}/a.sfz")
    m.select("A003")
    m.w.run(1000)
    card(m)
    kept = list((tmp_path / "Expander" / "boxes").rglob("library/sfz/*"))
    assert len(kept) == 1 and kept[0].stat().st_size == 4 + 2 * 40
    sha = hashlib.sha256((tmp_path / "Expander" / SET[1:] / "low.wav").read_bytes()).digest()
    assert kept[0].read_bytes()[4:36] == sha
    m.project("ONE", 1, SAVE)
    folder = tmp_path / "Expander" / SET[1:]
    (folder / "deeper").mkdir()
    (folder / "low.wav").rename(folder / "deeper" / "other name.wav")
    (folder / "high.wav").unlink()
    y = Lib(tmp_path, "MULTISAMPLE")
    y.project("ONE", 1)
    y.indexed()
    log = said(y, lambda: (y.select("A003"), y.w.run(1500)))
    assert log == ["msamp: a: 3 regions, 2 samples, 1 left out"] and loaded(y) == 1


def test_an_instrument_with_no_file_loads_when_it_comes(m, tmp_path):
    read(m, f"pool=inst:set:A003:{SET}/b.sfz")
    f = tmp_path / "Expander" / SET[1:] / "b.sfz"
    text = f.read_text()
    f.unlink()
    m.rescan()
    assert said(m, lambda: (m.select("A003"), m.w.run(1500))) == ["msamp: b: it cannot be read"]
    f.write_text(text)
    m.rescan()
    m.w.run(1000)
    assert loaded(m) == 1


# ---- a project's lists from 0.5.3 (old_lists.h; the reader itself: check_old.py)
OWN = f"Expander/shared/mods/{SIDECAR:08x}/rytm"                    # where the card's /.rytm is moved to


def digest(path):
    b = path.read_bytes()
    return f"{hashlib.sha256(b).hexdigest()} {len(b)}"


def was_053(card, projects, **files):
    """A 0.5.3 card: its sounds, projects.txt ({key: name}) and @001's files (the name's "_" is their ".")."""
    sound(card, "kick", "snare", folder="Samples")
    rytm = card / ".rytm"
    (rytm / "projects" / "@001").mkdir(parents=True)
    if projects is not None:
        (rytm / "projects.txt").write_text("".join(f"{k}\t{n}\t{i + 1}\t-\t-\n" for i, (k, n) in enumerate(projects.items())))
    for name, text in files.items():
        (rytm / "projects" / "@001" / (name.replace("_", ".") + ".txt")).write_text(text)


def smp(card, *rows):
    return "#sidecar samplepool 1\n" + "".join(
        f"{row} sample {digest(card / 'Samples' / f'{n}.wav')} /Samples/{n}.wav\t{n.upper()}\t4800 1 48000\n" for row, n in rows)


def opened(card, name="ONE", machine="GRANULAR"):
    x, got = Lib(card, machine), []
    got = [ln for ln in said(x, lambda: (x.project(name), x.w.run(1500))) if ln.startswith("pools:")]
    x.indexed()
    return x, got


def test_a_053_projects_lists_are_taken_over(tmp_path):
    was_053(tmp_path, {"@000": "ONE", "@001": "ONE", "@002": "OTHER"})
    p = tmp_path / ".rytm/projects/@001"
    (p / "samples.pool.txt").write_text(smp(tmp_path, ("A010", "kick"), ("C127", "snare")) + "H001 input IN\nH011 builtin PAD\n")
    (p / "wavetables.pool.txt").write_text("#sidecar wtpool 1\nA001 builtin PWM\n")
    (p / "pool-used.txt").write_text("#sidecar poolused 1\nsmp A010 3\nram smp C127\nram wt *\n")
    before = {f.name: f.read_bytes() for f in p.iterdir()}
    x, log = opened(tmp_path)
    assert log == ["pools: taken over from 0.5.3 (@001): SAMPLES 4, WAVETABLES 1"]
    assert x.bank("smp", "A")["rows"][0][:5] == [10, "sample", "KICK", "EXACT", KICK]
    assert files(x, "smp", "C") == {127: SNARE}
    assert short(x.bank("smp", "H")["rows"]) == [TEMPLATE[0], TEMPLATE[10]]   # what the list does not name is empty
    assert short(x.bank("wt", "A")["rows"]) == [[1, "builtin", "PWM"]]
    assert [x.row("smp", r)[3] for r in ("A010", "C127")] == [1, 0]
    assert [r[10] for b in "AC" for r in x.bank("smp", b)["rows"]] == [0, 1] and x.bank("wt", "A")["rows"][0][10] == 1
    card(x)
    assert x.record(LIST).exists() and x.record(LIST + 1).exists() and not x.record(LIST + 2).exists()
    now = tmp_path / OWN / "projects/@001"
    assert {f.name: f.read_bytes() for f in now.iterdir()} == before and not (tmp_path / ".rytm").exists()
    x.pool("pool=smp:unload:A010:yes")                              # and never again
    x.w.run(1500)
    x.project("ONE", count=1, why=SAVE)
    card(x)
    y, log = opened(tmp_path)
    assert log == [] and files(y) == {} and files(y, "smp", "C") == {127: SNARE}


def test_a_053_projects_sample_that_moved_is_found(tmp_path):
    was_053(tmp_path, {"@001": "ONE"})
    (tmp_path / ".rytm/projects/@001/samples.pool.txt").write_text(smp(tmp_path, ("A001", "kick")))
    (tmp_path / "Samples/kick.wav").rename(tmp_path / "Samples/other.wav")
    x, _ = opened(tmp_path)
    assert files(x) == {1: "/shared/Samples/other.wav"}


def test_a_053_projects_instruments_keep_their_samples(tmp_path):
    was_053(tmp_path, {"@001": "ONE"})
    sound(tmp_path, "low", "high", folder="Samples/Set")
    d = tmp_path / "Samples/Set"
    (d / "a.sfz").write_text("<region> sample=low.wav hikey=59\n<region> sample=high.wav lokey=60\n")
    key = digest(d / "a.sfz")
    (tmp_path / ".rytm/projects/@001/instruments.pool.txt").write_text(
        f"#sidecar instpool 1\nA003 instrument {key} /Samples/Set/a.sfz\tSET\n"
        + "".join(f" m {digest(d / n)} /Samples/Set/{n}\n" for n in ("low.wav", "high.wav")) + "\n")
    (d / "low.wav").rename(tmp_path / "Samples/elsewhere.wav")     # while 0.5.3 was off: known by its content
    x, log = opened(tmp_path, machine="MULTISAMPLE")
    assert log == ["pools: taken over from 0.5.3 (@001): INSTRUMENTS 1"]
    row = x.bank("inst", "A")["rows"][0]
    assert row[:3] == [3, "instrument", "SET"] and row[4] == SET + "/a.sfz"
    kept, = (tmp_path / "Expander/boxes").rglob("library/sfz/" + key[:16])
    moved = tmp_path / "Expander/shared/Samples/elsewhere.wav"
    assert kept.stat().st_size == 84 and kept.read_bytes()[:36] == b"M\1\2\0" + hashlib.sha256(moved.read_bytes()).digest()
    x.select("A003")
    x.w.run(1500)
    assert x.row("inst", "A003")[1] == EXACT and x.row("inst", "A003")[2] == 1


@pytest.mark.parametrize("text, why", [("#sidecar samplepool 2\nA001 input IN\n", "newer"), ("#sidecar samplepool 1\nA001 inp", "cannot be read"),
                                       ("", "cannot be read")])
def test_a_053_list_it_cannot_read_locks_its_own(tmp_path, text, why):
    was_053(tmp_path, {"@001": "ONE"}, samples_pool=text, wavetables_pool="#sidecar wtpool 1\n")
    x, log = opened(tmp_path)
    assert len(log) == 2 and why in log[0] and log[1] == "pools: taken over from 0.5.3 (@001): WAVETABLES 0"
    assert why in x.bank("smp", "H")["why"] and x.bank("smp", "H")["rows"] == x.bank("wt", "A")["rows"] == []
    assert x.pool(f"pool=smp:set:A001:{KICK}").endswith("LOCKED")
    card(x)
    assert not x.record(LIST).exists() and x.record(LIST + 1).exists()


def test_a_053_list_cut_between_its_renames(tmp_path):
    was_053(tmp_path, {"@001": "ONE"})
    (tmp_path / ".rytm/projects/@001/samples.pool.txt.prev").write_text(smp(tmp_path, ("A001", "kick")))
    x, _ = opened(tmp_path)
    assert files(x) == {1: KICK}


def test_several_053_projects_of_one_name_are_asked_for(tmp_path):
    was_053(tmp_path, {"@001": "ONE", "@007": "ONE"}, samples_pool="#sidecar samplepool 1\nB001 input BD\n")
    x, log = opened(tmp_path)
    assert log == ["pools: several 0.5.3 projects are named ONE (@001, @007): pool=import:<key> takes one"]
    assert short(x.bank("smp", "H")["rows"]) == TEMPLATE
    x.play(1)
    assert x.pool("pool=import:@001") == "pool: import @001: PLAYING: STOP FIRST"
    x.play(0)
    assert "nothing to take" in x.pool("pool=import:../x")
    log = said(x, lambda: (x.pool("pool=import:@007"), x.w.run(300)))
    assert "pools: no lists of 0.5.3 are under @007" in log and short(x.bank("smp", "H")["rows"]) == TEMPLATE
    put(x, "A007", KICK, "wt")                                      # a list of its own stays
    log = said(x, lambda: (x.pool("pool=import:@001"), x.w.run(300)))
    assert "pools: taken over from 0.5.3 (@001): SAMPLES 1" in log
    assert short(x.bank("smp", "B")["rows"]) == [[1, "input", "BD"]] and files(x, "wt")[7] == KICK


def test_a_053_card_that_knew_projects_by_name(tmp_path):
    was_053(tmp_path, None)
    p = tmp_path / ".rytm/projects"
    (p / "@001").rename(p / "TWO")
    (p / "TWO/samples.pool.txt").write_text(smp(tmp_path, ("A001", "kick")))
    x, log = opened(tmp_path)
    assert log == [] and files(x) == {} and short(x.bank("smp", "H")["rows"]) == TEMPLATE
    x.project("TWO")
    assert files(x) == {1: KICK}
    x.project("ONE")
    assert files(x) == {}


def test_a_053_list_is_read_again_until_the_project_is_saved(tmp_path):
    was_053(tmp_path, {"@001": "ONE"})
    (tmp_path / ".rytm/projects/@001/samples.pool.txt").write_text(smp(tmp_path, ("A001", "kick")))
    x, _ = opened(tmp_path)
    put(x, "A002", SNARE)
    x.w.run(100)
    x.project("ONE", count=1, why=LOAD)
    assert files(x) == {1: KICK}


def test_a_long_053_list_and_paths_that_do_not_fit(tmp_path):
    was_053(tmp_path, {"@001": "ONE"})
    rows = [f"{b}{r:03}" for b in "ABCDEFGH" for r in range(1, 128)]
    text = "#sidecar samplepool 1\n" + "".join(f"{row} sample - 5 /Samples/{'d' * 60}/{k}.wav\n" for k, row in enumerate(rows))
    text = text.replace(f"/{'d' * 60}/3.wav", f"/{'d' * 110}/3.wav")
    (tmp_path / ".rytm/projects/@001/samples.pool.txt").write_text(text)
    x, log = opened(tmp_path)
    assert log == ["pools: taken over from 0.5.3 (@001): SAMPLES 1015; left out: 1 rows with too long a path"]
    got = files(x, "smp", "H")
    assert len(got) == 127 and got[127] == f"/shared/Samples/{'d' * 60}/1015.wav"
    assert x.row("smp", "H127")[1] != EXACT


def test_a_project_opened_while_the_one_before_is_still_read(tmp_path):
    was_053(tmp_path, {"@001": "ONE", "@002": "TWO"})
    p = tmp_path / ".rytm/projects"
    rows = [f"{b}{r:03}" for b in "ABCDEFGH" for r in range(1, 128)]
    (p / "@001/samples.pool.txt").write_text("#sidecar samplepool 1\n" + "".join(f"{row} sample - 5 /Samples/{row}.wav\n" for row in rows))
    (p / "@002").mkdir()
    (p / "@002/samples.pool.txt").write_text(smp(tmp_path, ("A001", "kick")))
    x = Lib(tmp_path)
    x.w.box.set_project(PROJECTS["ONE"], "ONE", count=0, why=0)
    x.w.run(400)
    assert '"ready":false' in json.dumps(x.get("/pool?l=smp&b=0")[1]).replace(" ", "")
    x.w.box.set_project(PROJECTS["TWO"], "TWO", count=0, why=0)
    x.w.run(1500)
    assert files(x) == {1: KICK} and not x.record(LIST).exists()

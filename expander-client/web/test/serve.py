#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The runtime's host build with Sidecar's page on it, on this machine's port 8100, for browser.mjs or to look at:
  python3 serve.py EXPANDER_RUNTIME BUNDLE.zip [DISPLAY.exb [LIBRARY.exb [RECORDER.exb]]]
The runtime, its web side, card and simulated box are the ones its own tests use (tests/test_pages.py); here its clock
follows this machine's, and what comes in on the port goes to it as the board's listener would hand it on. The host build
has no board, so the heat, clock and kernel text of /api/status are made up below. MODULATION and PLAY stand beside LIBRARY's file, and are there too. Port 8101 is the test's hand on the Rytm and the
network: /code asks for a pairing code, /allow lets browsers pair, /revoke forgets them, /down and /up are a board that
does not answer, /unplug and /plug the box, /library?SHA256 whether the card's library has that file. LIBRARY is the real one (../services/library), with three files on the card, and so is
RECORDER, whose MASTER hears clicks from the box; what
the runtime logs ends up in this boot's log, as on a board."""
import json
import os
import pathlib
import re
import socket
import sys
import tempfile
import threading
import time
import traceback
import wave

RT, BUNDLE = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
DISPLAY, LIBRARY, RECORDER = ([pathlib.Path(a).resolve() for a in sys.argv[3:6]] + [None] * 3)[:3]
os.environ.update(EXPANDER_RUNTIME="c", PLAT_HOST_LOG="1", PLAT_HOST_MEMORY="256")   # (Library asks for more than a test's usual 16 MB)
sys.path[:0] = [str(RT / "tests"), str(RT)]
os.chdir(RT)
import test_pages as tp  # noqa: E402

GRANTS = os.environ.get("GRANTS", "status,logs,settings,update,library")
PORT = tp.PORT
SPARE = 33                                                        # the auto sampler's request


def mod(bundle, owner=3):
    items = [(tp.K.WEB, "SIDECAR", bundle, 1)]
    items.append((tp.K.BLOB, "DISPLAY", DISPLAY.read_bytes(), 1) if DISPLAY else tp.t.item("t_page"))
    requests = [tp.ModReq(15 if DISPLAY else 0, [], control="DISPLAY" if DISPLAY else "~T PAGE")]
    if LIBRARY:
        items.append((tp.K.BLOB, "LIBRARY", LIBRARY.read_bytes(), 1))
        requests.append(tp.ModReq(14, [], control="LIBRARY"))
    for req, name in ((13, "MODULATION"), (12, "PLAY")) if LIBRARY else ():
        items.append((tp.K.BLOB, name, LIBRARY.with_name(name.lower() + ".exb").read_bytes(), 1))
        requests.append(tp.ModReq(req, [], control=name))
    if RECORDER:
        items.append((tp.K.BLOB, "RECORDER", RECORDER.read_bytes(), 1))
        requests.append(tp.ModReq(30, [["RECORDER", 1, 1]]))
        items.append((tp.K.BLOB, "JUNO", (RECORDER.parent / "juno.exb").read_bytes(), 1))
        requests.append(tp.ModReq(SPARE, [["JUNO", 1, 1]]))
        requests[-1].on = False
    m = tp.Mod(owner, items=items, requests=requests, routes=routes)
    return m


def routes(grants):
    g = grants.get(30)
    if not g or not sum(g.counts):
        return {}
    s, r = grants.get(SPARE), g.handles(0)[0]
    out = {p: ((0, p, 0), (1, r, p), tp.t.UNITY) for p in (0, 1)}
    return {**out, 2: ((1, s.handles(0)[0], 0), (1, r, 36), tp.t.UNITY)} if s and sum(s.counts) else out


def spare(m, at):
    """The mod's part of a bundle, and of the auto sampler: 'P' 'V' 2 is a JUNO it wants, 0 none. How many messages were looked at."""
    for _, b in m.msgs[at:]:
        if b[:2] == b"PV" and b[2]:
            m.set_counts(SPARE, [1])
        elif b[:2] == b"PV" and SPARE in m.grants:
            m.release(SPARE)
        elif b[:2] == b"IG":                                      # a bundle's: which records are which pattern's or kit's (none here)
            W.w.box.send("MSG", inst=m.grants[14].control, stamp=tp.NONE, data=b"IN" + b[2:4] + b"\x7f\x7f" * 8)
    return len(m.msgs)


tp.page_mod = mod
_running = tp.t.running


class World(tp.Pages):
    def __init__(self, folder):
        self.dir, self.bundle = folder, BUNDLE.read_bytes()
        self.w = _running(mod(self.bundle), card_dir=folder, pages_key=tp.KEY, services=(1, 2, 3, 4, 5, 6, 8, 10))
        self.pi, self.mod, self.slot = self.w.pi, self.w.box.mods[0], 0
        self.h = self.mod.grants[15 if DISPLAY else 0].control
        self.settle()
        self.pi.input(self.w.port, 0, 480, 0.5)
        self.pi.board(0, load=(-1, 415, 330, 192), cores=4, pass_us=260, block_us=291, block_max_us=210, card_free_mb=10000, card_mb=30000)
        if LIBRARY:
            self.w.box.set_project(0x11, "ONE", count=0, why=0)   # its lists are the project's
            self.settle(500)
            on = self.mod.grants[14].control                      # T1 GRANULAR, T2 the Rytm's own SD CLASSIC, selected
            for m in ([*b"PT", 0x38, *[0x7F] * 7, *[0] * 9, 0x38, *[0x7F] * 11], b"LK\1", [*b"PK", 1, 0x7F, 3, *range(20, 100, 10)]):
                self.w.box.send("MSG", inst=on, stamp=tp.NONE, data=bytes(m))

    def allow(self):
        print("allow:", self.api("PUT", f"/api/pages/{self.mod.ident:08x}/by-code?grants={GRANTS}"))
        self.settle(20)

    def code(self):
        n = len(self.told())
        self.w.box.send("MSG", inst=self.h, stamp=tp.NONE, data=bytes([ord("P"), 1] if DISPLAY else [4, 1]))
        self.settle(100)
        got = [m for m in self.told()[n:] if len(m) == 10]
        return got[-1][2:].decode() if got else "none"


folder = pathlib.Path(tempfile.mkdtemp(prefix="sidecar-web-"))
log = folder / "Expander" / "log" / "0001"
log.mkdir(parents=True)
(log / "runtime.log").write_text("".join(f"00:00:{i:02} net: line {i}\n" for i in range(8)) + "00:00:09 usb: ERROR a made-up one\n")
for name in ("kick", "snare"):
    f = folder / "Expander" / "shared" / "Samples" / f"{name}.wav"
    f.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(f), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000), w.writeframes(name.encode().ljust(8)[:8] * 1200)   # (each its own)
(folder / "Expander" / "shared" / "JUNO").mkdir()
(folder / "Expander" / "shared" / "JUNO" / "Mine.syx").write_bytes(bytes([0xF0, 0x41, 0x30, 0, 0, *range(18), 0xF7]))   # a JUNO-106 patch


def keep_log(pipe, err):
    """The host build logs to stderr, "[ns] line": into the log on the card. What else comes there goes on."""
    for ln in os.fdopen(pipe, errors="replace"):
        m = re.match(r"\[(\d+)\] (.*)", ln)
        if m:
            with open(log / "runtime.log", "a") as f:
                f.write(f"00:01:{int(m[1]) // 10**9 % 60:02} rt: {m[2]}\n")
        else:
            os.write(err, ln.encode())


said, says = os.pipe()
threading.Thread(target=keep_log, args=(said, os.dup(2)), daemon=True).start()
os.dup2(says, 2)
W = World(folder)
lock = threading.Lock()
down = False
slots = set(range(6))
STATUS = {"log": "/log/0001", "temp": {"now": 61, "peak": 66, "warning": False, "warnings": 0},
          "cpu": {"mhz": 1800, "asked_mhz": 1800, "full_mhz": 1800, "lowered": False},
          "prevboot": {"end": "crash", "why": "a made-up one", "log": "/log/0001", "reset_status": "0x20"},
          "network": {"via": "wifi", "up": True, "associated": True, "names": [{"name": "sidecar", "state": "ours"}]},
          "card": {"used": 5 << 20, "granted": 64 << 20, "op_errors": 0, "save_errors": 0}, "library": {"files": 12, "bytes": 3 << 20}}


def clock():
    """The simulated time, on with this machine's."""
    at, seen = time.monotonic(), 0
    while True:
        time.sleep(0.01)
        with lock:
            now = time.monotonic()
            ms = int((now - at) * 1000)
            W.w.run(min(ms, 100))
            seen = spare(W.mod, seen)
            at = now if ms > 100 else at + ms / 1000


def board(raw):
    """/api/status with what only a board tells."""
    head, _, body = raw.partition(b"\r\n\r\n")
    s = json.loads(body)
    s.update(STATUS, kernel=f"xrt=1 commit=0123456 os=pass usbc=device box0=1935:0b48 uid0={UNIT} stream0=1 midi0=1 box1=none")
    body = json.dumps(s).encode()
    return re.sub(rb"Content-Length: \d+", b"Content-Length: %d" % len(body), head) + b"\r\n\r\n" + body


UNIT = W.api("GET", "/api/pages").json()["pages"][0]["boxes"][0]


def serve(c):
    slot = None
    try:
        c.settimeout(5)
        raw = b""
        while b"\r\n\r\n" not in raw:
            d = c.recv(65536)
            if not d:
                return
            raw += d
        head = raw.partition(b"\r\n\r\n")[0]
        n = re.search(rb"(?i)content-length: (\d+)", head)
        while len(raw) < len(head) + 4 + (int(n[1]) if n else 0):
            raw += c.recv(65536)
        if down:
            return
        with lock:
            if not slots:
                return                          # as the board: a connection too many is dropped
            slot = slots.pop()
            out, waiting = W.pi.http(slot, PORT, raw)
        if b"GET /api/status " in raw[:40] and b" 200 " in out[:20]:
            out = board(out)
        c.sendall(out)
        while waiting and not down:
            time.sleep(0.02)
            c.settimeout(0.001)
            try:
                if c.recv(1) == b"":
                    break
            except (TimeoutError, socket.timeout):
                pass
            c.settimeout(5)
            with lock:
                out, waiting = W.pi.http_pump(slot)
            if out:
                c.sendall(out)
    except OSError:
        pass
    except Exception:
        traceback.print_exc()
    finally:
        c.close()
        if slot is not None:
            with lock:
                W.pi.http_end(slot)
                slots.add(slot)


def hand(c):
    global down
    what = c.recv(4096).split(b" ")[1].decode()
    out = "ok"
    with lock:
        if what == "/code":
            out = W.code()
        elif what == "/allow":
            W.allow()
        elif what == "/revoke":
            for p in W.api("GET", "/api/pages").json()["pages"]:
                for k in p["tokens"]:
                    W.api("DELETE", f"/api/pages/{p['mod']}/tokens/{k['id']}")
        elif what in ("/down", "/up"):
            down = what == "/down"
        elif what.startswith("/library?"):
            out = "yes" if (folder / "Expander" / "library" / f"{what[9:]}.exb").is_file() else "no"
        elif what in ("/unplug", "/plug"):
            W.w.box.off() if what == "/unplug" else W.w.box.boot()
    c.sendall(f"HTTP/1.1 200 OK\r\nContent-Length: {len(out)}\r\nConnection: close\r\n\r\n{out}".encode())
    c.close()


def listen(port, f):
    s = socket.create_server(("127.0.0.1", port))
    while True:
        c, _ = s.accept()
        threading.Thread(target=f, args=(c,), daemon=True).start()


threading.Thread(target=clock, daemon=True).start()
threading.Thread(target=listen, args=(PORT + 1, hand), daemon=True).start()
print(f"http://127.0.0.1:{PORT}/", flush=True)
listen(PORT, serve)

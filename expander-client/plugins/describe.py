#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What the shim (shim/plugin_svc.cpp) must know about a plugin before it is compiled: its tables, read from the
linked plugin, and its manifest, as a C++ header of macros.

    describe.py PLUGIN.elf MANIFEST.json OUT.h [--stress STRESS.json]

PLUGIN.elf is the plugin's own objects linked with the runtime's linker script (exb.mk, step 1). The manifest is
upstream's (tools/rmp_pack.py has its rules). Refused, with the reason: a plugin whose licence is not known to go with
GPL-3.0-or-later (port plan D11, LICENSING.md), one that needs something the shim does not carry, a malformed table.
"""
import argparse
import json
import re
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SERVICES = HERE.parent / "services"
RELATIVE = {183: 1027, 62: 8}                        # R_AARCH64_RELATIVE, R_X86_64_RELATIVE
RMP_MAGIC, RMP3_MAGIC = 0x504D5252, 0x33504D52
MACHINE, EFFECT = 1, 2
CAPS = {0: "TRANSPORT", 1: "ARENA", 2: "GUARD", 3: "STEREO", 4: "AUDIO_IN", 5: "EFFECT", 6: "BUS", 7: "BLOCK_P", 8: "PAGES"}
# what the shim gives (plugin_svc.cpp, kHost3): everything but the signal bus and the declared pages; b->p to effects
CARRIED = sum(1 << b for b in (0, 1, 2, 3, 4, 5))
# Licences that may go into a GPL-3.0-or-later work. A manifest's text may name several, one a part, with ; or ,
# between them; each must be here.
LICENCES = (r"MIT\b", r"CC0(-1\.0)?\b", r"BSD-[23]-Clause\b", r"Zlib\b", r"ISC\b", r"Apache-2\.0\b", r"Unlicense\b",
            r"LGPL-(2\.1|3\.0)(-or-later|\+)?(?![\w.])", r"GPL-2\.0(-or-later|\+)(?![\w.])", r"GPL-3\.0(-or-later|\+|-only)?(?![\w.])",
            r"CC[ -]BY(-SA)?[ -]4\.0\b", r"0BSD\b")
LOOKS = ("dial", "centred", "fader", "list")
TEXTS = ("number", "bipolar", "enum", "list", "note", "time", "preset", "pool")
ROLES = ("free", "preset", "offset")                 # rmp_format.h's RMP_ROLE_*


class Refused(Exception):
    pass


class Image:
    """A linked plugin: its bytes by address, with the pointers its relocations make."""

    def __init__(self, d):
        self.d = d
        machine = struct.unpack_from("<H", d, 18)[0] if d[:4] == b"\x7fELF" else None
        if machine not in RELATIVE:
            raise Refused("not an AArch64 or x86-64 ELF")
        shoff, = struct.unpack_from("<Q", d, 40)
        n = struct.unpack_from("<H", d, 60)[0]
        self.sec = [struct.unpack_from("<IIQQQQIIQQ", d, shoff + 64 * i) for i in range(n)]
        self.ptr = {}
        for _, typ, _, _, off, size, *_ in self.sec:
            if typ == 4:                             # SHT_RELA
                for i in range(size // 24):
                    at, info, addend = struct.unpack_from("<QQq", d, off + 24 * i)
                    if info & 0xFFFFFFFF == RELATIVE[machine]:
                        self.ptr[at] = addend

    def symbol(self, want):
        for _, typ, _, _, off, size, link, *_ in self.sec:
            if typ != 2:                             # SHT_SYMTAB
                continue
            strs = self.sec[link][4]
            for i in range(size // 24):
                name, _, _, shndx, value, _ = struct.unpack_from("<IBBHQQ", self.d, off + 24 * i)
                at = strs + name
                if shndx and self.d[at:self.d.index(b"\0", at)].decode() == want:
                    return value
        raise Refused(f"no {want}: a plugin exports RMP_ENTRY const rmp_plugin {want}")

    def read(self, fmt, addr):
        for _, typ, flags, at, off, size, *_ in self.sec:
            if flags & 2 and typ != 8 and at <= addr and addr + struct.calcsize(fmt) <= at + size:
                return struct.unpack_from(fmt, self.d, off + addr - at)
        raise Refused(f"a table at {addr:#x}, outside the plugin's image")


def tables(image):
    e = image.symbol("rmp_entry")
    magic, api, state_bytes, permille = image.read("<4I", e)
    if magic != RMP_MAGIC or not 1 <= api <= 3:
        raise Refused(f"rmp_entry: magic {magic:#x}, api {api}")
    t = dict(api=api, state_bytes=state_bytes, permille=permille, kind=MACHINE, needs=0, wants=0, shared_min=0, shared_want=0,
             voice_min=0, voice_want=0, latency=0, out_channels=1, in_channels=0, aux_channels=0, v3=0,
             load_entry=int(api >= 2 and e + 64 + 8 in image.ptr))
    v3 = image.ptr.get(e + 64 + 8 * 4) if api >= 2 else None
    if v3 is None:
        if api == 3:
            raise Refused("api 3 without an rmp3_plugin")
        return t
    f = image.read("<10I2H6B", v3)
    if f[0] != RMP3_MAGIC or f[1] < 136:
        raise Refused(f"rmp3_plugin: magic {f[0]:#x}, {f[1]} bytes")
    t.update(v3=1, kind=f[3], needs=f[4], wants=f[5], shared_min=f[6], shared_want=f[7], voice_min=f[8], voice_want=f[9],
             latency=f[11], out_channels=f[12], in_channels=f[13], aux_channels=f[14])
    if t["kind"] not in (MACHINE, EFFECT):
        raise Refused(f"kind {t['kind']}: a machine (1) or an effect (2)")
    sig_out, sig_in = f[16], f[17]
    missing = [n for b, n in CAPS.items() if t["needs"] >> b & 1 and not (CARRIED | (1 << 7 if t["kind"] == EFFECT else 0)) >> b & 1]
    if missing:
        raise Refused(f"needs {', '.join(missing)}: not carried (README.md, \"What is not carried\")")
    if sig_out or sig_in:
        print(f"describe.py: note: {sig_out} signal outputs and {sig_in} inputs are declared and not carried", file=sys.stderr)
    return t


def licence(m):
    text = m.get("licence", "")
    bare = re.sub(r"\([^)]*\)", "", text)            # (whose work it is)
    parts = [p.strip() for p in re.split(r"[;,]", bare) if p.strip()]
    if not parts or not all(any(re.search(rf"(?<![\w-]){x}", p) for x in LICENCES) for p in parts):
        raise Refused(f"licence {text!r}: not known to go with GPL-3.0-or-later (port plan D11). Check it by hand, then add "
                      "it to LICENCES here")
    return text


def cstr(s):
    return json.dumps(str(s).encode("ascii", "replace").decode())


def fit(s, n, what):
    s = str(s)
    if len(s) > n:
        raise Refused(f"{what} {s!r}: over {n} characters")
    return s


def version(m):
    v = re.fullmatch(r"(\d+)\.(\d+)\.(\d+)", m.get("version", ""))
    a, b, c = (int(x) for x in v.groups()) if v else (99, 0, 0)
    if a > 15 or b > 31 or c > 31:
        raise Refused(f"version {m.get('version')!r}: a.b.c with a up to 15, b and c up to 31 (14 bits in an EXB header)")
    return a << 10 | b << 5 | c


def built_in():
    """The names of Sidecar's own services (../services). The runtime has one service a name for a box, and refuses another
    with CLASH"""
    names = set()
    for f in [SERVICES / "Makefile", *SERVICES.glob("*/*.cpp"), *SERVICES.glob("*/*.c")]:
        names.update(re.findall(r"""EXB_DESC = \{\.name = "([^"]+)"|-DSVC_NAME='"([^"]+)"'""", f.read_text(encoding="utf-8")))
    return {a or b for a, b in names}


def label(m):
    """The service's name: the plugin's, or if one of Sidecar's own services has that, the plugin's with USER after it. What
    people see is the manifest's name either way"""
    name = fit(m["name"], 15, "name")
    return f"{name[:11]} USER" if name in built_in() else name


def type_labels(m, knobs, d):
    """Labels that follow a list knob (upstream's docs/plugins.md, "type_labels"; tools/rmp_pack.py checks them in full):
    which knob, which other knob picks its list (0: none), how many names each list has, the knobs that change their
    labels, and one set of labels a name of all the lists together, a label being its short name in 5 columns, then its long."""
    tl = m.get("type_labels")
    if tl is None:
        d("TYPE_SETS", 0)
        return
    knob, follows, ps, sets = tl["knob"], tl.get("follows", 0), tl["params"], tl["sets"]
    lists = tl["lists"] if follows else [knobs[knob]["names"]]
    if len(sets) != sum(len(x) for x in lists) or any(len(x) != len(ps) for x in sets) or not 1 <= len(ps) <= 8 or len(lists) > 16:
        raise Refused("type_labels: a set for each name of the lists, a label for each of 1 to 8 knobs")
    text = lambda e: "" if e is None else f"{fit(e[1], 4, 'type_labels')!s:<5}{fit(e[0], 27, 'type_labels')}"
    names = [n for x in lists for n in x]
    d("TYPE_SETS", len(sets)), d("TYPE_KNOB", knob), d("TYPE_FOLLOWS", follows), d("TYPE_LISTS", len(lists)), d("TYPE_PARAMS_N", len(ps))
    d("TYPE_PARAMS", cstr(" ".join(map(str, ps))))
    d("TYPE_COUNTS", "{" + ", ".join(str(len(x)) for x in lists) + "}")
    d("TYPE_NAMES", "{" + ", ".join(cstr(fit(n, 32, "type_labels")) for n in names) + "}")
    d("TYPE_LABELS", "{" + ", ".join(cstr(text(e)) for x in sets for e in x) + "}")


def header(t, m, stress):
    knobs = {k["p"]: k for k in m.get("knobs", [])}
    out = ["// written by describe.py: what the shim is compiled for", "#pragma once"]
    d = lambda k, v: out.append(f"#define RXB_{k} {v}")
    d("NAME", cstr(label(m)))
    d("VERSION", version(m))
    d("ID", cstr(m["id"]))
    d("INFO", "{" + ", ".join(cstr(str(s)[:32]) for s in (
        m["name"], m.get("short", ""), m["id"], m.get("version", ""), m.get("licence", ""), m.get("page2", ""),
        m.get("page2_title", ""), m.get("preset_ext", ""))) + "}")
    d("INFO2", "{" + ", ".join(cstr(m.get(k, v)) for k, v in (("max_voices", 1), ("pitch", "note"), ("compatible_from", m.get("version", "")))) + "}")
    for k in ("api", "v3", "state_bytes", "shared_min", "shared_want", "voice_min", "voice_want", "latency", "load_entry"):
        d(k.upper(), t[k])
    d("EFFECT", int(t["kind"] == EFFECT))
    d("STEREO", int(t["out_channels"] == 2))
    d("IN", t["in_channels"] if t["kind"] == EFFECT else 0)
    d("AUX", t["aux_channels"])
    d("POOL", int(any(k.get("text") == "pool" for k in knobs.values())))

    params, labels, lo_hi, have, roles, names = [], [], [], 0, [0] * 16, []
    for p in range(1, 17):
        k = knobs.get(p)
        if k is None:                                # as upstream: a P without a knob reads 64 until the sound sets it
            params.append(f'{{"P{p}", {64 * 128}, EXB_MOD_OFF, 0, 0, 16383, 0, 0}}')
            labels.append('{"", 0, 0, 0, 0}')
            lo_hi.append("{0, 127}")
            continue
        look, text = k.get("look", "dial"), k.get("text", "number")
        lo, hi = k.get("min", 0), k.get("max", 127)
        default = k.get("default", min(max(64, lo), hi))
        kn = k.get("names", [])
        steps = len(kn) if look == "list" else 0
        mod = "OFF" if text in ("preset", "pool") else "STEP" if steps else "CONT"
        params.append(f"{{{cstr(fit(k.get('long', k.get('short', f'P{p}')), 15, f'P{p}'))}, {default * 128}, EXB_MOD_{mod}, "
                      f"{steps if mod == 'STEP' else 0}, {lo * 128}, {min(hi * 128 + 127, 16383)}, 0, 0}}")
        labels.append(f"{{{cstr(k.get('short', ''))}, {LOOKS.index(look)}, {TEXTS.index(text)}, {len(names)}, {len(kn)}}}")
        names += [fit(n, 32, f"P{p}'s name") for n in kn]
        lo_hi.append(f"{{{lo}, {hi}}}")
        have |= 1 << (p - 1)
        roles[p - 1] = ROLES.index(k.get("role", "free"))
    if t["kind"] == MACHINE:
        params.append(f'{{"OUT ST", 0, EXB_MOD_OFF, 2, 0, 16383, 0, 0}}')
    d("PARAMS", "{" + ", ".join(params) + "}")
    d("LABELS", "{" + ", ".join(labels) + "}")
    d("RANGES", "{" + ", ".join(lo_hi) + "}")
    pre = next((p - 1 for p in sorted(knobs) if knobs[p].get("text") == "preset"), -1) if t["kind"] == MACHINE else -1
    if pre >= 0:                                     # presets: shim/presets.h
        d("PRE", pre), d("KNOBS", f"0x{have:x}"), d("ROLES", "{" + ", ".join(map(str, roles)) + "}")
    d("NAMES", "{" + ", ".join(cstr(n) for n in names or [""]) + "}")
    d("N_NAMES", len(names))
    type_labels(m, knobs, d)

    worst = [knobs[p].get("default", 64) if p in knobs else 64 for p in range(1, 17)]
    for p, v in stress.get("p", {}).items():
        worst[int(p) - 1] = v
    d("STRESS_P", "{" + ", ".join(str(v) for v in worst) + "}")
    d("STRESS_NOTE", stress.get("note", 60))
    d("STRESS_BLOCKS", stress.get("blocks", 0))
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("elf"), ap.add_argument("manifest"), ap.add_argument("out")
    ap.add_argument("--stress", help="the knobs of its dearest state (README.md); default stress/<id>.json, else its defaults")
    a = ap.parse_args()
    try:
        t = tables(Image(Path(a.elf).read_bytes()))
        m = json.loads(Path(a.manifest).read_text(encoding="utf-8"))
        licence(m)
        s = Path(a.stress) if a.stress else HERE / "stress" / f"{m['id']}.json"
        stress = json.loads(s.read_text(encoding="utf-8")) if a.stress or s.exists() else {}
        Path(a.out).write_text(header(t, m, stress), encoding="utf-8")
    except Refused as e:
        print(f"{a.manifest}: refused: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

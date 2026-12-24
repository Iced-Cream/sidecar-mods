#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the Sidecar client mod (expander-client/box) as an elemod, and optionally lint and link a test build.

    python3 expander-client/tools/build_client.py --core <expander-core> --elek <elekloader> \\
        --stock <stock 1.74 .syx> --services <folder of the AArch64 .exb files> --out <folder> [--hash-only]
        [--link-core core.elemod --link-expander expander.elemod --syx T.syx --version-shown SC1T]

The services' .exb files are those services/Makefile builds (build/aarch64/*.exb). The payload carries them all
(D7's first elemod), or with --hash-only none: each is offered by its hash and the runtime takes it from its card
library (D7's second). The mod is built with expander-core's tools (tools/build.py's elekloader runner and
box/tools/pack.py) against the box layer and Rytm layer headers of that checkout. Needs the stock file, so it runs
on the PC; the stock file is never copied.
"""
import argparse
import hashlib
import json
import shutil
import subprocess
import sys
import tomllib
from pathlib import Path

HERE = Path(__file__).resolve().parent
BOX = HERE.parent / "box"


def payload_id(mod_id):
    """elekloader's link.payload_id: FNV-1a (32 bits) of the id's UTF-8 bytes."""
    h = 0x811C9DC5
    for b in mod_id.encode():
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def items_toml(src, hash_only):
    out = []
    for line in src.read_text().splitlines():
        out.append(line)
        if hash_only and line.startswith("file = "):
            out.append("hash_only = true")
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--core", type=Path, required=True, help="an expander-core checkout")
    ap.add_argument("--elek", type=Path, required=True)
    ap.add_argument("--stock", type=Path, required=True)
    ap.add_argument("--services", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--web", type=Path, default=BOX.parent / "web" / "build" / "sidecar-web.zip", help="the web page's bundle (make -C ../web)")
    ap.add_argument("--hash-only", action="store_true")
    ap.add_argument("--link-core", type=Path)
    ap.add_argument("--link-expander", type=Path)
    ap.add_argument("--syx", type=Path)
    ap.add_argument("--version-shown")
    a = ap.parse_args()
    core = a.core.resolve()
    sys.path.insert(0, str(core / "tools"))
    import build  # expander-core tools/build.py
    build.ELEK_DIR = a.elek.resolve()
    stock = a.stock.resolve()
    if sha(stock) != build.STOCK_SHA256:
        raise SystemExit(f"{stock} is not the stock 1.74 file the Rytm's box layer is written for")
    out = a.out.resolve()
    mdir = out / "sidecar-mod"
    shutil.rmtree(mdir, ignore_errors=True)
    mdir.mkdir(parents=True)
    for item in tomllib.loads((BOX / "items.toml").read_text())["item"]:
        if "file" in item:
            shutil.copy((a.web if item.get("kind") == "web" else a.services / item["file"]), mdir / item["file"])
    (mdir / "items.toml").write_text(items_toml(BOX / "items.toml", a.hash_only))
    subprocess.run([sys.executable, core / "box" / "tools" / "pack.py", mdir / "items.toml", "--out", mdir], check=True)
    mod = json.loads((BOX / "ar2" / "mod.src.json").read_text())
    mod.pop("_comment", None)
    mod["version"] = (BOX / "VERSION").read_text().strip()
    pid = payload_id(mod["id"])
    mod["cflags"] = mod["cflags"] + [f"-DSC_PAYLOAD=0x{pid:08x}u", f"-I{mdir.as_posix()}",
                                     f"-I{(core / 'box').as_posix()}", f"-I{(core / 'link').as_posix()}"]
    payload = (mdir / "payload.bin").read_bytes()
    rows = ",\n  ".join(", ".join(f"0x{b:02x}" for b in payload[i:i + 16]) for i in range(0, len(payload), 16))
    (mdir / "sidecar_all.c").write_text(
        "/* SPDX-License-Identifier: GPL-3.0-or-later */\n/* Made by expander-client/tools/build_client.py: do not edit. */\n"
        f'#include "{(BOX / "sidecar.c").as_posix()}"\n'
        '#include "items.c"\n'
        + (("__attribute__((used, section(\".payload\"), aligned(4)))\n"
            f"static const uint8_t sc_payload[{len(payload)}] = {{\n  {rows}\n}};\n") if payload else ""))
    (mdir / "mod.json").write_text(json.dumps(mod, indent=1) + "\n")
    bdir = out / ("sidecar-hash-only" if a.hash_only else "sidecar")
    shutil.rmtree(bdir, ignore_errors=True)
    build.elek("elekloader.sdk.build", mdir, "--stock", stock, "--out", bdir)
    el = next(bdir.glob("*.elemod"))
    print(f"built {el} (sidecar {mod['version']}, payload id 0x{pid:08x}, {len(payload)} payload bytes), sha256 {sha(el)}")
    if a.link_core:
        mods = [a.link_core.resolve(), a.link_expander.resolve(), el]
        lint = ["elekloader.lint", el, "--stock", stock]
        for m in mods[:-1]:
            lint += ["--with", m]
        build.elek(*lint)
        args = ["elekloader.patch", "--stock", stock]
        for m in mods:
            args += ["--mod", m]
        build.elek(*args, "--out", a.syx.resolve(), "--version", a.version_shown)
        for m in mods:
            print(f"mod {m.name} sha256 {sha(m)}")
        print(f"linked {a.syx}, sha256 {sha(a.syx)}")


if __name__ == "__main__":
    main()

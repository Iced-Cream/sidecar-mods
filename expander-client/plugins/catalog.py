#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The catalogue of the wrapped plugins: the built services, named as the expander's card library names them, and an
index of them.

    catalog.py --out DIR [--source URL]

DIR/library/<sha256>.exb   each service. Copied into /Expander/library/ on the card, or sent by `xrt.py install`,
                           that is an install (expander-runtime docs/CARD.md, "The library").
DIR/index.json             an entry a service, in the form of upstream's machine registry (trigcondition/
                           sidecar-machines, tools/build_index.py, schema 1), with board "expander". Two keys are added: `label`, the
                           name in the EXB's header, which a mod's offer gives beside the hash, and `package_licence`,
                           the licence of the built file: the plugin's own is `licence`, and the shim is
                           GPL-3.0-or-later.

catalog.json says which services there are, with the texts that a plugin's manifest does not have. The index has no
time in it, so the same services give the same file.
"""
import argparse
import hashlib
import json
import sys
from pathlib import Path

import describe

HERE = Path(__file__).resolve().parent
PLUGINS = HERE.parent / "upstream" / "plugins"
BUILD = HERE / "build"
UPSTREAM = "https://github.com/trigcondition/sidecar-firmware"


def entry(name, more, source):
    m = json.loads((PLUGINS / more["manifest"]).read_text(encoding="utf-8"))
    describe.licence(m)
    data = (BUILD / "aarch64" / f"{name}.exb").read_bytes()
    label, version = data[12:28].rstrip(b"\0").decode(), int.from_bytes(data[10:12], "little")
    if (label, version) != (describe.label(m), describe.version(m)):
        raise SystemExit(f"{name}.exb is {label!r} {version:#x}, its manifest asks for {describe.label(m)!r} {m['version']}: build it again")
    t = describe.tables(describe.Image((BUILD / "obj" / "aarch64" / name / "plugin.elf").read_bytes()))
    sha = hashlib.sha256(data).hexdigest()
    return data, {
        "id": m["id"], "kind": "effect" if t["kind"] == describe.EFFECT else "machine", "version": m["version"],
        "compatible_from": m.get("compatible_from", m["version"]), "name": m["name"], "short": m["short"],
        "author": more.get("author", "trigcondition"), "licence": more["licence"],
        "package_licence": more.get("package_licence", "GPL-3.0-or-later"), "board": "expander", "api": t["api"],
        "source": more.get("source", source), "sha256": sha, "description": more["description"], "label": label,
        "file": f"library/{sha}.exb", "size": len(data)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--source", default=UPSTREAM)
    a = ap.parse_args()
    lib = a.out / "library"
    lib.mkdir(parents=True, exist_ok=True)
    entries = []
    for name, more in json.loads((HERE / "catalog.json").read_text(encoding="utf-8")).items():
        data, e = entry(name, more, a.source)
        (a.out / e["file"]).write_bytes(data)
        entries.append(e)
    for what in ("id", "sha256", "label"):
        if len({e[what] for e in entries}) != len(entries):
            raise SystemExit(f"two services with one {what}")
    old = {p.name for p in lib.glob("*.exb")} - {f"{e['sha256']}.exb" for e in entries}
    if old:
        raise SystemExit(f"{lib} also holds {len(old)} services of an earlier build: start from an empty folder")
    entries.sort(key=lambda e: e["id"])
    index = {"schema": 1, "entries": entries, "latest": {e["id"]: {e["board"]: e["version"]} for e in entries}}
    (a.out / "index.json").write_text(json.dumps(index, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(f"{a.out}: {len(entries)} services, {sum(e['size'] for e in entries) / 1e6:.1f} MB")


if __name__ == "__main__":
    sys.exit(main())

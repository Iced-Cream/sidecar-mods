#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Packs the built page as a WEB bundle (expander-runtime docs/WEB.md, "Mods' pages"): python3 pack.py DIST OUT.zip
As `xrt.py bundle` does, but with fixed times and order, so the same page is always the same bytes and hash."""
import hashlib
import pathlib
import sys
import zipfile

PAGE = "title=Sidecar\nname=sidecar\ngrants=status,logs,settings,update,library\n"

src, out = pathlib.Path(sys.argv[1]), sys.argv[2]
files = {p.relative_to(src).as_posix(): p.read_bytes() for p in src.rglob("*") if p.is_file()}
files["page.txt"] = PAGE.encode()
if "index.html" not in files or len(files) > 64:
    sys.exit(f"{src}: not a page the runtime takes (index.html, at most 64 files)")
with zipfile.ZipFile(out, "w", zipfile.ZIP_STORED) as z:
    for name in sorted(files):
        info = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
        info.create_system = 3
        info.external_attr = 0o644 << 16
        z.writestr(info, files[name])
data = pathlib.Path(out).read_bytes()
print(f"{out}: {len(files)} files, {len(data)} bytes, sha256 {hashlib.sha256(data).hexdigest()}")

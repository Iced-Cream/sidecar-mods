#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Every tracked source file under expander-client/ must carry an SPDX-License-Identifier line in its first 5 lines
(GPL-3.0-or-later for the port's own files; GPL-2.0-or-later or GPL-3.0-or-later for files copied from upstream;
MIT for a third-party MIT file changed for the port). expander-client/upstream/ holds unchanged copies and is skipped."""
import subprocess, sys
EXT = {".c", ".h", ".cpp", ".hpp", ".s", ".py", ".sh", ".js", ".ts", ".mk"}
OK = ("GPL-2.0-or-later", "GPL-3.0-or-later", "MIT")
# Copies of upstream code (expander-client/upstream/, written by tools/sync_upstream.sh) keep their own notices,
# as LICENSING.md says, and are not checked here.
SKIP = ("expander-client/upstream/",)
files = subprocess.check_output(["git", "ls-files", "expander-client"], text=True).split()
bad = []
for f in files:
    if f.startswith(SKIP):
        continue
    if not any(f.endswith(e) for e in EXT):
        continue
    head = "".join(open(f, encoding="utf-8", errors="replace").readlines()[:5])
    if "SPDX-License-Identifier:" not in head or not any(l in head for l in OK):
        bad.append(f)
for f in bad:
    print("missing or unknown SPDX line:", f)
sys.exit(1 if bad else 0)

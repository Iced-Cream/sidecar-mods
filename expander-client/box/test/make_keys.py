#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The keys for the PC tests: box_keys.h for expander-core's box layer, and keys.json (name: code, in the profile's
order) for test_client.py.

    make_keys.py EXPANDER_CORE FOLDER -- the C++ compiler and its -I for elekloader's sdk/include and the runtime's blob

expander-core names the box's keys but not their codes, which its build reads from the user's stock OS file. The tests
have no such file, and the mod must get the codes it knows: those come from elekloader's keys.h, the services' own list
(services/common/box_keys.h) and play_pages.c. A key that none of them has gets a made-up code.
"""
import json
import re
import subprocess
import sys
import tomllib
from pathlib import Path

HERE = Path(__file__).resolve().parent
NONE = 0xFF


def main():
    core, out, cxx = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[4:]
    sys.path.insert(0, str(core / "box/tools"))
    import keys
    desc = tomllib.loads((core / "box/ar2/profile.toml").read_text())
    src, exe = out / "keys.cpp", out / "keys"
    rows = "".join(f'  {{"{k["name"]}", {k.get("elek", NONE)}}},\n' for k in desc["key"])
    src.write_text('#include <stdio.h>\n#include "analog-rytm-mk2/keys.h"\n'
                   f'#include "{HERE.parents[1]}/services/common/box_keys.h"\n'
                   "static const struct { const char* name; int elek; } keys[] = {\n" + rows + "};\n"
                   'int main() { for (const auto& k : keys) printf("%d %d\\n", k.elek, box_keys::find(k.name)); }\n')
    subprocess.run([*cxx, "-std=c++17", "-O1", "-o", str(exe), str(src)], check=True)
    found = [[int(c) for c in l.split()] for l in subprocess.run([exe], capture_output=True, text=True, check=True).stdout.splitlines()]
    mod = {"RECORD": "REC", "PLAY": "PLAY", "STOP": "STOP"}
    text = (HERE / "../play_pages.c").read_text()
    codes = []
    for name, known in zip(keys.names(desc), found):
        if name in mod:
            known.append(int(re.search(rf"^#define PL_K_{mod[name]} (0x[0-9a-f]+)", text, re.M)[1], 16))
        known = set(known) - {NONE}
        if len(known) > 1:
            sys.exit(f"make_keys: {name} has two codes")
        codes.append(known.pop() if known else None)
    free = (c for c in range(0xC0, NONE) if c not in codes)
    codes = [next(free) if c is None else c for c in codes]
    if len(set(codes)) != len(codes):
        sys.exit("make_keys: two keys have one code")
    (out / "box_keys.h").write_text(keys.header(desc, codes, False))
    (out / "keys.json").write_text(json.dumps(dict(zip(keys.names(desc), codes))))


if __name__ == "__main__":
    main()

# SPDX-License-Identifier: GPL-3.0-or-later
"""Scripts of pool edits, and upstream's answers to them (README.md): golden/<seed>.txt holds a line as oracle.cpp takes
it, then "= " and the answer. `--update` writes them again from the oracle."""
import argparse
import json
import random
import subprocess
import tempfile
import wave
from pathlib import Path

GOLDEN = Path(__file__).resolve().parent / "golden"
SEEDS = range(1, 9)
FILES = [f"/shared/Samples/s{k}.wav" for k in range(10)] + ["/shared/Samples/Drums/Kick 1.WAV", "/shared/Samples/a.b.wav",
         "/shared/Samples/" + "long name " * 5 + "x.wav"]
SAME = {"/shared/Samples/Drums/copy of s1.wav": FILES[1], "/shared/Samples/z4.wav": FILES[4]}   # one content, two names
SFZ = [f"/shared/Samples/i{k}.sfz" for k in range(3)]
ODD = ["/shared/Samples/notes.txt", "/shared/Samples/none.wav", "/shared/Samples/none.sfz", "Samples/s1.wav", "/shared/Samples/.wav"]


def make_card(root):
    """The files, each with another content, below `root` as the card's."""
    for k, name in enumerate(FILES):
        p = Path(root + name)
        p.parent.mkdir(parents=True, exist_ok=True)
        with wave.open(str(p), "wb") as f:
            f.setnchannels(1), f.setsampwidth(2), f.setframerate(48000)
            f.writeframes(bytes([k + 1, 0]) * (480 + k))
    for name, of in SAME.items():
        Path(root + name).write_bytes(Path(root + of).read_bytes())
    for k, name in enumerate(SFZ):
        Path(root + name).write_text(f"// {k}\n<region> sample=s{k}.wav key=60\n")


def script(seed):
    r = random.Random(seed)
    out = ["project ONE"]

    def row():
        return r.choice("AAABH") + f"{r.choice([1, 1, 2, 3, 4, 11, 12, 63, 64, 127]):03}"

    def path(lst):
        return r.choice(ODD) if r.random() < .06 else r.choice(SFZ if lst == "inst" else [*FILES, *SAME])
    for _ in range(90):
        lst = r.choice(["smp", "smp", "smp", "wt", "inst"])
        p = r.random()
        if p < .30:
            tail = r.choice(["", "", ":yes", ":force"])
            out.append(f"pool={lst}:{r.choice(['set', 'replace'])}:{row()}:{path(lst)}{tail}")
        elif p < .40:
            out.append(f"pool={lst}:add:{r.choice('ABH')}:{path(lst)}")
        elif p < .46:
            out.append(f"pool={lst}:take:{path(lst)}")
        elif p < .60:
            out.append(f"pool={lst}:unload:" + ",".join(row() + r.choice(["", ":yes"]) for _ in range(r.choice([1, 1, 3]))))
        elif p < .66:
            out.append(f"pool={lst}:input:{row()}:{r.choice(['IN', 'MAIN', 'CY-CB', 'NOPE'])}")
        elif p < .72:
            out.append(f"pool={lst}:builtin:{row()}:{r.choice(['PAD', 'BELLS', 'SYNC', 'BASIC'])}")
        elif p < .79:
            out.append(f"pool={lst}:undo")
        elif p < .82:
            out.append(f"pool={lst}:unused")
        elif p < .83:
            out.append(f"pool={lst}:fill:{r.choice('ABCZ')}:{r.choice(['/shared/Samples', '/shared/Samples/Drums', '/shared/None', 'x'])}")
        elif p < .85:
            out.append(f"pool={lst}:shown:{r.choice('ABCH')}")
        elif p < .88:
            out.append(r.choice(["pool", f"pool={lst}:set:A000:{FILES[0]}", "pool=smp:set:I001:/x.wav", "pool=smp:set:A128:/x.wav",
                                 "pool=smp:add:Z:/x.wav", "pool=smp:input:H1"]))
        elif p < .95:
            out.append(f"sel {row()}")
        elif p < .98:
            out.append(f"play {r.randrange(2)}")
        else:
            out += ["play 0", f"project {r.choice(['ONE', 'TWO'])}"]
        if len(out) % 15 == 0:
            out += [f"bank {k} {b}" for k in ("smp", "wt", "inst") for b in "ABH"]
    return out + ["play 0", "project TWO", "project ONE"] + [f"bank {k} {b}" for k in ("smp", "wt", "inst") for b in "ABCH"]


def rows(answer):
    """bank_json's rows, as far as they are compared: row, type, name, state, path, seen playing or not, voices, size."""
    return [[*x[:5], int(x[5] > 0), *x[6:8]] for x in answer["rows"]]


def ask(oracle, lines):
    with tempfile.TemporaryDirectory() as card:
        make_card(card)
        got = subprocess.run([oracle, card], input="\n".join(lines) + "\n", capture_output=True, text=True, check=True).stdout
    answers = [ln[2:] for ln in got.split("\n") if ln.startswith("= ")]
    assert len(answers) == len(lines), (len(answers), len(lines))
    return [json.dumps(rows(json.loads(a))) if ln.startswith("bank") else a for ln, a in zip(lines, answers)]


if __name__ == "__main__":
    a = argparse.ArgumentParser(description=__doc__)
    a.add_argument("--oracle", required=True)
    a.add_argument("--update", action="store_true")
    a = a.parse_args()
    GOLDEN.mkdir(exist_ok=True)
    for seed in SEEDS:
        lines = script(seed)
        text = "".join(f"{ln}\n= {got}\n" for ln, got in zip(lines, ask(a.oracle, lines)))
        f = GOLDEN / f"{seed}.txt"
        if a.update:
            f.write_text(text)
        assert f.read_text() == text, f"{f.name} differs"

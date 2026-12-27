// SPDX-License-Identifier: GPL-3.0-or-later
import { expect, it } from "vitest";
import { planLines, progress, running, type Job, type Plan } from "./bundles";

const job = (o: Partial<Job>): Job => ({ ok: true, job: "import", phase: "VERIFY", done: 0, total: 0, key: "ONE", file: "", msg: "", waiting: "", bytes: 0, ...o });
const plan = (o: Partial<Plan> = {}): Plan => ({
  ok: true, bundle: "/Bundles/a.sidecar.zip", into: "TWO", new_bytes: 2048, reused_bytes: 0, from: { name: "ONE", key: "ONE", created: "2025-12-23T10:00:00Z", sidecar: "0.5.3" },
  files: { all: 1, write: 1, reuse: 0, relocated: 0, left_out: 0 }, lists: [["SAMPLES", 3, 0]],
  parts: { patterns: 0, kits: 0, songs: 0, sequencer: false }, not_yet: { sends: 0, decays: 0, outs: false, copies: 0, unread: 0, old_lists: 0, rytm: 0, packages: 0 }, slots: [], slots_now: 0, n_missing: 0, missing: [], ...o,
});
const text = (p: Plan) => planLines(p, (n) => `${n} B`).map((l) => l.text);

it("says how far a job is and what it waits for", () => {
  expect(progress(job({ done: 1, total: 3 }))).toBe("Checking the bundle 33 %");
  expect(progress(job({ phase: "PLAN", waiting: "the card is being read" }))).toBe("Comparing it with the card, waiting: the card is being read");
  expect([job({}), job({ phase: "READY" }), job({ phase: "FAILED" }), null].map(running)).toEqual([true, false, false, false]);
});
it("a plain plan is three lines", () => {
  expect(text(plan())).toEqual(["From ONE, exported 2025-12-23 10:00 UTC, into TWO, the project loaded on the Rytm.", "1 file to write (2048 B), 0 already on the card.", "Lists: SAMPLES (3)."]);
});
it("warns of what is replaced and of what does not come", () => {
  const t = text(plan({
    lists: [["SAMPLES", 3, 4], ["WAVETABLES", 1, 1]], files: { all: 4, write: 1, reuse: 1, relocated: 1, left_out: 2 }, n_missing: 3, missing: ["/a.wav", "/b.wav"],
    parts: { patterns: 2, kits: 1, songs: 1, sequencer: true }, not_yet: { sends: 3, decays: 1, outs: true, copies: 0, unread: 1, old_lists: 0, rytm: 1, packages: 1 }, slots: [["U1", "synth", "1.0.0", false], ["UFX2", "echo", "1.1.0", true]], slots_now: 2,
  })).join("\n");
  for (const s of ["replaces the 4 rows of SAMPLES and the 1 row of WAVETABLES in TWO", "Also: 2 patterns, the LFOs, scenes, XY pad and INSERT settings of 1 kit, the sequencer's settings and 1 song.", "replace what TWO has at the same patterns and kits. The others stay as they are, and no song is written over.",
    "not brought in: the send levels into the buses of 3 kits, OUT's DEC of 1 kit, OUT and the bus filters of the project's default INSERT settings, 1 file this Sidecar cannot read and the Rytm's own project file", "User slots: U1 synth 1.0.0 and UFX2 echo 1.1.0.", "replaces the 2 user slots assigned in TWO", "Not installed here: synth 1.0.0. Its slot stays silent", "1 plugin file in the bundle cannot be used",
    "2 files are left out", "/a.wav, /b.wav and 1 more"]) expect(t).toContain(s);
});

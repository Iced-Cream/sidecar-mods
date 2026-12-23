// SPDX-License-Identifier: GPL-3.0-or-later
import { expect, it } from "vitest";
import { addCommand, exbHead, match, readCatalogue, stateWords, type Entry } from "./machines";

const sha = "ab".repeat(32);
const entry = (o: object = {}): Entry => ({ board: "expander", id: "org.synth", kind: "machine", version: "1.2.0", compatible_from: "1.0.0", name: "SYNTH", sha256: sha, label: "SYNTH", size: 64, ...o }) as unknown as Entry;
const index = (...entries: object[]) => JSON.stringify({ schema: 1, entries });
function exb(label = "SYNTH", version = 0x0a40, size = 64) {
  const b = new Uint8Array(size);
  b.set(new TextEncoder().encode("EXB1")), b.set([version & 255, version >> 8], 10), b.set(new TextEncoder().encode(label), 12);
  return b;
}

it("reads the Expander's plugins off a catalogue, and nothing that would break the command", () => {
  const bad = [{ board: "pi4" }, { id: "a b" }, { version: "1.2" }, { sha256: "AB" }, { name: "A\tB" }, { label: "" }, { kind: "rom" }].map(entry);
  expect(readCatalogue(index(entry(), ...bad, {})).map((e) => e.id)).toEqual(["org.synth"]);
  expect(() => readCatalogue(index(...bad))).toThrow("no plugins for the Expander");
  expect(() => readCatalogue("{")).toThrow("damaged");
  expect(() => readCatalogue('{"schema":2,"entries":[]}')).toThrow("not a plugin catalogue");
});
it("a file's own label and version", () => {
  expect(exbHead(exb())).toEqual({ label: "SYNTH", version: 0x0a40 });
  expect(exbHead(exb("SIXTEEN LETTERS!"))?.label).toBe("SIXTEEN LETTERS!");
  expect([exbHead(new Uint8Array(64)), exbHead(exb().subarray(0, 20))]).toEqual([null, null]);
});
it("takes a file only as the catalogue describes it", () => {
  expect(addCommand(match(exb(), sha, [entry()]))).toBe(`um=add:org.synth\t1.2.0\t1.0.0\tmachine\t${sha}\t${0x0a40}\t64\tSYNTH\tSYNTH`);
  expect(() => match(exb(), "cd".repeat(32), [entry()])).toThrow("not in the catalogue");
  expect(() => match(exb("OTHER"), sha, [entry()])).toThrow("another file");
  expect(() => match(exb("SYNTH", 1, 65), sha, [entry()])).toThrow("another file");
  expect(() => match(new Uint8Array(64), sha, [entry()])).toThrow("not a plugin");
});
it("says what a slot does", () => expect(["READY", "SET", "MISSING", "NEW"].map(stateWords)).toEqual(["ready", "on the card", "⚠ missing: its plugin is not installed", "new"]));

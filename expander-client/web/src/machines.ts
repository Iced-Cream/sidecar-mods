// SPDX-License-Identifier: GPL-3.0-or-later
// machines.ts - installing a plugin for the user slots. A plugin is a service file (.exb) that ../plugins built, and the
// catalogue beside it (index.json, `make catalog` there) says whose it is. The page checks one against the other, puts the
// file in the card's library and passes the plugin's name and hash to the Library service, which offers it from then on
// (port plan D7; services/library/known_plugins.h).

/** One plugin of a catalogue. */
export interface Entry { id: string; kind: "machine" | "effect"; version: string; compatible_from: string; name: string; sha256: string; label: string; size: number }
/** A plugin whose file is here. */
export interface Ready { entry: Entry; exb: number; bytes: Uint8Array }

const BOARD = "expander";
const LONGEST = 16 << 20;                               // what the runtime takes (PUT /api/library)
const VERSION = /^\d{1,3}\.\d{1,3}\.\d{1,3}$/;
const TEXT = /^[^\x00-\x1f\x7f]+$/;                     // (a tab would end a field of the command)

const usable = (x: any): x is Entry => !!x && x.board === BOARD && (x.kind === "machine" || x.kind === "effect") && /^[A-Za-z0-9._-]{1,31}$/.test(x.id)
  && VERSION.test(x.version) && VERSION.test(x.compatible_from) && /^[0-9a-f]{64}$/.test(x.sha256) && Number.isInteger(x.size) && TEXT.test(x.name) && TEXT.test(x.label);

/** The Expander's plugins in a catalogue's text. */
export function readCatalogue(text: string): Entry[] {
  let x: any;
  try { x = JSON.parse(text); } catch { throw new Error("the catalogue (index.json) is damaged"); }
  if (x?.schema !== 1 || !Array.isArray(x.entries)) throw new Error("this index.json is not a plugin catalogue");
  const out = x.entries.filter(usable);
  if (!out.length) throw new Error("this catalogue has no plugins for the Expander");
  return out;
}

/** A service file's own label and version, from its header (expander-runtime docs/BLOBS.md); null when it is none. */
export function exbHead(b: Uint8Array): { label: string; version: number } | null {
  if (b.length < 32 || String.fromCharCode(...b.subarray(0, 3)) !== "EXB") return null;
  const l = b.subarray(12, 28), end = l.indexOf(0);
  return { label: String.fromCharCode(...l.subarray(0, end < 0 ? 16 : end)), version: b[10] | (b[11] << 8) };
}

/** A chosen file against the catalogue, by its hash. Throws what is wrong with it. */
export function match(bytes: Uint8Array, sha256: string, catalogue: Entry[]): Ready {
  const head = exbHead(bytes);
  if (!head) throw new Error("not a plugin for the Expander");
  if (bytes.length > LONGEST) throw new Error(`longer than ${LONGEST >> 20} MB`);
  const entry = catalogue.find((e) => e.sha256 === sha256);
  if (!entry) throw new Error("not in the catalogue: choose the index.json that came with it");
  if (entry.size !== bytes.length || entry.label !== head.label) throw new Error("the catalogue describes another file");
  return { entry, exb: head.version, bytes };
}

/** The Library service's command that makes an installed file known. */
export const addCommand = ({ entry: e, exb }: Ready): string =>
  `um=add:${[e.id, e.version, e.compatible_from, e.kind, e.sha256, exb, e.size, e.label, e.name].join("\t")}`;

const STATE: Record<string, string> = {
  READY: "ready", SET: "on the card", MISSING: "⚠ missing: its plugin is not installed", BAD: "⚠ the Expander refused it", EMPTY: "empty",
};
export const stateWords = (state: string): string => STATE[state] ?? state.toLowerCase();

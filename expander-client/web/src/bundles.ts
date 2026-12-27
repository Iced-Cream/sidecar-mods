// SPDX-License-Identifier: GPL-3.0-or-later
// bundles.ts - what the Library service says of project bundles (services/library/bundles.h), and in words.

export type Phase = "IDLE" | "COLLECT" | "HASH" | "WRITE" | "VERIFY" | "PLAN" | "READY" | "STAGE" | "COMMIT" | "LINK" | "DONE" | "FAILED" | "CANCELLED";
export interface Job { ok: boolean; error?: string; job: "none" | "export" | "import"; phase: Phase; done: number; total: number; key: string; file: string; msg: string; waiting: string; bytes: number }
export interface Plan {
  ok: boolean; error?: string; bundle: string; into: string; new_bytes: number; reused_bytes: number;
  from: { name: string; key: string; created: string; sidecar: string };
  files: { all: number; write: number; reuse: number; relocated: number; left_out: number };
  lists: [name: string, rows: number, now: number][];
  parts: { patterns: number; kits: number; songs: number; sequencer: boolean };
  not_yet: { sends: number; decays: number; outs: boolean; copies: number; unread: number; old_lists: number; rytm: number; packages: number };
  slots: [slot: string, id: string, version: string, installed: boolean][]; slots_now: number;
  n_missing: number; missing: string[];
}

export const NOT_YET = "Not in a bundle: the Rytm's own sounds, kits and patterns.";
export const SUFFIX = ".sidecar.zip";
const OVER: Phase[] = ["IDLE", "READY", "DONE", "FAILED", "CANCELLED"];
export const running = (j: Job | null) => !!j && !OVER.includes(j.phase);

const DOES: Partial<Record<Phase, string>> = {
  COLLECT: "Reading the project", HASH: "Reading its files", WRITE: "Writing the bundle", VERIFY: "Checking the bundle", PLAN: "Comparing it with the card",
  STAGE: "Writing its files", COMMIT: "Putting them in place", LINK: "Filling in the project",
};
export function progress(j: Job): string {
  const part = j.total ? ` ${Math.min(100, Math.floor((100 * j.done) / j.total))} %` : "";
  return `${DOES[j.phase] ?? j.phase}${part}${j.waiting ? `, waiting: ${j.waiting}` : ""}`;
}

const count = (n: number, one: string, more = `${one}s`) => `${n} ${n === 1 ? one : more}`;
const and = (l: string[]) => (l.length < 2 ? l.join("") : `${l.slice(0, -1).join(", ")} and ${l.at(-1)}`);

/** A plan as the lines the user reads before the import: what comes, what it replaces, what stays out. */
export function planLines(p: Plan, size: (n: number) => string): { text: string; warn?: boolean }[] {
  const out: { text: string; warn?: boolean }[] = [], f = p.files;
  out.push({ text: `From ${p.from.name || p.from.key}${p.from.created ? `, exported ${p.from.created.slice(0, 16).replace("T", " ")} UTC` : ""}, into ${p.into}, the project loaded on the Rytm.` });
  out.push({ text: `${count(f.write, "file")} to write (${size(p.new_bytes)}), ${f.reuse} already on the card.` });
  if (f.relocated) out.push({ text: `${count(f.relocated, "file goes", "files go")} to a folder or a name of ${f.relocated === 1 ? "its" : "their"} own: the card has another file in the place, or the same one elsewhere.` });
  const full = p.lists.filter(([, , now]) => now);
  if (p.lists.length) out.push({ text: `Lists: ${and(p.lists.map(([n, rows]) => `${n} (${rows})`))}.` });
  if (full.length) out.push({ text: `This replaces ${and(full.map(([n, , now]) => `the ${count(now, "row")} of ${n}`))} in ${p.into}.`, warn: true });
  const b = p.parts, parts = [
    b.patterns && count(b.patterns, "pattern"), b.kits && `the LFOs, scenes, XY pad and INSERT settings of ${count(b.kits, "kit")}`, b.sequencer && "the sequencer's settings", b.songs && count(b.songs, "song"),
  ].filter((s): s is string => !!s);
  if (parts.length) out.push({ text: `Also: ${and(parts)}.` });
  if (b.patterns || b.kits || b.sequencer) out.push({ text: `They replace what ${p.into} has at the same patterns and kits. The others stay as they are${b.songs ? ", and no song is written over" : ""}.`, warn: true });
  const n = p.not_yet, left = [
    n.sends && `the send levels into the buses of ${count(n.sends, "kit")}`, n.decays && `OUT's DEC of ${count(n.decays, "kit")}`, n.outs && "OUT and the bus filters of the project's default INSERT settings",
    n.copies && "saved copies of patterns and kits", n.unread && count(n.unread, "file this Sidecar cannot read", "files this Sidecar cannot read"),
    n.old_lists && count(n.old_lists, "list of an older Sidecar", "lists of an older Sidecar"), n.rytm && "the Rytm's own project file",
  ].filter((s): s is string => !!s);
  if (left.length) out.push({ text: `In the bundle, but not brought in: ${and(left)}.`, warn: true });
  if (p.slots.length) out.push({ text: `User slots: ${and(p.slots.map(([s, id, v]) => `${s} ${id} ${v}`))}.` });
  if (p.slots_now) out.push({ text: `This replaces the ${count(p.slots_now, "user slot")} assigned in ${p.into}.`, warn: true });
  const need = p.slots.filter(([, , , here]) => !here);
  if (need.length) out.push({ text: `Not installed here: ${and([...new Set(need.map(([, id, v]) => `${id} ${v}`))])}. ${need.length === 1 ? "Its slot stays" : "Their slots stay"} silent until ${need.length === 1 ? "it is" : "they are"} installed (Voices, User machines).`, warn: true });
  if (n.packages) out.push({ text: `${count(n.packages, "plugin file")} in the bundle cannot be used: made for Sidecar without the Expander.`, warn: true });
  if (f.left_out) out.push({ text: `${count(f.left_out, "file is", "files are")} left out: the names are too long for the card here.`, warn: true });
  if (p.n_missing) out.push({ text: `Missing in the bundle already when it was made: ${p.missing.join(", ")}${p.n_missing > p.missing.length ? ` and ${p.n_missing - p.missing.length} more` : ""}.`, warn: true });
  return out;
}

// SPDX-License-Identifier: GPL-3.0-or-later
// runtime.ts - the runtime's /api/status (expander-runtime docs/WEB.md) as the /status members upstream's page reads
// (up to web-next's src/lib/health.ts, tiles.ts, box.ts). What the runtime does not know is left out, and the page then
// leaves its tile out. Pure (runtime.test.ts).

export interface RuntimeStatus {
  runtime?: string; version?: string; boot?: string; uptime_ms?: number;
  log?: string | null;
  temp?: { now: number; peak: number; warning: boolean; warnings: number };
  cpu?: { mhz: number; asked_mhz: number; full_mhz: number; lowered: boolean };
  prevboot?: { end: string; why: string; log: string; reset_status: string } | null;
  kernel?: string;
  network?: { via: string; up: boolean; associated?: boolean; names?: { name: string; state: string }[] };
  card?: Record<string, number> | null;
  library?: Record<string, unknown> | null;
  streams?: Record<string, number> | null;
  [key: string]: unknown;
}

/** `xrt=1 commit=1a2b3c4 up=73 ...` as a map. */
export function kernelFields(t: string | undefined): Record<string, string> {
  return Object.fromEntries((t ?? "").split(" ").filter((w) => w.includes("=")).map((w) => [w.slice(0, w.indexOf("=")), w.slice(w.indexOf("=") + 1)]));
}

/** The USB-C mode to show as chosen: what is stored, else what the port shows now (the kernel text's `usbc`). */
export const usbMode = (stored: string | undefined, now: string | undefined): "class" | "mirror" | undefined =>
  stored === "class" || stored === "mirror" ? stored : now === "mirror" ? "mirror" : now === "device" || now === "both" ? "class" : undefined;

const PRODUCT: Record<string, string> = { "1935:0b48": "Elektron Analog Rytm MKII", "1935:0b47": "Elektron Analog Four MKII" };

/** The page's status; unit: the box whose services answer (its DeviceUID), "" when there is none. */
export function pageStatus(s: RuntimeStatus, unit: string, host: string, release: string): Record<string, unknown> {
  const k = kernelFields(s.kernel), out: Record<string, unknown> = {};
  out.host = host;
  out.version = release;
  if (typeof s.uptime_ms === "number") out.uptime = Math.floor(s.uptime_ms / 1000);
  const boxes: Record<string, unknown>[] = [];
  for (const n of [0, 1]) {
    const id = k[`box${n}`];
    if (!id || id === "none") continue;
    const own = !!unit && k[`uid${n}`]?.toLowerCase() === unit.toLowerCase();
    // feat: every bit. What a section needs is a service that serves it (served.ts), not the box
    boxes.push({ key: String(n), id, n: 1, name: PRODUCT[id.toLowerCase()] ?? "", role: own ? "host" : "other", on: own ? 1 : 0, feat: 511,
      streaming: k[`stream${n}`] === "1", midi: k[`midi${n}`] === "1" });
  }
  if (s.kernel !== undefined) {
    const own = boxes.find((b) => b.on);
    out.boxes = boxes;
    out.streaming = !!own?.streaming;
    out.rytmMidi = !!own?.midi;
    out.link = own ? "expander" : "–";
    out.commit = k.commit;
  }
  if (s.temp) {
    out.temp = s.temp.now;
    out.tempWarn = s.temp.warning;
  }
  if (s.cpu) {
    out.cpu = { mhz: s.cpu.mhz };
    out.clockLow = s.cpu.lowered ? s.cpu.mhz : 0;
  }
  return out;
}

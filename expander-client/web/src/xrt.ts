// SPDX-License-Identifier: GPL-3.0-or-later
// xrt.ts - what the page uses of the runtime's own browser library, /_x/sign.js (expander-runtime docs/WEB.md): the
// signed requests, the pairing by code and the channel to the mod's control services.

export interface BoxOn { unit: string; live: boolean; room: number }
export interface Boxes { mod: string; title: string; grants: string[]; boxes: BoxOn[]; folders: unknown[] }
export interface FromBox { box: string; to: number; data: Uint8Array }
export interface WifiSettings {
  on: boolean; ssid: string; open: boolean; has_password: boolean; country: string;
  ip: string; netmask: string; gw: string; dns: string; change: "kept" | "waiting" | "trying" | "failed";
}
export interface Settings { wifi: WifiSettings; midi_bridge: boolean; usb_c: "cmdline" | "class" | "mirror"; cpu_mhz: number; needs_restart: boolean }
/** /api/settings/wifi/networks: GET the last scan's, PUT scan again */
export interface Network { ssid: string; rssi: number; ch: number; secured: boolean }
export interface Networks { scanning: boolean; scans: number; age_s: number | null; networks: Network[] }
/** GET /api/update */
export interface Update { board: number; commit: string; state: string; to: string; from: string; why: string; trial: boolean; kept_in_s: number | null }

export interface XrtPage {
  id: string;
  client: number;
  call(method: string, target: string, body?: BodyInit, headers?: Record<string, string>): Promise<Response>;
  boxes(): Promise<Boxes>;
  send(unit: string, data: string | Uint8Array): Promise<unknown>;
  listen(onMessage: (m: FromBox) => void, onState?: (up: boolean) => void): void;
  put(folder: string, path: string, data: ArrayBuffer): Promise<unknown>;
  settings(change?: Record<string, string>): Promise<Settings>;
  wifi(change: Record<string, string>, password?: string): Promise<Settings>;
  update(file?: Blob): Promise<Update>;
  leave(): Promise<void>;
}
export interface Codes { by_code: boolean; shown: boolean; grants: string[] }
export interface Xrt {
  sha256(bytes: Uint8Array): Uint8Array;
  hex(bytes: Uint8Array): string;
  page(): Promise<XrtPage | null>;
  pair(code: string, name: string): Promise<XrtPage>;
  codes(): Promise<Codes>;
  forget(): void;
}

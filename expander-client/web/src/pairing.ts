// SPDX-License-Identifier: GPL-3.0-or-later
// pairing.ts - the runtime's pairing (expander-runtime docs/WEB.md, "Pairing by code") with the face of upstream's
// src/lib/pairing.ts, whose place it takes. The code is on the Rytm, on Sidecar's page; neither it nor the token's
// secret crosses the network, and sign.js keeps the token in this browser.
import type { Host } from "./host";

export class Pairing {
  constructor(private readonly host: Host) {}

  /** The token's id (not a secret), while the runtime takes it. */
  get current(): string | null { return this.host.page?.id ?? null; }
  saved(): { client: string } | null {
    try {
      const id = localStorage.getItem("xrt-token")?.split(".")[0];
      return id ? { client: id } : null;
    } catch {
      return null;
    }
  }
  forgetLocal(): void { this.host.forget(); }
  /** "none" when there is no pairing: the auth it then sends is refused, which is how upstream's client learns of it. */
  async resume(): Promise<string> { return (await this.host.load())?.id ?? "none"; }
  async pair(code: string, name = browserName()): Promise<string> { return (await this.host.pair(code.replace(/\s+/g, ""), name)).id; }
}

/** What `xrt.py pages` lists this browser as: "Firefox on Windows". */
export function browserName(ua = navigator.userAgent): string {
  const b = /Edg\//.test(ua) ? "Edge" : /Firefox\//.test(ua) ? "Firefox" : /Chrome\//.test(ua) ? "Chrome" : /Safari\//.test(ua) ? "Safari" : "Browser";
  const o = /iPhone/.test(ua) ? "iPhone" : /iPad/.test(ua) ? "iPad" : /Android/.test(ua) ? "Android" : /Windows/.test(ua) ? "Windows" : /Mac OS/.test(ua) ? "Mac" : /Linux/.test(ua) ? "Linux" : "";
  return o ? `${b} on ${o}` : b;
}

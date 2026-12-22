// SPDX-License-Identifier: GPL-3.0-or-later
// channel.ts - the messages between the page and Sidecar's control services (../README.md, "The channel"; the services'
// side is ../../services/common/web.h). The runtime hands a page's message to every control service of the mod, so the
// first byte says whose it is. No DOM, no Vue.

/** The services by the client mod's request numbers (services/common/requests.h). */
export const SERVICES: Record<number, string> = { 12: "Play", 13: "Modulation", 14: "Library", 15: "Display" };

export type Kind = "c" | "q" | "s" | "u";
const HEAD = 4;
/** The longest message the runtime takes (EXB_WEB_MAX). */
export const MAX = 4096;

const utf8 = new TextEncoder();
const text = (b: Uint8Array) => new TextDecoder().decode(b);
const u16 = (b: Uint8Array, at: number) => b[at] | (b[at + 1] << 8);
const u32 = (b: Uint8Array, at: number) => (u16(b, at) | (u16(b, at + 2) << 16)) >>> 0;

/** A message to a service: its number, the request's id (1..65535), what it is, and its text. */
export function pack(to: number, id: number, kind: Kind, body: string): Uint8Array {
  const b = utf8.encode(body), out = new Uint8Array(HEAD + b.length);
  if (out.length > MAX) throw new Error("too long for one message");
  out[0] = to; out[1] = id & 255; out[2] = id >> 8; out[3] = kind.charCodeAt(0);
  out.set(b, HEAD);
  return out;
}

/** What a service says it serves: the topics, command words and paths upstream's page asks for, and which of the page's
 *  sections those are enough for ("/mix/mixer": served.ts). */
export interface Hello { name: string; topics: string[]; commands: string[]; paths: string[]; sections: string[] }

export type Incoming =
  | { kind: "hello"; from: number; hello: Hello }
  | { kind: "result"; from: number; id: number; code: number; text: string }
  | { kind: "data"; from: number; id: number; text: string }
  | { kind: "push"; from: number; topic: string; text: string };

interface Part { id: number; buf: Uint8Array; got: number }
/** The longest answer or push put together here: a wrong length must not take the page's memory. */
const WHOLE_MAX = 4 << 20;

const list = (v: unknown): string[] => (Array.isArray(v) ? v.filter((x): x is string => typeof x === "string") : []);

/** Puts a service's pieces together; one instance per open channel. Pieces of one text arrive in order. */
export class Reader {
  private parts = new Map<string, Part>();

  read(b: Uint8Array): Incoming | null {
    if (b.length < HEAD) return null;
    const from = b[0], id = u16(b, 1), rest = b.subarray(HEAD);
    switch (String.fromCharCode(b[3])) {
      case "h": {
        let h: Record<string, unknown>;
        try { h = JSON.parse(text(rest)); } catch { return null; }
        if (typeof h !== "object" || h === null) return null;
        for (const k of this.parts.keys()) if (k.startsWith(`${from} `)) this.parts.delete(k);   // made again: its halves are void
        return { kind: "hello", from, hello: { name: String(h.name ?? ""), topics: list(h.topics), commands: list(h.commands), paths: list(h.paths), sections: list(h.sections) } };
      }
      case "r":
        return rest.length < 2 ? null : { kind: "result", from, id, code: u16(rest, 0), text: text(rest.subarray(2)) };
      case "d": {
        const whole = this.piece(`${from} d ${id}`, id, rest);
        return whole === null ? null : { kind: "data", from, id, text: whole };
      }
      case "p": {
        const n = rest[0], topic = text(rest.subarray(1, 1 + n));
        const whole = this.piece(`${from} p ${topic}`, id, rest.subarray(1 + n));
        return whole === null ? null : { kind: "push", from, topic, text: whole };
      }
    }
    return null;
  }

  /** at u32, total u32, bytes. A push's id is its number: another number starts it afresh. */
  private piece(key: string, id: number, b: Uint8Array): string | null {
    if (b.length < 8) return null;
    const at = u32(b, 0), total = u32(b, 4), bytes = b.subarray(8);
    if (total > WHOLE_MAX || at + bytes.length > total) return null;
    let p = this.parts.get(key);
    if (at === 0) this.parts.set(key, (p = { id, buf: new Uint8Array(total), got: 0 }));
    if (!p || p.id !== id || p.got !== at || p.buf.length !== total) return void this.parts.delete(key), null;   // a piece is missing
    p.buf.set(bytes, at);
    p.got += bytes.length;
    if (p.got < total) return null;
    this.parts.delete(key);
    return text(p.buf);
  }
}

// SPDX-License-Identifier: GPL-3.0-or-later
// host.ts - the Expander in the place of upstream's Sidecar engine. Upstream's page talks to one WebSocket (/ws) and some
// HTTP endpoints; here both ends of that are in the browser: connection() is the socket SidecarClient opens and http()
// the fetch its Api uses, and behind them are the runtime's own endpoints (status, log) and Sidecar's control services
// over the page's channel (channel.ts). Upstream's client, its pages and their stores stay as they are.
// No Vue, and the browser's parts are passed in, so host.test.ts runs it in Node.
import type { WebSocketLike } from "../lib/client";
import { MAX, Reader, SERVICES, pack, type Hello, type Kind } from "./channel";
import { CardFiles } from "./files";
import { pageStatus, type RuntimeStatus } from "./runtime";
import type { Boxes, FromBox, Xrt, XrtPage } from "./xrt";

export interface HostOptions {
  xrt: Xrt;
  release: string;
  /** what the page's address says ("sidecar" of sidecar.local, or an address) */
  host: string;
  fetchFn?: typeof fetch;
  /** ms between two looks at the runtime's status and log */
  pollMs?: number;
  timeoutMs?: number;
}

export type GrantName = "status" | "logs" | "settings" | "update" | "library";

const PROTO = 1;            // of upstream's /ws (src/lib/protocol.ts)
const LOG_FIRST = 16384, LOG_MOST = 65536;

/** The HTTP status in one of sign.js's errors ("401 unknown key"); 0 when nothing answered. */
export const statusOf = (e: unknown): number => +(/^(\d{3}) /.exec((e as Error)?.message ?? "")?.[1] ?? 0);

function within<T>(ms: number, p: Promise<T>): Promise<T> {
  return new Promise((ok, no) => {
    const t = setTimeout(() => no(new Error("no answer in time")), ms);
    p.then((v) => (clearTimeout(t), ok(v)), (e) => (clearTimeout(t), no(e as Error)));
  });
}

interface Waiting { from: number; ok: (r: { code: number; text: string }) => void; timer: ReturnType<typeof setTimeout> }

class Socket implements WebSocketLike {
  readyState = 0;
  onopen: WebSocketLike["onopen"] = null;
  onclose: WebSocketLike["onclose"] = null;
  onerror: WebSocketLike["onerror"] = null;
  onmessage: WebSocketLike["onmessage"] = null;
  constructor(private readonly host: Host) {}
  send(data: string): void { this.host.fromClient(this, data); }
  close(): void { this.end("closed", false); }
  put(m: object): void { if (this.readyState === 1) this.onmessage?.({ data: JSON.stringify(m) }); }
  open(): void { this.readyState = 1; this.onopen?.({}); }
  end(reason: string, tell = true): void {
    if (this.readyState === 3) return;
    this.readyState = 3;
    this.host.closed(this);
    if (tell) this.onclose?.({ code: 1006, reason });
  }
}

export class Host {
  page: XrtPage | null = null;
  about: Boxes | null = null;
  /** the runtime's own status, newest */
  runtime: RuntimeStatus = {};
  /** what each control service serves, by its request number; empty until the channel is open */
  readonly services = new Map<number, Hello>();
  /** the channel to the services is open */
  channel = false;

  private sock: Socket | null = null;
  private topics = new Map<string, number | undefined>();
  private parts = new Map<number, Record<string, unknown>>();       // each service's part of the status
  private reader = new Reader();
  private waiting = new Map<number, Waiting>();
  private files = new CardFiles();
  private nextId = 1;
  private seq = 1;
  private timer: ReturnType<typeof setTimeout> | null = null;
  private helloTimer: ReturnType<typeof setTimeout> | null = null;
  private misses = 0;
  private log = { file: "", at: 0 };
  private watchers = new Set<() => void>();
  private readonly fetchFn: typeof fetch;
  private readonly pollMs: number;
  private readonly timeoutMs: number;
  private first: Promise<XrtPage | null> | null;

  constructor(private readonly o: HostOptions) {
    this.fetchFn = o.fetchFn ?? ((...a) => fetch(...a));
    this.pollMs = o.pollMs ?? 2000;
    this.timeoutMs = o.timeoutMs ?? 5000;
    // at once: sign.js takes a pairing link's token off the address before the router reads the address
    this.first = o.xrt.page();
    this.first.catch(() => undefined);
  }

  /** Called when the page, its grants, the services or the runtime's status changed. */
  watch(fn: () => void): () => void {
    this.watchers.add(fn);
    return () => void this.watchers.delete(fn);
  }
  private changed(): void { for (const f of this.watchers) f(); }

  granted(g: GrantName): boolean { return !!this.about?.grants.includes(g); }
  /** The box whose services this page talks to: the first the mod is on now. */
  get unit(): string { return this.about?.boxes.find((b) => b.live)?.unit ?? ""; }

  // ---- the pairing (pairing.ts)

  /** This browser's token as it is kept, or null. Rejects while the runtime does not answer. */
  async load(): Promise<XrtPage | null> {
    if (this.page) return this.page;
    const p = this.first ?? this.o.xrt.page();
    this.first = null;
    const got = await p;
    if (got && !this.page) this.page = got;
    return this.page;
  }
  async pair(code: string, name: string): Promise<XrtPage> {
    const p = await this.o.xrt.pair(code, name);
    this.retire();
    return (this.page = p);
  }
  codes(): ReturnType<Xrt["codes"]> { return this.o.xrt.codes(); }
  /** Gives the token up on both sides; here also when the runtime does not answer or knows it no more. */
  async leave(): Promise<void> {
    if (this.page) await within(this.timeoutMs, this.page.leave()).catch(() => undefined);
    this.forget();
  }
  /** Forgets the token in this browser (the runtime's own copy: page.leave()). */
  forget(): void {
    this.o.xrt.forget();
    this.first = null;
    this.retire();
    this.changed();
  }
  private retire(): void {
    // sign.js's listen() asks again for as long as the page is open: a page given up must never get through again
    if (this.page) this.page.call = () => new Promise(() => undefined);
    this.page = null;
    this.about = null;
    this.runtime = {};
    this.listening = null;
    this.log = { file: "", at: 0 };
    this.down();
  }

  /** The token is good: what it may do, and the channel. False when the runtime no longer knows it. */
  private async enter(): Promise<boolean> {
    const page = await within(this.timeoutMs, this.load());
    if (!page) return false;
    try {
      this.about = await within(this.timeoutMs, page.boxes());
    } catch (e) {
      if (statusOf(e) !== 401) throw e;
      if (this.page === page) this.forget();          // revoked
      return false;
    }
    if (this.listening !== page) {
      this.listening = page;
      page.listen((m) => { if (this.page === page) this.fromBox(m); }, (up) => { if (this.page === page) this.channelState(up); });
    }
    this.changed();
    void this.look().catch(() => undefined);           // the paired page's status at once, not at the next poll
    return true;
  }
  private listening: XrtPage | null = null;

  private channelState(up: boolean): void {
    this.channel = up;
    this.reader = new Reader();
    if (!up) this.down();
    this.changed();
  }
  private down(): void {
    this.channel = false;
    this.services.clear();
    this.parts.clear();
    for (const w of this.waiting.values()) { clearTimeout(w.timer); w.ok({ code: 503, text: "the box is not there" }); }
    this.waiting.clear();
    this.greet();
  }

  // ---- upstream's client (src/lib/client.ts)

  connection(): WebSocketLike {
    const s = new Socket(this);
    this.sock = s;
    void this.connect(s);
    return s;
  }
  private async health(): Promise<RuntimeStatus> {
    const r = await within(this.timeoutMs, this.fetchFn("/_x/health", { cache: "no-store" }));
    if (!r.ok) throw new Error(`${r.status} health`);
    return (await r.json()) as RuntimeStatus;
  }
  private async connect(s: Socket): Promise<void> {
    try {
      const h = await this.health();
      if (s.readyState !== 0) return;
      if (!this.page) this.runtime = h;
      this.misses = 0;
      s.open();
      this.hello(s);
      this.poll(s);
    } catch {
      s.end("no runtime");
    }
  }
  closed(s: Socket): void {
    if (this.sock !== s) return;
    this.sock = null;
    this.topics.clear();
    if (this.timer) clearTimeout(this.timer);
    this.timer = null;
  }

  private hello(s: Socket): void {
    const topics = new Set(["status", "log"]);
    for (const h of this.services.values()) for (const t of h.topics) topics.add(t);
    s.put({ type: "hello", payload: { proto: PROTO, server: "expander", version: this.o.release, topics: [...topics], later: [], caps: ["auth", "sub", "unsub", "cmd", "ping"], auth: "token", window: 4, maxMsg: MAX, minMs: 250, maxMs: 10000 } });
  }
  /** The services changed: a new hello, after which upstream's client asks for its topics again. */
  private greet(): void {
    if (this.helloTimer || !this.sock) return;
    this.helloTimer = setTimeout(() => {
      this.helloTimer = null;
      if (this.sock?.readyState === 1) this.hello(this.sock);
    }, 50);
  }

  fromClient(s: Socket, data: string): void {
    const m = JSON.parse(data) as { type: string; id?: number; payload?: Record<string, unknown> };
    if (m.type === "ack" || m.id === undefined) return;
    const yes = (payload: object) => s.put({ type: "reply", id: m.id, ok: true, payload });
    const no = (code: number, msg: string) => s.put({ type: "reply", id: m.id, ok: false, error: { code, msg, ...(code === 401 ? { pair: true } : {}) } });
    void this.answer(m.type, m.payload ?? {}, yes, no).catch((e) => no(statusOf(e) || 500, (e as Error).message));
  }
  private async answer(type: string, p: Record<string, unknown>, yes: (x: object) => void, no: (c: number, t: string) => void): Promise<void> {
    if (type === "ping") return yes({ t: Date.now() });
    if (type === "auth") return (await this.enter()) ? yes({ paired: true }) : no(401, "not paired");
    if (type === "sub") {
      const got: string[] = [], unknown: string[] = [];
      for (const t of (p.topics as string[]) ?? []) {
        const from = this.serving((h) => h.topics.includes(t));
        const own = t === "status" || t === "log";
        if (own || from.length) got.push(t); else unknown.push(t);
        if (own || from.length) this.topics.set(t, p.ms as number | undefined);
        for (const n of from) this.post(n, "s", [t, p.ms ?? 0, ...(p.strip ? [p.strip] : [])].join(" "));
      }
      yes({ topics: got, later: [], unknown, ms: p.ms });
      if (got.includes("status")) this.pushStatus();
      // what the log has already goes at once: with the next poll it would pass for the answer to a command given meanwhile
      if (got.includes("log")) void (this.looking ?? Promise.resolve()).catch(() => undefined).then(() => this.look()).catch(() => undefined);
      return;
    }
    if (type === "unsub") {
      for (const t of (p.topics as string[]) ?? [...this.topics.keys()]) {
        this.topics.delete(t);
        if (t === "log") this.log = { file: "", at: 0 };        // whoever asks next has none of it
        for (const n of this.serving((h) => h.topics.includes(t))) this.post(n, "u", t);
      }
      return yes({ topics: [...this.topics.keys()], later: [], unknown: [] });
    }
    if (type === "cmd") {
      if (!this.page) return no(401, "not paired");
      const c = String(p.c ?? ""), word = /^\w+/.exec(c)?.[0] ?? "";
      const to = this.serving((h) => h.commands.includes(word))[0];
      if (to === undefined) return no(501, word ? `no part of Sidecar here takes ${word}` : "an empty command");
      const r = await this.ask(to, "c", c);
      return r.code === 200 ? yes({}) : no(r.code, r.text);
    }
    no(404, "unknown type");
  }

  // ---- the runtime: its status and this boot's log, looked at while the page is open

  private poll(s: Socket): void {
    const again = () => { if (this.sock === s && s.readyState === 1) this.timer = setTimeout(look, this.pollMs); };
    const look = async () => {
      try {
        await this.look();
        this.misses = 0;
      } catch {
        // one lost answer is a busy network; two are a runtime that went away
        if (++this.misses >= 2 && this.sock === s) return s.end("the runtime does not answer");
      }
      again();
    };
    void look();
  }
  private boxesAt = 0;
  private looking: Promise<void> | null = null;
  /** One look at a time: two would read the same end of the log. */
  private look(): Promise<void> {
    return (this.looking ??= this.lookNow().finally(() => (this.looking = null)));
  }
  private async lookNow(): Promise<void> {
    const page = this.page;
    if (!page || !this.about) this.runtime = await this.health();
    else {
      try {
        if (this.granted("status")) this.runtime = (await within(this.timeoutMs, page.call("GET", "/api/status").then((r) => r.json()))) as RuntimeStatus;
        else this.runtime = await this.health();
        if (Date.now() - this.boxesAt >= 5 * this.pollMs) {
          this.boxesAt = Date.now();
          const had = this.unit, about = await within(this.timeoutMs, page.boxes());
          if (this.page !== page) return;
          this.about = about;
          if (this.unit !== had) { this.services.clear(); this.parts.clear(); this.greet(); if (this.unit) this.askWho(); }
        }
        if (this.topics.has("log")) await this.readLog(page);
      } catch (e) {
        if (statusOf(e) !== 401 || this.page !== page) throw e;
        this.forget();                                    // revoked while the page was open: upstream's client asks again
        this.greet();
      }
    }
    this.changed();
    this.pushStatus();
  }
  private pushStatus(): void {
    if (!this.topics.has("status")) return;
    this.push("status", Object.assign(pageStatus(this.runtime, this.unit, this.o.host, this.o.release), ...this.parts.values()));
  }
  private push(topic: string, payload: unknown): void {
    this.sock?.put({ type: "pub", topic, seq: this.seq++, payload });
  }

  /** The new end of this boot's runtime.log. */
  private async readLog(page: XrtPage): Promise<void> {
    if (!this.granted("logs")) {
      if (!this.log.file) this.push("log", { from: 0, to: 0, gap: false, text: "This browser's pairing does not cover the log (grant: logs).\n" });
      this.log.file = "-";
      return;
    }
    if (!this.runtime.log) return;
    const file = `${this.runtime.log}/runtime.log`, fresh = file !== this.log.file;
    if (fresh) this.log = { file, at: 0 };
    const from = this.log.at, r = await this.file(page, file, fresh ? `bytes=-${LOG_FIRST}` : `bytes=${from}-${from + LOG_MOST - 1}`);
    if (!r || this.page !== page || !r.bytes.length) return;
    // whole lines: the runtime may be in the middle of one
    let n = r.bytes.lastIndexOf(10) + 1;
    if (!n && r.bytes.length < LOG_MOST) return;
    n ||= r.bytes.length;
    const start = fresh && r.at > 0 ? r.bytes.indexOf(10) + 1 : 0;
    this.log.at = r.at + n;
    this.push("log", { from: r.at + start, to: r.at + n, gap: false, text: new TextDecoder().decode(r.bytes.subarray(start, n)) });
  }
  /** A piece of a file under /log, or null when there is nothing there (yet). */
  private async file(page: XrtPage, path: string, range: string): Promise<{ at: number; bytes: Uint8Array } | null> {
    try {
      const r = await within(this.timeoutMs * 2, page.call("GET", `/api/get?path=${encodeURIComponent(path)}`, undefined, { Range: range }));
      const at = /bytes (\d+)-/.exec(r.headers.get("Content-Range") ?? "")?.[1];
      return { at: at ? +at : 0, bytes: new Uint8Array(await r.arrayBuffer()) };
    } catch (e) {
      if ([404, 416].includes(statusOf(e))) return null;
      throw e;
    }
  }
  /** The last `most` bytes of a boot's log, for a report. */
  async logTail(folder: string, most = 1 << 20): Promise<string | null> {
    if (!this.page) return null;
    const r = await this.file(this.page, `${folder}/runtime.log`, `bytes=-${most}`);
    return r && new TextDecoder().decode(r.bytes);
  }

  // ---- the control services

  private serving(f: (h: Hello) => boolean): number[] {
    return [...this.services].filter(([, h]) => f(h)).map(([n]) => n);
  }
  private post(to: number, kind: Kind, body: string, id = 0): void {
    const unit = this.unit;
    if (this.page && unit) void this.page.send(unit, pack(to, id, kind, body)).catch((e) => this.done(id, 503, (e as Error).message));
  }
  /** "Who is there?": each service answers with its hello, as it does on its own when a page opens. */
  private askWho(): void { for (const n of Object.keys(SERVICES)) this.post(+n, "q", ""); }
  private ask(to: number, kind: Kind, body: string): Promise<{ code: number; text: string }> {
    const id = this.nextId;
    this.nextId = id >= 65535 ? 1 : id + 1;
    return new Promise((ok) => {
      const timer = setTimeout(() => this.done(id, 504, `${this.services.get(to)?.name || "Sidecar"} did not answer`), this.timeoutMs - 500);
      this.waiting.set(id, { from: to, ok, timer });
      this.post(to, kind, body, id);
    });
  }
  private done(id: number, code: number, text: string): void {
    const w = this.waiting.get(id);
    if (!w) return;
    this.waiting.delete(id);
    clearTimeout(w.timer);
    w.ok({ code, text });
  }
  private fromBox(m: FromBox): void {
    if (this.unit && m.box !== this.unit) return;
    const r = this.reader.read(m.data);
    if (!r) return;
    if (r.kind === "hello") {
      this.services.set(r.from, r.hello);
      this.parts.delete(r.from);
      // upstream's page tells its clock once, as it pairs: too early for a service that says hello after that, or again
      if (r.hello.paths.includes("/time")) void this.ask(r.from, "q", `POST /time\nepoch=${Math.floor(Date.now() / 1000)}&tz=${-new Date().getTimezoneOffset()}`);
      this.greet();
      this.changed();
    } else if (r.kind === "push") {
      let v: unknown;
      try { v = JSON.parse(r.text); } catch { return; }
      if (r.topic === "status") {
        // a service may send its members one at a time: the others stay as they were
        this.parts.set(r.from, { ...this.parts.get(r.from), ...(v as Record<string, unknown>) });
        this.pushStatus();
      } else if (this.topics.has(r.topic)) this.push(r.topic, v);
    } else if (this.waiting.get(r.id)?.from === r.from) this.done(r.id, r.kind === "result" ? r.code : 200, r.text);
  }

  // ---- upstream's HTTP endpoints (src/lib/api.ts): the ones a service says it serves; the rest are not here

  http: typeof fetch = async (input, init) => {
    const target = String(input), path = target.split("?")[0], method = init?.method ?? "GET";
    if (path === "/pair/status") return Response.json({ gate: "on" });       // what useSidecar.ts asks before it tries again
    if (path.startsWith("/fs/") && this.page && this.serving((h) => h.sections.includes("/library/files")).length) {
      const r = await this.files.answer(this.page, method, target, init?.body);
      if (r) return r;
    }
    const to = this.serving((h) => h.paths.includes(path))[0];
    if (to === undefined) return new Response("404 not on the expander", { status: 404 });
    const body = typeof init?.body === "string" ? `\n${init.body}` : "";
    const r = await this.ask(to, "q", `${method} ${target}${body}`);
    return new Response(r.text, { status: r.code });
  };
}

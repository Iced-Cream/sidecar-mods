// SPDX-License-Identifier: GPL-3.0-or-later
// Upstream's own client on the Host, with a runtime and a service made up here.
import { afterEach, beforeEach, expect, it, vi } from "vitest";
import { SidecarClient } from "../lib/client";
import { Host } from "./host";
import { Pairing, browserName } from "./pairing";
import type { FromBox, Xrt, XrtPage } from "./xrt";

const enc = new TextEncoder(), dec = new TextDecoder();
const HELLO = { name: "Display", topics: ["voices"], commands: ["brightness"], paths: ["/lists"], sections: ["/settings/display"] };

class World {
  up = true;
  tokens = new Set<string>();
  kept: string | null = null;
  grants = ["status", "logs"];
  log = "one\ntwo\n";
  sent: string[] = [];
  asked: string[] = [];
  live = true;
  mute = false;
  hear: ((m: FromBox) => void) | null = null;
  state: ((up: boolean) => void) | null = null;

  from(kind: string, id: number, body: Uint8Array | string, box = "u1") {
    const b = typeof body === "string" ? enc.encode(body) : body;
    this.hear?.({ box, to: 0, data: Uint8Array.from([15, id & 255, id >> 8, kind.charCodeAt(0), ...b]) });
  }
  hello() { this.from("h", 0, JSON.stringify(HELLO)); }
  piece(t: string) { const n = enc.encode(t); return Uint8Array.from([0, 0, 0, 0, n.length, 0, 0, 0, ...n]); }
  push(topic: string, v: unknown) { this.from("p", 1, Uint8Array.from([topic.length, ...enc.encode(topic), ...this.piece(JSON.stringify(v))])); }

  page(id: string): XrtPage {
    const check = () => {
      if (!this.up) throw new TypeError("Failed to fetch");
      if (!this.tokens.has(id)) throw new Error("401 unknown key");
    };
    const page = {
      id, client: 1,
      call: async (_m: string, target: string, _b?: BodyInit, h?: Record<string, string>) => {
        check();
        this.asked.push(target + (h?.Range ? ` ${h.Range}` : ""));
        if (target === "/api/status") return Response.json({ uptime_ms: 5000, log: "/log/0001", kernel: "box0=1935:0b48 uid0=u1 stream0=1 midi0=1", temp: { now: 50, peak: 50, warning: false, warnings: 0 } });
        const all = enc.encode(this.log), tail = /bytes=-(\d+)/.exec(h!.Range), at = tail ? Math.max(0, all.length - +tail[1]) : +/bytes=(\d+)/.exec(h!.Range)![1];
        if (at >= all.length) throw new Error("416 outside the file");
        return new Response(all.slice(at), { status: 206, headers: { "Content-Range": `bytes ${at}-${all.length - 1}/${all.length}` } });
      },
      boxes: async () => { check(); return { mod: "m", title: "Sidecar", grants: this.grants, boxes: [{ unit: "u1", live: this.live, room: 1 }], folders: [] }; },
      send: async (_u: string, d: Uint8Array) => {
        check();
        const kind = String.fromCharCode(d[3]), id = d[1] | (d[2] << 8), t = dec.decode(d.subarray(4));
        this.sent.push(`${d[0]} ${kind} ${t}`);
        if (this.mute) return;
        if (kind === "c") this.from("r", id, t === "brightness=9" ? Uint8Array.from([0x90, 1, ...enc.encode("5 to 100")]) : Uint8Array.from([200, 0]));
        if (kind === "q" && t) this.from("d", id, this.piece('{"ok":true}'));
      },
      listen: (m: (m: FromBox) => void, s: (up: boolean) => void) => { this.hear = m; this.state = s; s(true); this.hello(); },
      leave: async () => { check(); this.tokens.delete(id); },
    };
    return page as unknown as XrtPage;
  }
  xrt: Xrt = {
    sha256: (b) => b, hex: () => "",                    // (not the host's)
    page: async () => (this.kept ? this.page(this.kept) : null),
    pair: async (code) => { if (code !== "12345678") throw new Error("403 wrong code"); this.tokens.add("t1"); this.kept = "t1"; return this.page("t1"); },
    codes: async () => ({ by_code: true, shown: true, grants: this.grants }),
    forget: () => { this.kept = null; },
  };
}

let w: World, host: Host, client: SidecarClient, pairing: Pairing;
const status = vi.fn(), log = vi.fn();
const text = () => log.mock.calls.map(([p]) => p.text).join("");
function start() {
  const fetchFn = (async () => { if (!w.up) throw new TypeError("Failed to fetch"); return Response.json({ version: "1", boot: "b", uptime_ms: 1000 }); }) as unknown as typeof fetch;
  host = new Host({ xrt: w.xrt, release: "0.5.3", host: "sidecar.local", fetchFn });
  pairing = new Pairing(host);
  client = new SidecarClient({ url: "", socket: () => host.connection(), random: () => 0.5,
    getToken: async () => pairing.current ?? (await pairing.resume().catch(() => null)), refreshToken: () => pairing.resume().catch(() => null) });
  client.subscribe("status", status);
  client.subscribe("log", log);
  client.connect();
}
const run = (ms = 300) => vi.advanceTimersByTimeAsync(ms);

beforeEach(() => { vi.useFakeTimers(); status.mockReset(); log.mockReset(); w = new World(); });
afterEach(() => { client.close(); vi.useRealTimers(); });

it("shows the page unpaired, and pairs by code", async () => {
  start();
  await run();
  expect([client.state, client.paired]).toEqual(["open", false]);
  expect(status.mock.lastCall![0]).toEqual({ host: "sidecar.local", version: "0.5.3", uptime: 1 });
  await expect(client.command("brightness=50")).rejects.toMatchObject({ code: 401 });
  await expect(pairing.pair("1111 1111")).rejects.toThrow("wrong code");
  await pairing.pair("1234 5678");
  expect(await client.authenticate()).toBe(true);
  await run();
  expect(client.paired).toBe(true);
  expect(status.mock.lastCall![0]).toMatchObject({ temp: 50, streaming: true });
});

it("carries commands, queries and pushes to and from the service that serves them", async () => {
  w.tokens.add(w.kept = "t1");
  start();
  await run();
  expect(client.hello!.topics).toEqual(["status", "log", "voices"]);
  await client.command("brightness=50");
  await expect(client.command("brightness=9")).rejects.toMatchObject({ code: 400, message: "5 to 100" });
  await expect(client.command("nothere=1")).rejects.toMatchObject({ code: 501 });
  expect(await (await host.http("/lists?x=1")).text()).toBe('{"ok":true}');
  expect((await host.http("/pool")).status).toBe(404);
  const voices = vi.fn();
  client.subscribe("voices", voices, { ms: 100 });
  await run();
  w.push("voices", [1, 2]);
  w.push("status", { brightness: 50 });
  expect(voices).toHaveBeenCalledWith([1, 2]);
  expect(status.mock.lastCall![0]).toMatchObject({ temp: 50, brightness: 50 });
  w.push("status", { screensaver: 15 });                          // one member at a time: the others stay
  w.push("status", { brightness: 60 });
  expect(status.mock.lastCall![0]).toMatchObject({ brightness: 60, screensaver: 15 });
  expect(w.sent).toEqual(["15 c brightness=50", "15 c brightness=9", "15 q GET /lists?x=1", "15 s voices 100"]);
});

it("gives a section that opens the log there is at once, so that none of it passes for an answer", async () => {
  w.tokens.add(w.kept = "t1");
  start();
  client.close();                                                // (start()'s own has the log already)
  client = new SidecarClient({ url: "", socket: () => host.connection(), random: () => 0.5, getToken: async () => "t1", refreshToken: async () => "t1" });
  client.connect();
  await run(2500);                                               // between two polls
  log.mockReset();
  client.subscribe("log", log);
  await run(100);
  expect(text()).toBe("one\ntwo\n");
});

it("gives an answer when a service does not, and forgets the services when the box goes", async () => {
  w.tokens.add(w.kept = "t1");
  start();
  await run();
  w.mute = true;
  const late = expect(client.command("brightness=50")).rejects.toMatchObject({ code: 504 });
  await run(4600);
  await late;
  w.live = false;
  await run(12000);
  expect(host.services.size).toBe(0);
  w.live = true;
  await run(12000);
  expect(w.sent.filter((s) => s.endsWith(" q ")).length).toBe(4);      // each service asked who it is
});

it("reads the log once, on from where it was", async () => {
  w.tokens.add(w.kept = "t1");
  start();
  await run();
  w.log += "three\nhal";
  await run(2100);
  w.log += "f\n";
  await run(4200);
  expect(text()).toBe("one\ntwo\nthree\nhalf\n");
  w.log = Array.from({ length: 4000 }, (_, i) => `line ${i}`).join("\n") + "\n";
  await run(2100);
  expect(text().endsWith("line 3999\n")).toBe(true);
});

it("goes offline when the runtime does, and comes back without a second channel or a double log", async () => {
  w.tokens.add(w.kept = "t1");
  start();
  await run();
  w.up = false;
  await run(5000);
  expect(client.state).toBe("connecting");
  w.up = true;
  await run(20000);
  expect([client.state, client.paired, text()]).toEqual(["open", true, "one\ntwo\n"]);
});

it("notices a revoked token and asks for a pairing again; leaving gives the token up", async () => {
  w.tokens.add(w.kept = "t1");
  start();
  await run();
  w.tokens.clear();
  await run(5000);
  expect([client.paired, w.kept]).toEqual([false, null]);
  await pairing.pair("12345678");
  await client.authenticate();
  await run();
  expect(client.paired).toBe(true);
  await host.leave();
  await run();
  expect([client.paired, w.kept, w.tokens.size]).toEqual([false, null, 0]);
});

it("tells a service that takes the clock what time it is, each time that service says hello", async () => {
  vi.setSystemTime(1_800_000_000_000);                           // a whole second, so none ends before the check
  w.tokens.add(w.kept = "t1");
  w.hello = () => w.from("h", 0, JSON.stringify({ ...HELLO, paths: ["/time"] }));
  start();
  await run();
  w.hello();                                                     // made again
  await run();
  const told = w.sent.filter((t) => t.startsWith("15 q POST /time"));
  expect(told).toHaveLength(2);
  expect(told[1]).toBe(`15 q POST /time\nepoch=${Math.floor(Date.now() / 1000)}&tz=${-new Date().getTimezoneOffset()}`);
});

it("says when the pairing does not cover the log", async () => {
  w.grants = [];
  w.tokens.add(w.kept = "t1");
  start();
  await run(5000);
  expect(log).toHaveBeenCalledTimes(1);
  expect(text()).toContain("grant: logs");
  expect(w.asked).toEqual([]);
});

it("names the browser for the list of paired ones", () => {
  expect(browserName("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/140.0 Safari/537.36 Edg/140.0")).toBe("Edge on Windows");
  expect(browserName("Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X) AppleWebKit/605.1.15 Version/18.0 Mobile Safari/604.1")).toBe("Safari on iPhone");
});

// SPDX-License-Identifier: GPL-3.0-or-later
import { expect, it } from "vitest";
import { MAX, Reader, pack } from "./channel";
import { served } from "./served";
import { pageStatus } from "./runtime";

const bytes = (...p: (number | string)[]) => Uint8Array.from(p.flatMap((x) => (typeof x === "number" ? [x] : [...new TextEncoder().encode(x)])));
const u32 = (n: number) => [n & 255, (n >> 8) & 255, (n >> 16) & 255, n >>> 24];
const push = (id: number, at: number, total: number, t: string) => bytes(12, id, 0, "p", 3, "seq", ...u32(at), ...u32(total), t);

it("packs a message as the services read it, and refuses one the runtime would not take", () => {
  expect([...pack(13, 0x1234, "c", "lé")]).toEqual([13, 0x34, 0x12, 99, 108, 0xc3, 0xa9]);
  expect(() => pack(13, 1, "c", "x".repeat(MAX - 3))).toThrow();
});

it("reads a hello, a result and an answer", () => {
  const r = new Reader();
  expect(r.read(bytes(12, 0, 0, "h", '{"name":"Play","topics":["seq",3]}'))).toEqual({ kind: "hello", from: 12, hello: { name: "Play", topics: ["seq"], commands: [], paths: [], sections: [] } });
  expect(r.read(bytes(12, 7, 1, "r", 0x90, 1, "no"))).toEqual({ kind: "result", from: 12, id: 263, code: 400, text: "no" });
  expect(r.read(bytes(12, 7, 0, "d", ...u32(0), ...u32(2), "{}"))).toEqual({ kind: "data", from: 12, id: 7, text: "{}" });
  for (const bad of [bytes(1, 2), bytes(12, 0, 0, "h", "{"), bytes(12, 0, 0, "h", "null"), bytes(12, 0, 0, "z"), bytes(12, 0, 0, "r", 1)]) expect(r.read(bad)).toBeNull();
});

it("puts a push together from its pieces, and drops one with a piece missing", () => {
  const r = new Reader();
  expect(r.read(push(1, 0, 4, "ab"))).toBeNull();
  expect(r.read(push(1, 2, 4, "cd"))).toEqual({ kind: "push", from: 12, topic: "seq", text: "abcd" });
  r.read(push(2, 0, 6, "ab"));
  expect(r.read(push(2, 4, 6, "ef"))).toBeNull();            // 2..4 never came
  r.read(push(3, 0, 4, "ab"));
  expect(r.read(push(4, 2, 4, "cd"))).toBeNull();            // the end of another push
  expect(r.read(push(5, 0, 2, "ok"))).toMatchObject({ text: "ok" });
  expect(r.read(push(6, 0, 0xffffffff, "x"))).toBeNull();
});

it("shows what stands on the runtime, and the rest once a service serves it", () => {
  const play = { name: "Play", topics: [], commands: [], paths: [], sections: ["/seq", "/mix/mixer"] };
  for (const p of ["/", "/log", "/settings", "/settings/wifi"]) expect(served(p, [])).toBe(true);
  for (const p of ["/seq", "/mix", "/mix/mixer", "/tracks", "/settings/audio", "/settings/usb"]) expect(served(p, [])).toBe(false);
  expect(["/seq", "/mix", "/mix/mixer", "/mix/master", "/library"].map((p) => served(p, [play]))).toEqual([true, true, true, false, false]);
});

it("turns the runtime's status into the page's, and leaves out what it does not know", () => {
  const s = pageStatus({ uptime_ms: 73500, kernel: "xrt=1 commit=abc box0=1935:0b48 uid0=00AB stream0=1 midi0=0 box1=none", temp: { now: 81, peak: 82, warning: true, warnings: 1 }, cpu: { mhz: 1000, asked_mhz: 1800, full_mhz: 1800, lowered: true } }, "00ab", "sidecar.local", "0.5.3");
  expect(s).toMatchObject({ host: "sidecar.local", uptime: 73, streaming: true, rytmMidi: false, temp: 81, tempWarn: true, clockLow: 1000 });
  expect(s.boxes).toMatchObject([{ name: "Elektron Analog Rytm MKII", on: 1 }]);
  expect(Object.keys(pageStatus({}, "", "h", "1"))).toEqual(["host", "version"]);
});

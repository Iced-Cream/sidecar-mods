// SPDX-License-Identifier: GPL-3.0-or-later
// Upstream's own upload and download (lib/upload.ts, lib/fs.ts) over CardFiles, with a runtime made up here.
import { beforeEach, expect, it } from "vitest";
import { Api } from "../lib/api";
import { createFs } from "../lib/fs";
import { CHUNK, uploadFile } from "../lib/upload";
import { AHEAD, CardFiles, LONGEST } from "./files";
import type { XrtPage } from "./xrt";

const card = new Map<string, Uint8Array>();
let refuse = "", puts = 0, gets = 0;
const page = {
  call: async (_m: string, target: string, _b: unknown, h: Record<string, string>) => {
    const u = new URL(target, "http://x"), file = card.get(`${u.searchParams.get("folder")} ${u.searchParams.get("path")}`);
    if (u.pathname !== "/_x/get" || !file) throw new Error("404 no such file");
    gets++;
    const [, a, b] = /^bytes=(\d+)-(\d+)$/.exec(h.Range)!;
    return new Response(file.slice(+a, +b + 1), { status: 206 });
  },
  put: async (folder: string, path: string, data: ArrayBuffer) => {
    puts++;
    if (refuse) throw new Error(refuse);
    card.set(`${folder} ${path}`, new Uint8Array(data));
  },
} as unknown as XrtPage;

let files: CardFiles, api: Api;
beforeEach(() => {
  card.clear(), refuse = "", puts = 0, gets = 0, files = new CardFiles();
  api = new Api({ token: () => "t", fetchFn: async (t, i) => (await files.answer(page, i?.method ?? "GET", String(t), i?.body)) ?? new Response("404 the Library's") });
});
const bytes = (n: number) => Uint8Array.from({ length: n }, (_, i) => (i * 7) & 255);
const file = (b: Uint8Array) => new File([b as BlobPart], "a b&c.wav");

it("sends a file whole, once its last piece is there, and reads it back", async () => {
  const b = bytes(2 * CHUNK + 5), seen: number[] = [];
  expect(await uploadFile(api, file(b), "/Samples/a b&c.wav", (p) => seen.push(p.frac))).toBe(`done, ${b.length} bytes`);
  expect(puts).toBe(1);
  expect(card.get("/shared /Samples/a b&c.wav")).toEqual(b);
  expect(seen.at(-1)).toBe(1);
  expect(new Uint8Array(await (await createFs(api).get("/Samples/a b&c.wav", b.length)).arrayBuffer())).toEqual(b);
});
it("reads a long file with few requests, and one that changed anew", async () => {
  const b = bytes(2 * AHEAD + 70001), read = async (n: number) => new Uint8Array(await (await createFs(api).get("/long.wav", n)).arrayBuffer());
  card.set("/shared /long.wav", b);
  expect(Buffer.compare(await read(b.length), b)).toBe(0);
  expect(gets).toBe(3);
  card.set("/shared /long.wav", b.slice(5, 99));
  expect(await read(94)).toEqual(b.slice(5, 99));
});
it("sends an empty file", async () => {
  expect(await uploadFile(api, file(bytes(0)), "/e.wav")).toBe("done, 0 bytes");
  expect(card.get("/shared /e.wav")?.length).toBe(0);
});
it("says why the runtime refused a file, and keeps nothing of it", async () => {
  refuse = "507 the mod has no room for it";
  await expect(uploadFile(api, file(bytes(9)), "/a.wav")).rejects.toThrow("507 the mod has no room for it");
  refuse = "403 not this mod's file";
  await expect(uploadFile(api, file(bytes(9)), "/a.wav")).rejects.toThrow("not Sidecar's");
  expect(card.size).toBe(0);
});
it("refuses a file longer than the runtime takes before any of it is sent", async () => {
  const f = { size: LONGEST + 1, name: "long.wav", slice: () => new Blob([]) };
  await expect(uploadFile(api, f, "/long.wav")).rejects.toThrow("413 longer than 64 MB");
  expect(puts).toBe(0);
});
it("drops an upload that is given up, and leaves the rest of /fs to the Library", async () => {
  let pieces = 0;
  await expect(uploadFile(api, file(bytes(3 * CHUNK)), "/a.wav", undefined, () => ++pieces > 3)).rejects.toThrow("cancelled");
  expect(puts).toBe(0);
  expect(await files.answer(page, "POST", "/fs/del?path=%2Fa.wav.part", null)).toBeNull();   // it went already
  expect(await files.answer(page, "GET", "/fs/ls?path=%2F", undefined)).toBeNull();
});
it("a file that is not there", async () => {
  await expect(createFs(api).get("/none.wav", 5)).rejects.toThrow("HTTP 404");
});

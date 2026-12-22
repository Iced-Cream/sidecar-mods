// SPDX-License-Identifier: GPL-3.0-or-later
// files.ts - upstream's /fs/get and /fs/put (web-next src/lib/fs.ts, upload.ts) over the runtime's own page files
// (/_x/get, /_x/put: expander-runtime docs/WEB.md). The page's "/Samples/a.wav" is that file of the card's shared folder.
// Upstream's page sends a file in 48 KB pieces; the runtime takes it whole, with its sha256. So the pieces wait here and
// go in one request with the last. The rest of /fs is the Library service's (services/library/files_page.h).
import type { XrtPage } from "./xrt";

/** The longest file the runtime takes from a page. */
export const LONGEST = 64 << 20;

interface Coming { parts: Blob[]; got: number; total: number }

const words = (code: number, text: string) => new Response(`${code} ${text}`);   // refusals too come as HTTP 200 (upstream's fsweb)
const FOLDER = "/shared";

export class CardFiles {
  private coming = new Map<string, Coming>();

  /** Upstream's request, or null when it is not one of these. */
  async answer(page: XrtPage, method: string, target: string, body: unknown): Promise<Response | null> {
    const u = new URL(target, "http://page"), path = u.searchParams.get("path") ?? "", n = (k: string) => Number(u.searchParams.get(k));
    if (method === "GET" && u.pathname === "/fs/get") return this.get(page, path, n("off"), n("len"));
    if (method === "POST" && u.pathname === "/fs/put") return this.put(page, path, n("off"), n("total"), body);
    // an upload given up: upstream has its .part removed, and here that is what waits
    if (method === "POST" && u.pathname === "/fs/del" && path.endsWith(".part") && this.coming.delete(path.slice(0, -5))) return words(200, "deleted");
    return null;
  }

  private async get(page: XrtPage, path: string, off: number, len: number): Promise<Response> {
    const q = new URLSearchParams({ folder: FOLDER, path }).toString();
    try {
      return await page.call("GET", `/_x/get?${q}`, undefined, { Range: `bytes=${off}-${off + len - 1}` });
    } catch (e) {
      return new Response((e as Error).message, { status: status(e) });
    }
  }

  private async put(page: XrtPage, path: string, off: number, total: number, body: unknown): Promise<Response> {
    if (total > LONGEST) return words(413, `longer than ${LONGEST >> 20} MB: put it on the card with a computer`);
    const piece = body instanceof FormData ? body.get("f") : null;
    if (!(piece instanceof Blob)) return words(400, "no file");
    let c = this.coming.get(path);
    if (off === 0) this.coming.set(path, (c = { parts: [], got: 0, total }));
    if (!c || c.got !== off || c.total !== total) return words(409, `expected ${c?.got ?? 0}`);
    c.parts.push(piece);
    c.got += piece.size;
    if (c.got < total) return words(200, `ok ${c.got}`);
    this.coming.delete(path);
    try {
      await page.put(FOLDER, path, await new Blob(c.parts).arrayBuffer());
      return words(200, `done ${total}`);
    } catch (e) {
      const code = status(e), why = (e as Error).message.replace(/^\d{3} /, "");
      return words(code, code === 403 ? "a file of that name is there that is not Sidecar's: use another name" : why);
    }
  }
}

const status = (e: unknown): number => +(/^(\d{3}) /.exec((e as Error)?.message ?? "")?.[1] ?? 500);

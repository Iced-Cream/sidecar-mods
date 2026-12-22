// SPDX-License-Identifier: GPL-3.0-or-later
// settings.ts - the runtime's settings for the cards (docs/WEB.md, "Settings"): what is stored, a change, the restart
// that puts it in use. One copy for all cards, so "needs a restart" is the same on each.
import { ref, shallowRef } from "vue";
import { confirmAsk } from "../lib/confirm";
import { host } from "./app";
import type { Settings, XrtPage } from "./xrt";

const stored = shallowRef<Settings | null>(null);
const msg = ref("");
const bad = ref(false);
const busy = ref(false);

/** An error's words without sign.js's status number. */
export const words = (e: unknown): string => {
  const t = (e as Error).message.replace(/^\d{3} /, "");
  return t === "Failed to fetch" ? "The Expander does not answer." : t.charAt(0).toUpperCase() + t.slice(1);
};

async function run(f: (p: XrtPage) => Promise<Settings>, done = ""): Promise<boolean> {
  if (!host.page) return false;
  busy.value = true;
  try {
    stored.value = await f(host.page);
    msg.value = done;
    return !(bad.value = false);
  } catch (e) {
    msg.value = words(e);
    return !(bad.value = true);
  } finally {
    busy.value = false;
  }
}

export function useSettings() {
  return {
    stored, msg, bad, busy,
    load: () => run((p) => p.settings()),
    save: (change: Record<string, string>) => run((p) => p.settings(change), "Saved."),
    wifi: (change: Record<string, string>, password?: string) => run((p) => p.wifi(change, password), "Saved."),
    async restart() {
      if (!host.page || !(await confirmAsk({ title: "Restart the Expander", body: "The sound stops for about half a minute. This page comes back by itself.", yes: "Restart" }))) return;
      try {
        await host.page.call("PUT", "/api/restart");
        msg.value = "Restarting…";
        bad.value = false;
      } catch (e) {
        msg.value = words(e);
        bad.value = true;
      }
    },
  };
}

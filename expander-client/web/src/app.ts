// SPDX-License-Identifier: GPL-3.0-or-later
// app.ts - the page's one Host as Vue state. main.ts imports it before the router: sign.js has to take a pairing link's
// token off the address first.
import { computed, ref } from "vue";
import { WEB_BUILD } from "../lib/build";
import { Host } from "./host";
import { served as servedBy } from "./served";
import type { Xrt } from "./xrt";

const xrt = (window as unknown as { xrt?: Xrt }).xrt;
if (!xrt) {
  document.getElementById("app")!.textContent = "Part of this page did not arrive from the Expander. Reload it.";
  throw new Error("no /_x/sign.js");
}
export const host = new Host({ xrt, release: WEB_BUILD.version, host: location.host });

const changes = ref(0);
host.watch(() => changes.value++);
/** A value read off the host, read again whenever something in it changed. */
const live = <T>(f: () => T) => computed(() => (void changes.value, f()));

export const runtime = live(() => host.runtime);
export const about = live(() => host.about);
export const services = live(() => [...host.services.values()]);
export const served = (path: string): boolean => servedBy(path, services.value);
export const takes = (command: string): boolean => services.value.some((h) => h.commands.includes(command));
/** Some service takes commands: the console has someone to talk to. */
export const takesAny = computed(() => services.value.some((h) => h.commands.length > 0));

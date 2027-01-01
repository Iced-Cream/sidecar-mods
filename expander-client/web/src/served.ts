// SPDX-License-Identifier: GPL-3.0-or-later
// served.ts - which of upstream's pages and sections show. What stands on the runtime alone always does; any other only
// once a control service says it serves it (channel.ts, Hello.sections), so none is there with nothing behind it.
import type { Hello } from "./channel";

const OWN = ["/", "/log", "/settings/look", "/settings/pi", "/settings/usb", "/settings/wifi", "/settings/storage", "/settings/access", "/settings/update", "/settings/about"];

/** Whether a section shows, or a page of sections: with one that does. */
export function served(path: string, hellos: Iterable<Hello>): boolean {
  const all = [...OWN, ...[...hellos].flatMap((h) => h.sections)];
  return all.includes(path) || all.some((s) => path !== "/" && s.startsWith(`${path}/`));
}

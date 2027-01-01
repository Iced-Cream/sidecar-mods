// SPDX-License-Identifier: GPL-3.0-or-later
// Home's engine figures from the Library's status member (../../services/library/status_page.h), not from upstream's log lines.
import { expect, it } from "vitest";
import { pills, readEngine } from "../lib/health";
import { usbMode } from "./runtime";

const engine = { cores: [null, 41.5, 33, 19.2], blockMax: 210, passMax: 260, budget: 291 };

it("reads the member", () => {
  const e = readEngine({ cpu: { mhz: 2400 }, engine }, {});
  expect(e).toEqual({ cores: engine.cores, busiest: 41.5, blockMax: 210, passMax: 260, budget: 291, mhz: 2400, fifo: null });
  expect(pills({ underruns: 2 }, e).map((p) => [p.text, p.warn])).toEqual([["2 underruns", true], ["CPU 42 %", false]]);
  expect(pills({}, readEngine({ engine: { ...engine, blockMax: 300 } }, {}))[0].warn).toBe(true);
});

it("says nothing of cores that are not measured", () => {
  const e = readEngine({ engine: { ...engine, cores: [null, null, null, null] } }, {});
  expect([e.busiest, e.blockMax]).toEqual([null, null]);
});

it("shows the USB-C mode that is stored, else the one the port has", () => {
  expect([usbMode("mirror", "device"), usbMode("class", "mirror"), usbMode("cmdline", "mirror"), usbMode("cmdline", "both"), usbMode("cmdline", "off"), usbMode(undefined, undefined)])
    .toEqual(["mirror", "class", "mirror", "class", undefined, undefined]);
});

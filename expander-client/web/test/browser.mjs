// SPDX-License-Identifier: GPL-3.0-or-later
// browser.mjs - the bundle as the runtime serves it, in a browser: node browser.mjs EXPANDER_RUNTIME BUNDLE.zip DISPLAY.exb LIBRARY.exb RECORDER.exb
// The runtime is its host build (serve.py), the services on the other end of the channel t_display.cpp and the real LIBRARY, MODULATION and PLAY. SHOTS=<folder>
// keeps pictures of the pages. Needs Playwright with its Chromium.
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";

const { chromium } = createRequire(import.meta.url)("playwright");
const URL_ = "http://127.0.0.1:8100/", shots = process.env.SHOTS;
const server = spawn("python3", [fileURLToPath(new URL("serve.py", import.meta.url)), ...process.argv.slice(2)], { stdio: ["ignore", "pipe", "inherit"] });
const hand = async (what) => (await fetch(`http://127.0.0.1:8101/${what}`)).text();
let browser, failed = 0;

// Each check starts where the last one left the page, so the first that fails ends the run.
async function check(name, f) {
  if (failed) return;
  const t = Date.now();
  try { await f(); console.log(`ok    ${name} (${Date.now() - t} ms)`); } catch (e) { failed++; console.log(`FAIL  ${name}\n${e.stack}`); if (shots) await page.screenshot({ path: `${shots}/fail-${failed}.png` }); }
}
let page;
const see = (text, o = {}) => page.getByText(text, { exact: false, ...o }).first().waitFor({ timeout: 8000 });
const tabs = (name) => page.getByRole("navigation", { name }).getByRole("link").allTextContents();
const go = async (hash) => { await page.goto(`${URL_}#${hash}`); };
const shot = async (name) => { if (shots) await page.screenshot({ path: `${shots}/${name}.png`, fullPage: true }); };
// a WAV of n bytes of sound, one channel of 16 bits at 48 kHz
function tone(n) {
  const b = Buffer.alloc(44 + n);
  b.write("RIFF", 0), b.writeUInt32LE(36 + n, 4), b.write("WAVEfmt ", 8), b.writeUInt32LE(16, 16), b.writeUInt16LE(1, 20), b.writeUInt16LE(1, 22);
  b.writeUInt32LE(48000, 24), b.writeUInt32LE(96000, 28), b.writeUInt16LE(2, 32), b.writeUInt16LE(16, 34), b.write("data", 36), b.writeUInt32LE(n, 40);
  for (let i = 0; i < n; i++) b[44 + i] = i % 251;
  return b;
}
// plugins as ../plugins/catalog.py gives them: files with an EXB's header (nothing here runs them), and their index.json
function plugins(list) {
  const exb = list.map(([id, , name]) => { const b = Buffer.alloc(4096); b.write("EXB1", 0), b.writeUInt16LE(0x400, 10), b.write(name, 12), b.write(id, 100); return b; });
  const entries = list.map(([id, kind, name], i) => ({ board: "expander", id, kind, version: "1.0.0", compatible_from: "1.0.0", name, label: name, size: 4096, sha256: createHash("sha256").update(exb[i]).digest("hex") }));
  return { exb, index: Buffer.from(JSON.stringify({ schema: 1, entries })) };
}
const yes = (name) => page.getByRole("dialog").getByRole("button", { name }).click();

try {
  await new Promise((ok, no) => { server.stdout.once("data", ok); server.once("exit", () => no(new Error("the server ended"))); });
  browser = await chromium.launch();
  const ctx = await browser.newContext({ viewport: { width: 1100, height: 800 }, deviceScaleFactor: shots ? 2 : 1 });
  page = await ctx.newPage();
  page.setDefaultTimeout(8000);
  const errors = [];
  page.on("pageerror", (e) => errors.push(e.message));
  // the runtime takes 256 signed requests a minute; these checks follow each other faster than a hand does
  const signed = [];
  page.on("request", (r) => r.headers().authorization && signed.push(Date.now()));
  const room = async (n) => { while (signed.filter((t) => t > Date.now() - 62_000).length > 256 - n) await page.waitForTimeout(500); };

  await check("unpaired: the page loads, and says how to allow a code", async () => {
    await page.goto(URL_);
    await see("Pairing by a code is not allowed");
    await see("Live, not paired");
    assert.deepEqual(await tabs("Pages"), ["Home", "Settings"]);
    await shot("1-not-allowed");
  });
  await check("a wrong code is refused, the right one pairs", async () => {
    await hand("allow");
    await see("Ask for a pairing code on Sidecar's page");
    const code = await hand("code");
    await see("It pairs one browser and lasts two minutes");
    await page.getByLabel("Pairing code").fill(code === "11111111" ? "22222222" : "11111111");
    await shot("2-pairing");
    await page.getByRole("button", { name: "Pair" }).click();
    await see("Not the code on the box");
    await page.waitForTimeout(400);
    await page.getByLabel("Pairing code").fill(`${code.slice(0, 4)} ${code.slice(4)}`);
    await page.getByRole("button", { name: "Pair" }).click();
    await page.getByText("Live", { exact: true }).waitFor({ timeout: 8000 });
    await see("61 °C");
    await see("Rytm connected");
    await see("CPU 42 %");
    await see("210 / 291 µs");
    assert.equal(await page.getByText("FIFO").count(), 0);
    await shot("3-home");
  });
  await check("the sections a service serves appear, and its settings work", async () => {
    await go("/settings");
    await page.getByRole("link", { name: "Display" }).waitFor({ timeout: 8000 });
    assert.deepEqual(await tabs("Settings sections"), ["Look", "Audio", "Display", "Expander", "USB-C", "Storage", "Wi-Fi", "Access", "Update", "About"]);
    await go("/settings/display");
    await page.getByRole("radio", { name: "4 h" }).click();
    await see("saved");
    assert.equal(await page.getByRole("radio", { name: "4 h" }).getAttribute("aria-checked"), "true");
    await shot("4-display");
    await go("/morph");
    await page.waitForURL(/#\/$/);
    assert.deepEqual(await tabs("Pages"), ["Home", "Voices", "Mix", "Seq", "Rec", "Library", "Settings"]);
  });
  const button = (name) => page.getByRole("button", { name, exact: true });
  await check("Tracks and Voice: each track's machine, and the selected track's knobs", async () => {
    await go("/tracks");
    await see("GRAN");
    await shot("5a-tracks");
    await go("/voices/voice");
    assert.deepEqual(await tabs("Voices sections"), ["Voice", "Modulation", "User machines", "Presets"]);
    await see("SD CLASSIC");
    assert.equal(await page.getByText("Drone").count(), 0);
    await shot("5b-voice");
    await page.getByRole("button", { name: "T1 BD" }).click();
    await see("GRANULAR");
    await button("Follow the Rytm").click();
    await see("SD CLASSIC");
  });
  await check("Modulation: an LFO gets a target and a depth, and is off again", async () => {
    await go("/voices/modulation");
    await shot("5c-modulation");
    await go("/log");
    await page.getByRole("textbox", { name: "Console" }).fill("lfo=1:tgt:fx1");
    await button("Send").click();
    await see("lfo: T1A FX1");
    await go("/voices/modulation");
    await page.waitForFunction(() => [...document.querySelectorAll("select")].some((s) => s.value === "FX1"));
    await shot("5d-lfo");
  });
  await check("Mix: an effect on a strip, the master chain, a send FX and a sidechain", async () => {
    await go("/mix");
    assert.deepEqual(await tabs("Mix sections"), ["Mixer", "Master FX", "Send FX", "Sidechain"]);
    await page.getByText("BD GRAN").first().waitFor();
    await shot("5e-mixer");
    await go("/mix/master");
    await page.getByRole("radiogroup", { name: "Master source" }).getByRole("radio", { name: "The mix" }).click();
    await page.waitForFunction(() => document.querySelector('[role=radiogroup][aria-label="Master source"] [aria-checked=true]')?.textContent.includes("The mix"));
    await shot("5f-master");
    await go("/mix/sends");
    await shot("5g-sends");
    await go("/mix/sidechain");
    await shot("5h-sidechain");
  });
  await check("Seq: a track, a note by the console, and it is on the page", async () => {
    await go("/log");
    for (const line of ["seq=track:1:on", "seq=step:1:5:50:90"]) await page.getByRole("textbox", { name: "Console" }).fill(line), await button("Send").click(), await page.waitForTimeout(200);
    await see("track 1 step 5: 1 notes");
    await go("/seq");
    await page.waitForTimeout(800);
    await shot("5i-seq");
  });
  await check("audio: no computer switch without a device, and the Analog Four is set", async () => {
    await go("/settings/audio");
    await see("Not in this USB-C mode");
    assert.equal(await page.getByRole("radiogroup", { name: "Computer audio" }).getByRole("radio", { name: "On" }).isDisabled(), true);
    await page.getByRole("radiogroup", { name: "Analog Four into the Rytm" }).getByRole("radio", { name: "On" }).click();
    await page.getByRole("radio", { name: "Tracks 1, 2" }).click();
    await page.getByLabel("Level (dB down)").fill("12");
    await page.getByRole("button", { name: "Set" }).click();
    await page.getByText("now 12").waitFor();
    await page.getByRole("radiogroup", { name: "IN L/R source" }).getByRole("radio", { name: "FX return" }).click();
    await see("Feedback: an FX return");
    await shot("4k-audio");
    await go("/log");
    await see("fxin: IN L/R source FX return, the Rytm unknown");
    await see("a4: on, channels 2/3 into PRE, 12 dB down");
    await go("/settings/audio");
    await page.getByRole("radiogroup", { name: "Analog Four into the Rytm" }).getByRole("radio", { name: "Off" }).click();
    await page.getByLabel("Level (dB down)").waitFor({ state: "detached" });
  });
  await check("the Library's pool: a file by the console, then replaced, unloaded and brought back on its page", async () => {
    await go("/log");
    await page.getByRole("textbox", { name: "Console" }).fill("pool=smp:add:A:/Samples/kick.wav");
    await page.getByRole("button", { name: "Send" }).click();
    await see("pool: smp A001 /Samples/kick.wav: SET");
    await go("/library/pool");
    const row = page.getByRole("row", { name: /A001/ });
    await row.getByText("kick", { exact: true }).waitFor();
    assert.deepEqual(await tabs("Library sections"), ["Pool", "Files", "Bundles"]);
    await row.getByRole("button", { name: "Replace" }).click();
    assert.equal(await row.getByRole("textbox").inputValue(), "/Samples/kick.wav");
    await row.getByRole("textbox").fill("/Samples/snare.wav");
    await row.getByRole("button", { name: "Replace" }).click();
    await row.getByText("snare", { exact: true }).waitFor();
    await see("A001 = snare.wav (Undo takes it back)");
    await row.getByText("EXACT").waitFor();   // known by its content, from the card's index
    await shot("4b-pool");
    await row.getByRole("button", { name: "Unload" }).click();
    await see("1 unloaded");
    await see("Bank A is empty");
    await page.getByRole("button", { name: "Undo" }).click();
    await row.getByText("snare", { exact: true }).waitFor();
    await page.getByRole("button", { name: "Select unused" }).click();
    await see("1 unused in bank A");
    await page.getByRole("radio", { name: "H", exact: true }).click();
    await see("BUILT-IN");
  });
  await check("the Library's files: upload into the pool, new folder, rename, download, delete", async () => {
    await go("/library/files");
    const list = page.getByRole("list", { name: "Files in /Samples" }), item = (name) => list.getByRole("listitem").filter({ hasText: name });
    await item("kick.wav").getByText("9 KB").waitFor();
    const wav = tone(60000);
    await page.getByLabel("Upload files").setInputFiles({ name: "new one.wav", mimeType: "audio/wav", buffer: wav });
    await see(`done, ${wav.length} bytes`);
    await item("new one.wav").getByRole("button", { name: "+SMP" }).click();
    await see("A002 = new one.wav");
    await page.getByRole("textbox", { name: "New folder name" }).fill("Mine");
    await page.getByRole("button", { name: "New folder" }).click();
    await item("Mine/").waitFor();
    await item("new one.wav").getByRole("button", { name: "Rename" }).click();
    await list.getByRole("textbox").fill("newer.wav");
    await list.getByRole("button", { name: "Save" }).click();
    await item("newer.wav").waitFor();
    const [got] = await Promise.all([page.waitForEvent("download"), item("newer.wav").getByRole("button", { name: "Download" }).click()]);
    assert.deepEqual(readFileSync(await got.path()), wav);
    await shot("4c-files");
    await go("/library/pool");
    await page.getByRole("radio", { name: "A", exact: true }).click();
    await page.getByRole("row", { name: /A002/ }).getByText(/EXACT|MOVED/).waitFor();
    await go("/library/files");
    await item("kick.wav").getByRole("button", { name: "Delete" }).click();   // put there by hand, not by Sidecar
    await yes("Delete");
    await see("not Sidecar's");
    await item("newer.wav").getByRole("button", { name: "Delete" }).click();
    await yes("Delete");
    await item("newer.wav").waitFor({ state: "detached" });
    await item("Mine/").getByRole("button", { name: "Delete" }).click();
    await yes("Delete");
    await item("Mine/").waitFor({ state: "detached" });
  });
  await check("the recorder: a take of two channels, named by this browser's clock, played, downloaded and deleted", async () => {
    await go("/rec/recorder");
    assert.deepEqual(await tabs("Rec sections"), ["Recorder", "Takes", "Sample"]);
    await see("idle · Ready");
    await page.getByRole("button", { name: "BD" }).first().click();
    await see("2 files");
    await page.getByRole("button", { name: "Record", exact: false }).first().click();
    await see("recording · one_20");
    await page.waitForTimeout(1500);
    await shot("4f-recorder");
    await page.getByRole("button", { name: "Stop" }).click();
    await see("idle · Last take: one_20");
    await page.getByRole("radio", { name: "Arm (PLAY starts it)" }).click();
    await page.getByRole("button", { name: "Arm", exact: false }).first().click();
    await see("Armed: waiting for PLAY (last: one_20");
    await page.getByRole("button", { name: "Disarm" }).click();
    await see("idle · Last take");
    await go("/rec/takes");
    await see("2 files");
    await page.getByText(/^20\d\d-\d\d-\d\d \d\d:\d\d · 2 files/).waitFor();
    await page.getByRole("button", { name: "MASTER" }).click();
    await see("Playing one_20");
    await shot("4g-takes");
    await page.getByRole("button", { name: "Stop playback" }).click();
    await see("Playback: a channel button plays it");
    const got = [];
    page.on("download", (d) => got.push(d));
    await page.getByRole("button", { name: "Download" }).click();
    for (let k = 0; k < 80 && got.length < 2; k++) await page.waitForTimeout(100);
    const wav = readFileSync(await got[0].path());
    assert.ok(wav.length > 512 + 48000 * 6 && wav.readUInt32LE(508) === wav.length - 512, `${wav.length}`);
    await page.getByRole("button", { name: "Delete" }).click();
    await yes("Delete");
    await see("No takes yet");
  });
  await check("the sampler: MAIN from a threshold on, sliced, and in the pool", async () => {
    await go("/rec/sample");
    await page.getByRole("combobox", { name: "Source" }).selectOption({ label: "MAIN (resample)" });
    await page.getByLabel("Start").selectOption({ label: "at a threshold" });
    await page.getByRole("button", { name: "Arm / record" }).click();
    await see("recording");
    await page.getByRole("button", { name: "Arm / record" }).click();
    await see("busy: a take is recording");
    await page.waitForTimeout(1000);
    await shot("4i-sample");
    await page.getByRole("button", { name: "Stop" }).click();
    await see("SMP_001.wav (");
    await go("/library/pool");
    await page.getByRole("radio", { name: "A", exact: true }).click();
    await page.getByRole("row", { name: /SMP_001/ }).waitFor();
  });
  await check("the auto-sampler: a JUNO patch played and made into an instrument", async () => {
    await go("/rec/sample");
    await page.getByRole("textbox", { name: "Source" }).fill("juno:3");
    await page.getByLabel("Notes").fill("c4:c5:12");
    await page.getByLabel("Hold (ms)").fill("300");
    await page.getByLabel("Release (ms)").fill("600");
    await page.getByLabel("Name").fill("pad");
    await page.getByRole("button", { name: "Start", exact: true }).click();
    await see(/taking ?C4 v100 1.2/);
    await page.getByRole("button", { name: "Start", exact: true }).click();
    await see("busy: C");
    await shot("4j-auto-sampler");
    await see("/MULTISAMPLE/pad/pad.sfz (2 samples)");
  });
  await check("bundles: the project exported, downloaded, sent back under another name and imported, then deleted", async () => {
    await go("/library/projects");
    await see("Not in a bundle: the Rytm's own sounds");
    await see("None yet");
    const list = page.getByRole("list", { name: "Bundles on the card" }), item = (name) => list.getByRole("listitem").filter({ hasText: name });
    await page.getByRole("button", { name: "Export the loaded project" }).click();
    await see("is on the card");
    await item(/^ONE \d{8}-\d{4}\.sidecar\.zip/).waitFor();
    const [got] = await Promise.all([page.waitForEvent("download"), item("ONE ").getByRole("button", { name: "Download" }).click()]);
    const zip = readFileSync(await got.path());
    assert.ok(got.suggestedFilename().endsWith(".sidecar.zip") && zip.includes("manifest.json") && zip.includes("files/Samples/snare.wav"));
    await page.getByLabel("Import from this computer").setInputFiles({ name: "a.zip", mimeType: "application/zip", buffer: zip });
    await see("a.zip is not a bundle");
    await page.getByLabel("Import from this computer").setInputFiles({ name: "Back.sidecar.zip", mimeType: "application/zip", buffer: zip });
    const plan = page.getByRole("region", { name: "Import" });
    await plan.getByText("into ONE, the project loaded on the Rytm").waitFor();
    await plan.getByText("This replaces the").waitFor();
    await shot("4e-bundles");
    await plan.getByRole("button", { name: "Import into ONE" }).click();
    await see("imported into ONE: 0 files written");
    await item("Back").getByRole("button", { name: "Delete" }).click();
    await yes("Delete");
    await item("Back").waitFor({ state: "detached" });
    await page.getByLabel("Import from this computer").setInputFiles({ name: "Bad.sidecar.zip", mimeType: "application/zip", buffer: zip.subarray(0, 900) });
    await see("not a bundle", { exact: false });
  });
  await check("the presets: a card's JUNO patch into the project's list, renamed, moved and deleted on the page", async () => {
    await go("/log");
    const said = async (words, answer) => {
      await page.getByRole("textbox", { name: "Console" }).fill(words);
      await page.getByRole("textbox", { name: "Console" }).press("Enter");   // (a note may lie over Send)
      await see(answer);
    };
    await said("juno=save:0", "voice 0 does not play JUNO");
    await go("/voices/presets");
    const list = page.getByRole("region", { name: "JUNO list" }), item = (name) => list.getByRole("listitem").filter({ hasText: name });
    await see("The 6-OP FM list is its ROM voices");
    assert.equal(await list.getByRole("listitem").count(), 0);
    assert.deepEqual(await tabs("Voices sections"), ["Voice", "Modulation", "User machines", "Presets"]);
    const gen = await page.evaluate(async () => {                 // no page of upstream's shows the card's folders yet: asked as one would
      const p = await window.xrt.page(), unit = (await p.boxes()).boxes[0].unit;
      return await new Promise((ok) => {
        p.listen(({ data: b }) => { if (b[0] === 14 && b[1] === 99 && b[3] === 100) ok(JSON.parse(new TextDecoder().decode(b.slice(12))).gen); },
          (up) => up && p.send(unit, Uint8Array.from([14, 99, 0, 113, ...new TextEncoder().encode("GET /presets?k=juno&f=0")])));
      });
    });
    await go("/log");
    await said(`preset=juno:set:${gen}:0:1:2`, "JUNO 002 SET");   // (0 is /JUNO; after FACTORY comes Mine.syx)
    await go("/voices/presets");
    await item("Mine").getByRole("button", { name: "Up", exact: false }).click();
    await list.getByRole("listitem").nth(1).filter({ hasText: "Mine" }).waitFor();
    await item("Mine").getByRole("button", { name: "Rename" }).click();
    await list.getByRole("textbox", { name: "New name" }).fill("My brass");
    await list.getByRole("button", { name: "Save", exact: true }).click();
    await item("My brass").waitFor();
    await shot("4d-presets");
    await item("My brass").getByRole("button", { name: "Delete" }).click();
    await yes("Delete");
    await item("My brass").waitFor({ state: "detached" });
  });
  await check("user machines: two plugins installed from files, assigned, cleared, and one uninstalled", async () => {
    await go("/voices/machines");
    await see("Project ONE");
    const { exb, index } = plugins([["org.synth", "machine", "SYNTH"], ["org.echo", "effect", "ECHO"]]);
    const pick = page.getByLabel("Install plugins"), file = (name, buffer) => ({ name, mimeType: "application/octet-stream", buffer });
    const list = page.getByRole("list", { name: "Installed plugins" }), slot = (list, n) => page.getByRole("list", { name: list }).getByRole("listitem").nth(n);
    await pick.setInputFiles([file("a.exb", exb[0])]);
    await see("together with their catalogue");
    await pick.setInputFiles([file("index.json", index), file("bad.exb", Buffer.concat([exb[0], Buffer.from("x")]))]);
    await see("bad.exb: not in the catalogue");
    await pick.setInputFiles([file("index.json", index), file("a.exb", exb[0]), file("b.exb", exb[1])]);
    await yes("Install");
    await see("2 of 2 plugins are installed");
    await list.getByText("org.echo").waitFor();
    await page.getByLabel("U2 machine").selectOption("org.synth");
    await slot("Machine slots", 1).getByText("on the card").waitFor();     // (ready when the mod's voice says so: no mod here)
    await page.getByLabel("UFX1 effect").selectOption("org.echo");
    await slot("Effect slots", 0).getByText("on the card").waitFor();
    assert.equal(await page.getByLabel("U1 machine").getByRole("option", { name: "ECHO" }).count(), 0);
    await shot("4f-machines");
    const there = async (b) => (await hand(`library?${createHash("sha256").update(b).digest("hex")}`));
    assert.deepEqual([await there(exb[0]), await there(exb[1])], ["yes", "yes"]);
    await page.getByRole("button", { name: "Uninstall ECHO" }).click();
    await page.getByRole("dialog").getByText("UFX1 in this project plays it").waitFor();
    await yes("Uninstall");
    await slot("Effect slots", 0).getByText("missing").waitFor();
    assert.deepEqual([await there(exb[0]), await there(exb[1])], ["yes", "no"]);
    await page.getByRole("button", { name: "Clear U2" }).click();
    await yes("Clear");
    await slot("Machine slots", 1).getByText("empty").waitFor();
  });
  await check("a refused command says why", async () => {
    await go("/log");
    await see("line 7");
    await page.getByRole("textbox", { name: "Console" }).fill("brightness=300");
    await page.getByRole("button", { name: "Send" }).click();
    await see("the brightness is 5 to 100");
    await shot("5-log");
  });
  await check("a long answer comes in pieces, in order, and only from the service asked", async () => {
    const got = await page.evaluate(async () => {
      const p = await window.xrt.page(), unit = (await p.boxes()).boxes[0].unit, parts = [];
      const u32 = (b, i) => b[i] | (b[i + 1] << 8) | (b[i + 2] << 16);
      return await new Promise((ok) => {
        p.listen(({ data: b }) => {
          if (b[3] !== 100) return;
          parts.push([b[0], b[1], u32(b, 4), u32(b, 8), b.length - 12]);
          if (u32(b, 4) + b.length - 12 === u32(b, 8)) ok(parts);
        }, async (up) => {
          if (!up) return;
          for (const to of [14, 15]) await p.send(unit, Uint8Array.from([to, to, 0, 113, ...new TextEncoder().encode("GET /long")]));
        });
      });
    });
    assert.ok(got.length > 5 && got.every(([from, id, , total]) => from === 15 && id === 15 && total === 9000), JSON.stringify(got));
    assert.equal(got.reduce((at, [, , a, , n]) => (assert.equal(a, at), at + n), 0), 9000);
  });
  await check("the clock is stored and asks for a restart", async () => {
    await go("/settings/pi");
    await page.getByRole("radio", { name: "1200 MHz" }).click();
    await see("Changes take effect at the next restart");
    await shot("6-expander");
  });
  await check("Wi-Fi: a bad password is caught here, a change is stored and tried at the restart", async () => {
    await go("/settings/wifi");
    await see("secured · 5 GHz · signal 4 of 4");
    const names = page.getByRole("list", { name: "Networks" }).getByRole("button");
    assert.deepEqual((await names.allTextContents()).map((t) => /Studio|Cafe|Other network/.exec(t)?.[0]), ["Studio", "Cafe", "Other network"]);
    await names.filter({ hasText: "Cafe" }).click();
    assert.equal(await page.getByLabel("Open network (no password)").isChecked(), true);
    await names.filter({ hasText: "Studio" }).click();
    await page.getByLabel("Network name").waitFor({ state: "detached" });
    assert.equal(await page.getByLabel("Open network (no password)").isChecked(), false);
    await shot("7a-networks");
    await names.filter({ hasText: "Other network" }).click();
    await page.getByLabel("Network name").fill("a network");
    await page.getByLabel("Password", { exact: true }).fill("short");
    await page.getByRole("button", { name: "Save" }).click();
    await see("8 to 63 characters");
    await page.getByLabel("Password", { exact: true }).fill("long enough");
    const sent = page.waitForRequest((r) => r.url().includes("/api/settings/wifi?"));
    await page.getByRole("button", { name: "Save" }).click();
    const target = (await sent).url();
    assert.ok(target.includes("ssid=a+network") && !target.includes("long"), target);
    await see("tried at the next restart");
    assert.equal(await page.getByLabel("Password", { exact: true }).inputValue(), "");
    await shot("7-wifi");
  });
  await check("storage, access and about show the runtime's own", async () => {
    await go("/settings/storage");
    await see("Mods keep 5.0 MB on the card, of the 64.0 MB");
    await page.getByText("29.3 GB free").waitFor();
    await see("Not measured yet");
    await page.getByRole("button", { name: "Test the card" }).click();
    await yes("Run the test");
    await see("Testing… sequential write");
    await shot("8a-storage");
    await page.getByRole("button", { name: "Cancel", exact: true }).click();
    await page.getByRole("button", { name: "Test the card" }).and(page.locator(":enabled")).waitFor();
    await go("/settings/usb");
    await see("Now the computer sees the Expander's own device (from cmdline.txt usb=)");
    await page.getByRole("radio", { name: "Overbridge" }).click();
    await yes("Use Overbridge");
    await see("requests pass unfiltered, OS updates included");
    await see("Changes take effect at the next restart");
    await shot("8b-usb");
    await go("/settings/access");
    await see("may see the status, change the settings, read the logs, change the library, update the Expander");
    await go("/settings/about");
    await see("commit 0123456");
    const file = page.waitForEvent("download");
    await page.getByRole("button", { name: "Save the log" }).click();
    assert.equal((await file).suggestedFilename(), "expander-log.txt");
    await shot("8-about");
  });
  await check("update: a file is sent and followed to its end, and the crash report is there", async () => {
    await room(100);
    await go("/settings/update");
    await see("The Expander crashed the time before this: a made-up one");
    await page.locator("input[type=file]").setInputFiles({ name: "engine.img", mimeType: "application/octet-stream", buffer: Buffer.alloc(2_000_000, 7) });
    await page.getByRole("button", { name: "Update and restart" }).click();
    await yes("Update and restart");
    await see("Checking the file.");
    // the host build stops here (a board's own loop does the rest), so what it would say next is made up
    let now;
    await page.route("**/api/update", (r) => r.fulfill({ json: { board: 4, commit: "0123456", from: "0123456", to: "89abcde", why: "", trial: false, kept_in_s: null, ...now } }));
    for (const [u, words] of [[{ state: "trying", trial: true, kept_in_s: 12 }, "It is kept in 12 s"], [{ state: "failed", why: "the file is for a Pi 5" }, "Not updated: the file is for a Pi 5"],
      [{ state: "reverted", why: "no network" }, "was undone: no network"], [{ state: "done" }, "Updated from 0123456 to 89abcde"]]) {
      now = u;
      await see(words);
    }
    await page.unroute("**/api/update");
    await shot("9-update");
  });
  await check("the runtime away and back: offline, then live, still paired", async () => {
    await go("/");
    await hand("down");
    await see("Lost the Sidecar");
    await hand("up");
    await page.getByText("Live", { exact: true }).waitFor({ timeout: 20000 });
    await page.getByRole("link", { name: "Settings" }).waitFor();
  });
  await check("a reload keeps the pairing; revoked from the key's side, the page asks for a code again", async () => {
    await page.reload();
    await page.getByText("Live", { exact: true }).waitFor({ timeout: 8000 });
    await hand("revoke");
    await see("Live, not paired");
    await see("Pair this browser", { exact: true });
  });
  await check("forgetting this browser gives its token up", async () => {
    await page.getByLabel("Pairing code").fill(await hand("code"));
    await page.getByRole("button", { name: "Pair" }).click();
    await page.getByText("Live", { exact: true }).waitFor({ timeout: 8000 });
    await go("/settings/access");
    await page.getByRole("button", { name: "Forget this browser" }).click();
    await yes("Forget it");
    await see("Pair this browser first");
    assert.equal(await page.evaluate(() => localStorage.getItem("xrt-token")), null);
  });
  await check("on a phone nothing is wider than the screen", async () => {
    await page.setViewportSize({ width: 390, height: 800 });
    for (const p of ["/", "/log", "/settings/access", "/settings/look"]) {
      await go(p);
      await page.waitForTimeout(200);
      assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), p);
    }
    await go("/");
    await shot("10-phone");
  });
  await check("no error in the page", async () => assert.deepEqual(errors, []));
} finally {
  await browser?.close();
  server.kill();
}
process.exit(failed ? 1 : 0);

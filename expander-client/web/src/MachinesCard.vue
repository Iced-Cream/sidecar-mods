<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Voices › User machines, in the place of upstream's: the project's user slots (U1 to U5, UFX1 to UFX4) and the plugins
     installed for them. The slots are the Library service's (services/library/user_slots.h). -->
<script setup lang="ts">
import { computed, onMounted, onUnmounted, ref, watch } from "vue";
import Card from "../ui/Card.vue";
import { confirmAsk } from "../lib/confirm";
import { hb } from "../lib/fs";
import { notify } from "../lib/notify";
import { effectChoices, machineChoices, ufxCommand, ufxSlots, type UmRow } from "../lib/ufx";
import { useSidecar } from "../lib/useSidecar";
import Covered from "./Covered.vue";
import { about, host } from "./app";
import { addCommand, match, readCatalogue, stateWords, type Ready } from "./machines";
import type { Xrt } from "./xrt";

const { sha256, hex } = (window as unknown as { xrt: Xrt }).xrt;
const { api, cmd, paired } = useSidecar();
const rows = ref<UmRow[]>([]), busy = ref(""), msg = ref(""), bad = ref(false), lost = ref("");
let timer: ReturnType<typeof setTimeout> | undefined, gone = false;

function say(text: string, isBad = false) { msg.value = text; bad.value = isBad; notify.result(text, isBad); }
async function load() {
  if (!paired.value) return;
  await api.json<UmRow[]>("/um").then((r) => { rows.value = r; lost.value = ""; }, (e) => (lost.value = (e as Error).message));
}
async function poll() {
  clearTimeout(timer);
  await load();
  if (!gone) timer = setTimeout(poll, 2000);
}
onMounted(poll);
onUnmounted(() => { gone = true; clearTimeout(timer); });
watch(paired, (p) => { if (p) void load(); });

const of = (t: string) => rows.value.filter((r) => r.t === t);
const plugins = computed(() => of("plugin")), slots = computed(() => of("slot")), info = computed(() => of("plugins")[0]);
const machines = computed(() => machineChoices(rows.value).filter((p) => !p.older));
const effects = computed(() => effectChoices(rows.value)), ufx = computed(() => ufxSlots(rows.value));
const SRC: Record<string, string> = { sounds: "found from the sounds", inherited: "as in the project before", imported: "from a bundle" };

const run = (c: string) => cmd(c).then(() => { msg.value = ""; }, (e) => say((e as Error).message, true)).then(load);
function setUfx(n: number, id: string) {
  const c = ufxCommand(n, id);
  if (c) void run(c);
}
async function clear(n: number) {
  if (await confirmAsk({ title: `Clear U${n}`, body: `U${n} plays nothing until a machine is assigned again.`, yes: "Clear" })) void run(`um=clear:${n}`);
}

const why = (e: unknown) => (e as Error).message.replace(/^\d{3} /, "");
async function install(ev: Event) {
  const input = ev.target as HTMLInputElement, files = [...(input.files ?? [])];
  input.value = "";
  if (!files.length) return;
  const wrong: string[] = [], ready: Ready[] = [];
  try {
    busy.value = "Checking the files";
    const index = files.find((f) => f.name.toLowerCase().endsWith(".json")), exbs = files.filter((f) => f !== index);
    if (!index || !exbs.length) throw new Error("choose the plugins (.exb) together with their catalogue (index.json)");
    const catalogue = readCatalogue(await index.text());
    for (const f of exbs) {
      const bytes = new Uint8Array(await f.arrayBuffer());
      try { ready.push(match(bytes, hex(sha256(bytes)), catalogue)); } catch (e) { wrong.push(`${f.name}: ${why(e)}`); }
    }
  } catch (e) {
    busy.value = "";
    return say(why(e), true);
  }
  busy.value = "";
  const names = ready.map(({ entry: e }) => `${e.name} ${e.version}`);
  if (ready.length && (await confirmAsk({ title: names.length === 1 ? "Install a plugin" : `Install ${names.length} plugins`, body: `${names.join(", ")}. A plugin is a program that runs on the Expander: install only what you trust.`, yes: "Install" }))) {
    let done = 0;
    for (const r of ready) {
      busy.value = `Installing ${r.entry.name}, ${done + 1} of ${ready.length}`;
      try {
        await host.page!.call("PUT", `/api/library/${r.entry.sha256}`, r.bytes as BodyInit);
        await cmd(addCommand(r));
        done++;
      } catch (e) { wrong.push(`${r.entry.name}: ${why(e)}`); }
    }
    if (done) say(done === 1 && names.length === 1 ? `${names[0]} is installed` : `${done} of ${names.length} plugins are installed`);
  }
  if (wrong.length) say(`Not installed: ${wrong.join("; ")}`, true);
  busy.value = "";
  void load();
}
async function uninstall(p: UmRow) {
  const used = [...slots.value, ...ufx.value.map((s) => ({ ...s, slot: `FX${s.n}` }))].filter((s) => s.id === p.id).map((s) => `U${s.slot}`);
  const body = `Remove ${p.name} ${p.ver} from the card?${used.length ? ` ${used.join(", ")} in this project plays it.` : ""} Slots that play it are silent until it is installed again.`;
  if (!(await confirmAsk({ title: "Uninstall a plugin", body, yes: "Uninstall", danger: true }))) return;
  try {
    await cmd(`um=remove:${p.sha256}`);
    await host.page!.call("DELETE", `/api/library/${p.sha256}`).catch((e) => { if (!/^404/.test((e as Error).message)) throw e; });
    say(`${p.name} ${p.ver} is uninstalled`);
  } catch (e) {
    say(why(e), true);
  }
  void load();
}
</script>

<template>
  <Card label="User machines">
    <p v-if="!paired">The user machines need the pairing.</p>
    <template v-else>
      <p v-if="info" class="small">{{ info.project ? `Project ${info.project}` : "No project loaded" }}<template v-if="info.scanning"> · reading the installed plugins…</template></p>
      <p v-if="info?.locked" class="warm">What is assigned here holds only until the next project load, because the project's own slots could not be read: {{ info.locked }}</p>
      <ul class="slots" aria-label="Machine slots">
        <li v-for="s in slots" :key="s.slot">
          <span class="num id">U{{ s.slot }}</span>
          <span class="name"><b>{{ s.name || s.id || "—" }}</b><span class="small"> · {{ stateWords(s.state) }}<template v-if="SRC[s.src]"> · {{ SRC[s.src] }}</template></span></span>
          <select :value="s.id" :aria-label="`U${s.slot} machine`" @change="run(`um=assign:${s.slot}:${($event.target as HTMLSelectElement).value}`)">
            <option value="" disabled>Assign…</option>
            <option v-if="s.id && !machines.some((p) => p.id === s.id)" :value="s.id" disabled>{{ s.name || s.id }} (not installed)</option>
            <option v-for="p in machines" :key="p.id" :value="p.id">{{ p.name }} {{ p.ver }}</option>
          </select>
          <button type="button" :disabled="!s.id" :aria-label="`Clear U${s.slot}`" @click="clear(s.slot)">Clear</button>
        </li>
      </ul>
      <h3>Send FX user slots</h3>
      <ul class="slots" aria-label="Effect slots">
        <li v-for="s in ufx" :key="s.n">
          <span class="num id">UFX{{ s.n }}</span>
          <span class="name"><b>{{ s.name || "—" }}</b><span class="small"> · {{ stateWords(s.state) }}</span></span>
          <select :value="s.id" :aria-label="`UFX${s.n} effect`" @change="setUfx(s.n, ($event.target as HTMLSelectElement).value)">
            <option value="">None</option>
            <option v-if="s.id && !effects.some((e) => e.id === s.id)" :value="s.id" disabled>{{ s.name }} (not installed)</option>
            <option v-for="e in effects" :key="e.id" :value="e.id">{{ e.name }} {{ e.ver }}</option>
          </select>
        </li>
      </ul>
      <p v-if="msg || lost" role="status" :class="{ warm: bad || lost }">{{ msg || lost }}</p>
    </template>
  </Card>
  <Card v-if="paired" label="Installed plugins">
    <ul class="slots" aria-label="Installed plugins">
      <li v-for="p in plugins" :key="p.sha256">
        <span class="name"><b>{{ p.name }}</b> {{ p.ver }}<span class="small"> · {{ p.effect ? "effect" : "machine" }} · {{ p.id }} · {{ hb(p.size) }}<template v-if="p.older"> · a newer one is installed</template></span></span>
        <button v-if="about?.grants.includes('library')" type="button" class="danger" :aria-label="`Uninstall ${p.name} ${p.ver}`" @click="uninstall(p)">Uninstall</button>
      </li>
      <li v-if="!plugins.length" class="small">None yet.</li>
    </ul>
    <Covered grant="library">
      <p>To install, choose the plugins' .exb files and the index.json that came with them, all at once. Plugins made for Sidecar without the Expander (.rmp) do not run here.</p>
      <label class="btn" :class="{ off: !!busy }">Install plugins<input type="file" multiple accept=".exb,.json" class="visually-hidden" :disabled="!!busy" @change="install" /></label>
      <p v-if="busy" role="status">{{ busy }}</p>
    </Covered>
  </Card>
</template>

<style scoped>
h3 { font-size: 1rem; margin: 0.75rem 0 0; }
.slots { list-style: none; margin: 0; padding: 0; display: flex; flex-direction: column; gap: 0.375rem; }
.slots li { display: flex; flex-wrap: wrap; align-items: center; gap: 0.25rem 0.75rem; border-bottom: 1px solid var(--border); padding: 0.375rem 0; }
.id { font-size: 1.125rem; min-width: 3.5rem; }
.name { flex: 1 1 10rem; overflow-wrap: anywhere; }
.btn { display: inline-flex; align-items: center; align-self: flex-start; min-height: var(--target); padding: 0.5rem 0.875rem; border: var(--control-border-width) solid var(--control-border); border-radius: var(--radius-control); cursor: pointer; }
.btn:focus-within { outline: 3px solid var(--focus); outline-offset: 2px; }
.btn.off { opacity: 0.5; cursor: default; }
.danger { border-color: var(--warm); color: var(--warm); }
</style>

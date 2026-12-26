<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Library › Bundles, in the place of upstream's Projects: the project loaded on the Rytm into a bundle on the card, the
     bundles there (import, download, delete), and one from this computer. The Library service has the jobs. -->
<script setup lang="ts">
import { computed, onMounted, onUnmounted, ref, watch } from "vue";
import Card from "../ui/Card.vue";
import { confirmAsk } from "../lib/confirm";
import { createFs, hb, saveBlob, type FsEntry } from "../lib/fs";
import { notify } from "../lib/notify";
import { uploadFile } from "../lib/upload";
import { useSidecar } from "../lib/useSidecar";
import { NOT_YET, SUFFIX, planLines, progress, running, type Job, type Plan } from "./bundles";

const { api, paired } = useSidecar();
const fs = createFs(api);
const job = ref<Job | null>(null), plan = ref<Plan | null>(null), list = ref<FsEntry[]>([]);
const takes = ref(true);                              // the sampler's takes that nothing names too
const busy = ref("");                                  // what the page itself does: an upload, a download
const msg = ref(""), bad = ref(false);
let timer: ReturnType<typeof setTimeout> | undefined, gone = false, was = "";

function say(text: string, isBad = false) { msg.value = text; bad.value = isBad; notify.result(text, isBad); }
const lines = computed(() => (plan.value ? planLines(plan.value, hb) : []));
const at = computed(() => (running(job.value) ? job.value : null));

async function load() {
  if (!paired.value) return;
  const l = await fs.ls("/Bundles").catch(() => null);  // (no folder: no bundle yet)
  list.value = (l?.entries ?? []).filter((e) => !e.d && e.n.toLowerCase().endsWith(SUFFIX)).sort((a, b) => b.n.localeCompare(a.n));
}
async function look() {
  const j = await api.json<Job>("/bundle/status");
  const before = was;
  was = job.value && job.value.job === j.job ? job.value.phase : "";
  job.value = j;
  if (j.phase === "READY") plan.value ??= await api.json<Plan>("/bundle/plan");
  else plan.value = null;
  if (j.phase === was || (!before && !was)) return;     // (not what ended before the page was opened)
  if (j.phase === "DONE") say(j.msg), void load();
  else if (j.phase === "FAILED") say(j.msg, true);
}
async function poll() {
  clearTimeout(timer);
  if (paired.value) await look().catch(() => undefined);
  if (!gone) timer = setTimeout(poll, running(job.value) ? 1000 : 4000);
}
async function start(what: string, form: Record<string, string | number> = {}) {
  msg.value = "";
  const j = await api.post<Job>(`/bundle/${what}`, form).catch((e): Partial<Job> => ({ ok: false, error: (e as Error).message }));
  if (!j.ok) return say(j.error ?? "refused", true);
  plan.value = null, job.value = j as Job, was = "";
  void poll();
}
const verify = (name: string) => start("verify", { path: `/Bundles/${name}` });

async function download(e: FsEntry) {
  busy.value = `${e.n}: 0 %`;
  try {
    saveBlob(await fs.get(`/Bundles/${e.n}`, e.s, (n) => (busy.value = `${e.n}: ${Math.floor((100 * n) / e.s)} %`)), e.n);
  } catch (x) {
    say(`${e.n}: ${(x as Error).message}`, true);
  }
  busy.value = "";
}
async function remove(e: FsEntry) {
  if (!(await confirmAsk({ title: "Delete a bundle", body: `Delete ${e.n} from the card?`, yes: "Delete", danger: true }))) return;
  const r = await fs.del(`/Bundles/${e.n}`);
  say(r.ok ? `${e.n} deleted` : r.msg, !r.ok);
  void load();
}
async function upload(ev: Event) {
  const input = ev.target as HTMLInputElement, f = input.files?.[0];
  if (!f) return;
  const name = f.name;
  if (!name.toLowerCase().endsWith(SUFFIX)) say(`${name} is not a bundle: their names end in ${SUFFIX}`, true);
  else if (!list.value.some((e) => e.n.toLowerCase() === name.toLowerCase()) || (await confirmAsk({ title: "Replace a bundle", body: `The card has a ${name}. Replace it?`, yes: "Replace", danger: true }))) {
    busy.value = `${name}: 0 %`;
    try {
      await uploadFile(api, f, `/Bundles/${name}`, (p) => (busy.value = `${name}: ${p.text}`));
      await load();
      await verify(name);
    } catch (x) {
      say(`${name}: ${(x as Error).message.replace(/^\d{3} /, "")}`, true);
    }
    busy.value = "";
  }
  input.value = "";
}
onMounted(() => { void load(); void poll(); });
onUnmounted(() => { gone = true; clearTimeout(timer); });
watch(paired, (p) => { if (p) { void load(); void poll(); } });
</script>

<template>
  <Card label="Bundles">
    <p v-if="!paired">Bundles need the pairing.</p>
    <template v-else>
      <p>A bundle is one file with a project's patterns, LFOs, scenes, songs, samples, wavetables, instruments, presets and user slots, to keep or to give to another Sidecar.</p>
      <p class="small">{{ NOT_YET }}</p>
      <div class="acts">
        <button type="button" :disabled="!!at || !!busy" @click="start('export', { epoch: Math.floor(Date.now() / 1000), takes: takes ? 1 : 0 })">Export the loaded project</button>
        <label class="btn" :class="{ off: !!at || !!busy }">Import from this computer<input type="file" accept=".zip" class="visually-hidden" :disabled="!!at || !!busy" @change="upload" /></label>
        <label class="check"><input v-model="takes" type="checkbox" /> With the sampler's takes that the project does not use</label>
      </div>
      <div v-if="at" class="job" role="status">
        <span>{{ progress(at) }}</span>
        <progress :value="at.done" :max="at.total || 1" aria-label="Bundle job" />
        <button type="button" @click="start('cancel')">Cancel</button>
      </div>
      <p v-if="busy" role="status">{{ busy }}</p>
      <section v-if="plan" class="plan" aria-label="Import">
        <h3>Import {{ plan.bundle.replace("/Bundles/", "") }}?</h3>
        <ul><li v-for="l in lines" :key="l.text" :class="{ warm: l.warn }">{{ l.text }}</li></ul>
        <p class="small">Save the project on the Rytm to keep the import. To take it back, load the project again without saving.</p>
        <div class="acts">
          <button type="button" @click="start('import')">Import into {{ plan.into }}</button>
          <button type="button" @click="start('cancel')">Leave it</button>
        </div>
      </section>
      <p v-if="msg" role="status" :class="{ warm: bad }">{{ msg }}</p>

      <span class="label">On the card</span>
      <ul class="list" aria-label="Bundles on the card">
        <li v-for="b in list" :key="b.n">
          <span class="name">{{ b.n }}</span><span class="small">{{ hb(b.s) }}</span>
          <button type="button" :disabled="!!at || !!busy" @click="verify(b.n)">Import</button>
          <button type="button" :disabled="!!busy" @click="download(b)">Download</button>
          <button type="button" class="danger" :disabled="!!at" @click="remove(b)">Delete</button>
        </li>
        <li v-if="!list.length" class="small">None yet.</li>
      </ul>
    </template>
  </Card>
</template>

<style scoped>
.acts, .job { display: flex; flex-wrap: wrap; align-items: center; gap: 0.5rem 1rem; }
.btn { display: inline-flex; align-items: center; min-height: var(--target); padding: 0.5rem 0.875rem; border: var(--control-border-width) solid var(--control-border); border-radius: var(--radius-control); cursor: pointer; }
.check { display: inline-flex; align-items: center; gap: 0.5rem; min-height: var(--target); }
.btn:focus-within { outline: 3px solid var(--focus); outline-offset: 2px; }
.btn.off { opacity: 0.5; cursor: default; }
.plan { border: 1px solid var(--accent); border-radius: var(--radius-control); padding: 0.75rem 1rem; display: flex; flex-direction: column; gap: 0.5rem; }
.plan h3 { margin: 0; font-size: 1rem; overflow-wrap: anywhere; }
.plan ul { margin: 0; padding-left: 1.25rem; display: flex; flex-direction: column; gap: 0.25rem; }
.list { list-style: none; margin: 0; padding: 0; display: flex; flex-direction: column; gap: 0.25rem; }
.list li { display: flex; flex-wrap: wrap; align-items: center; gap: 0.25rem 0.75rem; border-bottom: 1px solid var(--border); padding: 0.25rem 0; }
.name { flex: 1 1 10rem; overflow-wrap: anywhere; }
.danger { border-color: var(--warm); color: var(--warm); }
progress { width: 10rem; accent-color: var(--accent); }
</style>

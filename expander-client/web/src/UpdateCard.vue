<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Settings › Update: the Expander's own software (expander-runtime docs/WEB.md, "Pi update"). One boot file, picked here,
     checked by the runtime and started on trial; the runtime keeps it or goes back by itself, and this card follows.
     Sidecar's own parts come with the mod on the Rytm. Below it, the report of a boot that crashed. -->
<script setup lang="ts">
import { computed, onUnmounted, ref, shallowRef } from "vue";
import Card from "../ui/Card.vue";
import { confirmAsk } from "../lib/confirm";
import { maskSecrets } from "../lib/prevboot";
import Covered from "./Covered.vue";
import { host, runtime } from "./app";
import { saveText } from "./save";
import { words } from "./settings";
import type { Update } from "./xrt";

const up = shallowRef<Update | null>(null);
const file = shallowRef<File | null>(null);
const input = ref<HTMLInputElement | null>(null);
const msg = ref(""), bad = ref(false), sending = ref(false);
const boot = computed(() => (up.value?.board === 5 ? "kernel_2712.img" : "engine.img"));
const under = computed(() => !!up.value && ["checking", "trying", "keeping"].includes(up.value.state));
const state = computed(() => {
  const u = up.value;
  if (!u) return "";
  switch (u.state) {
    case "checking": return "Checking the file. The Expander restarts by itself when it is good.";
    case "trying": case "keeping":
      return u.trial ? `Version ${u.to} is on trial${u.kept_in_s ? `. It is kept in ${u.kept_in_s} s` : ""}. Leave the Expander on.` : `Restarting into version ${u.to}, on trial.`;
    case "done": return `Updated from ${u.from} to ${u.to}.`;
    case "reverted": return `Version ${u.to} was undone${u.why ? `: ${u.why}` : ""}. The version before it runs.`;
    case "failed": return `Not updated: ${u.why}`;
  }
  return "";
});

let timer: ReturnType<typeof setTimeout> | undefined, gone = false;
async function look() {
  // it restarts in the middle of an update: no answer then is not an error
  if (host.page && host.granted("update") && !sending.value) up.value = await host.page.update().catch(() => up.value);
  if (!gone) timer = setTimeout(look, 2000);
}
void look();
onUnmounted(() => { gone = true; clearTimeout(timer); });

function pick(e: Event) {
  file.value = (e.target as HTMLInputElement).files?.[0] ?? null;
  msg.value = "";
}
async function install() {
  const f = file.value;
  if (!f || !host.page) return;
  if (!(await confirmAsk({ title: "Update the Expander", body: `${f.name} is sent to the Expander, which checks it and restarts into it on trial. The sound stops for about a minute. If it does not start, the version that runs now comes back by itself.`, yes: "Update and restart" }))) return;
  sending.value = true;
  bad.value = false;
  msg.value = "Sending the file…";
  try {
    await host.page.update(f);
    msg.value = "";
    file.value = null;
    if (input.value) input.value.value = "";
  } catch (e) {
    msg.value = words(e);
    bad.value = true;
  } finally {
    sending.value = false;
  }
}

const crash = computed(() => (runtime.value.prevboot?.end === "crash" ? runtime.value.prevboot : null));
const crashMsg = ref("");
async function saveCrash() {
  const c = crash.value;
  if (!c) return;
  crashMsg.value = "";
  try {
    const t = await host.logTail(c.log);
    if (t === null) crashMsg.value = "That log is no longer on the card.";
    else saveText("expander-crash.txt", maskSecrets(`why: ${c.why || "unknown"}\nreset_status: ${c.reset_status}\n\n${t}`));
  } catch (e) {
    crashMsg.value = words(e);
  }
}
</script>

<template>
  <Card label="Update">
    <Covered grant="update">
      <p v-if="up">The Expander (Raspberry Pi {{ up.board }}) runs version {{ up.commit }}.</p>
      <p v-if="state" role="status" :class="{ warm: up?.state === 'reverted' || up?.state === 'failed' }">{{ state }}</p>
      <form class="join" @submit.prevent="install">
        <label class="f"><span>New version (<code>{{ boot }}</code>)</span><input ref="input" type="file" accept=".img" :disabled="sending || under" @change="pick" /></label>
        <button type="submit" :disabled="!file || sending || under">Update and restart</button>
      </form>
      <p v-if="msg" role="status" :class="{ warm: bad }">{{ msg }}</p>
      <p class="small">This is the Expander's own software. Sidecar's sounds and this page come with the mod on the Rytm.</p>
    </Covered>
    <Covered v-if="crash" grant="logs">
      <p class="warm">The Expander crashed the time before this<template v-if="crash.why">: {{ crash.why }}</template>.</p>
      <button type="button" class="own" @click="saveCrash">Save the crash report</button>
      <p v-if="crashMsg" role="status" class="warm">{{ crashMsg }}</p>
    </Covered>
  </Card>
</template>

<style scoped>
.own { align-self: flex-start; }
.join { display: flex; flex-direction: column; align-items: flex-start; gap: 0.75rem; }
.f { display: flex; flex-direction: column; gap: 0.25rem; }
</style>

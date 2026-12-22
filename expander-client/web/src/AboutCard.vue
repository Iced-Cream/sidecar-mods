<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Settings › About: the versions, where the page is, and this start's log as a file for a report. -->
<script setup lang="ts">
import { computed, ref } from "vue";
import Card from "../ui/Card.vue";
import { WEB_BUILD, buildText } from "../lib/build";
import { maskSecrets } from "../lib/prevboot";
import { uptimeText } from "../lib/status";
import Covered from "./Covered.vue";
import { host, runtime, services } from "./app";
import { kernelFields } from "./runtime";
import { saveText } from "./save";
import { words } from "./settings";

const rows = computed(() => {
  const r = runtime.value, names = (r.network?.names ?? []).filter((n) => n.state === "ours").map((n) => `${n.name}.local`);
  return [
    ["This page", `Sidecar ${buildText(WEB_BUILD)}`],
    ["Expander", [r.version, kernelFields(r.kernel).commit].filter(Boolean).join(", commit ")],
    ["Address", [location.host, ...names.filter((n) => n !== location.host)].join(", ")],
    ["Running for", r.uptime_ms === undefined ? "" : uptimeText(r.uptime_ms / 1000)],
    ["Parts that answer", services.value.map((s) => s.name).join(", ") || "none"],
  ].filter(([, v]) => v);
});
const msg = ref("");
async function save() {
  msg.value = "";
  try {
    const t = runtime.value.log ? await host.logTail(runtime.value.log) : null;
    if (t === null) msg.value = "There is no log: the Expander has no card.";
    else saveText("expander-log.txt", maskSecrets(t));
  } catch (e) {
    msg.value = words(e);
  }
}
</script>

<template>
  <Card label="About" tone="plain">
    <dl class="kv">
      <template v-for="[k, v] in rows" :key="k"><dt class="label">{{ k }}</dt><dd>{{ v }}</dd></template>
    </dl>
    <Covered grant="logs">
      <button type="button" class="own" @click="save">Save the log</button>
      <p class="small">Send this file when you report a problem. Save it before a restart.</p>
      <p v-if="msg" role="status" class="warm">{{ msg }}</p>
    </Covered>
  </Card>
</template>

<style scoped>
.own { align-self: flex-start; }
.kv { display: grid; grid-template-columns: max-content 1fr; gap: 0.25rem 1rem; margin: 0; align-items: baseline; }
.kv dd { margin: 0; overflow-wrap: anywhere; }
</style>

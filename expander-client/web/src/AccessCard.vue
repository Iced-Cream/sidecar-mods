<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Settings › Access: this browser's pairing. The others are listed and revoked with the Expander's key only. -->
<script setup lang="ts">
import { computed } from "vue";
import Card from "../ui/Card.vue";
import { confirmAsk } from "../lib/confirm";
import { useSidecar } from "../lib/useSidecar";
import Covered from "./Covered.vue";
import { about, host } from "./app";

const { client } = useSidecar();
const WHAT: Record<string, string> = { status: "see the status", logs: "read the logs", settings: "change the settings", update: "update the Expander", library: "change the library" };
const may = computed(() => (about.value?.grants ?? []).map((g) => WHAT[g] ?? g));

async function forget() {
  if (!(await confirmAsk({ title: "Forget this browser", body: "It needs a new pairing code to change anything again.", yes: "Forget it", danger: true }))) return;
  await host.leave();
  await client.authenticate().catch(() => false);
}
</script>

<template>
  <Card label="Access">
    <Covered>
      <p>This browser is paired. It can use Sidecar's page<template v-if="may.length">, and may {{ may.join(", ") }}</template>.</p>
      <button type="button" class="own" @click="forget">Forget this browser</button>
    </Covered>
    <p class="small">
      The computer with the Expander's key lists every paired browser (<code>python tools/xrt.py pages</code>) and forgets one
      (<code>python tools/xrt.py unpair Sidecar TOKEN</code>).
    </p>
  </Card>
</template>

<style scoped>
.own { align-self: flex-start; }
</style>

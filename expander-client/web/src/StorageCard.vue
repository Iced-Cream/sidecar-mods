<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Settings › Storage: the Expander's card, as far as the runtime counts it (expander-runtime docs/CARD.md), its free room and its
     speed test (../../services/library/sdtest.h). Upstream's card has USB drives to eject besides, which the Expander does not take. -->
<script setup lang="ts">
import { computed, ref } from "vue";
import Card from "../ui/Card.vue";
import Covered from "./Covered.vue";
import { runtime } from "./app";
import { useSidecar } from "../lib/useSidecar";
import { confirmAsk } from "../lib/confirm";

const size = (n: number) => (n >= 2 ** 30 ? `${(n / 2 ** 30).toFixed(1)} GB` : n >= 2 ** 20 ? `${(n / 2 ** 20).toFixed(1)} MB` : `${Math.ceil(n / 1024)} KB`);
const card = computed(() => runtime.value.card);
const library = computed(() => runtime.value.library as Record<string, number> | null | undefined);
const errors = computed(() => (card.value ? card.value.op_errors + card.value.save_errors : 0));

const { status, cmd, paired } = useSidecar();
const st = computed(() => (status.value ?? {}) as Record<string, any>);
const room = computed(() => st.value.sd as { freeMB: number; totalMB: number } | undefined);
const test = computed(() => st.value.sdtest as Record<string, any> | undefined);
const gb = (mb: number) => (mb / 1024).toFixed(1);
const msg = ref("");
async function start() {
  if (await confirmAsk({ title: "SD card speed test", body: "About a minute of writes and reads on the card. Not while you play or record.", yes: "Run the test" })) await run("sdtest=start!");
}
async function run(c: string) {
  msg.value = "";
  try {
    await cmd(c);
  } catch (e) {
    msg.value = (e as Error).message;
  }
}
</script>

<template>
  <Card label="Storage">
    <Covered grant="status">
      <p v-if="!card">There is no card in the Expander, so nothing is kept on it.</p>
      <template v-else>
        <p v-if="room"><b>SD</b> · <span class="num">{{ gb(room.freeMB) }}</span> of {{ gb(room.totalMB) }} GB free</p>
        <p>Mods keep {{ size(card.used) }} on the card, of the {{ size(card.granted) }} set aside for them.</p>
        <p v-if="library">The library holds {{ library.files }} file{{ library.files === 1 ? "" : "s" }}, {{ size(library.bytes) }}.</p>
        <p v-if="errors" class="warm">{{ errors }} operation{{ errors === 1 ? "" : "s" }} on the card failed since the Expander started. Copy what you want to keep, and try another card.</p>
      </template>
    </Covered>
    <div v-if="test">
      <span class="label">SD card speed</span>
      <p v-if="test.state === 'running'" role="status">Testing… {{ test.phase }} <span class="num">{{ test.progress }}</span> %</p>
      <p v-else-if="test.have">
        {{ test.verdict }} · write <span class="num">{{ test.writeMBps }}</span> MB/s · read <span class="num">{{ test.readMBps }}</span> MB/s
        · random <span class="num">{{ test.rand32Iops }}</span> IOPS (p99 {{ test.rand32P99Ms }} ms)
      </p>
      <p v-else class="small">Not measured yet.</p>
      <p v-if="test.state === 'failed'" class="small warm">The last test failed: {{ test.phase }}</p>
      <button type="button" :disabled="!paired || test.state === 'running'" @click="start">Test the card</button>
      <button v-if="test.state === 'running'" type="button" @click="run('sdtest=cancel')">Cancel</button>
    </div>
    <p v-if="msg" class="small warm" role="status">{{ msg }}</p>
  </Card>
</template>

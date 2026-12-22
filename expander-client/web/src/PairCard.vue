<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- PairCard.vue - pairing this browser with the code on the Rytm (expander-runtime docs/WEB.md, "Pairing by code"). The
     runtime says whether codes are allowed at all and whether one is shown now, so the card says which step is next. -->
<script setup lang="ts">
import { onUnmounted, ref, shallowRef } from "vue";
import Card from "../ui/Card.vue";
import { useSidecar } from "../lib/useSidecar";
import { host } from "./app";
import { words } from "./settings";
import type { Codes } from "./xrt";

defineProps<{ box: string }>();
const { pair } = useSidecar();
const codes = shallowRef<Codes | null>(null);
const code = ref("");
const msg = ref("");
const busy = ref(false);

let timer: ReturnType<typeof setTimeout> | undefined, gone = false;
async function look() {
  codes.value = await host.codes().catch(() => codes.value);
  if (!gone) timer = setTimeout(look, 3000);
}
void look();
onUnmounted(() => { gone = true; clearTimeout(timer); });

async function send() {
  busy.value = true;
  msg.value = "";
  try {
    await pair(code.value);
  } catch (e) {
    msg.value = words(e);
  } finally {
    code.value = "";
    busy.value = false;
  }
}
</script>

<template>
  <Card label="Pair this browser" tone="warm">
    <template v-if="codes?.by_code === false">
      <p>Pairing by a code is not allowed on this Expander yet. Allow it once, on the computer with the Expander's key:</p>
      <code>python tools/xrt.py allow Sidecar --grant status,logs,settings,update,library</code>
      <p class="small">Or make a link for this browser only: <code>python tools/xrt.py pair Sidecar --grant status,logs,settings</code></p>
    </template>
    <template v-else>
      <p v-if="codes?.shown">Type the code that the {{ box }} shows. It pairs one browser and lasts two minutes.</p>
      <p v-else>Changes need a pairing. Ask for a pairing code on Sidecar's page on the {{ box }}, then type it here.</p>
      <form class="row" @submit.prevent="send">
        <label for="code">Pairing code</label>
        <input id="code" v-model="code" inputmode="numeric" autocomplete="off" maxlength="9" />
        <button type="submit" :disabled="busy || code.replace(/\s/g, '').length !== 8">Pair</button>
      </form>
    </template>
    <p v-if="msg" role="status" class="warm">{{ msg }}</p>
  </Card>
</template>

<style scoped>
.row { display: flex; flex-wrap: wrap; align-items: center; gap: 0.5rem; }
code { overflow-wrap: anywhere; }
</style>

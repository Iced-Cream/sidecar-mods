<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Settings › Wi-Fi. The runtime does not look for networks, so the name is typed. The password goes sealed (sign.js) and
     its field is emptied at once. A change is tried at the next restart and undone by the runtime when it fails. -->
<script setup lang="ts">
import { computed, ref, watch } from "vue";
import Card from "../ui/Card.vue";
import Segmented from "../ui/Segmented.vue";
import { checkJoin } from "../lib/wifi";
import Covered from "./Covered.vue";
import Restart from "./Restart.vue";
import { runtime } from "./app";
import { useSettings } from "./settings";

const { stored, busy, wifi, msg, bad } = useSettings();
const w = computed(() => stored.value?.wifi);
const VIA: Record<string, string> = { wifi: "Wi-Fi", ethernet: "Ethernet", usb: "USB-C" };
const via = computed(() => { const v = runtime.value.network?.via ?? ""; return VIA[v] ?? v; });
const CHANGE: Record<string, string> = {
  waiting: "This network is tried at the next restart. If it cannot be joined within 90 seconds, the last one that worked comes back.",
  trying: "Trying this network now.",
  failed: "The last change could not be joined, so the settings before it are back.",
};

const ssid = ref(""), country = ref(""), password = ref(""), open = ref(false), show = ref(false);
watch(w, (n) => { if (n) { ssid.value = n.ssid; country.value = n.country; open.value = n.open; } }, { immediate: true });
const same = computed(() => !!w.value?.has_password && ssid.value === w.value.ssid);

async function save() {
  const pass = open.value ? "" : password.value;
  password.value = "";
  const keep = same.value && !open.value && !pass;       // the kept password goes with the same name
  const wrong = keep ? null : checkJoin(ssid.value, pass, open.value);
  if (wrong) { msg.value = wrong; bad.value = true; return; }
  await wifi({ on: "1", ssid: ssid.value, open: open.value ? "1" : "0", country: country.value.toUpperCase() }, keep || open.value ? undefined : pass);
}
</script>

<template>
  <Card label="Wi-Fi">
    <Covered grant="settings">
      <p v-if="runtime.network">
        <template v-if="runtime.network.up">Connected through <b>{{ via }}</b>.</template>
        <template v-else>Not connected.</template>
      </p>
      <template v-if="w">
        <Segmented label="Wi-Fi" :options="[{ value: true, text: 'On' }, { value: false, text: 'Off' }]" :model-value="w.on" :disabled="busy || (!w.on && !w.ssid)" @update:model-value="(on: boolean) => wifi({ on: on ? '1' : '0' })" />
        <p v-if="CHANGE[w.change]" role="status" :class="{ warm: w.change === 'failed' }">{{ CHANGE[w.change] }}</p>
        <form class="join" @submit.prevent="save">
          <div class="f"><label for="wf-ssid">Network name</label><input id="wf-ssid" v-model="ssid" autocomplete="off" maxlength="32" /></div>
          <label class="check"><input v-model="open" type="checkbox" /> Open network (no password)</label>
          <div v-if="!open" class="f">
            <label for="wf-psk">Password</label>
            <span class="row">
              <input id="wf-psk" v-model="password" :type="show ? 'text' : 'password'" autocomplete="off" maxlength="64" :placeholder="same ? 'kept' : ''" />
              <button type="button" :aria-pressed="show" aria-controls="wf-psk" @click="show = !show">{{ show ? "Hide password" : "Show password" }}</button>
            </span>
          </div>
          <div class="f"><label for="wf-cc">Country (two letters)</label><input id="wf-cc" v-model="country" class="cc" autocomplete="off" maxlength="2" /></div>
          <button type="submit" :disabled="busy || !ssid || country.length !== 2">Save</button>
        </form>
      </template>
      <Restart />
    </Covered>
  </Card>
</template>

<style scoped>
.row { display: flex; flex-wrap: wrap; align-items: center; gap: 0.5rem; }
.join { display: flex; flex-direction: column; align-items: flex-start; gap: 0.75rem; }
.f { display: flex; flex-direction: column; gap: 0.25rem; }
.cc { width: 5rem; text-transform: uppercase; }
.check { display: flex; flex-direction: row; align-items: center; gap: 0.5rem; min-height: var(--target); }
.check input { min-width: 1.25rem; min-height: 1.25rem; }
</style>

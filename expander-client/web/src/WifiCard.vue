<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Settings › Wi-Fi: the networks around, or a name typed (Other network), as upstream's card. The first scan starts as the
     section opens. The password goes sealed (sign.js) and
     its field is emptied at once. A change is tried at the next restart and undone by the runtime when it fails. -->
<script setup lang="ts">
import { computed, onMounted, onUnmounted, ref, watch } from "vue";
import Card from "../ui/Card.vue";
import Segmented from "../ui/Segmented.vue";
import { bars, checkJoin } from "../lib/wifi";
import { useSidecar } from "../lib/useSidecar";
import Covered from "./Covered.vue";
import Restart from "./Restart.vue";
import { host, runtime } from "./app";
import { useSettings, words } from "./settings";
import type { Network, Networks } from "./xrt";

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

// the networks around
const { paired } = useSidecar();
const near = ref<Networks | null>(null), scanMsg = ref(""), other = ref(false);
let timer: ReturnType<typeof setTimeout> | undefined, gone = false;
async function networks(method: "GET" | "PUT") {
  clearTimeout(timer);
  if (!host.page || gone) return;
  try {
    near.value = await (await host.page.call(method, "/api/settings/wifi/networks")).json() as Networks;
    scanMsg.value = "";
    if (near.value.scanning && !gone) timer = setTimeout(() => void networks("GET"), 1000);
  } catch (e) {
    scanMsg.value = words(e);
  }
}
async function first() {
  await networks("GET");
  if (near.value && !near.value.scans && !near.value.scanning) await networks("PUT");
}
onMounted(() => void first());
watch(paired, (p) => p && void first());
onUnmounted(() => { gone = true; clearTimeout(timer); });
// a list without the chosen name leaves it in the field of Other network
const listed = computed(() => !!near.value?.networks.some((n) => n.ssid === ssid.value));
const typed = computed(() => other.value || !listed.value);
function choose(n: Network) {
  other.value = false;
  ssid.value = n.ssid;
  open.value = !n.secured;
}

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
        <div class="row">
          <span class="label">Networks</span>
          <button type="button" :disabled="near?.scanning" @click="networks('PUT')">{{ near?.scanning ? "Scanning…" : "Scan again" }}</button>
          <span v-if="scanMsg" class="small" role="status">{{ scanMsg }}</span>
        </div>
        <ul class="nets" aria-label="Networks">
          <li v-for="n in near?.networks ?? []" :key="n.ssid">
            <button type="button" class="net" :aria-pressed="!typed && ssid === n.ssid" @click="choose(n)">
              <span v-if="!typed && ssid === n.ssid" aria-hidden="true">✓ </span>
              <span class="name">{{ n.ssid }}</span>
              <span class="small">{{ n.secured ? "secured" : "open" }} · {{ n.ch > 14 ? "5" : "2.4" }} GHz · signal {{ bars(n.rssi) }} of 4</span>
            </button>
          </li>
          <li>
            <button type="button" class="net" :aria-pressed="typed" @click="other = true">
              <span v-if="typed" aria-hidden="true">✓ </span>Other network…
            </button>
          </li>
        </ul>
        <form class="join" @submit.prevent="save">
          <div v-if="typed" class="f"><label for="wf-ssid">Network name</label><input id="wf-ssid" v-model="ssid" autocomplete="off" maxlength="32" /></div>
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
.nets { list-style: none; margin: 0; padding: 0; display: flex; flex-direction: column; gap: 0.375rem; }
.net { width: 100%; text-align: left; display: flex; flex-wrap: wrap; align-items: baseline; gap: 0.25rem 0.75rem; }
.net[aria-pressed="true"] { border: 2px solid var(--accent); background: var(--accent-tint); font-weight: 700; }
.name { flex: 1 1 8rem; }
.cc { width: 5rem; text-transform: uppercase; }
.check { display: flex; flex-direction: row; align-items: center; gap: 0.5rem; min-height: var(--target); }
.check input { min-width: 1.25rem; min-height: 1.25rem; }
</style>

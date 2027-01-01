<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Settings › Audio: IN L/R (../../services/library/fxin.h), the computer on USB-C and the Analog Four into the Rytm
     (../../services/library/outside.h). Upstream's card without what has nothing behind it here: MIDI notes, output and the FIFO. -->
<script setup lang="ts">
import { computed, ref } from "vue";
import Card from "../ui/Card.vue";
import Segmented from "../ui/Segmented.vue";
import SaveState from "../ui/SaveState.vue";
import { useSetting } from "../lib/pending";
import { useSidecar } from "../lib/useSidecar";
import { boxName } from "../lib/tiles";

const { status, cmd, paired } = useSidecar();
const st = computed(() => (status.value ?? {}) as Record<string, any>);
const box = computed(() => boxName(status.value));
const ON_OFF = [{ value: true, text: "On" }, { value: false, text: "Off" }];
const PAIRS = [{ value: 0, text: "Main" }, { value: 2, text: "Tracks 1, 2" }, { value: 4, text: "Tracks 3, 4" }, { value: 6, text: "Inputs" }];

const fxin = useSetting<number>(status, { read: () => st.value.fxin?.want, toCmd: (v) => `fxin=${v}`, send: cmd });
const mac = useSetting<boolean>(status, { read: () => (st.value.mac == null ? undefined : !!st.value.mac), toCmd: (v) => `mac=${v ? "on" : "off"}`, send: cmd });
const a4 = useSetting<boolean>(status, { read: () => st.value.a4?.on, toCmd: (v) => `a4=${v ? "on" : "off"}`, send: cmd });
const pair = useSetting<number>(status, { read: () => st.value.a4?.ch, toCmd: (v) => `a4ch=${v}`, send: cmd });
const level = useSetting<number>(status, { read: () => st.value.a4?.att, toCmd: (v) => `a4att=${v}`, send: cmd });
const down = ref<number | null>(null);
function setLevel() {
  if (typeof down.value === "number") void level.set(Math.round(down.value));
}
</script>

<template>
  <Card label="Audio">
    <div v-if="st.fxin" class="field">
      <span class="label">{{ box }} IN L/R</span>
      <Segmented label="IN L/R source" :options="[{ value: 0, text: 'Inputs' }, { value: 1, text: 'FX return' }]" :model-value="fxin.value.value ?? 0" :disabled="!paired" @update:model-value="fxin.set" />
      <SaveState :state="fxin.state.value" :msg="fxin.msg.value" />
      <p v-if="fxin.value.value === 1" class="small warm"><span aria-hidden="true">⚠ </span>Feedback: an FX return that goes back into the same FX howls.</p>
      <p class="small">The {{ box }} reports: {{ st.fxin.state }}.</p>
    </div>
    <div class="field">
      <span class="label">Computer audio (USB-C)</span>
      <Segmented label="Computer audio" :options="ON_OFF" :model-value="mac.value.value ?? false" :disabled="!paired || st.mac == null" @update:model-value="mac.set" />
      <SaveState :state="mac.state.value" :msg="mac.msg.value" />
      <p v-if="st.mac == null" class="small">Not in this USB-C mode.</p>
      <p v-else class="small">The computer's OUT 1 to 12 play into the Rytm: Main, Main FX, then its eight voices. It can always record the Rytm's Main, voices and inputs on IN 1 to 12. On again at each start.</p>
    </div>
    <div class="field">
      <span class="label">Analog Four into the Rytm</span>
      <Segmented label="Analog Four into the Rytm" :options="ON_OFF" :model-value="a4.value.value ?? false" :disabled="!paired || !st.a4" @update:model-value="a4.set" />
      <SaveState :state="a4.state.value" :msg="a4.msg.value" />
      <p class="small">An Analog Four on the same Expander plays on PRE, in front of the Rytm's effects.</p>
    </div>
    <template v-if="a4.value.value">
      <div class="field">
        <span class="label">From the Analog Four</span>
        <Segmented label="From the Analog Four" :options="PAIRS" :model-value="pair.value.value ?? 0" :disabled="!paired" @update:model-value="pair.set" />
        <SaveState :state="pair.state.value" :msg="pair.msg.value" />
      </div>
      <form class="field" @submit.prevent="setLevel">
        <label for="a4att" class="label">Level (dB down)</label>
        <div class="row">
          <input id="a4att" v-model.number="down" type="number" min="0" max="60" step="1" :placeholder="String(st.a4?.att ?? '')" inputmode="numeric" />
          <button type="submit" :disabled="!paired || typeof down !== 'number'">Set</button>
          <span class="small">now <span class="num">{{ level.value.value ?? "–" }}</span></span>
        </div>
        <SaveState :state="level.state.value" :msg="level.msg.value" />
      </form>
    </template>
  </Card>
</template>

<style scoped>
.field { display: flex; flex-direction: column; gap: 0.375rem; align-items: flex-start; }
.row { display: flex; flex-wrap: wrap; align-items: center; gap: 0.5rem; }
input[type="number"] { width: 7rem; }
</style>

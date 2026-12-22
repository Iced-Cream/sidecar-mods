<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Restart.vue - under a card's settings: how the last change went, and the restart that puts it in use. -->
<script setup lang="ts">
import { onMounted, watch } from "vue";
import { useSidecar } from "../lib/useSidecar";
import { useSettings } from "./settings";

const { paired } = useSidecar();
const { stored, msg, bad, busy, load, restart } = useSettings();
onMounted(() => { msg.value = ""; void load(); });
watch(paired, (p) => p && void load());          // back after the restart: what is stored now
</script>

<template>
  <div class="restart">
    <p v-if="msg" role="status" :class="{ warm: bad }">{{ msg }}</p>
    <p v-if="stored?.needs_restart">Changes take effect at the next restart.</p>
    <button type="button" :disabled="busy" @click="restart">Restart the Expander</button>
  </div>
</template>

<style scoped>
.restart { display: flex; flex-direction: column; align-items: flex-start; gap: 0.5rem; }
p { margin: 0; }
</style>

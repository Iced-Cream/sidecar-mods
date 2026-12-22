<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Covered.vue - what a card shows needs this browser paired, with a grant: the slot when it is, else what to do. -->
<script setup lang="ts">
import { computed } from "vue";
import { useSidecar } from "../lib/useSidecar";
import { about } from "./app";
import type { GrantName } from "./host";

const props = defineProps<{ grant?: GrantName }>();
const { paired } = useSidecar();
const missing = computed(() => (props.grant && !about.value?.grants.includes(props.grant) ? props.grant : ""));
</script>

<template>
  <p v-if="!paired">Pair this browser first (<router-link to="/">Home</router-link>).</p>
  <p v-else-if="missing">
    This browser's pairing does not cover this. On the computer with the Expander's key, allow it, then pair this browser again:
    <code>python tools/xrt.py allow Sidecar --grant status,logs,settings,update,library</code>
  </p>
  <slot v-else />
</template>

<style scoped>
code { display: block; margin-top: 0.5rem; overflow-wrap: anywhere; }
a { color: var(--accent); }
</style>

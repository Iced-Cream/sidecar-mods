<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Settings › Storage: the Expander's card, as far as the runtime counts it (expander-runtime docs/CARD.md). -->
<script setup lang="ts">
import { computed } from "vue";
import Card from "../ui/Card.vue";
import Covered from "./Covered.vue";
import { runtime } from "./app";

const size = (n: number) => (n >= 2 ** 30 ? `${(n / 2 ** 30).toFixed(1)} GB` : n >= 2 ** 20 ? `${(n / 2 ** 20).toFixed(1)} MB` : `${Math.ceil(n / 1024)} KB`);
const card = computed(() => runtime.value.card);
const library = computed(() => runtime.value.library as Record<string, number> | null | undefined);
const errors = computed(() => (card.value ? card.value.op_errors + card.value.save_errors : 0));
</script>

<template>
  <Card label="Storage">
    <Covered grant="status">
      <p v-if="!card">There is no card in the Expander, so nothing is kept on it.</p>
      <template v-else>
        <p>Mods keep {{ size(card.used) }} on the card, of the {{ size(card.granted) }} set aside for them.</p>
        <p v-if="library">The library holds {{ library.files }} file{{ library.files === 1 ? "" : "s" }}, {{ size(library.bytes) }}.</p>
        <p v-if="errors" class="warm">{{ errors }} operation{{ errors === 1 ? "" : "s" }} on the card failed since the Expander started. Copy what you want to keep, and try another card.</p>
      </template>
    </Covered>
  </Card>
</template>

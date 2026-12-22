<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Settings › Expander: the Pi's temperature and clock, and its restart. -->
<script setup lang="ts">
import Card from "../ui/Card.vue";
import Segmented from "../ui/Segmented.vue";
import Covered from "./Covered.vue";
import Restart from "./Restart.vue";
import { runtime } from "./app";
import { useSettings } from "./settings";

const { stored, busy, save } = useSettings();
const CLOCKS = [{ value: 0, text: "Full" }, { value: 1200, text: "1200 MHz" }, { value: 1000, text: "1000 MHz" }];
</script>

<template>
  <Card label="Expander">
    <Covered grant="settings">
      <p v-if="runtime.temp" :class="{ warm: runtime.temp.warning }">
        {{ runtime.temp.now }} °C now, {{ runtime.temp.peak }} °C at most since it started<template v-if="runtime.temp.warning">. That is hot: give it air, or lower the clock</template>.
      </p>
      <p v-if="runtime.cpu">
        The processor runs at {{ runtime.cpu.mhz }} MHz<template v-if="runtime.cpu.lowered">, lowered because of the heat</template><template v-else-if="runtime.cpu.asked_mhz < runtime.cpu.full_mhz">, of {{ runtime.cpu.full_mhz }}</template>.
      </p>
      <span class="label">Processor clock</span>
      <Segmented label="Processor clock" :options="CLOCKS" :model-value="stored?.cpu_mhz ?? 0" :disabled="busy || !stored" @update:model-value="(v: number) => save({ cpu_mhz: String(v) })" />
      <p class="small">A lower clock runs cooler, for an Expander in a closed case. Fewer voices fit.</p>
      <Restart />
    </Covered>
  </Card>
</template>

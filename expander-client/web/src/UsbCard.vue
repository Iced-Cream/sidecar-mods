<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Settings › USB-C mode: the Expander's own device (class compliant) or the box itself (Overbridge), as upstream's card. The
     mode is the runtime's setting (expander-runtime docs/WEB.md, "Settings"), so a change takes the Expander's restart. -->
<script setup lang="ts">
import { computed } from "vue";
import Card from "../ui/Card.vue";
import Segmented from "../ui/Segmented.vue";
import { confirmAsk } from "../lib/confirm";
import { boxName } from "../lib/tiles";
import { useSidecar } from "../lib/useSidecar";
import Covered from "./Covered.vue";
import Restart from "./Restart.vue";
import { runtime } from "./app";
import { kernelFields, usbMode } from "./runtime";
import { useSettings } from "./settings";

const { status } = useSidecar();
const { stored, busy, save } = useSettings();
const box = computed(() => boxName(status.value));
const kernel = computed(() => kernelFields(runtime.value.kernel));
const mode = computed(() => usbMode(stored.value?.usb_c, kernel.value.usbc));
const overCable = computed(() => runtime.value.network?.via === "usb");
const SHOWN: Record<string, string> = { device: "the Expander's own device", mirror: "the box itself", both: "the Expander's own device, or the box itself while one is on", off: "nothing" };

async function pick(v: string) {
  if (v === "mirror") {
    const ok = await confirmAsk({
      title: "Overbridge mode",
      body: `The computer then talks to the ${box.value} itself through the Expander${kernel.value.os === "drop" ? "" : `, with nothing filtered: an OS update can reach the ${box.value} this way`}. There is no computer audio from Sidecar in this mode.${overCable.value ? " This page reaches the Expander over that USB-C cable, and its network goes too: to set it back, use Wi-Fi or Ethernet." : ""}`,
      yes: "Use Overbridge",
    });
    if (!ok) return;
  }
  await save({ usb_c: v });
}
</script>

<template>
  <Card label="USB-C mode">
    <Covered grant="settings">
      <Segmented label="USB-C mode" :options="[{ value: 'class', text: 'Class compliant' }, { value: 'mirror', text: 'Overbridge' }]" :model-value="mode ?? ''" :disabled="busy || !stored" @update:model-value="(v) => pick(String(v))" />
      <p v-if="SHOWN[kernel.usbc]">Now the computer sees {{ SHOWN[kernel.usbc] }}<template v-if="stored?.usb_c === 'cmdline'"> (from cmdline.txt usb=)</template>.</p>
      <p v-if="mode === 'mirror' && kernel.os !== 'drop'" class="small warm"><span aria-hidden="true">⚠ </span>Overbridge: the {{ box }}'s requests pass unfiltered, OS updates included.</p>
      <Restart />
    </Covered>
  </Card>
</template>

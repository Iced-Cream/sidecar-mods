#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copies the upstream code the expander client reuses as it is (port plan D2) from a sidecar-firmware checkout into
# expander-client/upstream/, then shows what changed against the copy in git, local edits included.
#   expander-client/tools/sync_upstream.sh SIDECAR_FIRMWARE_DIR
# The checkout must be at the commit UPSTREAM.md names (or a newer one you mean to take: update UPSTREAM.md with it).
#   upstream/engines/  the engine libraries as sidecar-firmware's core/engines/setup_engines.sh makes them (Plaits and
#                      stmlib, DaisySP, Juno, Sampler, MDKit), from the pinned third-party checkouts its scripts fetch
#   upstream/core/     the core files listed in CORE below, then the port's edits to them (upstream/patches/*.patch)
#   upstream/third_party/nam/  the files listed in NAM_FILES below, unchanged
#   upstream/sdk/rmp/, upstream/plugins/   the plugin SDK and the plugins listed in PLUGINS below, unchanged (../plugins)
#   upstream/third_party/mdkit/            mdkit's voices, for the mdkit plugin
#   upstream/web-next/, upstream/web/lfo.js, upstream/VERSION   the web page and what it reads beside it, then the
#                      port's edits to it (../web)
# Needs network the first time (the setup scripts clone eurorack, DaisySP and amy at pinned commits), and GNU sed
# (setup_engines.sh writes BSD's `sed -i ''`: a wrapper on PATH that drops the '' is made here).
set -euo pipefail
SF=$(cd "${1:?usage: sync_upstream.sh SIDECAR_FIRMWARE_DIR}" && pwd)
HERE=$(cd "$(dirname "$0")/.." && pwd)
DEST=$HERE/upstream
CORE=(
  machines.h
  platform.h
  md/md.h md/md.cpp
  engines/stream_voice.h
  simd.h
  wavetable/tables.h wavetable/tables.cpp
  seq/seq.h seq/clock.cpp seq/music.cpp seq/pattern.cpp seq/rng.h seq/xcmd.cpp
  arp/arp.h arp/arp.cpp poly.h inst_alloc.h inst_alloc.cpp
  midim/midim.h midim/midim.cpp
  mod/target.h
  chop/slicemap.h chop/slicemap.cpp
  sidecar_features.h ui/ui.h ui/canvas.cpp ui/widgets.h ui/widgets.cpp ui/page.h ui/page_keys.h ui/page_seq.cpp
  ui/fonts/font3x5.h ui/fonts/font5x7.h ui/fonts/LICENSE
  fx/insert.h fx/sat_fx.h fx/send_fx.h fx/cloudseed_fx.h fx/rings_fx.h fx/tape_fx.h fx/halo_fx.h fx/stutter_fx.h
  fx/knob_labels.h fx/limiter.h fx/THIRD_PARTY_LICENSES.txt
)
NAM=third_party/nam/embedded   # TONE3000's NAM A2-Lite engine (AMP): its Cortex-A76 build and its licence
NAM_FILES=(LICENSE NOTICE engines/cortex-a76/a2lite/nam_a2lite.c engines/cortex-a76/a2lite/nam_a2lite.h)
PLUGINS=(sc_acid sc_grain sc_metal sc_pluck sc_snare sc_wavepad nusaw vox hush1 raffo bp303 mdkit sophie modele mist
         ufx_bbd ufx_galactic ufx_nimbus ufx_phaser ufx_pingpong noiseplethora
         sine_test state_test fault_test v2_test api3_test)   # (these five are upstream's own tests)
MDKIT=(LICENSE NOTICE README.md VENDORED.md include src)   # what the mdkit plugin builds from (its Makefile: ../../third_party/mdkit)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
if sed --version >/dev/null 2>&1; then   # GNU sed: take BSD's `-i ''`
  cat > "$tmp/sed" <<'S'
#!/bin/bash
a=(); skip=0
for x in "$@"; do if [ "$skip" = 1 ]; then skip=0; [ -z "$x" ] && continue; fi; [ "$x" = -i ] && skip=1; a+=("$x"); done
exec /usr/bin/sed "${a[@]}"
S
  chmod +x "$tmp/sed"
  export PATH=$tmp:$PATH
fi
"$SF/core/engines/setup_engines.sh" "$tmp/engines" >/dev/null
rm -rf "$DEST/engines"
mkdir -p "$DEST"
cp -R "$tmp/engines" "$DEST/engines"
rm -rf "$DEST/web" "$DEST/web-next"
git -C "$SF" archive HEAD VERSION web/lfo.js web-next | tar -x -C "$DEST"
for f in "${CORE[@]}"; do
  [ -f "$SF/core/$f" ] || { echo "sync_upstream.sh: core/$f is not in $SF"; exit 1; }
  mkdir -p "$DEST/core/$(dirname "$f")"
  cp "$SF/core/$f" "$DEST/core/$f"
done
for f in "${NAM_FILES[@]}"; do
  [ -f "$SF/$NAM/$f" ] || { echo "sync_upstream.sh: $NAM/$f is not in $SF"; exit 1; }
  mkdir -p "$DEST/$NAM/$(dirname "$f")"
  cp "$SF/$NAM/$f" "$DEST/$NAM/$f"
done
rm -rf "$DEST/sdk" "$DEST/plugins" "$DEST/third_party/mdkit"
git -C "$SF" archive HEAD sdk/rmp "${PLUGINS[@]/#/plugins/}" "${MDKIT[@]/#/third_party/mdkit/}" | tar -x -C "$DEST"   # (tracked files only: no build output)
for p in "$DEST"/patches/*.patch; do patch -s -d "$DEST" -p1 < "$p"; done
echo "upstream at $(git -C "$SF" rev-parse --short HEAD); changes against the committed copy:"
git -C "$HERE" status --short -- upstream | head -50
git -C "$HERE" diff --stat -- upstream | tail -1

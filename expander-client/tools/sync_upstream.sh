#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copies the upstream code the expander client reuses as it is (port plan D2) from a sidecar-firmware checkout into
# expander-client/upstream/, then shows what changed against the copy in git, local edits included.
#   expander-client/tools/sync_upstream.sh SIDECAR_FIRMWARE_DIR
# The checkout must be at the commit UPSTREAM.md names (or a newer one you mean to take: update UPSTREAM.md with it).
#   upstream/engines/  the engine libraries as sidecar-firmware's core/engines/setup_engines.sh makes them (Plaits and
#                      stmlib, DaisySP, Juno, Sampler, MDKit), from the pinned third-party checkouts its scripts fetch
#   upstream/core/     the core files listed in CORE below, then the port's edits to them (upstream/patches/*.patch)
#   upstream/pi/ui/    the touchscreen app's pages (pi/ui: plain C on LVGL), unchanged, less its boot screen, Pi glue and
#                      remote; and its pattern editor (seq_touch: Play's), then the port's edit to that
#   upstream/pi/engine/spectrum.h   the web page's spectrum (Modulation's), unchanged
#   upstream/lvgl/     LVGL at the commit pi/ui/fetch-lvgl.sh pins: the sources the pages reach (LVGL below) and the headers
#                      those include with services/display/lv_conf.h (asked of gcc -MM)
#   upstream/teensy/libraries/RytmPlugins/src/   the user slots' map and resolver, the files listed in RMP below, unchanged
#   upstream/third_party/nam/  the files listed in NAM_FILES below, then patches/nam-part.patch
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
  sidecar_features.h ui/page_keys.h
  platform.h
  md/md.h md/md.cpp
  engines/stream_voice.h
  simd.h
  wavetable/tables.h wavetable/tables.cpp wavetable/wav_read.h wavetable/wt_make.h wavetable/wt_make.cpp
  seq/seq.h seq/clock.cpp seq/music.cpp seq/pattern.cpp seq/rng.h seq/xcmd.cpp
  seq/lockfill.h seq/lockfill.cpp seq/filltargets.h seq/filltargets.cpp lib/srclib.h seq/patwrite.h seq/patwrite.cpp seq/rytm_dump.h seq/rytm_dump.cpp
  arp/arp.h arp/arp.cpp poly.h inst_alloc.h inst_alloc.cpp
  midim/midim.h midim/midim.cpp
  song/song.h song/model.cpp song/json.cpp song/replay.cpp project_key.h project_key.cpp
  mod/target.h
  presets/md5.h
  rec/rec_names.h rec/rec_names.cpp rec/rec_wav.h
  samp/dsp.h samp/dsp.cpp samp/sampler.h samp/autosamp.h samp/sedit.h samp/sedit.cpp samp/sedit_dsp.h samp/sedit_dsp.cpp
  bundle/json.h bundle/json.cpp lib/sha256.h lib/sha256.cpp
  chop/slicemap.h chop/slicemap.cpp chop/chop.h chop/chop.cpp
  msamp/sfz.h msamp/sfz.cpp msamp/elmulti.h msamp/elmulti.cpp msamp/text.h
  sidecar_features.h ui/ui.h ui/canvas.cpp ui/widgets.h ui/widgets.cpp ui/page.h ui/page_keys.h ui/page_seq.cpp ui/page_song.cpp
  ui/page_fill.cpp ui/page_arp.cpp ui/page_poly.cpp ui/page_rec.cpp ui/page_menu.cpp ui/page_slots.cpp ui/page_lfo.cpp ui/page_morph.cpp ui/page_samp.cpp ui/page_auto.cpp ui/page_pool.cpp ui/page_project.cpp ui/page_chop.cpp ui/page_sedit.cpp ui/page_ins.cpp ui/page_mfx.cpp
  ui/pages.cpp ui/page_gfx.cpp ui/page_wave.cpp ui/page_wavegrain.cpp
  ui/fonts/font3x5.h ui/fonts/font5x7.h ui/fonts/LICENSE
  fx/insert.h fx/sat_fx.h fx/send_fx.h fx/cloudseed_fx.h fx/rings_fx.h fx/tape_fx.h fx/halo_fx.h fx/stutter_fx.h
  fx/knob_labels.h fx/limiter.h fx/THIRD_PARTY_LICENSES.txt
)
# src/*.c of LVGL, without the .c: what the pages' calls reach (a missing one is an undefined symbol when Display links)
LVGL=(
  core/lv_group core/lv_obj core/lv_obj_class core/lv_obj_draw core/lv_obj_event core/lv_obj_pos core/lv_obj_scroll
  core/lv_obj_style core/lv_obj_style_gen core/lv_obj_tree core/lv_refr display/lv_display
  draw/convert/lv_draw_buf_convert draw/lv_draw draw/lv_draw_arc draw/lv_draw_buf draw/lv_draw_image
  draw/lv_draw_label draw/lv_draw_line draw/lv_draw_mask draw/lv_draw_rect draw/lv_image_decoder
  draw/sw/blend/lv_draw_sw_blend draw/sw/blend/lv_draw_sw_blend_to_argb8888 draw/sw/blend/lv_draw_sw_blend_to_rgb565
  draw/sw/lv_draw_sw draw/sw/lv_draw_sw_arc draw/sw/lv_draw_sw_border draw/sw/lv_draw_sw_box_shadow
  draw/sw/lv_draw_sw_fill draw/sw/lv_draw_sw_grad draw/sw/lv_draw_sw_img draw/sw/lv_draw_sw_letter
  draw/sw/lv_draw_sw_line draw/sw/lv_draw_sw_mask draw/sw/lv_draw_sw_mask_rect draw/sw/lv_draw_sw_transform
  draw/sw/lv_draw_sw_triangle font/lv_font font/lv_font_fmt_txt indev/lv_indev indev/lv_indev_scroll
  layouts/lv_layout libs/bin_decoder/lv_bin_decoder lv_init misc/cache/class/lv_cache_lru_rb
  misc/cache/instance/lv_image_cache misc/cache/instance/lv_image_header_cache misc/cache/lv_cache
  misc/cache/lv_cache_entry misc/lv_anim misc/lv_anim_timeline misc/lv_area misc/lv_array misc/lv_async
  misc/lv_circle_buf misc/lv_color misc/lv_color_op misc/lv_event misc/lv_fs misc/lv_iter misc/lv_ll misc/lv_math
  misc/lv_palette misc/lv_rb misc/lv_style misc/lv_style_gen misc/lv_text misc/lv_timer misc/lv_utils osal/lv_os
  stdlib/builtin/lv_mem_core_builtin stdlib/builtin/lv_sprintf_builtin stdlib/builtin/lv_string_builtin
  stdlib/builtin/lv_tlsf stdlib/lv_mem themes/default/lv_theme_default themes/lv_theme tick/lv_tick
  widgets/label/lv_label
)
RMP=teensy/libraries/RytmPlugins/src   # which plugin a user slot plays (Library's user slots); its rmp_api.h reads sdk/rmp
RMP_FILES=(rmp_slots.h rmp_slots.cpp rmp_resolve.h rmp_resolve.cpp rmp_loader.h rmp_loader.cpp rmp_proto.h rmp_proto.cpp rmp_format.h
           rmp_manifest.h rmp_api.h rmp_presets.h rmp_presets.cpp)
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
rm -rf "$DEST/pi" "$DEST/lvgl"
mkdir -p "$DEST/pi/ui/fonts" "$DEST/pi/engine" "$DEST/lvgl"
cp "$SF/pi/engine/spectrum.h" "$DEST/pi/engine/"
cp "$SF"/pi/ui/*.[ch] "$SF/pi/ui/seq_touch.cpp" "$DEST/pi/ui/"
(cd "$DEST/pi/ui" && rm sidecar_splash.* sidecar_display.h display_hint.h dsi_rotate.h)
cp "$SF"/pi/ui/fonts/*.c "$SF/licenses/OFL-Arimo.txt" "$DEST/pi/ui/fonts/"
"$SF/pi/ui/fetch-lvgl.sh" "$tmp"
(cd "$tmp/lvgl-src"
 { printf '%s\n' LICENCE.txt "${LVGL[@]/%/.c}" | sed '/^LICENCE/!s,^,src/,'
   printf 'src/%s.c\n' "${LVGL[@]}" | cat - <(ls "$DEST"/pi/ui/*.c) |
     xargs gcc -MM -DLV_CONF_INCLUDE_SIMPLE -I"$HERE/services/display" -I. | tr -s ' \\' '\n' | grep '\.h$' |
     xargs realpath --relative-to=. | grep -v '^\.\.'
 } | sort -u | tar -cT - ) | tar -x -C "$DEST/lvgl"
for f in "${NAM_FILES[@]}"; do
  [ -f "$SF/$NAM/$f" ] || { echo "sync_upstream.sh: $NAM/$f is not in $SF"; exit 1; }
  mkdir -p "$DEST/$NAM/$(dirname "$f")"
  cp "$SF/$NAM/$f" "$DEST/$NAM/$f"
done
mkdir -p "$DEST/$RMP"
for f in "${RMP_FILES[@]}"; do
  [ -f "$SF/$RMP/$f" ] || { echo "sync_upstream.sh: $RMP/$f is not in $SF"; exit 1; }
  cp "$SF/$RMP/$f" "$DEST/$RMP/$f"
done
rm -rf "$DEST/sdk" "$DEST/plugins" "$DEST/third_party/mdkit"
git -C "$SF" archive HEAD sdk/rmp "${PLUGINS[@]/#/plugins/}" "${MDKIT[@]/#/third_party/mdkit/}" | tar -x -C "$DEST"   # (tracked files only: no build output)
for p in "$DEST"/patches/*.patch; do patch -s -d "$DEST" -p1 < "$p"; done
echo "upstream at $(git -C "$SF" rev-parse --short HEAD); changes against the committed copy:"
git -C "$HERE" status --short -- upstream | head -50
git -C "$HERE" diff --stat -- upstream | tail -1

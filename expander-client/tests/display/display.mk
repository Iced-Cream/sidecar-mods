# SPDX-License-Identifier: GPL-3.0-or-later
# tests/display/display.mk - builds the side-by-side run (README.md): upstream's screenshot program with its own pages
# and LVGL, all as its Makefile builds them, from a sidecar-firmware checkout at the commit upstream/UPSTREAM.md names.
#   make -f display.mk fetch                    LVGL and Circle's configuration of it, once (network)
#   make -f display.mk [CROSS=aarch64-linux-gnu-] OUT=<folder>
# `make test-display` in ../../services does all of it.
SIDECAR_FIRMWARE ?= ../../../../sidecar-firmware
EXPANDER_RUNTIME ?= ../../../../expander-runtime
SF := $(abspath $(SIDECAR_FIRMWARE))
RT := $(abspath $(EXPANDER_RUNTIME))
OUT ?= ../../services/build/host/twin
CROSS ?=
CC := $(CROSS)gcc
CXX := $(CROSS)g++
FETCH ?= $(OUT)/../../lvgl
LV := $(FETCH)/lvgl-src
ENG := ../../upstream/engines
OV := ../../services/build/rt
HERE := $(abspath .)
UI := $(SF)/pi/ui
CORE := $(SF)/core

# LVGL's configuration is Circle's own (addon/lvgl/lv_conf.h, 51.1.1), as upstream's build takes it: CIRCLE_LVCONF
CIRCLE_LVCONF ?= $(FETCH)/circle_lv_conf.h
F := -O2 -w -ffunction-sections -fdata-sections -D__key_t_defined -DLV_CONF_INCLUDE_SIMPLE -I$(OUT) -I$(LV) -I$(UI)
SEQ := -std=c++17 -DCORE_POLY=1 -DCORE_MSAMP=1 -DTEST -I$(CORE) -I$(CORE)/host -I$(SF)/teensy/libraries/RytmPlugins/src \
  -I$(SF)/sdk -I$(ENG)/Plaits -I$(ENG)/Juno -I$(ENG)/DaisySP -I$(ENG)/Sampler
RTF := -std=c11 -D_DEFAULT_SOURCE -I$(RT)/runtime -I$(OV)/blob -I$(RT)/platform -I$(RT)/platform/host -DPLAT_HOST_STEPPED

LV_C := $(shell cd $(LV) 2>/dev/null && find src -name '*.c' ! -path 'src/drivers/*' ! -path 'src/libs/freetype/*')
UI_C := $(filter-out %/sidecar_splash.c,$(wildcard $(UI)/*.c)) $(wildcard $(UI)/fonts/*.c) $(UI)/host/rytm_fake.c
CORE_CC := seq/pattern.cpp seq/music.cpp seq/xcmd.cpp seq/rytm_dump.cpp poly.cpp inst_alloc.cpp
OBJ := $(LV_C:%.c=$(OUT)/lv/%.o) $(patsubst $(SF)/%.c,$(OUT)/sf/%.o,$(UI_C)) $(CORE_CC:%.cpp=$(OUT)/core/%.o) \
  $(addprefix $(OUT)/,seq_touch.o seqdemo.o fuzz_blit.o allow_shim.o remote_srv.o rmt_proto.o rmt_views.o rmt_sha256.o \
  shot_twin.o twin.o feeds.o exb_read.o exb_load.o exb_names.o)

all: $(OUT)/shot_twin
$(OUT)/shot_twin: $(OBJ)
	$(CXX) -static -o $@ $^ -lm -Wl,--gc-sections
$(OUT)/lv_conf.h: $(CIRCLE_LVCONF)
	@mkdir -p $(@D)
	sed -e 's|<circle/startup.h>|<stdlib.h>|' -e 's|halt();|abort();|' $< > $@
fetch: $(CIRCLE_LVCONF)
	[ -d $(LV) ] || $(UI)/fetch-lvgl.sh $(FETCH)
.PHONY: all fetch
$(CIRCLE_LVCONF):
	@mkdir -p $(@D)
	curl -fsSL -o $@ https://raw.githubusercontent.com/rsta2/circle/Step51.1.1/addon/lvgl/lv_conf.h
$(OUT)/lv/%.o: $(LV)/%.c $(OUT)/lv_conf.h
	@mkdir -p $(@D)
	@$(CC) $(F) -c -o $@ $<
$(OUT)/sf/%.o: $(SF)/%.c $(OUT)/lv_conf.h
	@mkdir -p $(@D)
	$(CC) $(F) -c -o $@ $<
$(OUT)/core/%.o: $(CORE)/%.cpp $(OUT)/lv_conf.h
	@mkdir -p $(@D)
	$(CXX) $(F) $(SEQ) -c -o $@ $<
$(OUT)/seq_touch.o: $(UI)/seq_touch.cpp $(OUT)/lv_conf.h
	$(CXX) $(F) $(SEQ) -c -o $@ $<
$(OUT)/seqdemo.o $(OUT)/fuzz_blit.o $(OUT)/allow_shim.o: $(OUT)/%.o: $(UI)/host/%.cpp $(OUT)/lv_conf.h
	$(CXX) $(F) $(SEQ) -c -o $@ $<
$(OUT)/remote_srv.o: $(SF)/pi/engine/remote_srv.cpp $(OUT)/lv_conf.h
	$(CXX) $(F) -std=c++17 -c -o $@ $<
$(OUT)/rmt_%.o: $(UI)/remote/rmt_%.c $(OUT)/lv_conf.h
	$(CC) $(F) -c -o $@ $<
# its picture writer called through the comparison, its includes found from here, and LVGL's bands of the service's size
# (upstream's own on a Pi at 800x480; a glyph cut by a band's edge can differ by a pixel's shade)
$(OUT)/shot_c.inc: $(UI)/host/shot.c display.mk
	@mkdir -p $(@D)
	sed -e 's|^\twrite_png (p);|\tlv_refr_now (NULL); twin_frame (p, s_Fb, W, H);|' -e 's|s_Buf, 0, sizeof s_Buf|s_Buf, 0, (uint32_t)W * 48 * 2|' -e 's|"\.\./\.\./\.\./core/|"$(CORE)/|' -e 's|"\.\./sidecar|"sidecar|' $< > $@
	grep -q twin_frame $@ && grep -q 'W \* 48' $@
$(OUT)/shot_twin.o: shot_twin.c twin.h hooks.h zlib.h $(OUT)/shot_c.inc $(OUT)/lv_conf.h
	$(CC) -I$(HERE) $(F) '-DSHOT_C="$(abspath $(OUT))/shot_c.inc"' -c -o $@ $<
$(OUT)/feeds.o: feeds.cpp twin.h ../../services/common/display_feed.h
	$(CXX) -O2 -std=c++17 -w -I$(UI) -I../../services/common -I$(OV)/blob -c -o $@ $<
$(OUT)/twin.o: twin.c twin.h
	$(CC) -O2 $(RTF) -c -o $@ $<
$(OUT)/exb_read.o $(OUT)/exb_load.o: $(OUT)/%.o: $(RT)/runtime/%.c
	$(CC) -O2 $(RTF) -c -o $@ $<
$(OUT)/exb_names.o: $(OV)/runtime/exb_names.c
	$(CC) -O2 $(RTF) -c -o $@ $<

# SPDX-License-Identifier: GPL-3.0-or-later
# The Sidecar services: one render EXB per machine (port plan WP1.1) and the insert, send FX and master effects (WP4.1),
# built from upstream's engines (../upstream, unchanged) and the port's own glue here, and the control services, Play among
# them (WP3.2a, play/).
#   make                      the services for AArch64 (the expander) into build/aarch64/, and for the host (x86-64)
#                             into build/host/
#   make test                 the reference check (../tests/refs): every service against the reference renders,
#                             under qemu-user (REFS, FX_REFS, FX_MORE: the folders of the renders, see
#                             ../tests/refs/README.md)
#   make test-play            the Play service against upstream's sequencer (../tests/play)
#   make test-display         the Display service against upstream's touchscreen app (../tests/display)
#   make test-library         the Library service's pool lists against upstream's (../tests/library)
# Needs: an expander-runtime checkout (EXPANDER_RUNTIME, default ../../../expander-runtime) for blob/ and
# tools/exbpack.py; aarch64-linux-gnu-g++ (the reference renders were made with that compiler, g++ 13, and the same
# float flags); qemu-aarch64(-static) for the test.
EXPANDER_RUNTIME ?= ../../../expander-runtime
RT := $(abspath $(EXPANDER_RUNTIME))
ENG := ../upstream/engines
OV := build/rt
# TONE3000's NAM A2-Lite engine, for AMP
NAM := ../upstream/third_party/nam/embedded/engines/cortex-a76/a2lite
AARCH64_CXX ?= aarch64-linux-gnu-g++
AARCH64_CC ?= aarch64-linux-gnu-gcc
HOST_CXX ?= g++
HOST_CC ?= gcc
QEMU ?= qemu-aarch64-static

# As upstream's core build (core/Makefile CXXFLAGS / CFLAGS: -O2 -ffp-contract=fast -fPIC, ENG_FLAGS -DTEST), so the
# float code contracts the same way; then what a blob needs (blob/exb.h: no C++ library, no exceptions, no RTTI).
COMMON := -O2 -ffp-contract=fast -fPIC -DTEST -fvisibility=hidden -fno-plt -fno-asynchronous-unwind-tables \
  -fno-stack-protector -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-builtin-rand -w
CXXFLAGS := $(COMMON) -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics
CFLAGS := $(COMMON) -std=c99
INC := -Icommon -Ishim -Ishim/core/pool -I$(OV)/blob -I$(ENG)/Plaits -I$(ENG)/DaisySP -I$(ENG)/Juno -I$(ENG)/Sampler -I$(ENG)/MDKit
CINC := -I$(ENG)/MDKit -I$(ENG)/MDKit/glue
LDFLAGS := -shared -nostdlib -Wl,-Bsymbolic,-z,norelro,--build-id=none,-T,$(OV)/blob/exb.ld

PLAITS_ENG := $(filter-out %/stmlib/utils/random.cc,$(shell find $(ENG)/Plaits/plaits $(ENG)/Plaits/stmlib -name '*.cc' | sort))
COMMON_SRC := common/svc.cpp

# The machine services, then the effect services (WP4.1) and the track's last stage (WP4.3)
MACHINES := plaits juno daisy fm md wavetable dsps sampler livein granular chop msamp
EFFECTS := insert insertamp insertbus sendfx sendfxins master masteramp masterfx trackout
# the recorder's audio (its control part is in library): no reference renders, ../tests/library/test_recorder.py
TAPS := recorder
# the control parts: no reference renders (library: ../tests/pool, ../tests/library, play: ../tests/play, modulation: ../tests/modulation)
CONTROLS := library play modulation
SERVICES := $(MACHINES) $(EFFECTS) $(TAPS) $(CONTROLS)
# Modulation: its pages are upstream's, shown by LIBRARY's page code with a table of its own
modulation_SRC := modulation/modulation_svc.cpp modulation/lfo_page.cpp modulation/morph_page.cpp \
  modulation/ins_page.cpp modulation/mfx_page.cpp modulation/chains.cpp modulation/captures.cpp modulation/nam_file.cpp modulation/send_labels.cpp library/pages.cpp \
  ../upstream/core/ui/canvas.cpp ../upstream/core/ui/widgets.cpp library/libc.cpp play/libc.cpp
modulation_FLAGS := -Imodulation/shim -Ilibrary/shim -I../upstream/core -I../upstream/pi/ui -DPAGES_LIST='"../modulation/page_list.h"' \
  -U_FORTIFY_SOURCE -ffunction-sections -fdata-sections -Wl,--gc-sections
modulation_CSRC := ../upstream/third_party/nam/embedded/namb/namb_reader.c
modulation_AFLAGS := -mno-outline-atomics   # (pages.cpp's)
# Plaits' virtual analog engine at -O3, as upstream's Pi build has it (HOT_O3): an object of its own
PLAITS_HOT := $(ENG)/Plaits/plaits/dsp/engine/virtual_analog_engine.cc
plaits_SRC := plaits/plaits_svc.cpp $(filter-out $(PLAITS_HOT),$(PLAITS_ENG))
plaits_CSRC := $(PLAITS_HOT)
juno_SRC := juno/juno_svc.cpp
DAISY_ENG := $(ENG)/DaisySP/Filters/svf.cpp $(ENG)/DaisySP/Utility/dcblock.cpp
daisy_SRC := daisy/daisy_svc.cpp $(DAISY_ENG)
fm_SRC := fm/fm_svc.cpp $(PLAITS_ENG)
md_SRC := md/md_svc.cpp
wavetable_SRC := wavetable/wt_svc.cpp ../upstream/core/wavetable/tables.cpp
# DSP SAMPLE and SAMPLER: one source; SampleModes' grain budget per render core (exb_core), as on upstream's Pi
dsps_SRC := dsps/dsps_svc.cpp $(DAISY_ENG)
dsps_FLAGS := -DRYTM_RENDER_CORES=16
sampler_SRC := $(dsps_SRC)
sampler_FLAGS := -DRYTM_RENDER_CORES=16 -DSVC_SAMPLER
livein_SRC := livein/livein_svc.cpp
granular_SRC := granular/granular_svc.cpp
chop_SRC := chop/chop_svc.cpp chop/slicemap_engine.cpp
# (the slice map's file and edit code is the control service's: what no call reaches is left out)
chop_FLAGS := -ffunction-sections -fdata-sections -Wl,--gc-sections
msamp_SRC := msamp/msamp_svc.cpp
library_SRC := library/library_svc.cpp library/pools.cpp library/index.cpp library/instruments.cpp library/old_lists.cpp \
  library/tables.cpp library/levels.cpp ../upstream/core/wavetable/tables.cpp library/slices.cpp library/slicefile.cpp library/slicefields.cpp \
  library/presets.cpp library/preset_lists.cpp library/preset_index.cpp library/old_presets.cpp library/bundlefile.cpp library/bundles.cpp library/bundle_parts.cpp library/kit_texts.cpp library/ins_text.cpp modulation/chains.cpp modulation/send_labels.cpp library/seq_engine.cpp \
  library/user_slots.cpp library/user_knobs.cpp library/user_presets.cpp library/known_plugins.cpp library/old_slots.cpp library/old_settings.cpp library/slots_engine.cpp library/recorder.cpp library/takes.cpp library/rec_engine.cpp \
  library/sampler.cpp library/takedsp.cpp library/samp_engine.cpp library/autosamp.cpp library/loopfind.cpp \
  library/pages.cpp library/rec_page.cpp library/scope_page.cpp library/status_page.cpp library/outside.cpp library/fxin.cpp library/sdtest.cpp library/menu_page.cpp library/slots_page.cpp library/pair_page.cpp library/lists_page.cpp library/project_page.cpp library/midi_page.cpp library/msg_box.cpp library/box_browser.cpp \
  library/samp_page.cpp library/chop_page.cpp library/touch.cpp library/touch_lists.cpp library/touch_look.cpp library/touch_voice.cpp library/fm_panel.cpp library/touch_scope.cpp \
  $(addprefix ../upstream/core/ui/,page_rec.cpp page_slots.cpp canvas.cpp widgets.cpp) $(ENG)/Plaits/plaits/resources.cc \
  library/make_table.cpp library/sedit_engine.cpp library/sedit_io.cpp library/sedit_live.cpp library/sedit_page.cpp \
  library/src_page.cpp library/src_pages.cpp library/src_gfx.cpp library/src_wave.cpp library/src_grain.cpp library/bank_list.cpp library/file_preview.cpp play/chords.cpp \
  library/sfz_engine.cpp library/libc.cpp play/libc.cpp
# (of upstream's tables.cpp only a file's frames are asked; and some compilers turn _FORTIFY_SOURCE on, and memcpy becomes __memcpy_chk, which no blob may import)
library_FLAGS := -Ilibrary/shim/samp -Ilibrary/shim -I../upstream/core -I../upstream/pi/ui -Ibuild/gen -U_FORTIFY_SOURCE -ffunction-sections -fdata-sections -Wl,--gc-sections
library_AFLAGS := -mno-outline-atomics   # (pages.cpp's)
# Play: upstream's sequencer model, arpeggiator and allocator, unchanged, under the port's planner. Its shims stand
# before the others (play/shim/platform.h); libc.cpp has what it takes from the C library.
play_SRC := $(sort $(wildcard play/*.cpp)) $(addprefix ../upstream/core/,seq/clock.cpp seq/music.cpp seq/pattern.cpp \
  seq/xcmd.cpp seq/lockfill.cpp seq/filltargets.cpp seq/patwrite.cpp seq/rytm_dump.cpp arp/arp.cpp inst_alloc.cpp midim/midim.cpp \
  song/model.cpp song/json.cpp song/replay.cpp project_key.cpp lib/sha256.cpp ui/canvas.cpp ui/widgets.cpp) ../upstream/pi/ui/seq_touch.cpp ../upstream/pi/ui/rytm_pattern.c \
  $(ENG)/Plaits/plaits/resources.cc
# (of Plaits' tables only the FM presets' banks are reached: what is not is left out)
play_FLAGS := -Iplay/shim -Iplay -I../upstream/core -I../upstream/pi/ui -I$(ENG)/MDKit -U_FORTIFY_SOURCE -DCORE_POLY=1 -DCORE_MSAMP=1 \
  -ffunction-sections -fdata-sections -Wl,--gc-sections
play_AFLAGS := -mno-outline-atomics   # (page_draw.cpp's exchange in place, not a call to libgcc)
# C engine sources, compiled as C (upstream's CFLAGS: -std=c99, the same float flags)
md_CSRC := $(ENG)/MDKit/mdk_builtin.c $(sort $(wildcard $(ENG)/MDKit/mdkit_*.c))
# The effects: upstream's DSP is header code (../upstream/core/fx), the glue in fx/. -DSVC_AMP=n: AMP with n captures
# playing at once; -DSVC_SENDS: the send FX's TYPEs on the insert slots; SVC_NAME the blob's label
FXINC := -Ifx -I../upstream/core -I$(NAM)
# INSERT and MASTER at -O3, as upstream's Pi build has core/fx/insert.cpp and master.cpp (its HOT_O3). Without loop
# unswitching: it copies the filters' loops, each copy rounds its last bits its own way, and it saves 1 to 3 %.
HOT := -O3 -fno-unswitch-loops
FX_GLUE := fx/amp_svc.cpp fx/sends.cpp
insert_SRC := insert/insert_svc.cpp $(FX_GLUE)
insert_FLAGS := $(FXINC) $(HOT) -DSVC_NAME='"INSERT"'
insertamp_SRC := $(insert_SRC)
insertamp_FLAGS := $(FXINC) $(HOT) -DSVC_NAME='"INSERT AMP"' -DSVC_AMP=2
insertamp_CSRC := $(NAM)/nam_a2lite.c
insertbus_SRC := $(insert_SRC)
insertbus_FLAGS := $(FXINC) $(HOT) -DSVC_NAME='"INSERT BUS"' -DSVC_BUS -DSVC_SENDS
sendfx_SRC := sendfx/sendfx_svc.cpp $(FX_GLUE)
sendfx_FLAGS := $(FXINC) -DSVC_NAME='"SEND FX"' -DSVC_SENDFX
sendfxins_SRC := $(sendfx_SRC)
sendfxins_FLAGS := $(FXINC) -DSVC_NAME='"SEND FX INS"' -DSVC_SENDFX -DSVC_SENDS
master_SRC := master/master_svc.cpp $(FX_GLUE)
master_FLAGS := $(FXINC) $(HOT) -DSVC_NAME='"MASTER"'
masteramp_SRC := $(master_SRC)
masteramp_FLAGS := $(FXINC) $(HOT) -DSVC_NAME='"MASTER AMP"' -DSVC_AMP=2
masteramp_CSRC := $(NAM)/nam_a2lite.c
masterfx_SRC := $(master_SRC)
masterfx_FLAGS := $(FXINC) $(HOT) -DSVC_NAME='"MASTER FX"' -DSVC_AMP=2 -DSVC_SENDS
masterfx_CSRC := $(NAM)/nam_a2lite.c
trackout_SRC := trackout/trackout_svc.cpp
recorder_SRC := recorder/recorder_svc.cpp library/rec_engine.cpp play/libc.cpp
recorder_FLAGS := -U_FORTIFY_SOURCE -ffunction-sections -fdata-sections -Wl,--gc-sections

all: $(foreach s,$(SERVICES) display,build/aarch64/$(s).exb build/host/$(s).exb)

# The runtime's blob/ and tools/, with the imports the checkout does not declare yet added (common/add_imports.py:
# exb_core, exb_pool_pcm). This step goes once the runtime's main has them.
$(OV)/stamp: $(RT)/blob/exb.h $(RT)/tools/exbpack.py $(RT)/tools/exb.py common/add_imports.py
	mkdir -p $(OV)
	cp -R $(RT)/blob $(RT)/tools $(OV)/
	mkdir -p $(OV)/platform && cp $(RT)/platform/plat_math.h $(OV)/platform/
	python3 common/add_imports.py $(OV)
	touch $@

define service
$(1)_AOBJ := $$(patsubst $(ENG)/%.cc,build/aarch64/obj/%.o,$$(patsubst $(NAM)/%.c,build/aarch64/obj/nam/%.o,$$(patsubst $(ENG)/%.c,build/aarch64/obj/%.o,$$($(1)_CSRC))))
$(1)_HOBJ := $$(patsubst $(ENG)/%.cc,build/host/obj/%.o,$$(patsubst $(NAM)/%.c,build/host/obj/nam/%.o,$$(patsubst $(ENG)/%.c,build/host/obj/%.o,$$($(1)_CSRC))))
build/aarch64/$(1).elf: $$($(1)_SRC) $$($(1)_AOBJ) $(COMMON_SRC) $(OV)/stamp $(wildcard common/*.h fx/*.h shim/*.h shim/*/*.h shim/*/*/*.h $(1)/*.h $(1)/shim/*.h $(1)/shim/*/*.h)
	@mkdir -p build/aarch64
	$(AARCH64_CXX) $(CXXFLAGS) $$($(1)_FLAGS) $$($(1)_AFLAGS) $(INC) $(LDFLAGS) -o $$@ $$($(1)_SRC) $(COMMON_SRC) $$($(1)_AOBJ)
build/host/$(1).elf: $$($(1)_SRC) $$($(1)_HOBJ) $(COMMON_SRC) $(OV)/stamp $(wildcard common/*.h fx/*.h shim/*.h shim/*/*.h shim/*/*/*.h $(1)/*.h $(1)/shim/*.h $(1)/shim/*/*.h)
	@mkdir -p build/host
	$(HOST_CXX) $(CXXFLAGS) $$($(1)_FLAGS) $(INC) $(LDFLAGS) -o $$@ $$($(1)_SRC) $(COMMON_SRC) $$($(1)_HOBJ)
endef
$(foreach s,$(SERVICES),$(eval $(call service,$(s))))
build/aarch64/library.elf build/host/library.elf: $(addprefix ../upstream/core/ui/,page_menu.cpp page_pool.cpp page_project.cpp page_samp.cpp page_auto.cpp page_chop.cpp pages.cpp page_gfx.cpp page_wave.cpp page_wavegrain.cpp) ../upstream/core/seq/pattern.cpp play/store.cpp $(wildcard ../upstream/core/msamp/* ../upstream/core/chop/* ../upstream/core/rec/* ../upstream/core/samp/* ../upstream/teensy/libraries/RytmPlugins/src/*)   # (sfz_engine.cpp, slicefile.cpp, slots_engine.cpp, rec_engine.cpp, samp_engine.cpp and seq_engine.cpp include them)
build/aarch64/library.elf build/host/library.elf: build/gen/table_looks.h $(wildcard ../upstream/pi/ui/*.h modulation/*.h modulation/shim/fx/*.h)
build/gen/table_looks.h: library/table_looks_gen.cpp ../upstream/core/wavetable/tables.cpp ../upstream/core/wavetable/tables.h
	@mkdir -p build/gen
	$(HOST_CXX) -O2 -Ilibrary/shim -o build/gen/table_looks library/table_looks_gen.cpp ../upstream/core/wavetable/tables.cpp -lm
	build/gen/table_looks > $@
build/aarch64/modulation.elf build/host/modulation.elf: $(wildcard library/pages.* library/shim/*/*.h ../upstream/core/ui/page_*.cpp ../upstream/pi/ui/*.h)   # (included)
build/aarch64/play.elf build/host/play.elf: $(wildcard ../upstream/core/ui/page_*.cpp)   # (included)

build/aarch64/obj/%.o: $(ENG)/%.cc $(OV)/stamp
	@mkdir -p $(dir $@)
	$(AARCH64_CXX) $(CXXFLAGS) -O3 $(INC) -c -o $@ $<
build/aarch64/obj/%.o: $(ENG)/%.c $(OV)/stamp
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(CFLAGS) $(CINC) -c -o $@ $<
build/host/obj/%.o: $(ENG)/%.cc $(OV)/stamp
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(CXXFLAGS) -O3 $(INC) -c -o $@ $<
build/host/obj/%.o: $(ENG)/%.c $(OV)/stamp
	@mkdir -p $(dir $@)
	$(HOST_CC) $(CFLAGS) $(CINC) -c -o $@ $<

# Display: upstream's touchscreen pages and the part of LVGL they use, as C with what no call reaches left out, under
# the port's service. display_test is the same with the hooks of ../tests/display.
UI := ../upstream/pi/ui
LVGL := ../upstream/lvgl
DISPLAY_C := $(sort $(wildcard $(UI)/*.c $(UI)/fonts/*.c) $(shell find $(LVGL) -name '*.c'))
DISPLAY_CXX := display/display_svc.cpp display/screen.cpp display/libc.cpp
DISPLAY_DEPS := $(wildcard display/*.h) common/display_feed.h common/requests.h $(OV)/stamp
DISPLAY_FLAGS := $(COMMON) -U_FORTIFY_SOURCE -ffunction-sections -fdata-sections -DLV_CONF_INCLUDE_SIMPLE -Idisplay -Icommon \
  -I$(UI) -I$(LVGL) -I$(OV)/blob
# (upstream's pages have a typedef key_t, which glibc's headers have too)
DISPLAY_CFLAGS := $(DISPLAY_FLAGS) -std=gnu99 -D__key_t_defined
DISPLAY_LINK := $(DISPLAY_FLAGS) -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics $(LDFLAGS) -Wl,--gc-sections
define display
build/$(1)/obj/display/%.o: ../upstream/%.c display/lv_conf.h
	@mkdir -p $$(dir $$@)
	$(2) $(DISPLAY_CFLAGS) -c -o $$@ $$<
build/$(1)/obj/display/hooks.o: ../tests/display/hooks.c display/lv_conf.h
	@mkdir -p $$(dir $$@)
	$(2) $(DISPLAY_CFLAGS) -c -o $$@ $$<
$(1)_DISPLAY_O := $(patsubst ../upstream/%.c,build/$(1)/obj/display/%.o,$(DISPLAY_C))
build/$(1)/display.elf: $$($(1)_DISPLAY_O) $(DISPLAY_CXX) $(DISPLAY_DEPS)
	$(3) $(DISPLAY_LINK) -o $$@ $(DISPLAY_CXX) $$($(1)_DISPLAY_O)
build/$(1)/display_test.elf: $$($(1)_DISPLAY_O) build/$(1)/obj/display/hooks.o $(DISPLAY_CXX) $(DISPLAY_DEPS)
	$(3) $(DISPLAY_LINK) -DDISPLAY_TEST -o $$@ $(DISPLAY_CXX) $$($(1)_DISPLAY_O) build/$(1)/obj/display/hooks.o
endef
$(eval $(call display,aarch64,$(AARCH64_CC) -mno-outline-atomics,$(AARCH64_CXX) -mno-outline-atomics))
$(eval $(call display,host,$(HOST_CC),$(HOST_CXX)))

# NAM: its largest piece (ins::kChunk), and tiles of that size: fx/amp_svc.cpp always runs a whole one
NAMFLAGS := -DNAM_A2LITE_MAX_BUFFER_SIZE=16 -DNAM_A2LITE_BLOCK_HINT=16
build/aarch64/obj/nam/%.o: $(NAM)/%.c $(OV)/stamp
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(CFLAGS) $(NAMFLAGS) -c -o $@ $<
build/host/obj/nam/%.o: $(NAM)/%.c $(OV)/stamp
	@mkdir -p $(dir $@)
	$(HOST_CC) $(CFLAGS) $(NAMFLAGS) -c -o $@ $<

build/%.exb: build/%.elf
	python3 $(OV)/tools/exbpack.py $< $@

sizes: all
	@for f in build/aarch64/*.exb; do printf '%s\t%s\n' "$$(basename $$f .exb)" "$$(stat -c %s $$f)"; done

# The reference check's runner (../tests/refs/run_service.c), static for AArch64: the runtime's loader, the services'
# imports from glibc's libm as the reference renders had them
LOADER := $(RT)/runtime/exb_read.c $(RT)/runtime/exb_load.c
build/aarch64/run_service: ../tests/refs/run_service.c $(LOADER) $(OV)/stamp
	@mkdir -p build/aarch64 $(OV)/runtime
	cd $(OV) && python3 tools/exb.py write
	$(AARCH64_CC) -O2 -std=c11 -D_DEFAULT_SOURCE -static -I$(RT)/runtime -I$(OV)/blob -I$(RT)/platform -I$(RT)/platform/host -DPLAT_HOST_STEPPED -o $@ $< $(LOADER) \
	  $(OV)/runtime/exb_names.c -lm

# The same runner for this machine (x86-64 or whatever the host is), for timings (stress.py): the host EXBs
build/host/run_service: ../tests/refs/run_service.c $(LOADER) $(OV)/stamp build/aarch64/run_service
	@mkdir -p build/host
	$(HOST_CC) -O2 -std=c11 -D_DEFAULT_SOURCE -I$(RT)/runtime -I$(OV)/blob -I$(RT)/platform -I$(RT)/platform/host -DPLAT_HOST_STEPPED -o $@ $< $(LOADER) \
	  $(OV)/runtime/exb_names.c -lm

# The Play service's runner (../tests/play/run_play.c), for this machine and for AArch64
build/host/run_play build/aarch64/run_play: ../tests/play/run_play.c ../tests/play/keys.cpp common/box_keys.h ../tests/play/rytm.h ../tests/play/views.h $(LOADER) $(OV)/stamp
	@mkdir -p $(dir $@) $(OV)/runtime
	cd $(OV) && python3 tools/exb.py write
	$(if $(findstring host,$@),$(HOST_CXX),$(AARCH64_CXX)) -O2 -std=c++17 -Icommon -I$(OV)/blob -c -o $@_keys.o ../tests/play/keys.cpp
	$(if $(findstring host,$@),$(HOST_CC),$(AARCH64_CC) -static) -O2 -std=c11 -D_DEFAULT_SOURCE -I$(RT)/runtime -I$(OV)/blob -I../upstream/pi/ui \
	  -I$(RT)/platform -I$(RT)/platform/host -DPLAT_HOST_STEPPED -o $@ $< $@_keys.o $(LOADER) $(OV)/runtime/exb_names.c -lm

# MODULATION's check (../tests/modulation/check.py): its EXB by the same loader, with the runtime's calls stood in for
RUNMOD = -std=c11 -D_DEFAULT_SOURCE -I$(RT)/runtime -I$(OV)/blob -I$(RT)/platform -I$(RT)/platform/host -DPLAT_HOST_STEPPED -I../upstream/pi/ui
build/aarch64/run_modulation: ../tests/modulation/run_modulation.c build/aarch64/run_service
	$(AARCH64_CC) -O2 -static $(RUNMOD) -o $@ $< $(LOADER) $(OV)/runtime/exb_names.c -lm
build/host/run_modulation: ../tests/modulation/run_modulation.c build/aarch64/run_service
	@mkdir -p build/host
	$(HOST_CC) -O2 $(RUNMOD) -o $@ $< $(LOADER) $(OV)/runtime/exb_names.c -lm
MODREFS ?= /mnt/project-files/wp3.2b/refs
test-modulation: build/aarch64/modulation.exb build/aarch64/run_modulation build/host/modulation.exb build/host/run_modulation \
  $(foreach s,sendfx sendfxins insert insertamp insertbus master masteramp masterfx trackout,build/host/$(s).exb)
	python3 ../tests/modulation/check.py --refs $(MODREFS) --qemu $(QEMU) --build build
	MODULATION_EXB=$(abspath build/host/modulation.exb) EXPANDER_RUNTIME=c PYTHONPATH=$(RT)/tests:$(RT) \
	  python3 -m pytest -q -p no:cacheprovider --rootdir ../tests/modulation ../tests/modulation/test_runtime.py ../tests/modulation/test_captures.py

REFS ?= /mnt/project-files/wp1.1/seeded-refs
FX_REFS ?= /mnt/project-files/sidecar-0.5.3-refs/renders
FX_MORE ?= /mnt/project-files/wp4.1/refs
build/aarch64/nam_part: ../tests/refs/nam_part.c build/aarch64/obj/nam/nam_a2lite.o
	$(AARCH64_CC) -static $(CFLAGS) $(NAMFLAGS) -I$(NAM) -o $@ $^ -lm
test: all build/aarch64/run_service build/aarch64/nam_part
	$(QEMU) build/aarch64/nam_part
	python3 ../tests/refs/check_refs.py --refs $(REFS) --qemu $(QEMU) --build build $(MACHINES)
	python3 ../tests/refs/check_messages.py --qemu $(QEMU) --build build
	python3 ../tests/refs/check_juno_sync.py --build build --qemu $(QEMU)
	python3 ../tests/refs/check_unison.py --build build --qemu $(QEMU)
	python3 ../tests/refs/check_fx.py --refs $(FX_REFS) --more $(FX_MORE) --qemu $(QEMU) --build build $(EFFECTS)
	python3 ../tests/refs/check_user_fx.py --qemu $(QEMU) --build build
	python3 ../tests/refs/check_trackout.py --qemu $(QEMU) --build build

# SONG's lanes in pieces against upstream's in one go (../tests/play/lanes_check.cpp)
build/host/lanes_check: ../tests/play/lanes_check.cpp play/song_lanes.h $(wildcard ../upstream/core/song/*)
	@mkdir -p build/host
	$(HOST_CXX) -std=c++17 -O2 $(filter -I% -D%,$(play_FLAGS)) -ffunction-sections -Wl,--gc-sections -o $@ $< \
	  $(addprefix ../upstream/core/song/,replay.cpp model.cpp)

# Play against upstream's sequencer (../tests/play/README.md)
test-play: $(foreach t,host aarch64,build/$(t)/play.exb build/$(t)/run_play) build/host/library.exb build/host/modulation.exb build/host/lanes_check
	build/host/lanes_check
	python3 ../tests/play/check_touch.py
	python3 ../tests/play/check_touch.py --target aarch64
	python3 ../tests/play/check_play.py
	python3 ../tests/play/check_play.py --target aarch64
	python3 ../tests/play/check_service.py
	python3 ../tests/play/check_song.py
	python3 ../tests/play/check_song.py --target aarch64
	PLAY_EXB=$(abspath build/host/play.exb) EXPANDER_RUNTIME=c PYTHONPATH=$(RT)/tests:$(RT) \
	  python3 -m pytest -q -p no:cacheprovider --rootdir ../tests/play ../tests/play/test_runtime.py
	python3 ../tests/play/check_page.py
	python3 ../tests/play/check_page.py --target aarch64

# Display: its pages beside upstream's (SIDECAR_FIRMWARE: a sidecar-firmware checkout at the commit of
# ../upstream/UPSTREAM.md), then on the runtime (../tests/display/README.md). Needs an expander-core checkout for BOX POOL
SIDECAR_FIRMWARE ?= ../../../sidecar-firmware
TWIN := $(MAKE) -C ../tests/display -f display.mk SIDECAR_FIRMWARE=$(abspath $(SIDECAR_FIRMWARE)) EXPANDER_RUNTIME=$(RT) \
  FETCH=$(abspath build/lvgl) CIRCLE_LVCONF=$(abspath build/lvgl/circle_lv_conf.h)
test-display: $(foreach t,host aarch64,build/$(t)/display.exb build/$(t)/display_test.exb) $(foreach s,play modulation library chop granular wavetable msamp fm daisy recorder,build/host/$(s).exb)
	$(MAKE) -C $(EXPANDER_CORE)/services EXPANDER_RUNTIME=$(RT) build/host/boxpool_small.exb
	+$(TWIN) fetch
	+$(TWIN) OUT=$(abspath build/host/twin)
	+$(TWIN) OUT=$(abspath build/aarch64/twin) CROSS=$(AARCH64_CC:gcc=)
	python3 ../tests/display/run_twin.py --build build --qemu $(QEMU)
	DISPLAY_EXB=$(abspath build/host/display.exb) CORE_SERVICES_BUILD=$(abspath $(EXPANDER_CORE))/services/build/host \
	  EXPANDER_RUNTIME=c PLAT_HOST_MEMORY=256 PYTHONPATH=$(RT)/tests:$(RT) \
	  python3 -m pytest -q -p no:cacheprovider --rootdir ../tests/display ../tests/display/test_runtime.py ../tests/display/test_services.py ../tests/display/test_library_touch.py ../tests/display/test_web.py

.PHONY: all sizes test test-play test-modulation test-display

# The sample machines and LIBRARY on expander-core's BOX POOL, end to end under the runtime's C build
# (../tests/pool). Needs an expander-core checkout with services/boxpool. PYTEST_ARGS: e.g. -k dsps
EXPANDER_CORE ?= ../../../expander-core
pooltest: $(foreach s,juno fm dsps sampler granular chop msamp livein wavetable library recorder,build/host/$(s).exb) build/host/levels_check build/host/slices_check build/host/stream_check
	$(MAKE) -C $(EXPANDER_CORE)/services EXPANDER_RUNTIME=$(RT) build/host/boxpool_small.exb build/host/t_puser.exb
	cd $(RT)/tests && PYTHONPATH=$(RT):$(RT)/tests EXPANDER_RUNTIME=c SERVICES_BUILD=$(abspath build/host) \
	  CORE_SERVICES_BUILD=$(abspath $(EXPANDER_CORE))/services/build/host REFS=$(REFS) \
	  python3 -m pytest -q $(abspath ../tests/pool) $(PYTEST_ARGS)

# LIBRARY's pool lists: edits against upstream's answers, records, messages, the page (../tests/library)
test-library: $(foreach s,library play recorder granular msamp juno fm modulation chop dsps sampler wavetable trackout sendfx sendfxins insert insertamp insertbus master masteramp masterfx,build/host/$(s).exb)
	$(MAKE) -C $(EXPANDER_CORE)/services EXPANDER_RUNTIME=$(RT) build/host/boxpool_small.exb
	cd $(RT)/tests && PYTHONPATH=$(RT):$(RT)/tests EXPANDER_RUNTIME=c SERVICES_BUILD=$(abspath build/host) \
	  CORE_SERVICES_BUILD=$(abspath $(EXPANDER_CORE))/services/build/host \
	  python3 -m pytest -q $(abspath ../tests/library) $(PYTEST_ARGS)

# What upstream's StreamVoice plays, for ../tests/pool/test_streams.py
build/host/stream_check: ../tests/pool/stream/stream_check.cpp ../upstream/core/engines/stream_voice.h
	@mkdir -p build/host
	$(HOST_CXX) -O2 -ffp-contract=fast -std=c++17 -w -I../tests/pool/stream -I../tests/pool/stream/core/pool -o $@ $<

# LIBRARY's wavetable levels against upstream's maths, and how long a step takes (../tests/library/levels_check.cpp)
build/host/levels_check: ../tests/library/levels_check.cpp library/levels.cpp library/levels.h $(OV)/stamp
	@mkdir -p build/host
	$(HOST_CXX) $(CXXFLAGS) $(INC) -o $@ ../tests/library/levels_check.cpp library/levels.cpp \
	  ../upstream/core/wavetable/tables.cpp -lm
check-levels: build/host/levels_check
	build/host/levels_check time

# and MAKE WT, in pieces, against upstream's (../tests/library/make_check.cpp)
build/host/make_check: ../tests/library/make_check.cpp library/make_table.cpp library/make_table.h library/levels.cpp library/levels.h $(wildcard ../upstream/core/wavetable/*) $(OV)/stamp
	@mkdir -p build/host
	$(HOST_CXX) $(CXXFLAGS) $(INC) -o $@ ../tests/library/make_check.cpp library/make_table.cpp library/levels.cpp \
	  ../upstream/core/wavetable/tables.cpp -lm
check-make: build/host/make_check
	build/host/make_check time

# and CHOP's slice maps, in pieces, against upstream's code (../tests/library/slices_check.cpp)
build/host/slices_check: ../tests/library/slices_check.cpp $(wildcard library/slicef*) $(OV)/stamp
	@mkdir -p build/host
	$(HOST_CXX) $(CXXFLAGS) $(INC) -o $@ ../tests/library/slices_check.cpp library/slicefile.cpp library/slicefields.cpp -lm
check-slices: build/host/slices_check
	build/host/slices_check time

# and the sampler's work on a take, in pieces, against upstream's on the whole (../tests/library/samp_check.cpp)
build/host/samp_check: ../tests/library/samp_check.cpp library/takedsp.cpp library/takedsp.h library/loopfind.cpp library/loopfind.h $(wildcard ../upstream/core/samp/*) $(OV)/stamp
	@mkdir -p build/host
	$(HOST_CXX) $(CXXFLAGS) $(INC) -o $@ ../tests/library/samp_check.cpp library/takedsp.cpp library/loopfind.cpp library/samp_engine.cpp -lm
check-samp: build/host/samp_check
	build/host/samp_check time

# and its bundle files against 0.5.3's own writer and reader (../tests/library/bundle_check.cpp): UPSTREAM=<sidecar-firmware>
build/host/bundle_check: ../tests/library/bundle_check.cpp ../tests/library/bundle_twin.cpp library/bundlefile.cpp library/bundlefile.h $(OV)/stamp
	@mkdir -p build/host
	$(HOST_CXX) $(CXXFLAGS) -w -I$(UPSTREAM)/core -I$(UPSTREAM)/core/host -c -o build/host/bundle_twin.o ../tests/library/bundle_twin.cpp
	$(HOST_CXX) $(CXXFLAGS) $(INC) -o $@ ../tests/library/bundle_check.cpp build/host/bundle_twin.o library/bundlefile.cpp play/libc.cpp -lm
check-bundles: build/host/bundle_check
	build/host/bundle_check time

.PHONY: pooltest test-library check-make check-levels check-slices check-samp check-bundles

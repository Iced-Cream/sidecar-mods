# SPDX-License-Identifier: GPL-3.0-or-later
# The Sidecar services: one render EXB per machine (port plan WP1.1), built from upstream's engines
# (../upstream/engines, unchanged) and the port's own glue here, and the Play control service (WP3.2a, play/).
#   make                      the services for AArch64 (the expander) into build/aarch64/, and for the host (x86-64)
#                             into build/host/
#   make test                 the reference check (../tests/refs): every service against the reference renders,
#                             under qemu-user (REFS=<folder of the renders>, see ../tests/refs/README.md)
#   make test-play            the Play service against upstream's sequencer (../tests/play)
#   make test-library         the Library service's pool lists against upstream's (../tests/library)
# Needs: an expander-runtime checkout (EXPANDER_RUNTIME, default ../../../expander-runtime) for blob/ and
# tools/exbpack.py; aarch64-linux-gnu-g++ (the reference renders were made with that compiler, g++ 13, and the same
# float flags); qemu-aarch64(-static) for the test.
EXPANDER_RUNTIME ?= ../../../expander-runtime
RT := $(abspath $(EXPANDER_RUNTIME))
ENG := ../upstream/engines
OV := build/rt
AARCH64_CXX ?= aarch64-linux-gnu-g++
AARCH64_CC ?= aarch64-linux-gnu-gcc
HOST_CXX ?= g++
HOST_CC ?= gcc
QEMU ?= qemu-aarch64-static

# As upstream's core build (core/Makefile CXXFLAGS / CFLAGS: -O2 -ffp-contract=fast -fPIC, ENG_FLAGS -DTEST), so the
# float code contracts the same way; then what a blob needs (blob/exb.h: no C++ library, no exceptions, no RTTI).
COMMON := -O2 -ffp-contract=fast -fPIC -DTEST -fvisibility=hidden -fno-plt -fno-asynchronous-unwind-tables \
  -fno-stack-protector -fno-builtin-rand -w
CXXFLAGS := $(COMMON) -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics
CFLAGS := $(COMMON) -std=c99
INC := -Icommon -Ishim -I$(OV)/blob -I$(ENG)/Plaits -I$(ENG)/DaisySP -I$(ENG)/Juno -I$(ENG)/Sampler -I$(ENG)/MDKit
CINC := -I$(ENG)/MDKit -I$(ENG)/MDKit/glue
LDFLAGS := -shared -nostdlib -Wl,-Bsymbolic,-z,norelro,--build-id=none,-T,$(OV)/blob/exb.ld

PLAITS_ENG := $(filter-out %/stmlib/utils/random.cc,$(shell find $(ENG)/Plaits/plaits $(ENG)/Plaits/stmlib -name '*.cc' | sort))
COMMON_SRC := common/svc.cpp

MACHINES := plaits juno daisy fm md wavetable dsps sampler livein granular chop msamp
# the control parts: no reference renders (library: ../tests/pool, ../tests/library, play: ../tests/play)
CONTROLS := library play
SERVICES := $(MACHINES) $(CONTROLS)
# control services with no glue from common/ (modulation: ../tests/modulation)
PLAIN := modulation
modulation_SRC := modulation/modulation_svc.cpp
modulation_DEPS := $(wildcard modulation/*.h) ../upstream/core/mod/target.h common/requests.h
plaits_SRC := plaits/plaits_svc.cpp $(PLAITS_ENG)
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
library_SRC := library/library_svc.cpp library/pools.cpp
# (some compilers turn it on, and memcpy becomes __memcpy_chk, which no blob may import)
library_FLAGS := -U_FORTIFY_SOURCE
# Play: upstream's sequencer model, arpeggiator and allocator, unchanged, under the port's planner. Its shims stand
# before the others (play/shim/platform.h); libc.cpp has what it takes from the C library.
play_SRC := $(sort $(wildcard play/*.cpp)) $(addprefix ../upstream/core/,seq/clock.cpp seq/music.cpp seq/pattern.cpp \
  seq/xcmd.cpp arp/arp.cpp inst_alloc.cpp)
play_FLAGS := -Iplay/shim -Iplay -I../upstream/core -U_FORTIFY_SOURCE -DCORE_POLY=1 -DCORE_MSAMP=1
# C engine sources, compiled as C (upstream's CFLAGS: -std=c99, the same float flags)
md_CSRC := $(ENG)/MDKit/mdk_builtin.c $(sort $(wildcard $(ENG)/MDKit/mdkit_*.c))

all: $(SERVICES:%=build/aarch64/%.exb) $(SERVICES:%=build/host/%.exb) $(PLAIN:%=build/aarch64/%.exb) $(PLAIN:%=build/host/%.exb)

# The runtime's blob/ and tools/, with the imports the checkout does not declare yet added (common/add_imports.py:
# exb_core, exb_pool_pcm). This step goes once the runtime's main has them.
$(OV)/stamp: $(RT)/blob/exb.h $(RT)/tools/exbpack.py $(RT)/tools/exb.py common/add_imports.py
	mkdir -p $(OV)
	cp -R $(RT)/blob $(RT)/tools $(OV)/
	mkdir -p $(OV)/platform && cp $(RT)/platform/plat_math.h $(OV)/platform/
	python3 common/add_imports.py $(OV)
	touch $@

define service
$(1)_AOBJ := $$(patsubst $(ENG)/%.c,build/aarch64/obj/%.o,$$($(1)_CSRC))
$(1)_HOBJ := $$(patsubst $(ENG)/%.c,build/host/obj/%.o,$$($(1)_CSRC))
build/aarch64/$(1).elf: $$($(1)_SRC) $$($(1)_AOBJ) $(COMMON_SRC) $(OV)/stamp $(wildcard common/*.h shim/*.h shim/*/*.h shim/*/*/*.h $(1)/*.h $(1)/shim/*.h $(1)/shim/*/*.h)
	@mkdir -p build/aarch64
	$(AARCH64_CXX) $(CXXFLAGS) $$($(1)_FLAGS) $(INC) $(LDFLAGS) -o $$@ $$($(1)_SRC) $(COMMON_SRC) $$($(1)_AOBJ)
build/host/$(1).elf: $$($(1)_SRC) $$($(1)_HOBJ) $(COMMON_SRC) $(OV)/stamp $(wildcard common/*.h shim/*.h shim/*/*.h shim/*/*/*.h $(1)/*.h $(1)/shim/*.h $(1)/shim/*/*.h)
	@mkdir -p build/host
	$(HOST_CXX) $(CXXFLAGS) $$($(1)_FLAGS) $(INC) $(LDFLAGS) -o $$@ $$($(1)_SRC) $(COMMON_SRC) $$($(1)_HOBJ)
endef
$(foreach s,$(SERVICES),$(eval $(call service,$(s))))

define plain
build/aarch64/$(1).elf: $$($(1)_SRC) $$($(1)_DEPS) $(OV)/stamp
	@mkdir -p build/aarch64
	$(AARCH64_CXX) $(CXXFLAGS) -I../upstream/core -I$(OV)/blob $(LDFLAGS) -o $$@ $$($(1)_SRC)
build/host/$(1).elf: $$($(1)_SRC) $$($(1)_DEPS) $(OV)/stamp
	@mkdir -p build/host
	$(HOST_CXX) $(CXXFLAGS) -I../upstream/core -I$(OV)/blob $(LDFLAGS) -o $$@ $$($(1)_SRC)
endef
$(foreach s,$(PLAIN),$(eval $(call plain,$(s))))

build/aarch64/obj/%.o: $(ENG)/%.c $(OV)/stamp
	@mkdir -p $(dir $@)
	$(AARCH64_CC) $(CFLAGS) $(CINC) -c -o $@ $<
build/host/obj/%.o: $(ENG)/%.c $(OV)/stamp
	@mkdir -p $(dir $@)
	$(HOST_CC) $(CFLAGS) $(CINC) -c -o $@ $<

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
build/host/run_play build/aarch64/run_play: ../tests/play/run_play.c $(LOADER) $(OV)/stamp
	@mkdir -p $(dir $@) $(OV)/runtime
	cd $(OV) && python3 tools/exb.py write
	$(if $(findstring host,$@),$(HOST_CC),$(AARCH64_CC) -static) -O2 -std=c11 -D_DEFAULT_SOURCE -I$(RT)/runtime -I$(OV)/blob \
	  -I$(RT)/platform -I$(RT)/platform/host -DPLAT_HOST_STEPPED -o $@ $< $(LOADER) $(OV)/runtime/exb_names.c -lm

# MODULATION's check (../tests/modulation/check.py): its EXB by the same loader, with the runtime's calls stood in for
RUNMOD = -std=c11 -D_DEFAULT_SOURCE -I$(RT)/runtime -I$(OV)/blob -I$(RT)/platform -I$(RT)/platform/host -DPLAT_HOST_STEPPED
build/aarch64/run_modulation: ../tests/modulation/run_modulation.c build/aarch64/run_service
	$(AARCH64_CC) -O2 -static $(RUNMOD) -o $@ $< $(LOADER) $(OV)/runtime/exb_names.c -lm
build/host/run_modulation: ../tests/modulation/run_modulation.c build/aarch64/run_service
	@mkdir -p build/host
	$(HOST_CC) -O2 $(RUNMOD) -o $@ $< $(LOADER) $(OV)/runtime/exb_names.c -lm
MODREFS ?= /mnt/project-files/wp3.2b/refs
test-modulation: build/aarch64/modulation.exb build/aarch64/run_modulation build/host/modulation.exb
	python3 ../tests/modulation/check.py --refs $(MODREFS) --qemu $(QEMU) --build build
	MODULATION_EXB=$(abspath build/host/modulation.exb) EXPANDER_RUNTIME=c PYTHONPATH=$(RT)/tests:$(RT) \
	  python3 -m pytest -q -p no:cacheprovider --rootdir ../tests/modulation ../tests/modulation/test_runtime.py

REFS ?= /mnt/project-files/wp1.1/seeded-refs
test: all build/aarch64/run_service
	python3 ../tests/refs/check_refs.py --refs $(REFS) --qemu $(QEMU) --build build $(MACHINES)
	python3 ../tests/refs/check_messages.py --qemu $(QEMU) --build build
	python3 ../tests/refs/check_juno_sync.py --build build --qemu $(QEMU)

# Play against upstream's sequencer (../tests/play/README.md)
test-play: $(foreach t,host aarch64,build/$(t)/play.exb build/$(t)/run_play)
	python3 ../tests/play/check_play.py
	python3 ../tests/play/check_play.py --target aarch64
	python3 ../tests/play/check_service.py

.PHONY: all sizes test test-play test-modulation

# The sample machines and LIBRARY on expander-core's BOX POOL, end to end under the runtime's C build
# (../tests/pool). Needs an expander-core checkout with services/boxpool. PYTEST_ARGS: e.g. -k dsps
EXPANDER_CORE ?= ../../../expander-core
pooltest: $(foreach s,juno dsps sampler granular chop msamp livein library,build/host/$(s).exb)
	$(MAKE) -C $(EXPANDER_CORE)/services EXPANDER_RUNTIME=$(RT) build/host/boxpool_small.exb build/host/t_puser.exb
	cd $(RT)/tests && PYTHONPATH=$(RT):$(RT)/tests EXPANDER_RUNTIME=c SERVICES_BUILD=$(abspath build/host) \
	  CORE_SERVICES_BUILD=$(abspath $(EXPANDER_CORE))/services/build/host REFS=$(REFS) \
	  python3 -m pytest -q $(abspath ../tests/pool) $(PYTEST_ARGS)

# LIBRARY's pool lists: edits against upstream's answers, records, messages, the page (../tests/library)
test-library: build/host/library.exb build/host/granular.exb
	$(MAKE) -C $(EXPANDER_CORE)/services EXPANDER_RUNTIME=$(RT) build/host/boxpool_small.exb
	cd $(RT)/tests && PYTHONPATH=$(RT):$(RT)/tests EXPANDER_RUNTIME=c SERVICES_BUILD=$(abspath build/host) \
	  CORE_SERVICES_BUILD=$(abspath $(EXPANDER_CORE))/services/build/host \
	  python3 -m pytest -q $(abspath ../tests/library) $(PYTEST_ARGS)

.PHONY: pooltest test-library

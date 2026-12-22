# SPDX-License-Identifier: GPL-3.0-or-later
# Upstream plugins (.rmp packages' sources, Plugin API 1 to 3) as EXB render services (port plan WP8.1, WP8.2).
#   make                        upstream's shipped plugins (MACHINES, MDKIT, EFFECTS below), for AArch64 (the expander) into build/aarch64/ and for this
#                               computer into build/host/
#   make noiseplethora          Noise Plethora's nine packages; fetch_np.sh gets their sources first (network)
#   make plugin DIR=FOLDER      one plugin from its own unedited folder, the same way. More variables for its Makefile
#                               go in ARGS (ARGS="V=fx")
#   make catalog                all of those under the names the card library uses, with an index: build/catalog/
#   make test                   the reference check, the shim's own tests, the C runtime (tests/README.md)
#   make sizes                  what each file and each instance takes
# Needs: an expander-runtime checkout (EXPANDER_RUNTIME, default ../../../expander-runtime), aarch64-linux-gnu-g++,
# g++, python3; qemu-aarch64-static for the tests. A plugin folder finds upstream's SDK as its Makefile says
# (../../sdk/rmp/plugin.mk).
EXPANDER_RUNTIME ?= ../../../expander-runtime
RT := $(abspath $(EXPANDER_RUNTIME))
HERE := $(CURDIR)
OV := build/rt
UP := ../upstream/plugins
QEMU ?= qemu-aarch64-static
AARCH64_PREFIX ?= aarch64-linux-gnu-
# the host build is for tests: on an x86-64 with FMA its floats contract as AArch64's do
HOST_CFLAGS ?= $(shell grep -qsw fma /proc/cpuinfo && echo -mfma)

MACHINES := sc_acid sc_grain sc_metal sc_pluck sc_snare sc_wavepad nusaw vox hush1 raffo bp303 sophie modele mist
MDKIT := mdk_md mdk_pi mdk_efm mdk_trx
EFFECTS := ufx_bbd ufx_galactic ufx_nimbus ufx_phaser ufx_pingpong
NP := np_atari np_prime np_fibo np_phase np_fm np_pw np_ring np_noise np_walk
# upstream's own test plugins: built and tested, never part of a release
TESTS := v2_test sine_test state_test fault_test
RELEASE := $(MACHINES) $(MDKIT) $(EFFECTS)
all: $(RELEASE)

# folder, a tag for its objects, more make arguments
define build
+@$(MAKE) --no-print-directory -C $(1) -f Makefile -f $(HERE)/exb.mk BUILD=$(HERE)/build/obj/aarch64/$(2) \
  A64PREFIX=$(AARCH64_PREFIX) EXB_ARCH=aarch64 EXB_OUT=$(HERE)/build/aarch64 $(3) exb
+@$(MAKE) --no-print-directory -C $(1) -f Makefile -f $(HERE)/exb.mk BUILD=$(HERE)/build/obj/host/$(2) \
  A64PREFIX= EXB_ARCH=host EXB_CFLAGS="$(HOST_CFLAGS)" EXB_OUT=$(HERE)/build/host $(3) exb
endef

$(MACHINES) $(EFFECTS) $(TESTS): $(OV)/stamp
	$(call build,$(UP)/$@,$@)
# mdkit writes its patched cymbals into its own folder (its build/, not tracked), once for all four packages
$(MDKIT): mdk_%: $(OV)/stamp mdk-patched
	$(call build,$(UP)/mdkit,$@,FAM=$*)
mdk-patched:
	+@$(MAKE) --no-print-directory -C $(UP)/mdkit FAM=pi patched
# Noise Plethora copies its algorithms' headers into its own folder (its build/, not tracked)
NPSRC := $(HERE)/build/vendor
noiseplethora: $(NP)
$(NPSRC)/stamp: fetch_np.sh
	./fetch_np.sh $(NPSRC)
$(NP): np_%: $(OV)/stamp $(NPSRC)/stamp
	$(call build,$(UP)/noiseplethora,$@,PKG=$* NPDIR=$(NPSRC)/np AUDIO=$(NPSRC)/Audio)
# (V=needs is refused: it asks for the signal bus)
api3_%: $(OV)/stamp
	$(call build,$(UP)/api3_test,$@,V=$*)
t_side: $(OV)/stamp
	$(call build,tests/t_side,$@)
plugin: $(OV)/stamp
	@test -n "$(DIR)" || { echo "make plugin DIR=<the plugin's folder>"; exit 1; }
	$(call build,$(DIR),$(notdir $(abspath $(DIR)))$(if $(ARGS),-$(subst /,_,$(subst $() ,_,$(ARGS)))),$(ARGS))

# The runtime's blob/ and tools/, as ../services does; and its linker script with the place for a plugin's entry
# table (upstream's section .rmp_entry) added
$(OV)/stamp: $(RT)/blob/exb.h $(RT)/blob/exb.ld $(RT)/tools/exbpack.py $(RT)/tools/exb.py ../services/common/add_imports.py Makefile
	mkdir -p $(OV)/platform
	cp -R $(RT)/blob $(RT)/tools $(OV)/
	cp $(RT)/platform/plat_math.h $(OV)/platform/
	python3 ../services/common/add_imports.py $(OV)
	sed 's/\*(\.data\.rel\.ro \.data\.rel\.ro\.\*)/KEEP(*(.rmp_entry)) &/' $(OV)/blob/exb.ld > $(OV)/blob/exb_rmp.ld
	grep -q rmp_entry $(OV)/blob/exb_rmp.ld
	touch $@

# the runner of the reference checks (../tests/refs/run_service.c), as ../services builds it
LOADER := $(RT)/runtime/exb_read.c $(RT)/runtime/exb_load.c
RUNNER = -O2 -std=c11 -D_DEFAULT_SOURCE -I$(RT)/runtime -I$(OV)/blob -I$(RT)/platform -I$(RT)/platform/host \
  -DPLAT_HOST_STEPPED -o $@ $< $(LOADER) $(OV)/runtime/exb_names.c -lm
$(OV)/runtime/exb_names.c: $(OV)/stamp
	@mkdir -p $(OV)/runtime
	cd $(OV) && python3 tools/exb.py write
build/aarch64/run_service: ../tests/refs/run_service.c $(LOADER) $(OV)/runtime/exb_names.c
	@mkdir -p build/aarch64
	$(AARCH64_PREFIX)gcc -static $(RUNNER)
build/host/run_service: ../tests/refs/run_service.c $(LOADER) $(OV)/runtime/exb_names.c
	@mkdir -p build/host
	gcc $(RUNNER)
build/host/two_cores: tests/two_cores.c ../tests/refs/run_service.c $(LOADER) $(OV)/runtime/exb_names.c
	@mkdir -p build/host
	gcc $(RUNNER)

FIXTURES := v2_test sine_test state_test api3_dual api3_stereo api3_setupmore api3_fx t_side
# not MIST: its voices share one random generator, upstream's way, so two of them never render as one alone does
TWO_CORES := $(filter-out mist,$(MACHINES)) $(MDKIT) $(NP)
# the two instances' knobs: P1, P2, P3, P4 as 0..127
KNOBS := 0:20,1:100,2:30,3:64 0:90,1:40,2:110,3:10
# folders of references, one a work package; where two have a plugin, both are checked
REFS ?= /mnt/project-files/wp8.1 /mnt/project-files/wp8.2
test: all noiseplethora $(FIXTURES) build/aarch64/run_service build/host/run_service build/host/two_cores
	python3 tests/check_refs.py --refs $(REFS) --qemu $(QEMU)
	python3 tests/check_shim.py --qemu $(QEMU)
	for s in $(TWO_CORES); do build/host/two_cores build/host/$$s.exb $(KNOBS) || exit 1; done
	python3 tests/check_runtime.py --runtime $(RT) --refs $(REFS)

catalog: all noiseplethora
	rm -rf build/catalog
	python3 catalog.py --out build/catalog

sizes: all noiseplethora
	@python3 ../tests/refs/sizes.py --build build $(RELEASE) $(NP)

.PHONY: all plugin catalog sizes test noiseplethora mdk-patched $(MACHINES) $(MDKIT) $(EFFECTS) $(TESTS) $(NP) t_side

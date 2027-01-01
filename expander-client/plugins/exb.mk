# SPDX-License-Identifier: GPL-3.0-or-later
# plugins/exb.mk - builds an unedited upstream plugin folder as an EXB render service (port plan WP8.1). It is read
# after the plugin's own Makefile, which has said what the plugin is made of (NAME, SRCS, INCS, CFLAGS_EXTRA, vpath,
# MANIFEST and any variables of its own), and it uses the object rules and flags of upstream's sdk/rmp/plugin.mk:
#   make -C PLUGIN_DIR -f Makefile -f .../exb.mk BUILD=OBJECT_DIR A64PREFIX=... EXB_ARCH=aarch64|host EXB_OUT=DIR exb
# plugins/Makefile makes that call. Nothing is written into the plugin's folder.
EXB_DIR := $(dir $(lastword $(MAKEFILE_LIST)))
EXB_RT := $(EXB_DIR)build/rt
SVC := $(EXB_DIR)../services/common

# The Pi package's flags as plugin.mk has them (so the float code is contracted, and C library calls are left calls,
# as in upstream's package), less what places a package's image, plus what a blob needs (blob/exb.h).
A64FLAGS := $(filter-out -fno-pic -fno-pie -mcmodel=small -ffixed-x18 $(if $(filter host,$(EXB_ARCH)),-mcpu=% -mno-outline-atomics),$(A64FLAGS)) \
  -ffp-contract=fast -fPIC -fvisibility=hidden -fno-plt -fno-stack-protector -U_FORTIFY_SOURCE $(EXB_CFLAGS)
# Upstream's Teensy Audio shim: its current graph becomes one a render core (shim/audio_cores.cpp)
EXB_AUDIO := $(if $(filter AudioStream.cpp,$(SRCS)),$(EXB_DIR)shim/audio_cores.cpp)
ifneq ($(EXB_AUDIO),)
A64FLAGS += '-Daudio_current_graph=(*exb_audio_graph())'
endif
EXB_CXX := $(A64PREFIX)g++
EXB_FLAGS := -O2 -ffp-contract=fast -std=gnu++17 -fPIC -fvisibility=hidden -fno-plt -fno-asynchronous-unwind-tables \
  -fno-stack-protector -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-builtin-rand -ffunction-sections -fdata-sections -U_FORTIFY_SOURCE -Wall -Wextra \
  -Wno-missing-field-initializers $(if $(filter host,$(EXB_ARCH)),$(EXB_CFLAGS))
EXB_LD := -shared -nostdlib -Wl,-Bsymbolic,-z,norelro,--build-id=none,--no-warn-rwx-segments,--gc-sections,-T,$(EXB_RT)/blob/exb_rmp.ld

# upstream's C library shim is left out: memcpy and the others are the runtime's (blob/exb.h, CORE)
EXB_OBJS := $(filter-out %/rmp_libc.o,$(AOBJS))
EXB_GEN := $(BUILD)/gen
EXB_SHIM := $(EXB_DIR)shim/plugin_svc.cpp $(SVC)/svc.cpp
EXB_SHIM_H := $(EXB_DIR)shim/presets.h $(wildcard $(EXB_DIR)../upstream/teensy/libraries/RytmPlugins/src/rmp_presets.*)

# Noise Plethora: its Makefile names the headers it copies and generates for its Teensy and Mac objects only
ifneq ($(NP_CLASSES),)
$(EXB_OBJS): | $(foreach c,$(NP_CLASSES),build/np/P_$(c).hpp) $(if $(PKGU),$(BUILD)/np_members.h)
endif

# 1. the plugin alone, linked, so that its tables can be read; 2. the header, ports, parameters and labels from its
# tables and its manifest; 3. the service
$(BUILD)/plugin.elf: $(EXB_OBJS) $(EXB_AUDIO) $(EXB_RT)/stamp
	$(EXB_CXX) $(EXB_LD) -Wl,-u,rmp_entry -o $@ $(EXB_OBJS) $(EXB_AUDIO:%=-I$(EXB_RT)/blob %) -lgcc
$(EXB_GEN)/plugin_gen.h: $(BUILD)/plugin.elf $(MANIFEST) $(EXB_DIR)describe.py $(wildcard $(EXB_DIR)stress/*.json) $(EXB_STRESS)
	@mkdir -p $(EXB_GEN)
	python3 $(EXB_DIR)describe.py $(BUILD)/plugin.elf $(MANIFEST) $@ $(if $(EXB_STRESS),--stress $(EXB_STRESS))
$(EXB_OUT)/$(NAME).elf: $(EXB_GEN)/plugin_gen.h $(EXB_OBJS) $(EXB_SHIM) $(EXB_AUDIO) $(SVC)/svc.h $(EXB_SHIM_H)
	@mkdir -p $(EXB_OUT)
	$(EXB_CXX) $(EXB_FLAGS) $(EXB_LD) -I$(EXB_GEN) -I$(EXB_RT)/blob -I$(SVC) -I$(SDK).. -o $@ $(EXB_SHIM) $(EXB_AUDIO) $(EXB_OBJS) -lgcc
$(EXB_OUT)/$(NAME).exb: $(EXB_OUT)/$(NAME).elf
	python3 $(EXB_RT)/tools/exbpack.py $< $@
exb: $(EXB_OUT)/$(NAME).exb
.PHONY: exb

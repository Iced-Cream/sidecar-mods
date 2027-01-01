# SPDX-License-Identifier: GPL-3.0-or-later
# The Sidecar client mod on a PC: sidecar.c over expander-core's Rytm box layer and its stand-in core
# (box/test/fakecore.c), against expander-runtime's model runtime.
#   make test       test_client.py, flashed and +Drive
#   make live       test_play_live.py, test_users_live.py, test_samples_live.py, test_second_pages_live.py, test_juno_live.py, test_outside_live.py and test_plugin_knobs_live.py: the mod with the real Play, Library, plugins and machines on expander-runtime's C runtime. Builds the
#                   services' host blobs with g++ 13. Needs expander-core 0.19.0 and an
#                   expander-runtime with taps, EXB_EV_GRANT and exb_view; PYTEST_ARGS: e.g. -k sequenced
#   make cross      compile sidecar.c as the box build does (gcc-m68k-linux-gnu, mod.src.json's flags)
# EXPANDER_CORE is an expander-core checkout with xr_mod's keys (0.19.0),
# RUNTIME expander-runtime at the commit its link/wire/PIN names, ELEK the sdk/include of an elekloader checkout with core-ar2 0.38 (ev_ob_send, core_pattern_old_locks, CORE_MACHINE_BORROW, core_knob_no_lists, core_param_word, core_sample_list_close, CORE_MACHINE_SHARE, core_drive_say and core_ext_keep).
EXPANDER_CORE ?= ../../../../expander-core
RUNTIME ?= ../../../../expander-runtime
ELEK ?= ../../../../elekloader/elekloader/sdk/include
PY ?= python3
CC ?= cc
CXX ?= c++
EC := $(abspath $(EXPANDER_CORE))
CFLAGS ?= -std=c11 -O1 -g -Wall -Wextra -Wshadow -Werror -fsanitize=undefined,address -fno-sanitize-recover=undefined
SRC := $(EC)/box/ar2/xb_ar2.c $(EC)/box/ar2/xr.c $(EC)/box/ar2/menu.c $(EC)/box/ar2/screen.c $(EC)/box/test/fakecore.c \
       sidecar_host.c $(EC)/link/xl.c $(EC)/link/wire/xw.c $(EC)/link/wire/xw_util.c
INC := -I$(ELEK) -I$(EC)/link -I$(EC)/box -Ihost -Ibuild/keys
RUN := ELEK=$(abspath $(ELEK)) XL_RUNTIME=$(abspath $(RUNTIME)) EXPANDER_CORE=$(EC) LD_PRELOAD=$(shell $(CC) -print-file-name=libasan.so) ASAN_OPTIONS=detect_leaks=0
CROSS ?= m68k-linux-gnu-
MODFLAGS := -mcpu=5475 -msoft-float -Os -fno-strict-aliasing -fno-tree-loop-distribute-patterns -Wa,-mcpu=54455 \
  -std=gnu17 -ffreestanding -fno-builtin -nostdlib -fno-pic -fno-pie -fomit-frame-pointer -Wall -Wextra -Werror

.PHONY: all test live cross
all: build/libxbsc.so

# the box layer's key codes, which expander-core takes from a stock OS file: here the ones the mod knows
build/keys/box_keys.h: make_keys.py $(EC)/box/ar2/profile.toml $(EC)/box/tools/keys.py ../play_pages.c ../../services/common/box_keys.h
	mkdir -p build/keys
	$(PY) make_keys.py $(EC) build/keys -- $(CXX) -I$(ELEK) -I$(RUNTIME)/blob

build/libxbsc.so: build/keys/box_keys.h $(SRC) ../sidecar.c ../users.c ../names.c ../browse.c ../row_names.c ../bank_list.c ../sendfx.c ../trackout.c ../inserts.c ../master.c ../buses.c ../outside.c ../play.c ../play_pages.c ../recorder.c ../samples.c ../midi.c ../knobs.c ../params.c ../modulation.c ../display.c ../scene_lock.c ../status.c ../src_view.c ../msg_box.c ../juno.c ../up_map.c host/items.h $(EC)/box/ar2/sends.c
	mkdir -p build
	$(CC) $(CFLAGS) -DXB_HOST -DXL_SPIN_MAX=2000 -DXB_RAND=0x1234567u -DXR_DISABLE=fc_disable -DXR_CORE_DECL_EXTERN -shared -fPIC $(INC) -o $@ $(SRC)

test: all
	$(RUN) $(PY) -m pytest -q -p no:cacheprovider .

live: all
	$(MAKE) -C $(RUNTIME) all
	$(MAKE) -C $(EC)/services EXPANDER_RUNTIME=$(abspath $(RUNTIME)) build/host/boxreturn.exb build/host/boxpool.exb
	$(MAKE) -C ../../services EXPANDER_RUNTIME=$(abspath $(RUNTIME)) \
	  $(patsubst %,build/host/%.exb,plaits juno daisy fm md wavetable dsps sampler granular livein chop msamp sendfx trackout play library recorder modulation display insert sendfxins master masterfx insertamp masteramp insertbus)
	$(MAKE) -C ../../plugins EXPANDER_RUNTIME=$(abspath $(RUNTIME)) sc_acid ufx_bbd hush1 sc_pluck modele mdk_md v2_test
	EXPANDER_LIVE=1 $(RUN) $(PY) -m pytest -q -p no:cacheprovider test_play_live.py test_users_live.py test_samples_live.py test_second_pages_live.py test_juno_live.py test_outside_live.py test_plugin_knobs_live.py $(PYTEST_ARGS)

# items.h as pack.py writes it, from stand-in blobs with the services' names (the cross check needs only the names)
cross:
	mkdir -p build/cross
	$(PY) make_stand_ins.py build/cross
	$(PY) $(EC)/box/tools/pack.py build/cross/items.toml --out build/cross
	$(CROSS)gcc $(MODFLAGS) -I$(ELEK) -I$(EC)/link -I$(EC)/box -Ibuild/cross -DSC_PAYLOAD=0x5c1d0001u -c ../sidecar.c -o build/cross/sidecar.o
	$(CROSS)gcc $(MODFLAGS) -I$(ELEK) -I$(EC)/link -I$(EC)/box -Ibuild/cross -c build/cross/items.c -o build/cross/items.o
	$(CROSS)size build/cross/sidecar.o build/cross/items.o
	$(CROSS)nm -u build/cross/sidecar.o
	! $(CROSS)nm -u build/cross/sidecar.o | grep ' mem'   # the box has no C library

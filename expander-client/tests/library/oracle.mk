# SPDX-License-Identifier: GPL-3.0-or-later
# tests/library/oracle.mk - builds the oracle against upstream's own core (sidecar-firmware ace19d7 with WP0.1's Linux
# patch, README.md):  make -C <sidecar-firmware>/core -f Makefile -f <this file> build/pools_oracle
POOLS_TESTS := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
$(B)/pools_oracle: $(POOLS_TESTS)oracle.cpp $(CORE_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) -o $@ $< $(CORE_OBJ) $(B)/libengines.a
# and the presets' twin (check_presets.py):  SERVICES=<this repository>/expander-client/services  ... build/preset_twin
SERVICES ?= $(POOLS_TESTS)../../services
PRESETS := presets.cpp preset_lists.cpp preset_index.cpp old_presets.cpp
$(B)/preset_twin: $(POOLS_TESTS)preset_twin.cpp $(wildcard $(SERVICES)/library/*preset* $(SERVICES)/common/*.h) $(CORE_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) -g -fsanitize=address,undefined -fno-sanitize=vptr -ffunction-sections -Wl,--gc-sections -I../pi/engine -I$(SERVICES)/common -I$(SERVICES)/build/rt/blob -o $@ $< \
	  $(addprefix $(SERVICES)/library/,$(PRESETS)) ../pi/engine/presetweb.cpp $(CORE_OBJ) $(B)/libengines.a
# and 0.5.3's own bundle job over a card folder (test_bundles.py), linked from the objects:  ... build/bundle_oracle
$(B)/bundle_oracle: tests/demo/bundle_tool.cpp $(CORE_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) -o $@ $< $(CORE_OBJ) $(B)/libengines.a
# and its status pages' pictures (test_pages.py):  ... build/pages_oracle
$(B)/pages_oracle: $(POOLS_TESTS)pages_oracle.cpp $(CORE_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) -o $@ $< $(CORE_OBJ) $(B)/libengines.a
# and its LFO and MORPH pages' (test_mod_pages.py):  ... build/mod_pages_oracle
$(B)/mod_pages_oracle: $(POOLS_TESTS)mod_pages_oracle.cpp $(CORE_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) -o $@ $< $(CORE_OBJ) $(B)/libengines.a
# and CHOP's editor's (test_chop_page.py):  ... build/chop_page_oracle
$(B)/chop_page_oracle: $(POOLS_TESTS)chop_page_oracle.cpp $(CORE_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) -o $@ $< $(CORE_OBJ) $(B)/libengines.a

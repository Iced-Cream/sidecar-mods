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
# and the check of a bundle's texts (check_texts.cpp), which reads six of its sources in; the port's chains.cpp has upstream's names, so its namespace gets another:  SERVICES=...  build/check_texts
TEXTS_OBJ := $(filter-out $(addprefix $(B)/obj/,lfo.o mod/scene.o mod/xypad.o mod/learn.o seq/seq.o fx/insert_card.o),$(CORE_OBJ))
TEXTS_SRC := library/kit_texts.cpp library/ins_text.cpp modulation/chains.cpp modulation/send_labels.cpp
TEXTS_PORT := $(patsubst %.cpp,$(B)/texts/%.o,$(TEXTS_SRC))
$(B)/texts/%.o: $(SERVICES)/%.cpp $(wildcard $(SERVICES)/library/*_text*.h $(SERVICES)/modulation/*.h)
	@mkdir -p $(dir $@)
	$(CXX) -std=c++17 -O1 -g -w -fsanitize=address -Dcore=port_core -Dsniprintf=snprintf -I$(SERVICES)/library/shim -I$(SERVICES)/common -I$(SERVICES)/shim \
	  -I$(SERVICES)/../upstream/core -c -o $@ $<
$(B)/check_texts: $(POOLS_TESTS)check_texts.cpp $(TEXTS_PORT) $(TEXTS_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) -w -fsanitize=address -o $@ $< $(TEXTS_PORT) $(TEXTS_OBJ) $(B)/libengines.a
# and its sample editor (test_sedit.py):  ... build/sedit_oracle
$(B)/sedit_oracle: $(POOLS_TESTS)sedit_oracle.cpp $(CORE_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) -o $@ $< $(CORE_OBJ) $(B)/libengines.a
# and its SAMPLE EDIT page's (test_sedit_page.py):  ... build/sedit_page_oracle
$(B)/sedit_page_oracle: $(POOLS_TESTS)sedit_page_oracle.cpp $(CORE_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) -o $@ $< $(CORE_OBJ) $(B)/libengines.a
# and the pictures over the Rytm's SRC page (test_src_page.py):  ... build/src_page_oracle
$(B)/src_page_oracle: $(POOLS_TESTS)src_page_oracle.cpp $(CORE_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) -o $@ $< $(CORE_OBJ) $(B)/libengines.a
# and the SCOPE page's (test_scope_page.py), from its own file without the rest of the core:  ... build/scope_oracle
$(B)/scope_oracle: $(POOLS_TESTS)scope_oracle.cpp ui/page_scope.cpp ui/canvas.cpp ui/widgets.cpp
	@mkdir -p $(B)
	$(CXX) -std=c++17 -O1 -w -DCORE_UI_TOOLS=1 -Dsniprintf=snprintf -I. -Ihost -o $@ $< ui/canvas.cpp ui/widgets.cpp

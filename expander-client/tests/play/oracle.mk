# SPDX-License-Identifier: GPL-3.0-or-later
# tests/play/oracle.mk - builds the oracle against upstream's own core (sidecar-firmware ace19d7 with WP0.1's Linux
# patch, README.md):  make -C <sidecar-firmware>/core -f Makefile -f <this file> build/play_oracle
PLAY_TESTS := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
WRAP := _ZN4core4inst6seq_onEiiiRKNS_3seq7PolyCfgE _ZN4core4inst7seq_offEii \
  _ZN4core4inst7play_onEiiiRKNS_3seq7PolyCfgE _ZN4core4inst8play_offEii
$(B)/play_oracle: $(PLAY_TESTS)oracle.cpp $(PLAY_TESTS)rytm.h $(CORE_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) $(WRAP:%=-Wl,--wrap=%) -o $@ $< $(CORE_OBJ) $(B)/libengines.a

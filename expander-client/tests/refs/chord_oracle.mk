# SPDX-License-Identifier: GPL-3.0-or-later
# tests/refs/chord_oracle.mk - builds the oracle of check_chords.py against upstream's own core (sidecar-firmware ace19d7;
# on Linux as README.md, "Chords", says):  make -C <sidecar-firmware>/core -f Makefile -f <this file> build/chord_oracle
REFS_TESTS := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
$(B)/chord_oracle: $(REFS_TESTS)chord_oracle.cpp $(CORE_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) -o $@ $< $(CORE_OBJ) $(B)/libengines.a

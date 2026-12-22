# SPDX-License-Identifier: GPL-3.0-or-later
# tests/library/oracle.mk - builds the oracle against upstream's own core (sidecar-firmware ace19d7 with WP0.1's Linux
# patch, README.md):  make -C <sidecar-firmware>/core -f Makefile -f <this file> build/pools_oracle
POOLS_TESTS := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
$(B)/pools_oracle: $(POOLS_TESTS)oracle.cpp $(CORE_OBJ) $(B)/libengines.a
	$(CXX) $(CXXFLAGS) -o $@ $< $(CORE_OBJ) $(B)/libengines.a

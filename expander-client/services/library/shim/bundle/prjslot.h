// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/bundle/prjslot.h - upstream core/bundle/prjslot.h asks what becomes of a project slot's files. Here
// they are records of the project and go with it: nothing is ever asked.
#pragma once
namespace core {
namespace prjslot {
inline int ask() { return 0; }
inline const char* ask_line(int) { return ""; }
inline const char* ask_footer() { return ""; }
inline void answer(bool) {}
inline const char* last() { return ""; }
}  // namespace prjslot
}  // namespace core

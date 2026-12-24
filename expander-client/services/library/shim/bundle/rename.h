// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/bundle/rename.h - upstream core/bundle/rename.h asks if a project renamed on the Rytm keeps its files. Here
// they are records of the project and go with it: nothing is ever asked.
#pragma once
namespace core {
namespace rename {
enum State : int { kIdle = 0, kAsk };
inline int state() { return kIdle; }
inline const char* from() { return ""; }
inline const char* to() { return ""; }
inline int files() { return 0; }
inline int answer(bool) { return 0; }
inline const char* last() { return ""; }
}  // namespace rename
}  // namespace core

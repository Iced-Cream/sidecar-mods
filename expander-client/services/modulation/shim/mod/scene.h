// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/mod/scene.h - of upstream core/mod/scene.h (sidecar-firmware ace19d7), what the MORPH page asks.
// The scenes are the service's own (../../scene.h), which have upstream's fields; the calls are in ../../page_state.h.
#pragma once
#include "../../scene.h"

namespace core {
namespace scene {
using modsvc::kFaderMax;
using modsvc::kLearn;
using modsvc::kPage;
using modsvc::kQperf;
using modsvc::kQpMutedOnly;
using modsvc::kScenes;
using modsvc::kTouch;
using modsvc::kWeb;
using modsvc::QpView;
using modsvc::Scene;
using State = modsvc::Scenes;

const State& state();
bool lock(int n, mod::Tid t, uint16_t v);
bool unlock(int n, mod::Tid t);
void clear(int n);
void set_ab(int a, int b);
void set_sel(int n);
void set_fader(uint16_t v, int source);
int fader_played();
int fader_source();
QpView qperf_view();
bool qp_wants_knob();
int qp_mode();
int rytm_kit();
int kit_note(uint32_t now_ms);
bool locked();
inline bool edit() { return false; }         // a scene's side held on another page: not in the port
inline int edit_side() { return -1; }
}  // namespace scene
}  // namespace core

// SPDX-License-Identifier: GPL-3.0-or-later
// A test plugin for the shim (../check_shim.py), Plugin API 3: a machine with a side input in stereo and a view.
//   out L = aux L * GAIN * velocity while the gate is open, out R the same of aux R. view 3: one line of text.
#include "rmp/rmp_api3.h"

typedef struct { float gain, vel; int32_t gate; } side;

static int32_t s_init(const rmp_host *h) {
  const rmp3_host *x = rmp3_host_of(h);
  return x && x->caps & RMP3_CAP_AUDIO_IN ? 0 : 1;
}
static void s_note_on(void *st, float note, float vel) { side *s = st; (void)note; s->vel = vel, s->gate = 1; }
static void s_note_off(void *st) { ((side *)st)->gate = 0; }
static void s_params(void *st, const float *p) { ((side *)st)->gain = p[0] / 127.0f; }
static void s_render(void *st, const rmp3_block *b) {
  const side *s = st;
  const float g = s->gate ? s->gain * s->vel : 0.0f;
  for (int32_t i = 0; i < b->n; ++i) {
    b->out[0][i] = b->aux[0][i] * g;
    if (b->out[1]) b->out[1][i] = b->aux[1][i] * g;
  }
}
static int32_t s_view(void *st, int32_t id, rmp3_view *v) {
  (void)st;
  if (id != 3) return -1;
  v->kind = RMP3_VIEW_TEXT, v->lines = 1, v->text[0][0] = 'O', v->text[0][1] = 'K', v->text[0][2] = 0;
  return 0;
}
static const rmp3_plugin g3 = {
  .magic = RMP3_MAGIC, .size = sizeof(rmp3_plugin), .minor = RMP3_MINOR,
  .kind = RMP3_KIND_MACHINE, .places = RMP3_AT_VOICE, .needs = RMP3_CAP_AUDIO_IN, .wants = RMP3_CAP_STEREO,
  .out_channels = 2, .aux_channels = 2, .render = s_render, .view = s_view,
};
RMP_ENTRY const rmp_plugin rmp_entry = {
  .magic = RMP_PLUGIN_MAGIC, .api = 3u, .state_bytes = sizeof(side), .cpu_permille = 5,
  .init = s_init, .note_on = s_note_on, .note_off = s_note_off, .params = s_params,
  .reserved = { [RMP_P_V3] = RMP_FN(&g3) },
};

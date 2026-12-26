// SPDX-License-Identifier: GPL-3.0-or-later
// tests/play/views.h - the touchscreen's SEQ and SONG views as a line of text, for oracle.cpp and run_play.c: check_touch.py
// compares the two. Counters that only say "it changed" (gen, ne_gen) are left out.
#pragma once
#include <stdio.h>

#include "sidecar_seqed.h"
#include "sidecar_song.h"

static void print_seq(const sidecar_seq_view_t* v, int playhead) {
  printf("valid=%d track=%d tracks=%d,%d,%d,%d pattern=%d project=%s machine=%s length=%d npages=%d dnote=%d dvel=%d dlen=%d transport=%d "
         "bpm10=%d undo=%d redo=%d show_req=%u swing=%d poly=%d,%d,%d poly_info=%s speed=%d dir=%d key=%d scale=%d qnt=%d rnd=%d,%d,%d "
         "seed=%d,%d edit_page=%d ne=%d,%d,%d,%d playhead=%d chord=",
         v->valid, v->track, v->tracks[0], v->tracks[1], v->tracks[2], v->tracks[3], v->pattern, v->project, v->machine, v->length, v->npages,
         v->dnote, v->dvel, v->dlen, v->transport, v->bpm10, v->undo, v->redo, v->show_req, v->swing, v->poly_voices, v->poly_alloc,
         v->poly_unison, v->poly_info, v->speed, v->dir, v->key, v->scale, v->qnt, v->rnd_mode, v->rnd_oct, v->rnd_wght, v->seed,
         v->seed_fixed, v->edit_page, v->ne_on, v->ne_step, v->ne_pitch, v->ne_sel, playhead);
  for (int i = 0; i < SEQED_CHORDS; ++i) printf("%s,", v->chord[i]);
  printf(" steps=");
  for (int i = 0; i < SEQED_STEPS; ++i)
    if (v->locks[i] || v->cond[i] || v->xstep[i] || v->rt_cnt[i] || v->rt_mode[i] || v->fx_cmd[i] || v->fx_val[i] || v->lcond[i] || v->arpl[i])
      printf("%d:%d.%d.%d.%d.%d.%d.%d.%d.%d,", i, v->locks[i], v->cond[i], v->xstep[i], v->rt_cnt[i], v->rt_mode[i], v->fx_cmd[i],
             v->fx_val[i], v->lcond[i], v->arpl[i]);
  printf(" n=%d notes=", v->n);
  for (int i = 0; i < v->n; ++i)
    printf("%d.%d.%d.%d.%d.%d,", v->note[i].step, v->note[i].micro, v->note[i].pitch, v->note[i].vel, v->note[i].len, v->note[i].flags);
}

static void print_song(const sidecar_song_view_t* v) {
  printf("valid=%d state=%d name=%s project=%s msg=%s config=%s cfg_wrong=%d", v->valid, v->state, v->name, v->project, v->msg, v->config,
         v->cfg_wrong);
  for (int i = 0; i < SSG_CFG_ROWS; ++i) printf(" row%d=%s", i, v->cfg_row[i]);
  printf(" length=%u playhead=%u events=%u bpm10=%d pattern=%d takes=%d take_i=%d recovered=%d settings=%d undo=%d show_req=%u", v->length,
         v->playhead, v->events, v->bpm10, v->pattern, v->takes, v->take_i, v->recovered, v->settings, v->undo, v->show_req);
  const ssg_block_t* const b[3] = {v->blocks, v->mutes, v->scenes};
  const int bn[3] = {v->nblocks, v->nmutes, v->nscenes};
  static const char* const names[3] = {"blocks", "mutes", "scenes"};
  for (int k = 0; k < 3; ++k) {
    printf(" %s=", names[k]);
    for (int i = 0; i < bn[k]; ++i) printf("%u-%u:%d,", b[k][i].t0, b[k][i].t1, b[k][i].v);
  }
  printf(" perf=");
  for (int i = 0; i < v->nperf; ++i) printf("%u:%d,", v->perf[i].t, v->perf[i].v);
  printf(" tempo=");
  for (int i = 0; i < v->ntempo; ++i) printf("%u:%d,", v->tempo[i].t, v->tempo[i].v);
  printf(" marks=");
  for (int i = 0; i < v->nmarks; ++i) printf("%u,", v->marks[i]);
  for (int k = 0; k < v->nlanes; ++k) {
    printf(" lane=%s/%d:", v->lane[k].label, v->lane[k].sidecar);
    for (int i = 0; i < v->lane[k].n; ++i) printf("%u:%d,", v->lane[k].p[i].t, v->lane[k].p[i].v);
  }
}

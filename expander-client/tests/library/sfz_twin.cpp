// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/sfz_twin.cpp - what a reader makes of the texts of a file, as text (check_sfz.py). Built twice: against
// upstream's own core/msamp (-DUPSTREAM: parse()), and against the Library's, read a few characters a call.
//   sfz_twin FILE      u32 length, text, ..; for each a line with the counts, then its samples and regions
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "msamp/sfz.h"
#include "msamp/elmulti.h"

using namespace core::msamp;

static Region region[1024];
static char sample[512][kPath];

int main(int, char** v) {
  FILE* f = fopen(v[1], "rb");
  uint32_t n, k = 0;
  while (f && fread(&n, 4, 1, f) == 1) {
    std::vector<char> t(n + 1);
    if (n && fread(t.data(), 1, n, f) != n) return 1;
    Desc d;
    memset(&d, 0, sizeof d);
    d.regions = region, d.max_regions = 1024, d.samples = sample, d.max_samples = 512;
    memset((void*)region, 0, sizeof region);
#ifdef UPSTREAM
    const bool ok = parse(t.data(), (int)n, "/Samples/Set", &d);
#else
    static const int kBites[] = {1, 7, 64, 512, 100000};
    alignas(8) static uint8_t mem[kReadBytes];
    memset(mem, 0xA5, sizeof mem);
    read_open(mem, t.data(), (int)n, "/Samples/Set", &d, is_elmulti(t.data(), (int)n));
    int r;
    while ((r = read_more(mem, kBites[k % 5])) == 1) {}
    const bool ok = r == 0;
#endif
    printf("%u %d %d %d %d %d %d %d [%s] [%s]\n", k++, ok, d.nregions, d.nsamples, d.ignored, d.skipped, d.malformed, d.load,
           d.first_ignored, d.err);
    for (int i = 0; i < d.nsamples; ++i) printf("s %s\n", sample[i]);
    for (int i = 0; i < d.nregions; ++i) {
      const Region& g = region[i];
      printf("r %d %d %d %d %d %d %d %d %d %d", g.sample, g.lokey, g.hikey, g.keycenter, g.lovel, g.hivel, g.trigger, g.loop_mode,
             g.transpose, g.pitch_keytrack);
      printf(" %u %u %u %u %u %u", g.offset, g.end, g.loop_start, g.loop_end, g.seq_length, g.seq_position);
      for (float x : {g.tune, g.volume, g.amplitude, g.pan, g.width, g.position, g.amp_veltrack, g.lorand, g.hirand, g.attack, g.hold,
                      g.decay, g.sustain, g.release})
        printf(" %a", (double)x);
      printf("\n");
    }
  }
  return 0;
}

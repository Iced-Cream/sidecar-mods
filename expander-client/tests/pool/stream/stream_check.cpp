// SPDX-License-Identifier: GPL-3.0-or-later
// tests/pool/stream/stream_check.cpp - what upstream 0.5.3 plays when it streams a sample: its StreamVoice
// (upstream/core/engines/stream_voice.h, unchanged) on a file that is always read in time, and voices.cpp's last step
// without a resonator (tanhf(x) * 0.7 * 32767). test_streams.py compares the machines with it.
//   stream_check RAW CHANNELS RATE SEMITONES START END REVERSE LOOP LEVEL PAIR CHUNKS     (START, END: 0..120)
// RAW: int16 frames; the answer, on stdout: int16 L R of CHUNKS x 12 frames.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>

#include "../../../upstream/core/engines/stream_voice.h"

int main(int argc, char** argv) {
  if (argc != 12) return 2;
  FILE* f = fopen(argv[1], "rb");
  if (!f) return 1;
  std::vector<uint8_t> d;
  uint8_t b[4096];
  for (size_t n; (n = fread(b, 1, sizeof b, f)) > 0;) d.insert(d.end(), b, b + n);
  fclose(f);
  const float semis = (float)atof(argv[4]), start = (float)atof(argv[5]) / 120.0f, end = (float)atof(argv[6]) / 120.0f;
  const bool rev = atoi(argv[7]), loop = atoi(argv[8]), pair = atoi(argv[10]);
  static uint8_t head[rytm::StreamVoice::kHead], ring[rytm::StreamVoice::kRingBytes];
  rytm::StreamVoice v;
  v.attach(head, ring);
  card::FileRec r = {"", (uint16_t)atoi(argv[2]), 16, 0, (uint32_t)d.size(), (uint32_t)atoi(argv[3])};
  core::File file;
  file.d = d.data(), file.n = d.size();
  if (!v.prepare(r, file, 0, 0, start, rev)) return 1;
  v.trigger();
  for (int k = atoi(argv[11]); k > 0; --k) {
    while (v.refill()) {}
    float l[12], q[12];
    v.render(semis, start, end, loop, (float)atof(argv[9]), l, 12, pair ? q : nullptr);
    for (int i = 0; i < 12; ++i) {
      const float o[2] = {l[i], pair ? q[i] : l[i]};
      for (float x : o) {
        const float y = tanhf(x) * 0.7f * 32767.0f;
        const int16_t s = (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
        fwrite(&s, 2, 1, stdout);
      }
    }
  }
  return v.underruns() ? 3 : 0;
}

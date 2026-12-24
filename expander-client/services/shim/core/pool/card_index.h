// SPDX-License-Identifier: GPL-3.0-or-later
// services/shim/core/pool/card_index.h - what upstream's StreamVoice (../upstream/core/engines/stream_voice.h, unchanged)
// takes from core/pool/card_index.h and from the board's core::File, for a service: here a "file" is a sample of
// expander-core's box pool, its frames as the pool gives them, int16 in one or two channels from byte 0 on. The reads are
// in ../msamp/cardq.h. (-Ishim/core/pool is what finds the header's "../pool/card_index.h" and "../msamp/cardq.h" here.)
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace core {

// A sample's frames on the card. Its owner, the machine, keeps the slot up to date: LIBRARY may load the sample anew, into
// another slot, while it plays (the start of a long sample first, then all of it).
struct PoolFile {
  int slot = -1;
  uint32_t frames = 0;      // the file's
  int ch = 1;
  uint32_t within = 0;      // the next read is needed so soon: frames of the box from now
};
class File {
 public:
  explicit File(PoolFile* p = nullptr) : p_(p) {}
  bool isOpen() const { return p_; }
  void close() { p_ = nullptr; }
  PoolFile* file() const { return p_; }
  // StreamVoice's reads without a card queue: never called, cardq::worker() is true
  bool seekSet(uint64_t) { return false; }
  int read(void*, size_t) { return -1; }

 private:
  PoolFile* p_;
};

}  // namespace core

namespace card {

struct FileRec {
  char name[1];
  uint16_t channels, bits;
  uint32_t data_offset, data_len, rate;
};
struct Index {
  bool file(int, int, FileRec*) { return false; }
  bool open(int, const FileRec&, core::File*) { return false; }
};

}  // namespace card

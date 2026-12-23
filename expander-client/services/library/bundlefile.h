// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/bundlefile.h - a project bundle as a file, <NAME>.sidecar.zip (port plan WP5.2): the zip's headers and
// the manifest, written and read a bounded piece at a time, with no card access. Same format as 0.5.3, both ways. Replaces
// sidecar-firmware ace19d7 core/bundle/zip.cpp and manifest.cpp, which do a whole directory or manifest in one call.
//
//   the zip   stored entries, CRC-32 and size in each local header, no data descriptors (0.5.3 refuses them, so the
//             runtime's EXB_JOB_PACK cannot write one), no ZIP64, each entry's data at a multiple of 4096 bytes,
//             manifest.json first
//   read as   untrusted: sizes and names checked between the directory, the local headers and the manifest
// Checked against upstream's code: ../../tests/library/bundle_check.cpp.
#pragma once
#include <stdint.h>

#include "../../upstream/core/bundle/json.h"
#include "../../upstream/core/lib/sha256.h"

namespace bundle {

constexpr uint32_t kAlign = 4096;
constexpr uint64_t kMost = 0x100000000ull - 65536;     // a bundle's bytes
constexpr int kEntries = 4096, kPaths = 8192, kMissing = 256;   // upstream's
constexpr int kName = 201, kCardPath = 201;            // with the end
constexpr uint32_t kText = 1u << 20;                   // the manifest's
constexpr int kLocal = 30 + kName + kAlign + 6;        // a local header at most, as written here
constexpr int kCentral = 46 + kName, kEnd = 22;

enum Kind : uint8_t { kPool = 0, kProject, kSample, kSfz, kTake, kSong, kSeq, kPackage, kRytm, kKinds };

struct Entry {
  char name[kName];
  uint8_t kind;
  bool abs_refs;                   // an .sfz that names samples from the card's root on
  uint32_t size, crc;
  uint8_t sha[32];
  uint32_t local, data;            // in the zip
  int first, paths;                // its card paths, in Manifest::path
  char fmt[16];
  int fmt_ver;
  int next;                        // in its name's chain
};
struct Manifest {
  int version, min_reader;
  char created[24], clock[12], sidecar[32], board[8];
  char rytm_name[24], key[24];
  struct { char name[16]; int ver; } formats[8];
  int n_formats, sqp, song, slots;
  int n, n_paths, n_missing;
  int n_slots;                     // user machines it names
  char slot_id[5][32], slot_ver[5][12], slot_name[5][12];   // (the last three only written)
  int slot_no[5], slot_fp[5];
  Entry e[kEntries];
  char path[kPaths][kCardPath];
  char missing[kMissing][kCardPath];
  int chain[4096];                 // entries by name, -1 none

  void clear();
  int add(const char* name, int kind);              // -1: no room, or the name is there or not allowed
  bool add_path(int entry, const char* path);       // an entry's together, right after add()
  int find(const char* name) const;
  void add_missing(const char* path);
  void add_format(const char* name, int ver);
};
bool name_ok(const char* name);    // relative, no "..", no '\\', ':' or control characters

// The manifest's text into buf. step(): 1 more to do, 0 done (len), -1 no room
struct ManifestWriter {
  core::bundle::JOut o;
  const Manifest* m;
  int at, rytm;                    // the entry, and the last of the Rytm's own
  uint64_t bytes;
  int count[kKinds];
  void start(const Manifest* what, char* buf, uint32_t cap);
  int step();
  uint32_t len() const { return o.n; }
};
// ... and from text that stays where it is until done. step(): 1, 0 done, -1 refused: err
struct ManifestReader {
  core::bundle::JIn j;
  Manifest* m;
  uint8_t in;                      // 0 between its members, 1 in "entries", 2 in "missing"
  bool format, entries;
  char err[96];
  void start(const char* text, uint32_t n, Manifest* to);
  int step();

 private:
  bool bad(const char* what);
  bool str(char* out, int cap, const char* what);
  bool num(int64_t* v, int64_t lo, int64_t hi, const char* what);
  bool member(const char* k);
  bool entry();
  int end();
};

// Writing: a header's bytes into buf. put_local also says where the entry and its data are. 0: over kMost
int put_local(Entry* e, uint64_t at, uint32_t dos, uint8_t* buf);
int put_central(const Entry& e, uint32_t dos, uint8_t* buf);
int put_end(int entries, uint32_t cd_at, uint32_t cd_size, uint8_t* buf);
uint32_t dos_time(uint32_t epoch);                  // date << 16 | time; 0 seconds: 1980

// Reading: the end, then each directory entry, then each local header. err says why not
struct Dir { uint32_t at, size; int n; };
bool get_end(const uint8_t* last22, uint64_t file, Dir* d, const char** err);
int get_central(const uint8_t* p, uint32_t left, const Dir& d, Entry* e, const char** err);   // its bytes, -1 refused
bool get_local(const uint8_t* p, uint32_t n, uint64_t end, Entry* e, const char** err);        // end: where the next starts

}  // namespace bundle

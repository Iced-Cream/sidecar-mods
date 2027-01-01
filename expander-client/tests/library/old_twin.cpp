// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/old_twin.cpp - the Library's import of a 0.5.3 project's pool files (old_lists.h, with the pool lists it
// writes) beside upstream's own reader of them (core/lib/pools_fmt.cpp, core/fmt/fmt.cpp), on the texts of a file
// (check_old.py). The card is these texts: a read ends a call later, at most what was asked for.
//   old_twin FILE      u32 length, text, .. in fours: samples.pool.txt, wavetables.., instruments.., pool-used.txt
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

#include "../../services/library/instruments.h"
#include "../../services/library/old_lists.h"
#include "../../services/library/pools.h"
#include "fmt/fmt.h"
#include "lib/pools.h"
#include "lib/pools_fmt.h"

namespace up = core::pools;

// ---- the card and the runtime
static std::string text[4], said;
static std::map<std::string, std::string> kept;
static const char* const kFiles[] = {"samples.pool.txt", "wavetables.pool.txt", "instruments.pool.txt", "pool-used.txt"};
static int jobs, result, got;
extern "C" {
int exb_file_read(const char* name, uint64_t from, void* buf, int n) {
  for (int i = 0; i < 4; ++i)
    if (name == std::string("shared/rytm/projects/@005/") + kFiles[i]) {
      result = EXB_DONE_OK, got = (int)text[i].copy((char*)buf, (size_t)n, from);
      return ++jobs;
    }
  printf("asked for %s\n", name), exit(1);
}
int exb_file_write(const char* name, const void* data, int n) {
  kept[name] = std::string((const char*)data, (size_t)n), result = EXB_DONE_OK, got = n;
  return ++jobs;
}
int exb_file_list(const char*, uint32_t, struct exb_file*, int) { return result = EXB_DONE_OK, got = 1, ++jobs; }
int exb_job_cancel(int) { return 0; }
int exb_project(struct exb_project*) { return -1; }
void exb_log(const char* t) { said += t, said += '\n'; }
extern "C" uint64_t exb_now(void) { return 0; }
int exb_rec_get(int, int, void*, int) { return -1; }
int exb_rec_put(int, int, const void*, int) { return -1; }
}
namespace inst {
void sfz_name(const uint8_t* key, char out[32]) { snprintf(out, 32, "%02x%02x%02x%02x", key[0], key[1], key[2], key[3]); }
}
namespace card {
const char* state_text(int) { return ""; }
void Index::hash_soon(int) {}
uint32_t key_of(const char*) { return 0; }
int Index::find(const char*) const { return -1; }
State Index::resolve(const uint8_t*, uint64_t, const char*, int*) const { return kMissing; }
}

// ---- what upstream reads, as rows here
struct Want {
  std::vector<pools::Entry> e;
  std::map<std::string, std::string> kept;
  std::string key, members;
  int list, at, n, left;
};
static void members(Want* w) {
  if (w->at >= 0) w->e[w->at].frames = (uint32_t)w->n;
  if (w->at >= 0 && w->n && w->n <= 512 && !w->key.empty())
    w->kept[w->key] = std::string{'M', (char)inst::kKeepVersion, (char)w->n, (char)(w->n >> 8)} + w->members;
  w->at = -1, w->n = 0, w->members.clear(), w->key.clear();
}
static bool line(void* x, const up::text::Line& l) {
  Want* w = static_cast<Want*>(x);
  if (l.member) {
    char m[40] = {};
    if (l.ref.has_sha) memcpy(m, l.ref.sha, 32), memcpy(m + 32, &l.ref.size, 8);
    return w->members.append(m, 40), ++w->n, true;
  }
  members(w);
  pools::Entry& e = w->e[l.code];
  memset(&e, 0, sizeof e);
  e.type = l.type, e.id = l.id;
  if (pools::has_file(e)) {
    const std::string path = std::string("/shared") + l.ref.hint;
    if (path.size() >= sizeof e.path || !up::accepts_file(w->list, path.c_str())) return e.type = pools::kEmpty, e.id = 0, ++w->left, true;
    memcpy(e.path, path.c_str(), path.size()), e.frames = l.frames, e.rate = l.rate, e.ch = l.ch, e.size = l.ref.size;
    if ((e.has_sha = l.ref.has_sha)) memcpy(e.sha, l.ref.sha, 32);
    if (l.type == pools::kInstrument) {
      char k[32];
      w->at = l.code;
      if (e.has_sha) inst::sfz_name(e.sha, k), w->key = k;
    }
  }
  snprintf(e.name, sizeof e.name, "%s", l.name);
  return true;
}
static uint16_t want_used[3][1024];
static bool want_ram[3][1024], want_all[3];
static bool used(void*, const up::text::Used& u) {
  if (u.ram == 2) want_all[u.list] = true;
  else if (u.ram) want_ram[u.list][u.code] = true;
  else want_used[u.list][u.code] = (uint16_t)(!u.count ? 1 : u.count > 0xFFFF ? 0xFFFF : u.count);
  return true;
}
static const char* const kFormats[] = {"samplepool", "wtpool", "instpool", "poolused"};
static int head(int i, uint32_t* body) {   // 0 read, 1 damaged, 2 newer
  core::fmt::Sniffed s;
  const core::fmt::Bytes b = {(const uint8_t*)text[i].data(), (uint32_t)text[i].size()};
  if (!core::fmt::text_header(b, kFormats[i], &s)) return 1;
  return *body = s.body, s.min_reader > 1 && s.version > 1 ? 2 : 0;
}

static pools::Pools port;
static old::Lists lists;
static bool take(void*, const char* key) { return key && lists.start(key); }
static void moved(void*, int, int) {}

int main(int, char** v) {
  FILE* f = fopen(v[1], "rb");
  uint32_t n, files = 0, rows = 0, locked = 0, sets = 0;
  static int adopt = -1;
  for (;; ++files) {
    for (auto& t : text) {
      if (fread(&n, 4, 1, f) != 1) return printf("%u %u %u %u\n", files, rows, locked, sets), 0;
      t.resize(n);
      if (n && fread(&t[0], 1, n, f) != n) return 1;
    }
    memset((void*)&port, 0, sizeof port);
    port.init();
    port.moved = moved, port.take_old = take, port.load = -1;
    lists.init(&port, &adopt);
    kept.clear(), said.clear();
    char answer[200];
    txt::Out o(answer, sizeof answer);
    port.command("pool=import:@005", false, &o);
    for (long k = 0; lists.busy(); ++k) {
      if (k > 100000) return printf("project %u: it does not end\n", files), 1;
      lists.step(1000 * (uint64_t)k);
      for (int* job : {&lists.job, &lists.keep_job})
        if (*job > 0) {
          struct exb_event e = {};
          e.type = EXB_EV_DONE, e.a = (uint32_t)*job, e.b = (uint32_t)result, e.n = (uint32_t)got;
          lists.done(e);
        }
    }
    auto differs = [&](const char* what, int i, int c) {
      printf("project %u, %s: list %d, %d\nport: %s", files, what, i, c, said.c_str());
      return 1;
    };
    if (port.load != -1) return differs("still loading", 0, 0);
    std::map<std::string, std::string> keep;
    int own = 0;
    for (int i = 0; i < 3; ++i) {
      Want w = {std::vector<pools::Entry>(1024), {}, "", "", i, -1, 0, 0};
      memset((void*)w.e.data(), 0, 1024 * sizeof w.e[0]);
      for (int c = 0; c < 1024; ++c) w.e[c].type = pools::row_of(c) ? pools::kEmpty : pools::kOff;
      uint32_t body = 0;
      char why[80];
      int bad = head(i, &body);
      if (!bad && !up::text::parse(i, text[i].data() + body, (uint32_t)text[i].size() - body, line, &w, why, sizeof why)) bad = 1;
      if (!bad) members(&w), own |= 1 << i;
      if (bad) w.kept.clear();
      for (auto& k : w.kept) keep[k.first] = k.second;
      if (port.l[i].locked != (bad != 0) || port.l[i].own != !bad) return differs(bad ? "not refused" : "refused", i, bad);
      if (bad && !strstr(port.l[i].why, bad == 2 ? "newer" : "cannot be read")) return differs("why", i, bad);
      locked += bad != 0;
      for (int c = 0; c < 1024; ++c) {
        const pools::Entry &a = port.e[i][c], &b = w.e[c];
        if (bad ? a.type >= pools::kSample
                : a.type != b.type || a.id != b.id || a.ch != b.ch || a.frames != b.frames || a.rate != b.rate || a.size != b.size ||
                      a.has_sha != b.has_sha || memcmp(a.sha, b.sha, 32) || strcmp(a.path, b.path) || (b.name[0] && strcmp(a.name, b.name)))
          return printf("%d/%d frames %u/%u, %s / %s, %s / %s\n", a.type, b.type, a.frames, b.frames, a.path, b.path, a.name, b.name), differs("row", i, c);
        rows += a.type >= pools::kSample;
      }
    }
    // Of a list that is damaged further on, samples it had by then may be kept: what they are named by is their content
    for (auto& k : keep)
      if (!kept.count(k.first) || (kept.size() == keep.size() && kept[k.first] != k.second)) return differs(("kept " + k.first).c_str(), 0, 0);
    sets += (uint32_t)keep.size();
    uint32_t body = 0;
    memset(want_used, 0, sizeof want_used), memset(want_ram, 0, sizeof want_ram), memset(want_all, 0, sizeof want_all);
    if (own && !head(3, &body) && up::text::parse_used(text[3].data() + body, (uint32_t)text[3].size() - body, used, nullptr, nullptr, 0))
      for (int i = 0; i < 3; ++i)
        for (int c = 0; c < 1024; ++c)
          if (own >> i & 1 && (port.e[i][c].ram != want_ram[i][c] || port.l[i].ram_all != want_all[i])) return differs("ram", i, c);
          else if (own >> i & 1 && port.used[i][c] != want_used[i][c]) return differs("used", i, c);
  }
}

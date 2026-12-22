// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/preset_twin.cpp - the Library's JUNO and 6-OP FM presets (services/library/presets.h) beside upstream
// Sidecar 0.5.3's own (core/presets, core/user/lists.cpp, pi/engine/presetweb.cpp), on one card (check_presets.py).
//   preset_twin CARD < lines
// CARD is a 0.5.3 card with a project of the key PRJ. A line, and what is written for it, upstream's first, then the port's:
//   cmd WORDS          a console line -> two answers
//   get QUERY          GET /presets?QUERY -> two JSON texts
//   lists              GET /lists -> two JSON texts
//   voice V juno|fm|- PAT K0..K5     what track V plays from now on
// After each line, "pat" and two sums over the bytes every PAT picks on both machines: upstream's, and what a voice of the
// port's holds that got the list by messages. At the end "rec": the lists read back from their records are the same.
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "engine.h"
#include "fmt/fmt.h"
#include "msamp/cardq.h"
#include "platform.h"
#include "pool/pool.h"
#include "presets/preset_index.h"
#include "presetweb.h"
#include "user/lists.h"
#include "voices.h"

#define card port_card   // (upstream has a card::Index of its own)
#include "../../services/common/sample_rows.h"
#include "../../services/library/presets.h"

namespace core {
bool fm_bytes(int pat, uint8_t* b);
int juno_pick(int pat, const uint8_t** b, const char** name);
extern int juno_pat[], fm_pat[];
}

// ---- the port's side: the runtime, with jobs that end a call later
static std::string card_dir;
static uint64_t now_us = 50000000;
static int jobs, done_code, done_n;
static std::map<int, std::string> records;
static presets::Presets* port;
struct Told { uint16_t who; std::string d; };
static std::vector<Told> to_port, answers;
static std::vector<std::string> web_said;

struct Track { int kind = -1, pat = 0; int k[6] = {}; } track[12];
struct Machine {                                  // a voice of the port's: one for each machine, on track 0
  presets::List<presets::kJunoBytes, presets::kJunoPiece> juno;
  presets::List<presets::kFmBytes, presets::kFmPiece> fm;
} voice;

static std::string on_card(const char* name) {
  std::string s = name;
  if (!s.rfind("/shared/", 0)) return card_dir + s.substr(7);
  if (!s.rfind("shared/rytm/", 0)) return card_dir + "/.rytm/" + s.substr(12);
  printf("asked for %s\n", name), exit(1);
}
extern "C" {
int exb_file_list(const char* folder, uint32_t from, struct exb_file* out, int max) {
  std::vector<std::string> names;
  if (DIR* d = opendir(on_card(folder).c_str())) {
    while (const dirent* e = readdir(d))
      if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names.push_back(e->d_name);
    closedir(d);
    done_code = EXB_DONE_OK;
  } else {
    done_code = EXB_DONE_ABSENT;
  }
  std::sort(names.begin(), names.end());          // (upstream's host port sorts too)
  done_n = 0;
  for (uint32_t i = from; i < names.size() && done_n < max; ++i) {
    struct stat st;
    stat((on_card(folder) + "/" + names[i]).c_str(), &st);
    exb_file& x = out[done_n++];
    memset(&x, 0, sizeof x), x.at = i, x.dir = S_ISDIR(st.st_mode), x.size = (uint64_t)st.st_size;
    snprintf(x.name, sizeof x.name, "%s", names[i].c_str());
  }
  return ++jobs;
}
int exb_file_read(const char* name, uint64_t from, void* buf, int n) {
  FILE* f = fopen(on_card(name).c_str(), "rb");
  done_code = f ? EXB_DONE_OK : EXB_DONE_ABSENT, done_n = 0;
  if (f) fseek(f, (long)from, SEEK_SET), done_n = (int)fread(buf, 1, (size_t)n, f), fclose(f);
  return ++jobs;
}
int exb_job_cancel(int) { return 0; }
int exb_project(struct exb_project* p) { return memset(p, 0, sizeof *p), strcpy(p->name, "PRJ"), 0; }
void exb_log(const char*) {}
uint64_t exb_now(void) { return now_us; }
int exb_core(void) { return 0; }
int exb_wake(uint32_t) { return 0; }
int exb_web(int, const void* d, int n) { return web_said.emplace_back((const char*)d, (size_t)n), 0; }
int exb_rec_get(int, int key, void* buf, int cap) {
  if (!records.count(key)) return -1;
  records[key].copy((char*)buf, (size_t)cap);
  return (int)records[key].size();
}
int exb_rec_put(int, int key, const void* d, int n) { return records[key] = std::string((const char*)d, (size_t)n), 0; }
int exb_part(int req, int part, int* first, int* count) {   // JUNO is part 0 of a track, FM part 1
  if (req > 11 || part > 1) return -1;
  return *first = 100 + req * 2 + part, *count = 1, 0;
}
int exb_tell(const void* d, int n) { return answers.push_back({::rows::kFromMod, std::string((const char*)d, (size_t)n)}), 0; }
int exb_send(int inst, int, int, int, const void* data, int n, int) {
  const uint8_t* d = (const uint8_t*)data;
  const std::string s((const char*)data, (size_t)n);
  if (inst < 0) return to_port.push_back({(uint16_t)(100 + (d[0] == 'F')), s}), 0;
  const int t = (inst - 100) / 2, kind = (inst - 100) % 2;
  if (d[1] == 'Q' && track[t].kind == kind) {     // (a machine that rests is not called)
    std::string a = {(char)d[0], 'V', (char)track[t].pat};
    for (int k = 0; k < 6 && !kind; ++k) a += (char)track[t].k[k];
    to_port.push_back({(uint16_t)inst, a});
  }
  if (!t && !kind) voice.juno.take('J', d, n);
  if (!t && kind) voice.fm.take('F', d, n);
  return 0;
}
}
static web::Page page;
static void port_step(presets::Presets* p) {
  static int seen = 0;
  if (jobs != seen) {
    exb_event e = {};
    seen = jobs, e.type = EXB_EV_DONE, e.a = (uint16_t)jobs, e.b = (uint32_t)done_code, e.n = (uint32_t)done_n;
    p->done(e);
  }
  std::vector<Told> in;
  in.swap(to_port);
  for (const Told& m : in) p->msg(m.who, (const uint8_t*)m.d.data(), (uint32_t)m.d.size());
  p->step(exb_now(), &page);
  page.pump();
  voice.juno.ask('J', 0), voice.fm.ask('F', 0);
  now_us += 250;
}
static uint64_t sum(uint64_t h, const uint8_t* b, size_t n) {
  for (size_t i = 0; i < n; ++i) h = (h ^ (b ? b[i] : 0x55)) * 0x100000001b3ull;
  return h;
}
static uint64_t port_pats() {
  uint64_t h = 1;
  const auto& j = voice.juno;
  const auto& f = voice.fm;
  static const uint8_t quiet[18] = {0};
  for (int p = 0; p < 128; ++p) {                 // as juno_svc.cpp's pick and fm_svc.cpp's select
    const int s = p >= j.rows ? j.rows - 1 : p, e = p >= (f.rows ? f.rows : 96) ? (f.rows ? f.rows : 96) - 1 : p;
    const bool last = p == 127 && j.rows == 127 && j.used[126] && !memcmp(j.b[126], juno::kPatches[126].b, 18);
    h = sum(h, !j.rows || last ? juno::kPatches[p].b : j.used[s] ? j.b[s] : quiet, 18);
    h = sum(h, !f.rows ? presets::rom_voice(e) : f.used[e] ? f.b[e] : nullptr, 128);
  }
  return h;
}

// ---- upstream's
static uint64_t up_us = 1000000;
static void up_run(int n) {
  for (int i = 0; i < n; ++i) {
    core::presets::step();
    core::project_lists_step();
    core::host_card_core(0), core::cardq::service(), core::host_card_core(3);
    core::fmt::post_step();
    up_us += 1000;
    core::host_fake_time(true, up_us);
  }
}
static uint64_t up_pats() {
  uint64_t h = 1;
  for (int p = 0; p < 128; ++p) {
    const uint8_t* b;
    const char* name;
    uint8_t f[128];
    core::juno_pick(p, &b, &name);
    h = sum(h, b, 18);
    h = sum(h, core::fm_bytes(p, f) ? f : nullptr, 128);
  }
  return h;
}
static std::string port_get(const std::string& q) {
  web::Msg m = {1, 7, web::kQuery, q.c_str(), (int)q.size()};
  web_said.clear();
  port->ask(&page, m);
  for (int i = 0; i < 4000 && (port->waiting() || page.busy() || web_said.empty()); ++i) port_step(port);
  std::string text;
  for (const std::string& s : web_said) text += s[3] == 'd' ? s.substr(12) : "?" + s.substr(6);
  return text;
}

int main(int, char** v) {
  card_dir = v[1];
  core::host_set_card(v[1]);
  core::host_fake_time(true, up_us);
  core::host_set_log_sink([](const char*, int) {});
  core::Fs fs;
  if (!fs.begin() || !core::engine_begin()) return printf("upstream does not start\n"), 1;
  core::project_switch_named("PRJ", "PRJ", false);
  core::cardq::set_worker(true);
  for (int i = 0; i < 200000 && (i < 50 || core::lists_busy() || !core::presets::ready()); ++i) up_run(1);

  static int adopt = -1;
  port = (presets::Presets*)calloc(1, sizeof *port);
  static presets::Presets* again = (presets::Presets*)calloc(1, sizeof *again);
  page.init(14, "{}");
  voice.juno.init(), voice.fm.init();
  port->init(&adopt);
  port->card.start(now_us);
  const auto settle = [&] { for (int i = 0; i < 200; ++i) port_step(port); };
  for (int i = 0; i < 400000 && (i < 50 || !port->lists.ready() || !port->card.ready); ++i) port_step(port);
  settle();

  std::string line;
  static char a[262144];
  const auto pats = [&] { printf("pat %llx\npat %llx\n", (unsigned long long)up_pats(), (unsigned long long)port_pats()); };
  pats();
  while (std::getline(std::cin, line)) {
    const std::string rest = line.substr(std::min(line.size(), line.find(' ') + 1));
    if (!line.rfind("cmd ", 0)) {
      a[0] = 0;
      lists::command(rest.c_str(), a, 400);
      printf("%s\n", a);
      char b[400];
      txt::Out o(b, sizeof b);
      answers.clear();
      const int r = port->command(rest.c_str(), ::rows::kFromMod, false, &o);
      up_run(20), settle();
      if (r == 2)
        for (int i = 0; i < 5000 && answers.empty(); ++i) port_step(port);
      settle();
      printf("%s\n", r == 1 ? b : answers.empty() ? "no answer" : answers[0].d.c_str() + 2);
    } else if (!line.rfind("get ", 0)) {
      a[presetweb::json(rest.c_str(), a, sizeof a)] = 0;
      printf("%s\n%s\n", a, port_get("GET /presets?" + rest).c_str());
    } else if (line == "lists") {
      lists::publish_now();
      a[lists::json_copy(a, sizeof a)] = 0;
      port_get("GET /lists"), settle();           // (the first asks the voices what they play)
      printf("%s\n%s\n", a, port_get("GET /lists").c_str());
    } else {
      std::istringstream s(rest);
      std::string kind;
      int t;
      s >> t >> kind >> track[t].pat;
      for (int& k : track[t].k) s >> k;
      core::V& x = core::v[t];
      track[t].kind = kind == "juno" ? 0 : kind == "fm" ? 1 : -1;
      x.juno = kind == "juno", x.fm = kind == "fm";
      core::juno_pat[t] = core::fm_pat[t] = track[t].pat;
      x.p[0] = (float)track[t].pat;
      for (int k = 0; k < 6; ++k) x.p[1 + k] = (float)track[t].k[k];
    }
    pats();
  }
  for (int i = 0; i < 3000; ++i) port_step(port);
  bool same = true;
  if (!records.empty()) {                         // (none: neither list is the project's own)
    again->init(&adopt);
    for (int i = 0; i < 3000; ++i) port_step(again);
    for (int k = 0; k < presets::kKinds; ++k) {
      const auto &p = port->lists.l[k], &q = again->lists.l[k];
      same = same && p.n == q.n && p.own == q.own && !q.locked;
      for (int s = 0; same && s < p.n; ++s) {
        const presets::Row &x = p.row[s], &y = q.row[s];
        same = x.used == y.used && (!x.used || (x.have == y.have && !strcmp(x.name, y.name) &&
               (!x.have || !memcmp(x.b, y.b, (size_t)presets::bytes_of(k))) && (k == presets::kJuno || (x.voice == y.voice && !memcmp(x.md5, y.md5, 16)))));
      }
    }
  }
  printf("rec %d %d %d\n", same, port->lists.l[0].n, port->lists.l[1].n);
}

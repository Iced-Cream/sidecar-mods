// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/library_svc.cpp - LIBRARY, the control service that keeps what the project plays from the card (port
// plan WP5.2, D13): the three POOL lists (pools.h), and which of their samples are in expander-core's BOX POOL for the
// voices that have them (voices.h). It is the control blob of the request req::kLibrary (common/requests.h), one
// instance for the mod. Its first start with a 0.5.3 card moves that card's folders into the shared folder (D10).
//
// Not here yet, because a blob cannot list a folder, read a file's bytes or hash one: the card's index and browser,
// files found again after a move, FILL, instruments' samples, presets, slice maps, table levels, bundles, 0.5.3's own
// pool files. The recorder and the sampler are parts of their own.
//
// Messages (EXB_EV_MSG, 7-bit bytes but for text; u14 is two bytes and n5 five, low first; a row is upstream's
// pool_slot, bank * 127 + 1..127, 0 none; a code is bank * 128 + row):
//   from the mod or another service of the mod, answered to the asker the same way:
//     'P' 'C' text                 a console line of upstream's POOL, "pool=smp:set:A010:/shared/Samples/kick.wav"
//                                  (docs: ../README.md) -> 'P' 'A' its answer, "pool: smp A010 ...: SET"
//     'P' 'G' list u14 code        what a row holds -> 'P' 'G' list, u14 code, type (pools.h Type), state (State),
//                                  voices that have it, 1 when seen playing, its name
//   to the mod:
//     'P' 'S' lists                the lists that changed, a bit each: rows shown are to be asked for again
//   from a voice:
//     'S' 'W' u14 row              it has this row selected, or trigs it (0: none): loaded if it is not, else used now.
//                                  Answered at once with 'S' 'S'; a voice asks again until it is (common/row_slots.h)
//     'S' 'P' u14 slot             it plays this pool slot from now on (0x3FFF: none)
//     'J' 'K' k0..k5               JUNO: the box's knobs CUT RES ENV ATK DEC REL are to be set to these; answered with
//                                  the same bytes once they are on their way to the mod
//   to a voice that asked for the row:
//     'S' 'S' u14 row, u14 slot, n5 frames     where the row is (0x3FFF: nowhere yet, or no longer), and each time that
//                                  changes
//     'G' 'K' u14 row, u8 kind     what the row is, before 'S' 'S' and when it changes, unless it is what the template
//                                  has there: 0 a file, 1..10 a live source, 11 PAD, 12 BELLS, 13 nothing
//   to every voice of the tracks, once, when this instance starts:
//     'S' 'N'                      it is new: what a voice told an earlier one, or heard from it, no longer counts
//   to the mod:
//     'J' 'K' u14 voice, k0..k5    set that voice's six knobs
//   to and from BOX POOL: services/boxpool/boxpool.c in expander-core. The mod opens this instance to the box for bytes
//   (INVITE), or the pool cannot answer.
//
// The mod's page (EXB_EV_WEB; text, as upstream's console and its GET /pool):
//   "pool=..."                         -> {"pool":"<the answer>"}
//   "pool?l=smp&b=A"                   -> {"list","bank","ready","locked","why","count","rows":[[row,type,name,state,path,
//                                         times seen,voices,size 0,members 0,channels,0],..],"next"}: "next" not 0: the
//                                         rows go on, ask with "&r=<next>"
//   "pool?l=smp&b=A&u=1"               -> {"list","bank","unused":[rows]}: rows with a file, not seen playing
//   and by itself, to every page: {"changed":[lists]}. Other messages are for the mod's other services.
#include "exb_desc.h"

#include "pools.h"
#include "text.h"
#include "voices.h"

namespace {

using rows::get14;
using rows::kFromMod;
using rows::put14;

struct Library {
  pools::Pools lists;
  voices::Voices vs;
  int adopt;                       // the job that moves a 0.5.3 card's folders, -1 none
  bool adopted;                    // it was asked for since this instance started
  char text[EXB_WEB_MAX + 1];
  char line[400];                  // a console line, or its answer beside `text`

  bool playing() const {
    struct exb_clock c;
    exb_clock(&c);
    return c.state == EXB_PLAY;
  }
  static void answer(uint16_t who, const void* d, int n) {
    if (who == kFromMod) exb_tell(d, n);
    else exb_send(who, EXB_EV_MSG, 0, 0, d, n, 0);
  }
  void take(const uint8_t* d, uint32_t n) { txt::copy(line, sizeof line, (const char*)d, n); }

  void msg(uint16_t who, const uint8_t* d, uint32_t n) {
    if (vs.msg(who, d, n) || n < 2 || d[0] != 'P') return;
    if (d[1] == 'C') {
      take(d + 2, n - 2);
      text[0] = 'P', text[1] = 'A';
      txt::Out o(text + 2, (int)sizeof line);
      if (lists.command(line, playing(), &o)) answer(who, text, 2 + o.n);
    } else if (d[1] == 'G' && n >= 5 && d[2] < pools::kLists && get14(d + 3) < (uint32_t)pools::kCodes) {
      const int l = d[2], c = (int)get14(d + 3), users = vs_users(this, l, c);
      const pools::Entry& e = lists.e[l][c];
      uint8_t m[9 + pools::kName] = {'P', 'G', d[2], d[3], d[4], e.type, e.st, (uint8_t)users, lists.used[l][c] != 0};
      const int k = (int)strlen(e.name);
      memcpy(m + 9, e.name, (size_t)k);
      answer(who, m, 9 + k);
    }
  }
  static const char* arg(const char* p, char what) {   // "l=smp&b=A": what follows "b=", null none
    for (; p; p = txt::find(p, '&'), p = p ? p + 1 : p)
      if (p[0] == what && p[1] == '=') return p + 2;
    return nullptr;
  }
  void page(uint16_t who, const uint8_t* d, uint32_t n) {
    if (n < 4 || n >= sizeof line || memcmp(d, "pool", 4)) return;
    take(d, n);
    txt::Out o(text, sizeof text);
    if (line[4] == '?') {
      char tag[5] = "smp";
      if (const char* l = arg(line + 5, 'l')) txt::copy(tag, sizeof tag, l, txt::find(l, '&') ? (size_t)(txt::find(l, '&') - l) : strlen(l));
      const char* b = arg(line + 5, 'b');
      const char* r = arg(line + 5, 'r');
      const char* u = arg(line + 5, 'u');
      const int list = pools::list_of(tag), bank = b ? txt::lower(*b) - 'a' : 0;
      if (list < 0 || bank < 0 || bank >= pools::kBanks) return;
      int from = 0;
      for (; r && *r >= '0' && *r <= '9' && from < pools::kRows; ++r) from = from * 10 + (*r - '0');
      if (u && *u == '1') lists.unused_json(list, bank, &o);
      else lists.bank_json(list, bank, from, &o);
    } else {
      char said[sizeof line];
      txt::Out a(said, sizeof said);
      if (!lists.command(line, playing(), &a)) return;
      o.raw("{\"pool\":").json(said).ch('}');
    }
    exb_web(who, text, o.n);
  }
  void changes() {   // once a step, however much an edit changed
    const uint32_t c = lists.ready() ? lists.take_changed() : 0;
    if (!c) return;
    const uint8_t m[3] = {'P', 'S', (uint8_t)c};
    exb_tell(m, sizeof m);
    txt::Out o(text, 64);
    o.raw("{\"changed\":[");
    for (int l = 0, first = 1; l < pools::kLists; ++l)
      if (c >> l & 1) (first ? o : o.ch(',')).json(pools::tag(l)), first = 0;
    o.raw("]}");
    exb_web(0, text, o.n);
  }
  void step(const struct exb_step* s) {
    vs.start();
    bool wake = false;
    for (uint32_t i = 0; i < s->n_events; ++i) {
      const struct exb_event& e = s->events[i];
      if (e.type == EXB_EV_MSG) msg(e.a, (const uint8_t*)e.data, e.n);
      else if (e.type == EXB_EV_WEB && e.b == EXB_WEB_MSG) page(e.a, (const uint8_t*)e.data, e.n);
      else if (e.type == EXB_EV_OPEN) vs.pool_check();
      else if (e.type == EXB_EV_WAKE) wake = true;
      else if (e.type == EXB_EV_FILE && e.b == 1) vs.files_came();
      else if (e.type == EXB_EV_PROJECT) {
        lists.reload();
        if (!adopted) adopted = true, adopt = exb_job(EXB_JOB_ADOPT, nullptr, nullptr);   // (nothing to do: it ends OK)
      } else if (e.type == EXB_EV_DONE && adopt > 0 && e.a == adopt) {
        adopt = -1;
        vs.files_came();
      }
    }
    if (wake) vs.wake();
    const uint64_t now = exb_now();
    const bool was = lists.ready();
    lists.step(now, playing());
    if (!was && lists.ready()) vs.lists_in();
    changes();
    const uint32_t a = vs.end(), b = lists.due(now, playing()), at = a < b ? a : b;
    if (at != ~0u) exb_wake(at);
  }
  static int vs_users(void* x, int list, int code) {
    return list == pools::kSamples ? static_cast<Library*>(x)->vs.users(code) : 0;
  }
  static void row_moved(void* x, int list, int code) {
    if (list == pools::kSamples) static_cast<Library*>(x)->vs.moved(code);
  }
};

void* make(const struct exb_make*) {
  Library* x = (Library*)exb_alloc(sizeof(Library));
  if (!x) return nullptr;
  x->lists.init();
  x->lists.moved = Library::row_moved, x->lists.users = Library::vs_users, x->lists.ctx = x;
  x->lists.reload();
  x->vs.init(&x->lists);
  x->adopt = -1, x->adopted = false;
  return x;
}
void step(void* inst, const struct exb_step* s) { static_cast<Library*>(inst)->step(s); }

const struct exb_control kControl = {EXB_IF, nullptr, make, step, nullptr, nullptr};

}  // namespace

// The queue: every voice's two messages at once, and what the pool and the mod send
EXB_DESC = {.name = "LIBRARY", .version = 1, .kind = EXB_KIND_CONTROL, .queue = 192, .inst_bytes = sizeof(Library) + 64};
EXB_PORTS = {};
EXB_PARAMS = {{.name = "NONE", .def = 0, .mod = EXB_MOD_OFF, .hi = 16383}};
EXB_ENTRY { return &kControl; }

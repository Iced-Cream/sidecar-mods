// SPDX-License-Identifier: GPL-3.0-or-later
// t_display.cpp - a control service for test/browser.mjs that stands where Sidecar's Display service will: it uses
// services/common/web.h as a real one does. Two settings, a query with a long answer, a topic, and the pairing code:
// its mod's message 'P', 1 asks for one, and its mod is told what came of it ('P', which, digits).
#include "../../services/common/web.h"
#include "../../services/common/requests.h"
#include "exb_desc.h"

namespace {

const char kHello[] = R"({"name":"Display","topics":["voices"],"commands":["brightness","screensaver"],"paths":["/lists"],"sections":["/settings/display"]})";

struct Display {
  web::Page page;
  int brightness, screensaver, subs;
  bool dirty;
  char status[64], list[9000];

  static char* put(char* p, const char* s) { while (*s) *p++ = *s++; return p; }
  static char* num(char* p, int v) { if (v > 9) p = num(p, v / 10); *p++ = static_cast<char>('0' + v % 10); return p; }
  // "name=12": the figure, -1 when it is another command
  static int set(const web::Msg& m, const char* name) {
    int i = 0, v = 0;
    while (name[i]) { if (i >= m.n || m.text[i] != name[i]) return -1; ++i; }
    for (; i < m.n; ++i) v = v * 10 + (m.text[i] - '0');
    return v;
  }
  void show() {
    if (page.busy()) return;                    // the last one is still on its way out of this buffer
    char* p = put(num(put(status, "{\"brightness\":"), brightness), ",\"screensaver\":");
    p = put(num(p, screensaver), "}");
    page.push(0, "status", status, static_cast<int>(p - status));
    dirty = false;
  }
  void step(const exb_step* s) {
    for (uint32_t i = 0; i < s->n_events; ++i) {
      const exb_event& e = s->events[i];
      const uint8_t* d = static_cast<const uint8_t*>(e.data);
      if (e.type == EXB_EV_MSG && e.n >= 2 && d[0] == 'P') exb_web_pair(d[1]);
      if (e.type == EXB_EV_WEB && e.b == EXB_WEB_OPEN) dirty = true;
      if (e.type == EXB_EV_WEB && e.b >= EXB_WEB_CODE && e.b <= EXB_WEB_CODE_NO) {
        uint8_t o[2 + EXB_WEB_CODE_N] = {'P', static_cast<uint8_t>(e.b)};
        for (uint32_t k = 0; k < e.n && k < EXB_WEB_CODE_N; ++k) o[2 + k] = d[k];
        exb_tell(o, 2 + static_cast<int>(e.n));
      }
      web::Msg m;
      if (!page.take(e, &m)) continue;
      int v;
      if (m.kind == web::kSubscribe) page.push(m.page, "voices", "[1,2,3]", 7);
      else if (m.kind == web::kQuery) page.answer(m, list, sizeof list);
      else if (m.kind == web::kCommand && (v = set(m, "brightness=")) >= 0) {
        if (v >= 5 && v <= 100) brightness = v, dirty = true;
        page.result(m, v >= 5 && v <= 100 ? 200 : 400, v >= 5 && v <= 100 ? "" : "the brightness is 5 to 100");
      } else if (m.kind == web::kCommand && (v = set(m, "screensaver=")) >= 0) {
        screensaver = v, dirty = true;
        page.result(m, 200, "");
      } else if (m.kind == web::kCommand) page.result(m, 400, "not a command here");
    }
    if (dirty) show();
    page.pump();
    if (dirty) exb_wake(2000);
  }
};

void* make(const exb_make*) {
  Display* x = static_cast<Display*>(exb_alloc(sizeof(Display)));
  if (!x) return x;
  x->page.init(req::kDisplay, kHello);
  x->brightness = 80, x->screensaver = 15, x->dirty = true;
  // [7,7,7,...], as long as nine pieces
  for (unsigned i = 0; i < sizeof x->list; ++i) x->list[i] = i == 0 ? '[' : i + 1 == sizeof x->list ? ']' : i % 2 ? '7' : ',';
  x->list[sizeof x->list - 2] = ' ';
  x->list[sizeof x->list - 3] = '7';
  return x;
}
void step(void* x, const exb_step* s) { static_cast<Display*>(x)->step(s); }

const exb_control kControl = {EXB_IF, nullptr, make, step, nullptr, nullptr};
}  // namespace

EXB_DESC = {.name = "DISPLAY", .version = 1, .kind = EXB_KIND_CONTROL, .queue = 32, .inst_bytes = sizeof(Display) + 64};
EXB_PORTS = {};
EXB_PARAMS = {{.name = "NONE", .def = 0, .mod = EXB_MOD_OFF, .hi = 16383}};
EXB_ENTRY { return &kControl; }

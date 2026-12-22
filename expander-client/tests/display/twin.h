// SPDX-License-Identifier: GPL-3.0-or-later
// tests/display/twin.h - the Display service's test EXB beside upstream's screenshot run: what the run does to its pages
// is said to the service as messages, touches and time, and their pictures and commands are compared (README.md).
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void twin_open(const char* exb);
int twin_close(void);                                       // 0: no difference
void twin_size(int w, int h);
void twin_tick(int ms);
void twin_handler(int down, int x, int y);                  // lv_timer_handler with the finger there
void twin_handled(void);                                    // it is over
void twin_refresh(void);                                    // lv_refr_now
void twin_frame(const char* name, const uint16_t* px, int w, int h);
void twin_command(const char* line);
void twin_hook(int n, int args, const int* a);
void twin_finger2(int down, int x, int y);
void twin_message(const void* d, int n);                    // from the mod
// feeds.cpp: upstream's setter calls as views, through the services' own sender
void twin_view(int feed, const void* view);
void twin_status(const void* s);
void twin_pattern(const void* pat, int index, const char* project, const char* kit, const char* where);
void twin_where(const char* where, int stale);
int exb_send(int inst, int type, int a, int b, const void* data, int n, int delay);
#ifdef __cplusplus
}
#endif

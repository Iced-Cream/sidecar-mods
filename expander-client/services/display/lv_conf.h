// SPDX-License-Identifier: GPL-3.0-or-later
// services/display/lv_conf.h - LVGL 9.4.0 as the Display service builds it. What decides a picture is as in the
// configuration upstream uses (Circle 51.1.1's addon/lvgl/lv_conf.h, sidecar-firmware ace19d7); everything not named
// here is LVGL's default. What the pages do not use is left out, because the whole blob goes over the link:
// tests/display compares every page's pixels with a build that has all of it.
#ifndef LV_CONF_H
#define LV_CONF_H
#define LV_COLOR_DEPTH 16

// Memory: LVGL's own allocator in a pool of the instance's memory (display_svc.cpp). Strings: LVGL's own.
#include <stddef.h>
#ifdef __cplusplus
extern "C"
#else
extern
#endif
void* sc_lv_pool(size_t bytes);
#define LV_USE_STDLIB_MALLOC LV_STDLIB_BUILTIN
#define LV_USE_STDLIB_STRING LV_STDLIB_BUILTIN
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_BUILTIN
#define LV_MEM_SIZE (1024 * 1024U)
#define LV_MEM_POOL_ALLOC sc_lv_pool

// No memory left, or a null object: LVGL cannot go on. The trap is a fault: the runtime ends the draw and tells the mod.
#define LV_ASSERT_HANDLER_INCLUDE <stddef.h>
#define LV_ASSERT_HANDLER __builtin_trap();
#define LV_USE_ASSERT_NULL 1
#define LV_USE_ASSERT_MALLOC 1
#define LV_USE_LOG 0

#define LV_ATTRIBUTE_MEM_ALIGN_SIZE 64

// The pages draw on plain objects and labels with fonts of their own.
#define LV_USE_ANIMIMG 0
#define LV_USE_ARC 0
#define LV_USE_ARCLABEL 0
#define LV_USE_BAR 0
#define LV_USE_BUTTON 0
#define LV_USE_BUTTONMATRIX 0
#define LV_USE_CALENDAR 0
#define LV_USE_CANVAS 0
#define LV_USE_CHART 0
#define LV_USE_CHECKBOX 0
#define LV_USE_DROPDOWN 0
#define LV_USE_IMAGE 0
#define LV_USE_IMAGEBUTTON 0
#define LV_USE_KEYBOARD 0
#define LV_USE_LED 0
#define LV_USE_LINE 0
#define LV_USE_LIST 0
#define LV_USE_MENU 0
#define LV_USE_MSGBOX 0
#define LV_USE_ROLLER 0
#define LV_USE_SCALE 0
#define LV_USE_SLIDER 0
#define LV_USE_SPAN 0
#define LV_USE_SPINBOX 0
#define LV_USE_SPINNER 0
#define LV_USE_SWITCH 0
#define LV_USE_TABLE 0
#define LV_USE_TABVIEW 0
#define LV_USE_TEXTAREA 0
#define LV_USE_TILEVIEW 0
#define LV_USE_WIN 0
#define LV_USE_OBSERVER 0
#define LV_USE_THEME_SIMPLE 0
#define LV_USE_THEME_MONO 0
#define LV_USE_FLEX 0
#define LV_USE_GRID 0

// The software renderer: this display's format and the ones a layer or a glyph needs.
#define LV_DRAW_SW_SUPPORT_RGB565_SWAPPED 0
#define LV_DRAW_SW_SUPPORT_RGB565A8 0
#define LV_DRAW_SW_SUPPORT_RGB888 0
#define LV_DRAW_SW_SUPPORT_XRGB8888 0
#define LV_DRAW_SW_SUPPORT_ARGB8888_PREMULTIPLIED 0
#define LV_DRAW_SW_SUPPORT_L8 0
#define LV_DRAW_SW_SUPPORT_AL88 0
#define LV_DRAW_SW_SUPPORT_I1 0

// Every text names its font. LVGL wants a default all the same: one of the UI's, so that Montserrat stays out.
#define LV_FONT_MONTSERRAT_14 0
#define LV_FONT_CUSTOM_DECLARE LV_FONT_DECLARE(sidecar_ar13)
#define LV_FONT_DEFAULT &sidecar_ar13

#define LV_USE_DEMO_WIDGETS 0
#endif

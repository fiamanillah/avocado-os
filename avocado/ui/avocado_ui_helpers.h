#pragma once

#include <cstdint>
#include <string>

#include "lvgl.h"

namespace avocado::ui {

// Canonical monochrome E-Ink palette & layout metrics shared across UI modules.
// NOTE: Sub-pages (Apps/Display/Settings) use kStatusH=56, kBodyTop=156, kContentW=628;
// Shell screens (Home/Library/Audiobooks/Transfer/Global Chrome) preserve kShellStatusH=62,
// kShellMarginX=36, kShellContentW=612 so existing screen geometry does not shift.
inline constexpr int kStatusH = 56;
inline constexpr int kTitleBarH = 84;
inline constexpr int kBodyTop = 156;
inline constexpr int kContentW = 628;

inline constexpr int kShellStatusH = 62;
inline constexpr int kShellTitleBarH = 84;
inline constexpr int kShellBodyTop = kShellStatusH + kShellTitleBarH + 20;
inline constexpr int kShellMarginX = 36;
inline constexpr int kShellContentW = 684 - kShellMarginX * 2;  // 612

inline lv_color_t ink(bool dark = false) { return dark ? lv_color_white() : lv_color_black(); }
inline lv_color_t paper(bool dark = false) { return dark ? lv_color_hex(0x111111) : lv_color_hex(0xFFFFFF); }
inline lv_color_t card(bool dark = false) { return dark ? lv_color_hex(0x222222) : lv_color_hex(0xFFFFFF); }
inline lv_color_t muted(bool dark = false) { return dark ? lv_color_hex(0xAAAAAA) : lv_color_hex(0x555555); }
inline lv_color_t rule(bool dark = false) { return dark ? lv_color_hex(0x444444) : lv_color_hex(0x777777); }

lv_obj_t* label(lv_obj_t* parent, const char* txt, const lv_font_t* font, lv_color_t color);
lv_obj_t* icon(lv_obj_t* parent, const char* glyph, const lv_font_t* font, lv_color_t color);

lv_obj_t* toggle_pill(lv_obj_t* parent, bool on, const lv_font_t* font,
                      const lv_style_t* st_btn, const lv_style_t* st_btn_solid,
                      lv_event_cb_t cb, void* user_data, int w = 96, int h = 44);

lv_obj_t* section_header(lv_obj_t* parent, const char* title, const lv_font_t* font, int w);

lv_obj_t* progress_bar(lv_obj_t* parent, int w, int h, int value, int radius,
                       lv_color_t track_bg, lv_color_t border_col);

// Populate [ - ] [ 10-box scrub bar ] [ + ] controls inside an existing flex row.
lv_obj_t* box_stepper_controls(lv_obj_t* row, const char* minus_ic, const char* plus_ic,
                               const lv_font_t* icon_font, const lv_style_t* st_row,
                               int filled_boxes, uintptr_t kind_tag, lv_event_cb_t cb,
                               void* user_data, int btn_w, int btn_h, int segs_w,
                               int box_w, int box_h, bool scrub_pressing,
                               lv_obj_t** out_boxes = nullptr);

// Styled Previous/Next pagination button with disabled look when !enabled.
lv_obj_t* pager_button(lv_obj_t* parent, const char* txt, const lv_font_t* font,
                       const lv_style_t* st_enabled, const lv_style_t* st_disabled,
                       int w, int h, int radius, bool enabled, intptr_t delta,
                       lv_event_cb_t cb, void* user_data);

std::string format_mmss(int sec);
std::string format_bytes_short(uint64_t bytes, bool include_gb = false);

}  // namespace avocado::ui

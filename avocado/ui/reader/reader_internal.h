#pragma once

#include "avocado/ui/avocado_app.h"
#include "avocado/ui/avocado_ui_helpers.h"
#include "avocado/ui/theme/avocado_icons.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unordered_set>

namespace fs = std::filesystem;

namespace avocado {

inline lv_color_t rc_paper(bool dark = false) { return ui::paper(dark); }
inline lv_color_t rc_card(bool dark = false) { return ui::card(dark); }
inline lv_color_t rc_rule(bool dark = false) { return ui::rule(dark); }
inline lv_color_t rc_muted(bool dark = false) { return ui::muted(dark); }
inline lv_color_t rc_ink(bool dark = false) { return ui::ink(dark); }

inline lv_obj_t* r_icon(lv_obj_t* parent, const char* glyph, const lv_font_t* font, lv_color_t col) {
    return ui::icon(parent, glyph, font, col);
}
inline lv_obj_t* r_label(lv_obj_t* parent, const char* text, const lv_font_t* font, lv_color_t col) {
    return ui::label(parent, text, font, col);
}

inline const char* contrast_name(uint8_t c) {
    static const char* kNames[] = {"Soft", "Normal", "Crisp", "Ultra"};
    return kNames[std::min<uint8_t>(c, 3)];
}
inline const char* weight_name(uint8_t w) {
    static const char* kNames[] = {"Light", "Regular", "Medium", "SemiBold", "Bold", "Heavy"};
    return kNames[std::min<uint8_t>(w, 5)];
}
inline const char* frame_name(uint8_t f) {
    static const char* kNames[] = {"No", "Thin", "Double"};
    return kNames[std::min<uint8_t>(f, 2)];
}
inline const char* touch_mode_name(uint8_t m) {
    static const char* kNames[] = {"Three tap zones", "Two halves", "Swipe only"};
    return kNames[std::min<uint8_t>(m, 2)];
}
inline bool rendered_page_has_image(const RenderedPage& p) {
    for (const auto& ln : p.lines) {
        if (ln.is_image) return true;
    }
    return false;
}

void apply_stepper_btn_state(lv_obj_t* btn, bool enabled);
void apply_pill_btn_active(lv_obj_t* btn, bool active);

}  // namespace avocado

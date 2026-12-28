#pragma once

#include "avocado/ui/avocado_app.h"
#include "avocado/ui/avocado_ui_helpers.h"
#include "avocado/ui/theme/avocado_icons.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace avocado {

inline constexpr int kStatusH = ui::kStatusH;
inline constexpr int kTitleH = ui::kTitleBarH;
inline constexpr int kBodyTop = ui::kBodyTop;
inline constexpr int kContentW = ui::kContentW;

inline lv_color_t dc_paper() { return ui::paper(); }
inline lv_color_t dc_card() { return ui::card(); }
inline lv_color_t dc_rule() { return ui::rule(); }
inline lv_color_t dc_muted() { return ui::muted(); }
inline lv_color_t dc_ink() { return ui::ink(); }

inline lv_obj_t* d_icon(lv_obj_t* parent, const char* glyph, const lv_font_t* font, lv_color_t col) {
    return ui::icon(parent, glyph, font, col);
}
inline lv_obj_t* d_label(lv_obj_t* parent, const char* text, const lv_font_t* font, lv_color_t col) {
    return ui::label(parent, text, font, col);
}

inline const char* refresh_desc(RefreshMode m) {
    switch (m) {
        case RefreshMode::Clear: return "Sharp: clears ghosting often for crispest text.";
        case RefreshMode::Fast: return "Fast: most responsive UI, may leave faint ghosting.";
        default: return "Balanced: smooth everyday reading with periodic clears.";
    }
}
inline const char* aa_scope_desc(uint8_t scope) {
    switch (scope) {
        case 0: return "Smooth 16-level gray text everywhere.";
        case 1: return "Anti-aliasing on Home & menus; crisp 1-bit in Reader.";
        case 2: return "Anti-aliasing in Reader only; sharp 1-bit on menus.";
        default: return "Off: crisp 1-bit monochrome text everywhere.";
    }
}
inline std::string clean_stem(const std::string& filename) {
    std::string s = fs::path(filename).stem().string();
    for (char& c : s) {
        if (c == '_' || c == '-') c = ' ';
    }
    return s;
}

}  // namespace avocado

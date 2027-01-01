#pragma once

#include "avocado/ui/avocado_app.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/book_cache.h"
#include "avocado/ui/avocado_ui_helpers.h"
#include "avocado/ui/theme/avocado_icons.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <unordered_map>

namespace fs = std::filesystem;

namespace avocado {

inline constexpr int kStatusH = ui::kStatusH;
inline constexpr int kTitleH = ui::kTitleBarH;
inline constexpr int kBodyTop = ui::kBodyTop;
inline constexpr int kContentW = ui::kContentW;

inline lv_color_t ac_paper() { return ui::paper(); }
inline lv_color_t ac_rule() { return ui::rule(); }
inline lv_color_t ac_muted() { return ui::muted(); }
inline lv_color_t ac_ink() { return ui::ink(); }

inline lv_obj_t* a_icon(lv_obj_t* parent, const char* glyph, const lv_font_t* font, lv_color_t col) {
    return ui::icon(parent, glyph, font, col);
}
inline lv_obj_t* a_label(lv_obj_t* parent, const char* text, const lv_font_t* font, lv_color_t col) {
    return ui::label(parent, text, font, col);
}
inline std::string fmt_mmss(uint32_t sec) { return ui::format_mmss(static_cast<int>(sec)); }
inline std::string fmt_size(uint64_t bytes) { return ui::format_bytes_short(bytes, false); }
inline lv_obj_t* make_app_section_hdr(lv_obj_t* parent, const char* title, const lv_font_t* font, int w) {
    return ui::section_header(parent, title, font, w);
}

inline const char* plugin_icon_glyph(const std::string& id, const std::string& icon) {
    const std::string key = !icon.empty() ? icon : id;
    if (key == "calculator") return icons::ICON_CALCULATOR;
    if (key == "tasks" || key == "check") return icons::ICON_LIST_TODO;
    if (key == "mosque" || key == "prayer") return icons::ICON_MOSQUE;
    if (key == "blocks") return icons::ICON_BLOCKS;
    if (key == "chart") return icons::ICON_STATS_CHART;
    if (key == "layers") return icons::ICON_LAYERS;
    if (key == "moon_star") return icons::ICON_MOON_STAR;
    if (key == "moon") return icons::ICON_MOON;
    if (key == "clock") return icons::ICON_CLOCK;
    if (key == "timer") return icons::ICON_TIMER;
    if (key == "book") return icons::ICON_BOOK;
    if (key == "dict") return icons::ICON_BOOK_A;
    if (key == "audio") return icons::ICON_HEADPHONES;
    if (key == "notes") return icons::ICON_HIGHLIGHTER;
    if (key == "zap") return icons::ICON_ZAP;
    return icons::ICON_GRID;
}

}  // namespace avocado

#pragma once

#include "avocado/ui/avocado_app.h"
#include "avocado/ui/avocado_ui_helpers.h"
#include "avocado/ui/theme/avocado_icons.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

namespace avocado {

inline constexpr int kStatusH = ui::kStatusH;
inline constexpr int kTitleH = ui::kTitleBarH;
inline constexpr int kBodyTop = ui::kBodyTop;
inline constexpr int kContentW = ui::kContentW;

inline lv_color_t sc_paper() { return ui::paper(); }
inline lv_color_t sc_card() { return ui::card(); }
inline lv_color_t sc_rule() { return ui::rule(); }
inline lv_color_t sc_muted() { return ui::muted(); }
inline lv_color_t sc_ink() { return ui::ink(); }

inline lv_obj_t* s_icon(lv_obj_t* parent, const char* glyph, const lv_font_t* font, lv_color_t col) {
    return ui::icon(parent, glyph, font, col);
}
inline lv_obj_t* s_label(lv_obj_t* parent, const char* text, const lv_font_t* font, lv_color_t col) {
    return ui::label(parent, text, font, col);
}
inline std::string fmt_bytes(uint64_t bytes) { return ui::format_bytes_short(bytes, true); }
inline lv_obj_t* make_section_hdr(lv_obj_t* parent, const char* title, const lv_font_t* font, int w) {
    return ui::section_header(parent, title, font, w);
}
inline lv_obj_t* make_toggle_pill(lv_obj_t* parent, bool on, const lv_font_t* font,
                                  const lv_style_t* st_solid, const lv_style_t* st_row,
                                  lv_event_cb_t cb, void* user_data, int w = 96, int h = 42) {
    return ui::toggle_pill(parent, on, font, st_row, st_solid, cb, user_data, w, h);
}

inline const char* rssi_quality(int8_t rssi) {
    if (rssi >= -55) return "Strong";
    if (rssi >= -70) return "Good";
    return "Fair";
}

inline const char* key_icon(HardwareKey k) {
    switch (k) {
        case HardwareKey::Power: return icons::ICON_POWER;
        case HardwareKey::Boot: return icons::ICON_SUN;
        case HardwareKey::VolumeUp: return icons::ICON_VOLUME;
        case HardwareKey::VolumeDown: return icons::ICON_VOLUME;
        case HardwareKey::BezelPrev: return icons::ICON_CHEVRON_LEFT;
        case HardwareKey::BezelHome: return icons::ICON_HOME;
        case HardwareKey::BezelNext: return icons::ICON_CHEVRON_RIGHT;
        default: return icons::ICON_KEYBOARD;
    }
}

inline const char* action_icon(KeyAction a) {
    switch (a) {
        case KeyAction::NextPage: return icons::ICON_CHEVRON_RIGHT;
        case KeyAction::PrevPage: return icons::ICON_CHEVRON_LEFT;
        case KeyAction::Back: return icons::ICON_ARROW_LEFT;
        case KeyAction::Home: return icons::ICON_HOME;
        case KeyAction::QuickControls: return icons::ICON_SLIDERS;
        case KeyAction::FrontlightToggle: return icons::ICON_SUN;
        case KeyAction::FullRefresh: return icons::ICON_REFRESH;
        case KeyAction::SleepWake: return icons::ICON_MOON;
        case KeyAction::PowerOff: return icons::ICON_POWER;
        case KeyAction::AppsMenu: return icons::ICON_GRID;
        case KeyAction::DictLookup: return icons::ICON_BOOK_A;
        default: return icons::ICON_CLOSE;
    }
}

inline const char* short_action_label(KeyAction a) {
    switch (a) {
        case KeyAction::None: return "None";
        case KeyAction::NextPage: return "Next";
        case KeyAction::PrevPage: return "Prev";
        case KeyAction::Back: return "Back";
        case KeyAction::Home: return "Home";
        case KeyAction::QuickControls: return "Quick";
        case KeyAction::FrontlightToggle: return "Light";
        case KeyAction::FullRefresh: return "Refresh";
        case KeyAction::SleepWake: return "Sleep";
        case KeyAction::PowerOff: return "Off";
        case KeyAction::AppsMenu: return "Apps";
        case KeyAction::DictLookup: return "Dict";
        default: return "None";
    }
}

inline const char* haptic_strength_name(uint8_t lvl) {
    switch (lvl) {
        case 1: return "Soft (35ms)";
        case 2: return "Medium (50ms)";
        case 3: return "Strong (70ms)";
        default: return "Off";
    }
}

inline const char* bt_mode_label(BtAudioMode m) {
    switch (m) {
        case BtAudioMode::Off: return "Off (Sleep)";
        case BtAudioMode::Speaker: return "Speaker";
        case BtAudioMode::HeadphonesTx: return "Headphones";
    }
    return "Off";
}


}  // namespace avocado

#include "avocado/ui/avocado_app.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/book_cache.h"
#include "avocado/ui/avocado_ui_helpers.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "avocado/ui/theme/avocado_icons.h"

namespace fs = std::filesystem;

namespace avocado {

void AvocadoApp::render_settings() {
    build_title_bar(root_, "Settings");

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, ui::kShellContentW, kDisplayHeight - ui::kShellBodyTop - 20);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, ui::kShellBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 18, 0);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_OFF);

    // tag >= 0 -> SettingsDetail(tag); -1 -> LockScreen; -2 -> ReadingSync; -3 -> Transfer
    struct Tile { const char* icon; const char* label; int target; };
    struct Group { const char* title; std::vector<Tile> tiles; };
    const Group groups[] = {
        {"DISPLAY & READING", {
            {icons::ICON_SUN, "Display & Light", 0},
            {icons::ICON_TYPE, "Fonts", 1},
            {icons::ICON_LOCK, "Lock Screen", -1},
            {icons::ICON_KEYBOARD, "Keys & Haptics", 2},
        }},
        {"CONNECTIVITY & SYNC", {
            {icons::ICON_WIFI, "Wi-Fi", 3},
            {icons::ICON_BLUETOOTH, "Bluetooth", 4},
            {icons::ICON_REFRESH, "Reading Sync", -2},
            {icons::ICON_SHARE, "File Transfer", -3},
        }},
        {"DEVICE & SYSTEM", {
            {icons::ICON_USER, "Owner Info", 5},
            {icons::ICON_HARD_DRIVE, "Storage & USB", 10},
            {icons::ICON_CLOCK, "Date & Time", 7},
            {icons::ICON_BATTERY, "Power & Battery", 8},
            {icons::ICON_INFO, "System & About", 9},
        }},
    };

    const int tile_w = (ui::kShellContentW - 14) / 2;
    for (const auto& g : groups) {
        lv_obj_t* sec = lv_obj_create(body);
        lv_obj_set_size(sec, ui::kShellContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(sec, &st_flat_, 0);
        lv_obj_clear_flag(sec, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(sec, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(sec, 10, 0);

        // Minimalist section header + subtle hairline rule
        lv_obj_t* hdr = lv_obj_create(sec);
        lv_obj_set_size(hdr, ui::kShellContentW, 24);
        lv_obj_add_style(hdr, &st_flat_, 0);
        lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(hdr, 12, 0);
        ui::label(hdr, g.title, f_xs(), ui::muted());
        lv_obj_t* rule = lv_obj_create(hdr);
        lv_obj_set_height(rule, 1);
        lv_obj_set_flex_grow(rule, 1);
        lv_obj_set_style_bg_color(rule, ui::rule(), 0);
        lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(rule, 0, 0);

        // 2-Column Tactile Grid (Icon + Setting Name only)
        lv_obj_t* grid = lv_obj_create(sec);
        lv_obj_set_size(grid, ui::kShellContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(grid, &st_flat_, 0);
        lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(grid, 14, 0);
        lv_obj_set_style_pad_row(grid, 12, 0);

        for (const auto& t : g.tiles) {
            const bool light_dim = is_power_saver() && (t.target == 3 || t.target == 4 || t.target == -2);
            lv_obj_t* card = lv_button_create(grid);
            lv_obj_set_size(card, tile_w, 96);
            lv_obj_add_style(card, &st_row_, 0);
            if (light_dim) {
                lv_obj_set_style_bg_color(card, lv_color_hex(0xE8E8E8), 0);
                lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
                lv_obj_set_style_border_width(card, 1, 0);
                lv_obj_set_style_border_color(card, lv_color_hex(0xB8B8B8), 0);
            } else {
                lv_obj_set_style_border_color(card, ui::ink(), 0);
            }
            lv_obj_set_style_radius(card, 12, 0);
            lv_obj_set_style_pad_hor(card, 18, 0);
            lv_obj_set_style_pad_ver(card, 0, 0);
            lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(card, 14, 0);

            const lv_color_t fg = light_dim ? lv_color_hex(0x888888) : ui::ink();
            if (font_icon_md_) ui::icon(card, t.icon, font_icon_md_, fg);
            lv_obj_t* lbl = ui::label(card, t.label, f_sm(), fg);
            lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
            lv_obj_set_flex_grow(lbl, 1);

            lv_obj_set_user_data(card, reinterpret_cast<void*>(static_cast<intptr_t>(t.target)));
            lv_obj_add_event_cb(card, [](lv_event_t* e) {
                auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int target = static_cast<int>(reinterpret_cast<intptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                if (target == -1) app->open_lockscreen_settings();
                else if (target == -2) app->open_reading_sync();
                else if (target == -3) app->open_transfer_mode(0);
                else if (target == 2) app->open_keys_haptics(-1);
                else if (target == 10) app->open_storage_settings();
                else app->show_screen(ScreenId::SettingsDetail, target);
            }, LV_EVENT_CLICKED, this);
        }
    }
}

void AvocadoApp::render_settings_detail(int category) {
    switch (category) {
        case 0: render_display_settings(); return;
        case 1: render_fonts_settings(); return;
        case 2: render_keys_haptics_settings(); return;
        case 3: render_wifi_settings(); return;
        case 4: render_bluetooth_settings(); return;
        case 5: render_owner_settings(); return;
        case 6: render_reading_sync(); return;
        case 7: render_datetime_settings(); return;
        case 8: render_power_settings(); return;
        case 10: render_storage_usb_settings(); return;
        default: render_about_settings(); return;
    }
}


}  // namespace avocado

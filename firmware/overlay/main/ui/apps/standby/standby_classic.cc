/**
 * @file standby_classic.cc
 * @brief Minimalist Avocado OS standby & powered-off screen for Metalio E-Ink 4 Plus.
 */
#include <cstdio>
#include <ctime>
#include <lvgl.h>

#include "ui/apps/standby/standby_classic_priv.h"
#include "ui/apps/standby/standby_classic_ui.h"
#include "ui/common/drawing/font/ui_fonts.h"
#include "ui/common/drawing/ui_theme.h"

bool StandbyClassic_alive = false;
bool StandbyClassic_as_overlay = false;
std::vector<TodoItem> StandbyClassic_todos;

StandbyClassicUiState& StandbyClassic_State() {
    static StandbyClassicUiState s;
    return s;
}

const lv_font_t* StandbyClassic_WeatherFont() {
    return UiFont(UiFontRole::Large);
}

const lv_font_t* StandbyClassic_TodoFont() {
    return UiFont();
}

void StandbyClassic_RefreshDateOnce() {
    if (!StandbyClassic_State().date_lbl) return;
    time_t now = time(nullptr);
    struct tm tm_info = {};
    if (localtime_r(&now, &tm_info) != nullptr && tm_info.tm_year >= (2020 - 1900)) {
        char buf[48];
        std::strftime(buf, sizeof(buf), "%A, %B %d, %Y", &tm_info);
        lv_label_set_text(StandbyClassic_State().date_lbl, buf);
    } else {
        lv_label_set_text(StandbyClassic_State().date_lbl, "Metalio E-Ink 4 Plus");
    }
}

void StandbyClassic_ApplyWeatherUi() {}

namespace {

void BuildAvocadoSleepScreen(lv_obj_t* root, bool powered_off) {
    if (!root) return;
    lv_obj_set_style_bg_color(root, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_set_style_border_width(root, 0, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* box = lv_obj_create(root);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(box, 16, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t* title = lv_label_create(box);
    lv_label_set_text(title, "Avocado OS");
    lv_obj_set_style_text_color(title, lv_color_black(), 0);
    if (const lv_font_t* f = UiFont(UiFontRole::Large)) {
        lv_obj_set_style_text_font(title, f, 0);
    }

    lv_obj_t* rule = lv_obj_create(box);
    lv_obj_remove_style_all(rule);
    lv_obj_set_size(rule, 96, 2);
    lv_obj_set_style_bg_color(rule, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);

    lv_obj_t* date_lbl = lv_label_create(box);
    lv_obj_set_style_text_color(date_lbl, lv_color_hex(0x444444), 0);
    if (const lv_font_t* f = UiFont()) {
        lv_obj_set_style_text_font(date_lbl, f, 0);
    }
    StandbyClassic_State().date_lbl = date_lbl;
    StandbyClassic_RefreshDateOnce();

    lv_obj_t* hint = lv_label_create(box);
    lv_label_set_text(hint, powered_off ? "Powered off · Hold Power to turn on"
                                        : "Sleeping · Press Power to wake");
    lv_obj_set_style_text_color(hint, lv_color_hex(0x666666), 0);
    lv_obj_set_style_margin_top(hint, 40, 0);
    if (const lv_font_t* f = UiFont()) {
        lv_obj_set_style_text_font(hint, f, 0);
    }
}

}  // namespace

void UiPinPowerOffCover() {}
void UiClearPowerOffCover() {}

void MonoleafPoweredOff_BuildUi(lv_obj_t* root) {
    BuildAvocadoSleepScreen(root, true);
}

void StandbyClassic_BuildUi(lv_obj_t* root) {
    BuildAvocadoSleepScreen(root, false);
}

void StandbyClassic_StartOverlayRuntime() {
    StandbyClassic_RefreshDateOnce();
}

void StandbyClassic_Build(lv_obj_t* root, bool as_overlay) {
    if (!root) return;
    StandbyClassic_as_overlay = as_overlay;
    StandbyClassic_alive = true;
    StandbyClassic_State() = StandbyClassicUiState{};
    StandbyClassic_BuildUi(root);
}

void StandbyClassic_StartRuntime() {
    if (!StandbyClassic_alive) return;
    StandbyClassic_StartOverlayRuntime();
}

void StandbyClassic_StopRuntime() {}

void StandbyClassic_Teardown() {
    StandbyClassic_alive = false;
    StandbyClassic_as_overlay = false;
    StandbyClassic_todos.clear();
    StandbyClassic_State() = StandbyClassicUiState{};
}

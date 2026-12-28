/**
 * @file ui_theme.cc
 * @brief Zero-focus, zero-pressed-border E-Ink theme for Avocado OS.
 *        Replaces lv_theme_mono (which drew 1px focus squares around clicked buttons
 *        and triggered a wasted finger-down E-Ink refresh before finger-up clicks).
 */
#include <lvgl.h>
#include "ui_theme.h"

static bool s_dark = false;
static bool s_reading = false;

bool UiThemeIsDark() {
    return s_dark;
}

bool UiThemeSetDark(bool dark) {
    s_dark = dark;
    return true;
}

bool UiThemeIsReading() {
    return s_reading;
}

void UiThemeSetReading(bool enabled) {
    s_reading = enabled;
}

void UiThemeApply(lv_display_t* display) {
    // Disabling LVGL's built-in mono/default theme removes all LV_STATE_FOCUSED
    // outlines and LV_STATE_PRESSED border/color transitions so finger-down never
    // invalidates widgets or triggers an extra E-Ink refresh.
    if (display != nullptr) {
        lv_display_set_theme(display, nullptr);
    }
}

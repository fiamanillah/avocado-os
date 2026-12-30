#include "avocado/ui/avocado_ui_helpers.h"

#include <cstdio>

namespace avocado::ui {

lv_obj_t* label(lv_obj_t* parent, const char* txt, const lv_font_t* font, lv_color_t color) {
    lv_obj_t* l = lv_label_create(parent);
    lv_label_set_text(l, txt ? txt : "");
    if (font) lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

lv_obj_t* icon(lv_obj_t* parent, const char* glyph, const lv_font_t* font, lv_color_t color) {
    return label(parent, glyph, font, color);
}

lv_obj_t* toggle_pill(lv_obj_t* parent, bool on, const lv_font_t* font,
                      const lv_style_t* st_btn, const lv_style_t* st_btn_solid,
                      lv_event_cb_t cb, void* user_data, int w, int h) {
    lv_obj_t* b = lv_button_create(parent);
    lv_obj_add_style(b, on ? st_btn_solid : st_btn, 0);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, ink(), 0);
    lv_obj_set_style_radius(b, h / 2, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_t* l = label(b, on ? "ON" : "OFF", font, on ? paper() : ink());
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    return b;
}

lv_obj_t* section_header(lv_obj_t* parent, const char* title, const lv_font_t* font, int w) {
    lv_obj_t* hdr = lv_obj_create(parent);
    lv_obj_set_size(hdr, w, 24);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(hdr, 0, 0);
    lv_obj_set_style_pad_all(hdr, 0, 0);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hdr, 12, 0);
    label(hdr, title, font, muted());
    lv_obj_t* r = lv_obj_create(hdr);
    lv_obj_set_height(r, 1);
    lv_obj_set_flex_grow(r, 1);
    lv_obj_set_style_bg_color(r, rule(), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    return hdr;
}

lv_obj_t* progress_bar(lv_obj_t* parent, int w, int h, int value, int radius,
                       lv_color_t track_bg, lv_color_t border_col) {
    lv_obj_t* b = lv_bar_create(parent);
    lv_obj_set_size(b, w, h);
    lv_bar_set_range(b, 0, 100);
    lv_bar_set_value(b, value, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(b, track_bg, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(b, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(b, border_col, LV_PART_MAIN);
    lv_obj_set_style_border_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(b, radius, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, ink(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(b, radius, LV_PART_INDICATOR);
    return b;
}

std::string format_mmss(int sec) {
    if (sec < 0) sec = 0;
    char buf[24];
    if (sec >= 3600) {
        std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", sec / 3600, (sec % 3600) / 60, sec % 60);
    } else {
        std::snprintf(buf, sizeof(buf), "%02d:%02d", sec / 60, sec % 60);
    }
    return buf;
}

std::string format_bytes_short(uint64_t bytes, bool include_gb) {
    char buf[40];
    if (include_gb && bytes >= (1024ull * 1024ull * 1024ull)) {
        std::snprintf(buf, sizeof(buf), "%.1f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= 1024ull * 1024ull) {
        std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024ull) {
        if (include_gb) {
            std::snprintf(buf, sizeof(buf), "%.0f KB", static_cast<double>(bytes) / 1024.0);
        } else {
            std::snprintf(buf, sizeof(buf), "%llu KB", static_cast<unsigned long long>(bytes / 1024ull));
        }
    } else {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

}  // namespace avocado::ui

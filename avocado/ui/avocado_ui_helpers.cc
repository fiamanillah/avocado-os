#include "avocado/ui/avocado_ui_helpers.h"

#include <algorithm>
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

lv_obj_t* box_stepper_controls(lv_obj_t* row, const char* minus_ic, const char* plus_ic,
                               const lv_font_t* icon_font, const lv_style_t* st_row,
                               int filled_boxes, uintptr_t kind_tag, lv_event_cb_t cb,
                               void* user_data, int btn_w, int btn_h, int segs_w,
                               int box_w, int box_h, bool scrub_pressing,
                               lv_obj_t** out_boxes) {
    auto mk_pm = [&](const char* pm_ic, uint8_t code) {
        lv_obj_t* b = lv_button_create(row);
        lv_obj_set_size(b, btn_w, btn_h);
        lv_obj_add_style(b, st_row, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, ink(), 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_ext_click_area(b, 8);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        if (icon_font && pm_ic) lv_obj_center(icon(b, pm_ic, icon_font, ink()));
        lv_obj_set_user_data(b, reinterpret_cast<void*>((kind_tag << 8) | static_cast<uintptr_t>(code)));
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    };
    mk_pm(minus_ic, 0);

    lv_obj_t* segs = lv_obj_create(row);
    lv_obj_set_size(segs, segs_w, btn_h);
    lv_obj_set_style_bg_opa(segs, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(segs, 0, 0);
    lv_obj_set_style_pad_all(segs, 0, 0);
    lv_obj_clear_flag(segs, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(segs, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(segs, 6);
    lv_obj_clear_flag(segs, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_flex_flow(segs, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(segs, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    for (int box = 1; box <= 10; ++box) {
        lv_obj_t* sb = lv_obj_create(segs);
        lv_obj_set_size(sb, box_w, box_h);
        lv_obj_set_style_bg_color(sb, (box <= filled_boxes) ? ink() : paper(), 0);
        lv_obj_set_style_bg_opa(sb, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(sb, ink(), 0);
        lv_obj_set_style_border_width(sb, 2, 0);
        lv_obj_set_style_radius(sb, 4, 0);
        lv_obj_set_style_shadow_width(sb, 0, 0);
        lv_obj_set_style_pad_all(sb, 0, 0);
        lv_obj_clear_flag(sb, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(sb, LV_OBJ_FLAG_CLICKABLE);
        if (out_boxes) out_boxes[box - 1] = sb;
    }

    auto seg_pos_cb = [](lv_event_t* e) {
        auto* target = static_cast<lv_obj_t*>(lv_event_get_target(e));
        uintptr_t ktag = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
        int box = 5;
        if (lv_indev_t* indev = lv_indev_active()) {
            lv_point_t pt{};
            lv_indev_get_point(indev, &pt);
            lv_area_t coords{};
            lv_obj_get_coords(target, &coords);
            const int w = std::max(1, static_cast<int>(coords.x2 - coords.x1 + 1));
            box = std::clamp(1 + ((static_cast<int>(pt.x) - static_cast<int>(coords.x1)) * 10) / w, 1, 10);
        }
        lv_obj_set_user_data(target, reinterpret_cast<void*>((ktag << 8) | static_cast<uintptr_t>(10 + box)));
    };
    lv_obj_add_event_cb(segs, seg_pos_cb, LV_EVENT_CLICKED, reinterpret_cast<void*>(kind_tag));
    lv_obj_add_event_cb(segs, cb, LV_EVENT_CLICKED, user_data);
    if (scrub_pressing) {
        lv_obj_add_event_cb(segs, seg_pos_cb, LV_EVENT_PRESSING, reinterpret_cast<void*>(kind_tag));
        lv_obj_add_event_cb(segs, cb, LV_EVENT_PRESSING, user_data);
    }

    mk_pm(plus_ic, 1);
    return segs;
}

lv_obj_t* pager_button(lv_obj_t* parent, const char* txt, const lv_font_t* font,
                       const lv_style_t* st_enabled, const lv_style_t* st_disabled,
                       int w, int h, int radius, bool enabled, intptr_t delta,
                       lv_event_cb_t cb, void* user_data) {
    lv_obj_t* b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_add_style(b, enabled ? st_enabled : st_disabled, 0);
    if (!enabled) {
        lv_obj_set_style_bg_color(b, lv_color_hex(0xEBEBEB), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(0xC2C2C2), 0);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_set_style_border_color(b, ink(), 0);
    }
    if (radius >= 0) lv_obj_set_style_radius(b, radius, 0);
    lv_obj_center(label(b, txt, font, enabled ? ink() : lv_color_hex(0x969696)));
    if (enabled && cb) {
        lv_obj_set_user_data(b, reinterpret_cast<void*>(delta));
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    }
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

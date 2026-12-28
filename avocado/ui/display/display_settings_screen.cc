#include "avocado/ui/display/display_internal.h"

namespace avocado {

namespace {

void set_onoff_pill(lv_obj_t* btn, bool on) {
    lv_obj_set_style_bg_color(btn, on ? dc_ink() : dc_paper(), 0);
    lv_obj_set_style_border_color(btn, on ? dc_ink() : dc_rule(), 0);
    if (lv_obj_t* lbl = lv_obj_get_child(btn, 0)) {
        lv_label_set_text(lbl, on ? "On" : "Off");
        lv_obj_set_style_text_color(lbl, on ? dc_paper() : dc_ink(), 0);
    }
}

}  // namespace

void AvocadoApp::render_display_settings() {
    build_title_bar(root_, "Display & Frontlight");

    // 2-Tab Segmented Switcher
    lv_obj_t* tabs = lv_obj_create(root_);
    lv_obj_set_size(tabs, kContentW, 50);
    lv_obj_align(tabs, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(tabs, &st_flat_, 0);
    lv_obj_clear_flag(tabs, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(tabs, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tabs, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto add_dtab = [&](const char* ic, const char* lbl, int idx) {
        bool act = (display_tab_ == idx);
        lv_obj_t* b = lv_button_create(tabs);
        lv_obj_set_size(b, (kContentW - 12) / 2, 46);
        lv_obj_add_style(b, act ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, dc_ink(), 0);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 8, 0);
        lv_color_t fg = act ? dc_paper() : dc_ink();
        if (font_icon_xs_) d_icon(b, ic, font_icon_xs_, fg);
        d_label(b, lbl, f_sm(), fg);
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(idx)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->display_tab_ = static_cast<int>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            a->show_screen(ScreenId::SettingsDetail, 0);
        }, LV_EVENT_CLICKED, this);
    };
    add_dtab(icons::ICON_SUN, "Frontlight & Refresh", 0);
    add_dtab(icons::ICON_SLIDERS, "Calibration & Image", 1);

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 72);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop + 62);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 14, 0);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_OFF);

    // Reusable 10-box clickable stepper (Icon | - | 10 boxes | + | Value)
    // kind: 0=Brightness, 1=Warmth, 2=ImageContrast, 3=VCOM
    auto add_10box_stepper = [&](const char* title, const char* ic, int filled_boxes,
                                 const std::string& val_txt, uint8_t kind, bool disabled = false) {
        lv_obj_t* card = lv_obj_create(body);
        lv_obj_set_size(card, kContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(card, &st_row_, 0);
        lv_obj_set_style_border_color(card, disabled ? dc_rule() : dc_ink(), 0);
        lv_obj_set_style_pad_hor(card, 16, 0);
        lv_obj_set_style_pad_ver(card, 12, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(card, 10, 0);

        lv_obj_t* top = lv_obj_create(card);
        lv_obj_set_size(top, kContentW - 36, 28);
        lv_obj_add_style(top, &st_flat_, 0);
        lv_obj_clear_flag(top, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t* tl = lv_obj_create(top);
        lv_obj_set_size(tl, LV_SIZE_CONTENT, 28);
        lv_obj_align(tl, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_add_style(tl, &st_flat_, 0);
        lv_obj_clear_flag(tl, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(tl, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(tl, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(tl, 8, 0);
        if (ic && font_icon_xs_) d_icon(tl, ic, font_icon_xs_, disabled ? dc_muted() : dc_ink());
        d_label(tl, title, f_sm(), disabled ? dc_muted() : dc_ink());
        lv_obj_align(d_label(top, val_txt.c_str(), f_sm(), disabled ? dc_muted() : dc_ink()),
                     LV_ALIGN_RIGHT_MID, 0, 0);

        lv_obj_t* row = lv_obj_create(card);
        lv_obj_set_size(row, kContentW - 36, 48);
        lv_obj_add_style(row, &st_flat_, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        auto apply_cb = +[](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            uintptr_t pk = reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
            uint8_t k = static_cast<uint8_t>((pk >> 8) & 0xFF);
            uint8_t code = static_cast<uint8_t>(pk & 0xFF);  // 0=minus, 1=plus, 2=icon toggle, 11..20=box 1..10

            if (k == 0) {  // Brightness
                auto fl = a->hal_.get_frontlight();
                if (code == 2) {
                    if (fl.enabled && fl.brightness > 0) {
                        a->prev_brightness_ = fl.brightness;
                        fl.enabled = false;
                    } else {
                        fl.enabled = true;
                        fl.brightness = (a->prev_brightness_ > 0) ? a->prev_brightness_ : 35;
                    }
                } else {
                    int v = fl.enabled ? fl.brightness : 0;
                    if (code == 0) v = std::max(0, v - 5);
                    else if (code == 1) v = std::min(100, v + 5);
                    else v = (code - 10) * 10;
                    fl.brightness = static_cast<uint8_t>(v);
                    fl.enabled = (v > 0);
                    if (fl.brightness > 0) a->prev_brightness_ = fl.brightness;
                }
                a->cfg_.frontlight = fl;
                a->hal_.set_frontlight(fl);
            } else if (k == 1) {  // Warmth
                auto fl = a->hal_.get_frontlight();
                if (code == 2) {
                    fl.warmth = (fl.warmth >= 50) ? 0 : 100;
                } else {
                    int v = fl.warmth;
                    if (code == 0) v = std::max(0, v - 10);
                    else if (code == 1) v = std::min(100, v + 10);
                    else v = (code - 10) * 10;
                    fl.warmth = static_cast<uint8_t>(v);
                }
                a->cfg_.frontlight = fl;
                a->hal_.set_frontlight(fl);
            } else if (k == 2) {  // Image & Cover Contrast (0..10)
                int v = a->cfg_.image_contrast;
                if (code == 0) v = std::max(0, v - 1);
                else if (code == 1) v = std::min(10, v + 1);
                else v = std::clamp(static_cast<int>(code) - 10, 0, 10);
                a->cfg_.image_contrast = static_cast<uint8_t>(v);
                a->cover_cache_.set_contrast_level(a->cfg_.image_contrast);
                a->configure_page_renderer();
            } else if (k == 3) {  // Manual VCOM (-2400 .. -1200 mV, 20 mV fine step)
                a->cfg_.vcom_auto = false;
                a->hal_.set_vcom_auto_mode(false);
                int v = a->cfg_.vcom_mv;
                if (code == 0) v = std::max(-2400, v - 20);
                else if (code == 1) v = std::min(-1200, v + 20);
                else {
                    // Box 1 -> -2400 mV ... Box 10 -> -1320 mV (120 mV/step)
                    int b = std::clamp(static_cast<int>(code) - 10, 1, 10);
                    v = std::clamp(-2400 + (b - 1) * 120, -2400, -1200);
                }
                a->cfg_.vcom_mv = static_cast<int16_t>(v);
                a->hal_.set_vcom_mv(a->cfg_.vcom_mv);
                a->hal_.request_full_refresh();
            }
            auto sync_stepper_boxes = [&](lv_obj_t* step_card, int filled, const std::string& val_s) {
                if (!step_card) return;
                if (lv_obj_t* top_row = lv_obj_get_child(step_card, 0)) {
                    const uint32_t tn = lv_obj_get_child_count(top_row);
                    if (tn > 1) lv_label_set_text(lv_obj_get_child(top_row, tn - 1), val_s.c_str());
                }
                if (lv_obj_t* ctrl_row = lv_obj_get_child(step_card, 1)) {
                    if (lv_obj_t* segs_obj = lv_obj_get_child(ctrl_row, 1)) {
                        for (uint32_t bi = 0; bi < std::min<uint32_t>(10, lv_obj_get_child_count(segs_obj)); ++bi) {
                            const bool active = (static_cast<int>(bi) + 1 <= filled);
                            lv_obj_set_style_bg_color(lv_obj_get_child(segs_obj, bi), active ? dc_ink() : dc_paper(), 0);
                        }
                    }
                }
            };
            auto set_pills_pair = [&](lv_obj_t* grp, bool first_on) {
                if (!grp) return;
                for (uint32_t i = 0; i < std::min<uint32_t>(2, lv_obj_get_child_count(grp)); ++i) {
                    lv_obj_t* p = lv_obj_get_child(grp, i);
                    const bool on = (i == 0) ? first_on : !first_on;
                    lv_obj_remove_style(p, &a->st_btn_solid_, 0);
                    lv_obj_remove_style(p, &a->st_row_, 0);
                    lv_obj_add_style(p, on ? &a->st_btn_solid_ : &a->st_row_, 0);
                    lv_obj_set_style_border_color(p, dc_ink(), 0);
                    if (lv_obj_t* l = lv_obj_get_child(p, 0)) lv_obj_set_style_text_color(l, on ? dc_paper() : dc_ink(), 0);
                }
            };

            lv_obj_t* trig = static_cast<lv_obj_t*>(lv_event_get_target(e));
            lv_obj_t* c = lv_obj_get_parent(lv_obj_get_parent(trig));
            if (k == 0) {
                const auto& fl = a->cfg_.frontlight;
                const int b_fill = fl.enabled ? std::clamp((fl.brightness + 5) / 10, 0, 10) : 0;
                const std::string b_str = fl.enabled ? (std::to_string(fl.brightness) + "%") : "Off";
                sync_stepper_boxes(c, b_fill, b_str);
                if (lv_obj_t* body_obj = lv_obj_get_parent(c)) {
                    if (lv_obj_t* fl_row = lv_obj_get_child(body_obj, 0)) {
                        set_pills_pair(lv_obj_get_child(fl_row, 1), fl.enabled);
                    }
                }
                a->mark_config_dirty();
                a->refresh_status_bar();
                return;
            } else if (k == 1) {
                const auto& fl = a->cfg_.frontlight;
                const int w_fill = std::clamp((fl.warmth + 5) / 10, 0, 10);
                const std::string w_str =
                    std::string(fl.warmth <= 25 ? "Cool " : (fl.warmth >= 65 ? "Warm " : "Neutral ")) +
                    std::to_string(fl.warmth) + "%";
                sync_stepper_boxes(c, w_fill, w_str);
                a->mark_config_dirty();
                return;
            } else if (k == 2) {
                sync_stepper_boxes(c, std::clamp<int>(a->cfg_.image_contrast, 0, 10),
                                   std::to_string(a->cfg_.image_contrast) + " / 10");
                a->mark_config_dirty();
                return;
            } else if (k == 3) {
                const int f_fill = std::clamp((a->cfg_.vcom_mv + 2400) / 120 + 1, 1, 10);
                sync_stepper_boxes(c, f_fill, std::to_string(a->cfg_.vcom_mv) + " mV");
                if (lv_obj_t* body_obj = lv_obj_get_parent(c)) {
                    if (lv_obj_t* vcard = lv_obj_get_child(body_obj, 1)) {
                        if (lv_obj_t* vhdr = lv_obj_get_child(vcard, 0)) {
                            set_pills_pair(lv_obj_get_child(vhdr, 1), false);
                        }
                        const uint32_t vn = lv_obj_get_child_count(vcard);
                        if (vn > 1) {
                            if (lv_obj_t* vfoot = lv_obj_get_child(vcard, vn - 1)) {
                                if (lv_obj_t* ml = lv_obj_get_child(vfoot, 0)) {
                                    char mb[48];
                                    std::snprintf(mb, sizeof(mb), "Active VCOM: %d mV", a->cfg_.vcom_mv);
                                    lv_label_set_text(ml, mb);
                                }
                            }
                        }
                    }
                }
                a->mark_config_dirty();
                return;
            }
            a->mark_config_dirty();
            a->refresh_status_bar();
            a->show_screen(ScreenId::SettingsDetail, 0);
        };

        auto mk_pm = [&](const char* sym_ic, uint8_t code) {
            lv_obj_t* b = lv_button_create(row);
            lv_obj_set_size(b, 46, 42);
            lv_obj_add_style(b, &st_row_, 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_border_color(b, disabled ? dc_rule() : dc_ink(), 0);
            lv_obj_set_style_radius(b, 8, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_set_ext_click_area(b, 8);
            lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
            if (font_icon_xs_) lv_obj_center(d_icon(b, sym_ic, font_icon_xs_, disabled ? dc_muted() : dc_ink()));
            if (!disabled) {
                uintptr_t pk = (static_cast<uintptr_t>(kind) << 8) | code;
                lv_obj_set_user_data(b, reinterpret_cast<void*>(pk));
                lv_obj_add_event_cb(b, apply_cb, LV_EVENT_CLICKED, this);
            } else {
                lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
            }
        };

        if (kind == 0 || kind == 1) {
            lv_obj_add_flag(tl, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_ext_click_area(tl, 8);
            uintptr_t pk_ic = (static_cast<uintptr_t>(kind) << 8) | 2u;
            lv_obj_set_user_data(tl, reinterpret_cast<void*>(pk_ic));
            lv_obj_add_event_cb(tl, apply_cb, LV_EVENT_CLICKED, this);
        }
        mk_pm(icons::ICON_MINUS, 0);

        // Single continuous clickable strip (zero dead gaps between boxes)
        lv_obj_t* segs = lv_obj_create(row);
        lv_obj_set_size(segs, kContentW - 146, 42);
        lv_obj_add_style(segs, &st_flat_, 0);
        lv_obj_clear_flag(segs, LV_OBJ_FLAG_SCROLLABLE);
        if (!disabled) {
            lv_obj_add_flag(segs, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_ext_click_area(segs, 6);
            lv_obj_clear_flag(segs, LV_OBJ_FLAG_GESTURE_BUBBLE);
        } else {
            lv_obj_clear_flag(segs, LV_OBJ_FLAG_CLICKABLE);
        }
        lv_obj_set_flex_flow(segs, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(segs, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        for (int box = 1; box <= 10; ++box) {
            bool on = (box <= filled_boxes);
            lv_obj_t* sb = lv_obj_create(segs);
            lv_obj_set_size(sb, 41, 24);
            lv_obj_set_style_bg_color(sb, on ? (disabled ? dc_muted() : dc_ink()) : dc_paper(), 0);
            lv_obj_set_style_bg_opa(sb, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(sb, disabled ? dc_rule() : dc_ink(), 0);
            lv_obj_set_style_border_width(sb, 2, 0);
            lv_obj_set_style_radius(sb, 4, 0);
            lv_obj_set_style_shadow_width(sb, 0, 0);
            lv_obj_set_style_pad_all(sb, 0, 0);
            lv_obj_clear_flag(sb, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(sb, LV_OBJ_FLAG_CLICKABLE);
        }
        if (!disabled) {
            lv_obj_add_event_cb(segs, [](lv_event_t* e) {
                auto* target = static_cast<lv_obj_t*>(lv_event_get_target(e));
                uintptr_t ktag = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
                lv_indev_t* indev = lv_indev_active();
                int box = 5;
                if (indev) {
                    lv_point_t pt{};
                    lv_indev_get_point(indev, &pt);
                    lv_area_t coords{};
                    lv_obj_get_coords(target, &coords);
                    const int w = std::max(1, static_cast<int>(coords.x2 - coords.x1 + 1));
                    box = std::clamp(1 + ((static_cast<int>(pt.x) - static_cast<int>(coords.x1)) * 10) / w, 1, 10);
                }
                lv_obj_set_user_data(target, reinterpret_cast<void*>((ktag << 8) | static_cast<uintptr_t>(10 + box)));
            }, LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<uintptr_t>(kind)));
            lv_obj_add_event_cb(segs, apply_cb, LV_EVENT_CLICKED, this);
        }

        mk_pm(icons::ICON_PLUS, 1);
    };

    auto mk_pill_btn = [&](lv_obj_t* parent, const char* txt, bool solid, uintptr_t tag,
                           lv_event_cb_t cb, int min_w = 0) {
        lv_obj_t* b = lv_button_create(parent);
        if (min_w > 0) lv_obj_set_size(b, min_w, 40);
        else lv_obj_set_height(b, 40);
        lv_obj_add_style(b, solid ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, dc_ink(), 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_pad_hor(b, min_w > 0 ? 0 : 14, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_set_ext_click_area(b, 6);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_center(d_label(b, txt, f_xs(), solid ? dc_paper() : dc_ink()));
        lv_obj_set_user_data(b, reinterpret_cast<void*>(tag));
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
        return b;
    };

    if (display_tab_ == 0) {
        // --- TAB 0: FRONTLIGHT & REFRESH ---
        auto fl = hal_.get_frontlight();

        // Global Frontlight Power Row
        lv_obj_t* flr = lv_obj_create(body);
        lv_obj_set_size(flr, kContentW, 56);
        lv_obj_add_style(flr, &st_row_, 0);
        lv_obj_set_style_border_color(flr, dc_ink(), 0);
        lv_obj_set_style_pad_hor(flr, 16, 0);
        lv_obj_clear_flag(flr, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(flr, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(flr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        d_label(flr, "Frontlight", f_sm(), dc_ink());
        lv_obj_t* flg = lv_obj_create(flr);
        lv_obj_set_size(flg, LV_SIZE_CONTENT, 44);
        lv_obj_add_style(flg, &st_flat_, 0);
        lv_obj_clear_flag(flg, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(flg, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(flg, 8, 0);
        mk_pill_btn(flg, "On", fl.enabled, 1, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            auto f = a->hal_.get_frontlight();
            f.enabled = true;
            if (f.brightness == 0) f.brightness = 30;
            a->cfg_.frontlight = f;
            a->hal_.set_frontlight(f);
            a->mark_config_dirty();
            a->refresh_status_bar();
            lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
            lv_obj_t* grp = lv_obj_get_parent(btn);
            lv_obj_t* body_obj = lv_obj_get_parent(lv_obj_get_parent(grp));
            for (uint32_t i = 0; i < std::min<uint32_t>(2, lv_obj_get_child_count(grp)); ++i) {
                lv_obj_t* p = lv_obj_get_child(grp, i);
                const bool on = (i == 0);
                lv_obj_remove_style(p, &a->st_btn_solid_, 0);
                lv_obj_remove_style(p, &a->st_row_, 0);
                lv_obj_add_style(p, on ? &a->st_btn_solid_ : &a->st_row_, 0);
                lv_obj_set_style_border_color(p, dc_ink(), 0);
                if (lv_obj_t* l = lv_obj_get_child(p, 0)) lv_obj_set_style_text_color(l, on ? dc_paper() : dc_ink(), 0);
            }
            if (lv_obj_t* bcard = lv_obj_get_child(body_obj, 1)) {
                const int fill = std::clamp((f.brightness + 5) / 10, 0, 10);
                if (lv_obj_t* tr = lv_obj_get_child(bcard, 0)) {
                    const uint32_t tn = lv_obj_get_child_count(tr);
                    if (tn > 1) lv_label_set_text(lv_obj_get_child(tr, tn - 1), (std::to_string(f.brightness) + "%").c_str());
                }
                if (lv_obj_t* segs_o = lv_obj_get_child(lv_obj_get_child(bcard, 1), 1)) {
                    for (uint32_t bi = 0; bi < std::min<uint32_t>(10, lv_obj_get_child_count(segs_o)); ++bi) {
                        lv_obj_set_style_bg_color(lv_obj_get_child(segs_o, bi), (static_cast<int>(bi) + 1 <= fill) ? dc_ink() : dc_paper(), 0);
                    }
                }
            }
        }, 72);
        mk_pill_btn(flg, "Off", !fl.enabled, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            auto f = a->hal_.get_frontlight();
            f.enabled = false;
            a->cfg_.frontlight = f;
            a->hal_.set_frontlight(f);
            a->mark_config_dirty();
            a->refresh_status_bar();
            lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
            lv_obj_t* grp = lv_obj_get_parent(btn);
            lv_obj_t* body_obj = lv_obj_get_parent(lv_obj_get_parent(grp));
            for (uint32_t i = 0; i < std::min<uint32_t>(2, lv_obj_get_child_count(grp)); ++i) {
                lv_obj_t* p = lv_obj_get_child(grp, i);
                const bool on = (i == 1);
                lv_obj_remove_style(p, &a->st_btn_solid_, 0);
                lv_obj_remove_style(p, &a->st_row_, 0);
                lv_obj_add_style(p, on ? &a->st_btn_solid_ : &a->st_row_, 0);
                lv_obj_set_style_border_color(p, dc_ink(), 0);
                if (lv_obj_t* l = lv_obj_get_child(p, 0)) lv_obj_set_style_text_color(l, on ? dc_paper() : dc_ink(), 0);
            }
            if (lv_obj_t* bcard = lv_obj_get_child(body_obj, 1)) {
                if (lv_obj_t* tr = lv_obj_get_child(bcard, 0)) {
                    const uint32_t tn = lv_obj_get_child_count(tr);
                    if (tn > 1) lv_label_set_text(lv_obj_get_child(tr, tn - 1), "Off");
                }
                if (lv_obj_t* segs_o = lv_obj_get_child(lv_obj_get_child(bcard, 1), 1)) {
                    for (uint32_t bi = 0; bi < std::min<uint32_t>(10, lv_obj_get_child_count(segs_o)); ++bi) {
                        lv_obj_set_style_bg_color(lv_obj_get_child(segs_o, bi), dc_paper(), 0);
                    }
                }
            }
        }, 72);

        // 10-box Brightness & Warm/Cool Tone Steppers
        int br_boxes = fl.enabled ? std::clamp((fl.brightness + 5) / 10, 0, 10) : 0;
        int wm_boxes = std::clamp((fl.warmth + 5) / 10, 0, 10);
        std::string wm_txt = (fl.warmth <= 25 ? "Cool " : (fl.warmth >= 65 ? "Warm " : "Neutral ")) +
                             std::to_string(fl.warmth) + "%";
        add_10box_stepper("Brightness", icons::ICON_SUN, br_boxes,
                          fl.enabled ? (std::to_string(fl.brightness) + "%") : "Off", 0);
        add_10box_stepper("Warm / Cool Tone", icons::ICON_FLAME, wm_boxes, wm_txt, 1);

        // Refresh Mode Card (Sharp | Balanced | Fast + 1-line explanation)
        lv_obj_t* rcard = lv_obj_create(body);
        lv_obj_set_size(rcard, kContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(rcard, &st_row_, 0);
        lv_obj_set_style_border_color(rcard, dc_ink(), 0);
        lv_obj_set_style_pad_hor(rcard, 16, 0);
        lv_obj_set_style_pad_ver(rcard, 12, 0);
        lv_obj_clear_flag(rcard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(rcard, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(rcard, 10, 0);

        lv_obj_t* rrow = lv_obj_create(rcard);
        lv_obj_set_size(rrow, kContentW - 36, 42);
        lv_obj_add_style(rrow, &st_flat_, 0);
        lv_obj_clear_flag(rrow, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(rrow, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(rrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        d_label(rrow, "Refresh mode", f_sm(), dc_ink());
        lv_obj_t* rg = lv_obj_create(rrow);
        lv_obj_set_size(rg, LV_SIZE_CONTENT, 42);
        lv_obj_add_style(rg, &st_flat_, 0);
        lv_obj_clear_flag(rg, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(rg, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(rg, 8, 0);
        const char* rnames[] = {"Sharp", "Balanced", "Fast"};
        for (int i = 0; i < 3; ++i) {
            mk_pill_btn(rg, rnames[i], static_cast<int>(cfg_.refresh_mode) == i, static_cast<uintptr_t>(i),
                        [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                auto* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
                int m = static_cast<int>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)));
                a->cfg_.refresh_mode = static_cast<RefreshMode>(m);
                a->hal_.set_refresh_mode(a->cfg_.refresh_mode);
                a->mark_config_dirty();
                lv_obj_t* grp = lv_obj_get_parent(btn);
                const uint32_t cnt = lv_obj_get_child_count(grp);
                for (uint32_t ci = 0; ci < cnt; ++ci) {
                    lv_obj_t* sib = lv_obj_get_child(grp, ci);
                    const bool act = (sib == btn);
                    lv_obj_set_style_bg_color(sib, act ? dc_ink() : dc_paper(), 0);
                    lv_obj_set_style_border_color(sib, act ? dc_ink() : dc_rule(), 0);
                    if (lv_obj_t* lbl = lv_obj_get_child(sib, 0)) {
                        lv_obj_set_style_text_color(lbl, act ? dc_paper() : dc_ink(), 0);
                    }
                }
                if (lv_obj_t* card = lv_obj_get_parent(lv_obj_get_parent(grp))) {
                    if (lv_obj_t* desc = lv_obj_get_child(card, 1)) {
                        lv_label_set_text(desc, refresh_desc(a->cfg_.refresh_mode));
                    }
                }
            });
        }
        d_label(rcard, refresh_desc(cfg_.refresh_mode), f_xs(), dc_muted());

        // Full Refresh Interval row
        lv_obj_t* frow = lv_obj_create(rcard);
        lv_obj_set_size(frow, kContentW - 36, 42);
        lv_obj_add_style(frow, &st_flat_, 0);
        lv_obj_clear_flag(frow, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(frow, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(frow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        d_label(frow, "Full clear every", f_sm(), dc_ink());
        lv_obj_t* fg = lv_obj_create(frow);
        lv_obj_set_size(fg, LV_SIZE_CONTENT, 42);
        lv_obj_add_style(fg, &st_flat_, 0);
        lv_obj_clear_flag(fg, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(fg, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(fg, 6, 0);
        const std::pair<const char*, uint8_t> fr_opts[] = {{"No", 0}, {"5", 5}, {"10", 10}, {"15", 15}, {"20", 20}};
        for (const auto& fo : fr_opts) {
            mk_pill_btn(fg, fo.first, cfg_.full_refresh_interval == fo.second, fo.second, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                auto* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
                a->cfg_.full_refresh_interval = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(btn)));
                a->hal_.set_full_refresh_interval(a->cfg_.full_refresh_interval);
                a->mark_config_dirty();
                lv_obj_t* grp = lv_obj_get_parent(btn);
                const uint32_t cnt = lv_obj_get_child_count(grp);
                for (uint32_t ci = 0; ci < cnt; ++ci) {
                    lv_obj_t* sib = lv_obj_get_child(grp, ci);
                    const bool act = (sib == btn);
                    lv_obj_set_style_bg_color(sib, act ? dc_ink() : dc_paper(), 0);
                    lv_obj_set_style_border_color(sib, act ? dc_ink() : dc_rule(), 0);
                    if (lv_obj_t* lbl = lv_obj_get_child(sib, 0)) {
                        lv_obj_set_style_text_color(lbl, act ? dc_paper() : dc_ink(), 0);
                    }
                }
            }, 54);
        }

        // Global Anti-Aliasing Scope Card
        lv_obj_t* aacard = lv_obj_create(body);
        lv_obj_set_size(aacard, kContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(aacard, &st_row_, 0);
        lv_obj_set_style_border_color(aacard, dc_ink(), 0);
        lv_obj_set_style_pad_hor(aacard, 16, 0);
        lv_obj_set_style_pad_ver(aacard, 12, 0);
        lv_obj_clear_flag(aacard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(aacard, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(aacard, 10, 0);

        lv_obj_t* aar = lv_obj_create(aacard);
        lv_obj_set_size(aar, kContentW - 36, 42);
        lv_obj_add_style(aar, &st_flat_, 0);
        lv_obj_clear_flag(aar, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(aar, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(aar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        d_label(aar, "Anti-aliasing", f_sm(), dc_ink());
        lv_obj_t* aag = lv_obj_create(aar);
        lv_obj_set_size(aag, LV_SIZE_CONTENT, 42);
        lv_obj_add_style(aag, &st_flat_, 0);
        lv_obj_clear_flag(aag, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(aag, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(aag, 6, 0);
        const char* aanames[] = {"Everywhere", "Home", "Reader", "Off"};
        for (int i = 0; i < 4; ++i) {
            mk_pill_btn(aag, aanames[i], cfg_.aa_scope == i, static_cast<uintptr_t>(i), [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                auto* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
                const uint8_t scope = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(btn)));
                a->set_aa_scope(scope);
                lv_obj_t* grp = lv_obj_get_parent(btn);
                const uint32_t cnt = lv_obj_get_child_count(grp);
                for (uint32_t ci = 0; ci < cnt; ++ci) {
                    lv_obj_t* sib = lv_obj_get_child(grp, ci);
                    const bool act = (sib == btn);
                    lv_obj_set_style_bg_color(sib, act ? dc_ink() : dc_paper(), 0);
                    lv_obj_set_style_border_color(sib, act ? dc_ink() : dc_rule(), 0);
                    if (lv_obj_t* lbl = lv_obj_get_child(sib, 0)) {
                        lv_obj_set_style_text_color(lbl, act ? dc_paper() : dc_ink(), 0);
                    }
                }
                if (lv_obj_t* card = lv_obj_get_parent(lv_obj_get_parent(grp))) {
                    if (lv_obj_t* desc = lv_obj_get_child(card, 1)) {
                        lv_label_set_text(desc, aa_scope_desc(a->cfg_.aa_scope));
                    }
                }
            });
        }
        d_label(aacard, aa_scope_desc(cfg_.aa_scope), f_xs(), dc_muted());

        // Screen Transitions & Hardware Panel Power Card
        lv_obj_t* tcard = lv_obj_create(body);
        lv_obj_set_size(tcard, kContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(tcard, &st_row_, 0);
        lv_obj_set_style_border_color(tcard, dc_ink(), 0);
        lv_obj_set_style_pad_hor(tcard, 16, 0);
        lv_obj_set_style_pad_ver(tcard, 12, 0);
        lv_obj_clear_flag(tcard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(tcard, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(tcard, 8, 0);

        auto add_toggle_row = [&](const char* title, bool initial, void (*on_click)(lv_event_t*)) {
            lv_obj_t* row = lv_obj_create(tcard);
            lv_obj_set_size(row, kContentW - 36, 42);
            lv_obj_add_style(row, &st_flat_, 0);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            d_label(row, title, f_sm(), dc_ink());
            mk_pill_btn(row, initial ? "On" : "Off", initial, 1, on_click, 84);
        };

        add_toggle_row("Short wave animation", cfg_.ui_wave_anim, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.ui_wave_anim = !a->cfg_.ui_wave_anim;
            a->mark_config_dirty();
            set_onoff_pill(static_cast<lv_obj_t*>(lv_event_get_target(e)), a->cfg_.ui_wave_anim);
        });
        d_label(tcard, "Small low-power 8-phase edge wave when switching screens or lists.", f_xs(), dc_muted());

        add_toggle_row("Clean flash on open", cfg_.one_flash_nav, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.one_flash_nav = !a->cfg_.one_flash_nav;
            a->mark_config_dirty();
            set_onoff_pill(static_cast<lv_obj_t*>(lv_event_get_target(e)), a->cfg_.one_flash_nav);
        });
        d_label(tcard, "Clears ghosting with one calm flash when switching screens.", f_xs(), dc_muted());

        lv_obj_t* tr2 = lv_obj_create(tcard);
        lv_obj_set_size(tr2, kContentW - 36, 42);
        lv_obj_add_style(tr2, &st_flat_, 0);
        lv_obj_clear_flag(tr2, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(tr2, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(tr2, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        d_label(tr2, "Display power save", f_sm(), dc_ink());
        lv_obj_t* tr2g = lv_obj_create(tr2);
        lv_obj_set_size(tr2g, LV_SIZE_CONTENT, 42);
        lv_obj_add_style(tr2g, &st_flat_, 0);
        lv_obj_clear_flag(tr2g, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(tr2g, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(tr2g, 8, 0);
        mk_pill_btn(tr2g, "Auto-off (hw)", true, 1, [](lv_event_t*) {}, 132);
        mk_pill_btn(tr2g, "Flash now", false, 0, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->hal_.request_full_refresh();
        });
        d_label(tcard, "Hardware always cuts E-Ink display power between refreshes to save battery.", f_xs(), dc_muted());

        // Dedicated Lock Screen & Wallpapers Entry Row
        lv_obj_t* lrow = lv_button_create(body);
        lv_obj_set_size(lrow, kContentW, 68);
        lv_obj_add_style(lrow, &st_row_, 0);
        lv_obj_set_style_border_color(lrow, dc_ink(), 0);
        lv_obj_set_style_pad_hor(lrow, 16, 0);
        if (font_icon_sm_) lv_obj_align(d_icon(lrow, icons::ICON_LOCK, font_icon_sm_, dc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_align(d_label(lrow, "Lock Screen & Wallpapers", f_sm(), dc_ink()), LV_ALIGN_LEFT_MID, 34, 0);
        const char* snames[] = {"Book Cover", "Wallpaper", "Calendar", "Clock"};
        lv_obj_align(d_label(lrow, snames[std::min<uint8_t>(cfg_.sleep_style, 3)], f_xs(), dc_muted()),
                     LV_ALIGN_RIGHT_MID, -26, 0);
        if (font_icon_sm_) lv_obj_align(d_icon(lrow, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, dc_muted()), LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_event_cb(lrow, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_lockscreen_settings();
        }, LV_EVENT_CLICKED, this);
    } else {
        // --- TAB 1: CALIBRATION & IMAGE (Image Contrast + VCOM White Level) ---
        add_10box_stepper("Image & Cover Contrast", icons::ICON_SLIDERS, cfg_.image_contrast,
                          std::to_string(cfg_.image_contrast) + " / 10", 2);

        // VCOM Mode + Calibration Card
        lv_obj_t* vcard = lv_obj_create(body);
        lv_obj_set_size(vcard, kContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(vcard, &st_row_, 0);
        lv_obj_set_style_border_color(vcard, dc_ink(), 0);
        lv_obj_set_style_pad_hor(vcard, 16, 0);
        lv_obj_set_style_pad_ver(vcard, 14, 0);
        lv_obj_clear_flag(vcard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(vcard, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(vcard, 12, 0);

        lv_obj_t* vhdr = lv_obj_create(vcard);
        lv_obj_set_size(vhdr, kContentW - 36, 42);
        lv_obj_add_style(vhdr, &st_flat_, 0);
        lv_obj_clear_flag(vhdr, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(vhdr, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(vhdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        d_label(vhdr, "White Level (VCOM)", f_sm(), dc_ink());

        lv_obj_t* vg = lv_obj_create(vhdr);
        lv_obj_set_size(vg, LV_SIZE_CONTENT, 42);
        lv_obj_add_style(vg, &st_flat_, 0);
        lv_obj_clear_flag(vg, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(vg, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(vg, 8, 0);
        mk_pill_btn(vg, "Auto (Factory)", cfg_.vcom_auto, 1, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.vcom_auto = true;
            a->hal_.set_vcom_auto_mode(true);
            const int16_t fmv = a->hal_.get_factory_vcom_mv();
            a->cfg_.vcom_mv = fmv;
            a->hal_.set_vcom_mv(fmv);
            a->hal_.request_full_refresh();
            a->save_config();
            a->show_screen(ScreenId::SettingsDetail, 0);
        });
        mk_pill_btn(vg, "Manual", !cfg_.vcom_auto, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.vcom_auto = false;
            a->hal_.set_vcom_auto_mode(false);
            a->hal_.set_vcom_mv(a->cfg_.vcom_mv);
            a->hal_.request_full_refresh();
            a->save_config();
            a->show_screen(ScreenId::SettingsDetail, 0);
        });

        lv_obj_t* vguide = d_label(vcard,
            "Screen contrast voltage (-1600 mV default). If off, white looks gray — "
            "adjust until White is brightest and Black is deepest.",
            f_xs(), dc_muted());
        lv_label_set_long_mode(vguide, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(vguide, kContentW - 40);

        // Live 3-Swatch Calibration Bar (Pure White | 50% Gray | Deep Black)
        lv_obj_t* sw_row = lv_obj_create(vcard);
        lv_obj_set_size(sw_row, kContentW - 36, 94);
        lv_obj_add_style(sw_row, &st_flat_, 0);
        lv_obj_clear_flag(sw_row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(sw_row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(sw_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        auto add_swatch = [&](const char* lbl, lv_color_t bg, lv_color_t fg) {
            lv_obj_t* box = lv_obj_create(sw_row);
            lv_obj_set_size(box, (kContentW - 56) / 3, 86);
            lv_obj_set_style_bg_color(box, bg, 0);
            lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(box, dc_ink(), 0);
            lv_obj_set_style_border_width(box, 2, 0);
            lv_obj_set_style_radius(box, 10, 0);
            lv_obj_set_style_shadow_width(box, 0, 0);
            lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_center(d_label(box, lbl, f_sm(), fg));
        };
        add_swatch("White", lv_color_hex(0xFFFFFF), dc_ink());
        add_swatch("50% Gray", lv_color_hex(0x888888), dc_paper());
        add_swatch("Deep Black", lv_color_hex(0x000000), dc_paper());

        // Fine Reset Row
        lv_obj_t* vfoot = lv_obj_create(vcard);
        lv_obj_set_size(vfoot, kContentW - 36, 42);
        lv_obj_add_style(vfoot, &st_flat_, 0);
        lv_obj_clear_flag(vfoot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(vfoot, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(vfoot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        int active_mv = cfg_.vcom_auto ? hal_.get_vcom_mv() : cfg_.vcom_mv;
        char mv_buf[48];
        std::snprintf(mv_buf, sizeof(mv_buf), "Active VCOM: %d mV%s", active_mv,
                      cfg_.vcom_auto ? " (Factory)" : "");
        d_label(vfoot, mv_buf, f_xs(), dc_ink());
        mk_pill_btn(vfoot, "Reset Factory", false, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            const int16_t fmv = a->hal_.get_factory_vcom_mv();
            a->cfg_.vcom_mv = fmv;
            a->cfg_.vcom_auto = true;
            a->hal_.set_vcom_auto_mode(true);
            a->hal_.set_vcom_mv(fmv);
            a->hal_.request_full_refresh();
            a->save_config();
            a->show_screen(ScreenId::SettingsDetail, 0);
        });

        int vcom_boxes = std::clamp((active_mv + 2400) / 120 + 1, 1, 10);
        char vval[24];
        std::snprintf(vval, sizeof(vval), "%d mV", active_mv);
        add_10box_stepper("Manual VCOM Stepper (20 mV steps)", icons::ICON_SUN, vcom_boxes,
                          vval, 3, cfg_.vcom_auto);
    }
}


}  // namespace avocado

#include "avocado/ui/display/display_internal.h"

namespace avocado {

namespace {

void sync_pill_group(lv_obj_t* grp, uint32_t active_idx, const lv_style_t* solid_st,
                     const lv_style_t* row_st) {
    if (!grp) return;
    const uint32_t cnt = lv_obj_get_child_count(grp);
    for (uint32_t i = 0; i < cnt; ++i) {
        lv_obj_t* sib = lv_obj_get_child(grp, i);
        const bool act = (i == active_idx);
        lv_obj_remove_style(sib, solid_st, 0);
        lv_obj_remove_style(sib, row_st, 0);
        lv_obj_add_style(sib, act ? solid_st : row_st, 0);
        lv_obj_set_style_border_color(sib, act ? dc_ink() : dc_rule(), 0);
        if (lv_obj_t* lbl = lv_obj_get_child(sib, 0)) {
            lv_obj_set_style_text_color(lbl, act ? dc_paper() : dc_ink(), 0);
        }
    }
}

void set_onoff_pill(lv_obj_t* btn, bool on) {
    lv_obj_set_style_bg_color(btn, on ? dc_ink() : dc_paper(), 0);
    lv_obj_set_style_border_color(btn, on ? dc_ink() : dc_rule(), 0);
    if (lv_obj_t* lbl = lv_obj_get_child(btn, 0)) {
        lv_label_set_text(lbl, on ? "On" : "Off");
        lv_obj_set_style_text_color(lbl, on ? dc_paper() : dc_ink(), 0);
    }
}

void sync_stepper_box(lv_obj_t* box, int filled, const std::string& val_s) {
    if (!box) return;
    if (lv_obj_t* top_row = lv_obj_get_child(box, 0)) {
        const uint32_t tn = lv_obj_get_child_count(top_row);
        if (tn > 1) lv_label_set_text(lv_obj_get_child(top_row, tn - 1), val_s.c_str());
    }
    if (lv_obj_t* ctrl_row = lv_obj_get_child(box, 1)) {
        if (lv_obj_t* segs_obj = lv_obj_get_child(ctrl_row, 1)) {
            for (uint32_t bi = 0; bi < std::min<uint32_t>(10, lv_obj_get_child_count(segs_obj)); ++bi) {
                const bool active = (static_cast<int>(bi) + 1 <= filled);
                lv_obj_set_style_bg_color(lv_obj_get_child(segs_obj, bi), active ? dc_ink() : dc_paper(), 0);
            }
        }
    }
}

std::string format_warmth_label(uint8_t warmth) {
    const char* tone = (warmth <= 25) ? "Cool " : (warmth >= 65 ? "Warm " : "Neutral ");
    return std::string(tone) + std::to_string(warmth) + "%";
}

struct StepperRefs {
    lv_obj_t* brightness_box = nullptr;
    lv_obj_t* fl_pills = nullptr;
    lv_obj_t* refresh_desc = nullptr;
    lv_obj_t* aa_desc = nullptr;
    lv_obj_t* vcom_pills = nullptr;
    lv_obj_t* vcom_status_lbl = nullptr;
    lv_obj_t* vcom_box = nullptr;
};

}  // namespace

void AvocadoApp::render_display_settings() {
    build_title_bar(root_, "Display & Light");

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
    add_dtab(icons::ICON_SUN, "Light & Screen", 0);
    add_dtab(icons::ICON_SLIDERS, "Quality & Panel", 1);

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 72);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop + 62);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 12, 0);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_OFF);

    auto* refs = new StepperRefs{};
    lv_obj_add_event_cb(body, [](lv_event_t* e) {
        delete static_cast<StepperRefs*>(lv_event_get_user_data(e));
    }, LV_EVENT_DELETE, refs);

    auto make_card = [&]() {
        lv_obj_t* c = lv_obj_create(body);
        lv_obj_set_size(c, kContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(c, &st_row_, 0);
        lv_obj_set_style_border_color(c, dc_ink(), 0);
        lv_obj_set_style_pad_hor(c, 16, 0);
        lv_obj_set_style_pad_ver(c, 12, 0);
        lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(c, 10, 0);
        return c;
    };

    auto mk_pill_btn = [&](lv_obj_t* parent, const char* txt, bool solid, uintptr_t tag,
                           lv_event_cb_t cb, int min_w = 0, void* udata = nullptr) {
        lv_obj_t* b = lv_button_create(parent);
        if (min_w > 0) lv_obj_set_size(b, min_w, 40);
        else lv_obj_set_height(b, 40);
        lv_obj_add_style(b, solid ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, solid ? dc_ink() : dc_rule(), 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_pad_hor(b, min_w > 0 ? 0 : 12, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_set_ext_click_area(b, 6);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_center(d_label(b, txt, f_xs(), solid ? dc_paper() : dc_ink()));
        lv_obj_set_user_data(b, reinterpret_cast<void*>(tag));
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, udata ? udata : this);
        return b;
    };

    // Builds an in-card 10-box clickable stepper (kind: 0=Brightness, 1=Warmth, 2=ImageContrast, 3=VCOM)
    auto add_stepper = [&](lv_obj_t* parent, const char* title, const char* ic, int filled_boxes,
                           const std::string& val_txt, uint8_t kind, StepperRefs* rptr) -> lv_obj_t* {
        lv_obj_t* box = lv_obj_create(parent);
        lv_obj_set_size(box, kContentW - 36, LV_SIZE_CONTENT);
        lv_obj_add_style(box, &st_flat_, 0);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(box, 8, 0);

        lv_obj_t* top = lv_obj_create(box);
        lv_obj_set_size(top, kContentW - 36, 26);
        lv_obj_add_style(top, &st_flat_, 0);
        lv_obj_clear_flag(top, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t* tl = lv_obj_create(top);
        lv_obj_set_size(tl, LV_SIZE_CONTENT, 26);
        lv_obj_align(tl, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_add_style(tl, &st_flat_, 0);
        lv_obj_clear_flag(tl, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(tl, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(tl, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(tl, 8, 0);
        if (ic && font_icon_xs_) d_icon(tl, ic, font_icon_xs_, dc_ink());
        d_label(tl, title, f_sm(), dc_ink());
        lv_obj_align(d_label(top, val_txt.c_str(), f_sm(), dc_ink()), LV_ALIGN_RIGHT_MID, 0, 0);

        lv_obj_t* row = lv_obj_create(box);
        lv_obj_set_size(row, kContentW - 36, 46);
        lv_obj_add_style(row, &st_flat_, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        auto apply_cb = +[](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            lv_obj_t* trig = static_cast<lv_obj_t*>(lv_event_get_target(e));
            uintptr_t pk = reinterpret_cast<uintptr_t>(lv_obj_get_user_data(trig));
            uint8_t k = static_cast<uint8_t>((pk >> 8) & 0xFF);
            uint8_t code = static_cast<uint8_t>(pk & 0xFF);
            lv_obj_t* sbox = lv_obj_get_parent(lv_obj_get_parent(trig));
            auto* r = static_cast<StepperRefs*>(lv_obj_get_user_data(sbox));

            if (k == 0) {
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
                    v = (code == 0) ? std::max(0, v - 5)
                                    : (code == 1 ? std::min(100, v + 5) : (code - 10) * 10);
                    fl.brightness = static_cast<uint8_t>(v);
                    fl.enabled = (v > 0);
                    if (fl.brightness > 0) a->prev_brightness_ = fl.brightness;
                }
                a->cfg_.frontlight = fl;
                a->hal_.set_frontlight(fl);
                const int fill = fl.enabled ? std::clamp((fl.brightness + 5) / 10, 0, 10) : 0;
                sync_stepper_box(sbox, fill, fl.enabled ? (std::to_string(fl.brightness) + "%") : "Off");
                if (r && r->fl_pills) sync_pill_group(r->fl_pills, fl.enabled ? 0u : 1u, &a->st_btn_solid_, &a->st_row_);
                a->refresh_status_bar();
            } else if (k == 1) {
                auto fl = a->hal_.get_frontlight();
                if (code == 2) {
                    fl.warmth = (fl.warmth >= 50) ? 0 : 100;
                } else {
                    int v = fl.warmth;
                    v = (code == 0) ? std::max(0, v - 10)
                                    : (code == 1 ? std::min(100, v + 10) : (code - 10) * 10);
                    fl.warmth = static_cast<uint8_t>(v);
                }
                a->cfg_.frontlight = fl;
                a->hal_.set_frontlight(fl);
                sync_stepper_box(sbox, std::clamp((fl.warmth + 5) / 10, 0, 10), format_warmth_label(fl.warmth));
            } else if (k == 2) {
                int v = a->cfg_.image_contrast;
                v = (code == 0) ? std::max(0, v - 1)
                                : (code == 1 ? std::min(10, v + 1) : std::clamp(static_cast<int>(code) - 10, 0, 10));
                a->cfg_.image_contrast = static_cast<uint8_t>(v);
                a->cover_cache_.set_contrast_level(a->cfg_.image_contrast);
                a->configure_page_renderer();
                sync_stepper_box(sbox, v, std::to_string(v) + " / 10");
            } else if (k == 3) {
                a->cfg_.vcom_auto = false;
                a->hal_.set_vcom_auto_mode(false);
                int v = a->cfg_.vcom_mv;
                if (code == 0) v = std::max(-2400, v - 20);
                else if (code == 1) v = std::min(-1200, v + 20);
                else v = std::clamp(-2400 + (std::clamp(static_cast<int>(code) - 10, 1, 10) - 1) * 120, -2400, -1200);
                a->cfg_.vcom_mv = static_cast<int16_t>(v);
                a->hal_.set_vcom_mv(a->cfg_.vcom_mv);
                a->hal_.request_full_refresh();
                sync_stepper_box(sbox, std::clamp((v + 2400) / 120 + 1, 1, 10), std::to_string(v) + " mV");
                if (r && r->vcom_pills) sync_pill_group(r->vcom_pills, 1u, &a->st_btn_solid_, &a->st_row_);
                if (r && r->vcom_status_lbl) {
                    char mb[48];
                    std::snprintf(mb, sizeof(mb), "Active VCOM: %d mV", a->cfg_.vcom_mv);
                    lv_label_set_text(r->vcom_status_lbl, mb);
                }
            }
            a->mark_config_dirty();
        };

        lv_obj_set_user_data(box, rptr);
        if (kind == 0 || kind == 1) {
            lv_obj_add_flag(tl, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_ext_click_area(tl, 8);
            lv_obj_set_user_data(tl, reinterpret_cast<void*>((static_cast<uintptr_t>(kind) << 8) | 2u));
            lv_obj_add_event_cb(tl, apply_cb, LV_EVENT_CLICKED, this);
        }

        auto mk_pm = [&](const char* sym_ic, uint8_t code) {
            lv_obj_t* b = lv_button_create(row);
            lv_obj_set_size(b, 46, 42);
            lv_obj_add_style(b, &st_row_, 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_border_color(b, dc_ink(), 0);
            lv_obj_set_style_radius(b, 8, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_set_ext_click_area(b, 8);
            lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
            if (font_icon_xs_) lv_obj_center(d_icon(b, sym_ic, font_icon_xs_, dc_ink()));
            lv_obj_set_user_data(b, reinterpret_cast<void*>((static_cast<uintptr_t>(kind) << 8) | code));
            lv_obj_add_event_cb(b, apply_cb, LV_EVENT_CLICKED, this);
        };
        mk_pm(icons::ICON_MINUS, 0);

        lv_obj_t* segs = lv_obj_create(row);
        lv_obj_set_size(segs, kContentW - 146, 42);
        lv_obj_add_style(segs, &st_flat_, 0);
        lv_obj_clear_flag(segs, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(segs, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(segs, 6);
        lv_obj_clear_flag(segs, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_flex_flow(segs, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(segs, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        for (int b_idx = 1; b_idx <= 10; ++b_idx) {
            lv_obj_t* sb = lv_obj_create(segs);
            lv_obj_set_size(sb, 41, 22);
            lv_obj_set_style_bg_color(sb, (b_idx <= filled_boxes) ? dc_ink() : dc_paper(), 0);
            lv_obj_set_style_bg_opa(sb, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(sb, dc_ink(), 0);
            lv_obj_set_style_border_width(sb, 2, 0);
            lv_obj_set_style_radius(sb, 4, 0);
            lv_obj_set_style_shadow_width(sb, 0, 0);
            lv_obj_set_style_pad_all(sb, 0, 0);
            lv_obj_clear_flag(sb, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(sb, LV_OBJ_FLAG_CLICKABLE);
        }
        lv_obj_add_event_cb(segs, [](lv_event_t* e) {
            auto* target = static_cast<lv_obj_t*>(lv_event_get_target(e));
            uintptr_t ktag = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
            int hit = 5;
            if (lv_indev_t* indev = lv_indev_active()) {
                lv_point_t pt{};
                lv_indev_get_point(indev, &pt);
                lv_area_t coords{};
                lv_obj_get_coords(target, &coords);
                const int w = std::max(1, static_cast<int>(coords.x2 - coords.x1 + 1));
                hit = std::clamp(1 + ((static_cast<int>(pt.x) - static_cast<int>(coords.x1)) * 10) / w, 1, 10);
            }
            lv_obj_set_user_data(target, reinterpret_cast<void*>((ktag << 8) | static_cast<uintptr_t>(10 + hit)));
        }, LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<uintptr_t>(kind)));
        lv_obj_add_event_cb(segs, apply_cb, LV_EVENT_CLICKED, this);

        mk_pm(icons::ICON_PLUS, 1);
        return box;
    };

    if (display_tab_ == 0) {
        // --- TAB 0: FRONTLIGHT, REFRESH & LOCK SCREEN ---
        auto fl = hal_.get_frontlight();
        lv_obj_t* fl_card = make_card();

        lv_obj_t* flr = lv_obj_create(fl_card);
        lv_obj_set_size(flr, kContentW - 36, 44);
        lv_obj_add_style(flr, &st_flat_, 0);
        lv_obj_clear_flag(flr, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(flr, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(flr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        d_label(flr, "Frontlight", f_md(), dc_ink());

        lv_obj_t* flg = lv_obj_create(flr);
        lv_obj_set_size(flg, LV_SIZE_CONTENT, 42);
        lv_obj_add_style(flg, &st_flat_, 0);
        lv_obj_clear_flag(flg, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(flg, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(flg, 8, 0);
        lv_obj_set_user_data(flg, refs);
        refs->fl_pills = flg;

        auto on_fl_pill = [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
            const bool enable = (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)) != 0);
            lv_obj_t* grp = lv_obj_get_parent(btn);
            auto* r = static_cast<StepperRefs*>(lv_obj_get_user_data(grp));
            auto f = a->hal_.get_frontlight();
            f.enabled = enable;
            if (enable && f.brightness == 0) f.brightness = 30;
            a->cfg_.frontlight = f;
            a->hal_.set_frontlight(f);
            a->mark_config_dirty();
            a->refresh_status_bar();
            sync_pill_group(grp, enable ? 0u : 1u, &a->st_btn_solid_, &a->st_row_);
            if (r && r->brightness_box) {
                const int fill = enable ? std::clamp((f.brightness + 5) / 10, 0, 10) : 0;
                sync_stepper_box(r->brightness_box, fill, enable ? (std::to_string(f.brightness) + "%") : "Off");
            }
        };
        mk_pill_btn(flg, "On", fl.enabled, 1, on_fl_pill, 72);
        mk_pill_btn(flg, "Off", !fl.enabled, 0, on_fl_pill, 72);

        const int br_boxes = fl.enabled ? std::clamp((fl.brightness + 5) / 10, 0, 10) : 0;
        const int wm_boxes = std::clamp((fl.warmth + 5) / 10, 0, 10);
        refs->brightness_box = add_stepper(fl_card, "Brightness", icons::ICON_SUN, br_boxes,
                                           fl.enabled ? (std::to_string(fl.brightness) + "%") : "Off", 0, refs);
        add_stepper(fl_card, "Warm / Cool Tone", icons::ICON_FLAME, wm_boxes,
                    format_warmth_label(fl.warmth), 1, refs);

        // Refresh Card
        lv_obj_t* rcard = make_card();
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
        lv_obj_set_user_data(rg, refs);
        const char* rnames[] = {"Sharp", "Balanced", "Fast"};
        for (int i = 0; i < 3; ++i) {
            mk_pill_btn(rg, rnames[i], static_cast<int>(cfg_.refresh_mode) == i, static_cast<uintptr_t>(i),
                        [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                auto* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
                const uint32_t m = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)));
                a->cfg_.refresh_mode = static_cast<RefreshMode>(m);
                a->hal_.set_refresh_mode(a->cfg_.refresh_mode);
                a->mark_config_dirty();
                lv_obj_t* grp = lv_obj_get_parent(btn);
                sync_pill_group(grp, m, &a->st_btn_solid_, &a->st_row_);
                if (auto* r = static_cast<StepperRefs*>(lv_obj_get_user_data(grp))) {
                    if (r->refresh_desc) lv_label_set_text(r->refresh_desc, refresh_desc(a->cfg_.refresh_mode));
                }
            });
        }
        refs->refresh_desc = d_label(rcard, refresh_desc(cfg_.refresh_mode), f_xs(), dc_muted());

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
        const uint8_t fr_vals[5] = {0, 5, 10, 15, 20};
        const char* fr_names[5] = {"No", "5", "10", "15", "20"};
        for (int i = 0; i < 5; ++i) {
            const uintptr_t packed = (static_cast<uintptr_t>(i) << 8) | fr_vals[i];
            mk_pill_btn(fg, fr_names[i], cfg_.full_refresh_interval == fr_vals[i], packed, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                auto* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
                const uintptr_t pk = reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn));
                a->cfg_.full_refresh_interval = static_cast<uint8_t>(pk & 0xFF);
                a->hal_.set_full_refresh_interval(a->cfg_.full_refresh_interval);
                a->mark_config_dirty();
                sync_pill_group(lv_obj_get_parent(btn), static_cast<uint32_t>(pk >> 8),
                                &a->st_btn_solid_, &a->st_row_);
            }, 54);
        }

        // Lock Screen & Wallpapers Entry Row (exact names matching lockscreen_wallpaper_screen.cc)
        lv_obj_t* lrow = lv_button_create(body);
        lv_obj_set_size(lrow, kContentW, 68);
        lv_obj_add_style(lrow, &st_row_, 0);
        lv_obj_set_style_border_color(lrow, dc_ink(), 0);
        lv_obj_set_style_pad_hor(lrow, 16, 0);
        if (font_icon_sm_) lv_obj_align(d_icon(lrow, icons::ICON_LOCK, font_icon_sm_, dc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_align(d_label(lrow, "Lock Screen & Wallpapers", f_sm(), dc_ink()), LV_ALIGN_LEFT_MID, 34, 0);
        static const char* const snames[] = {"Book Cover", "Wallpaper", "Reading Stats", "Avocado"};
        lv_obj_align(d_label(lrow, snames[std::min<uint8_t>(cfg_.sleep_style, 3)], f_xs(), dc_muted()),
                     LV_ALIGN_RIGHT_MID, -26, 0);
        if (font_icon_sm_) lv_obj_align(d_icon(lrow, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, dc_muted()), LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_event_cb(lrow, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_lockscreen_settings();
        }, LV_EVENT_CLICKED, this);
    } else {
        // --- TAB 1: QUALITY, TRANSITIONS & VCOM PANEL ---
        lv_obj_t* aacard = make_card();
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
        lv_obj_set_user_data(aag, refs);
        const char* aanames[] = {"Everywhere", "Home", "Reader", "Off"};
        for (int i = 0; i < 4; ++i) {
            mk_pill_btn(aag, aanames[i], cfg_.aa_scope == i, static_cast<uintptr_t>(i), [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                auto* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
                const uint32_t scope = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)));
                a->set_aa_scope(static_cast<uint8_t>(scope));
                lv_obj_t* grp = lv_obj_get_parent(btn);
                sync_pill_group(grp, scope, &a->st_btn_solid_, &a->st_row_);
                if (auto* r = static_cast<StepperRefs*>(lv_obj_get_user_data(grp))) {
                    if (r->aa_desc) lv_label_set_text(r->aa_desc, aa_scope_desc(a->cfg_.aa_scope));
                }
            });
        }
        refs->aa_desc = d_label(aacard, aa_scope_desc(cfg_.aa_scope), f_xs(), dc_muted());

        // Transitions Card (clean toggles only — no no-op dummy button)
        lv_obj_t* tcard = make_card();
        auto add_toggle_row = [&](const char* title, const char* hint, bool initial, void (*on_click)(lv_event_t*)) {
            lv_obj_t* row = lv_obj_create(tcard);
            lv_obj_set_size(row, kContentW - 36, 42);
            lv_obj_add_style(row, &st_flat_, 0);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            d_label(row, title, f_sm(), dc_ink());
            mk_pill_btn(row, initial ? "On" : "Off", initial, 1, on_click, 80);
            d_label(tcard, hint, f_xs(), dc_muted());
        };
        add_toggle_row("Short wave animation",
                       "Calm 8-phase transition wave when switching screens.",
                       cfg_.ui_wave_anim, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.ui_wave_anim = !a->cfg_.ui_wave_anim;
            a->mark_config_dirty();
            set_onoff_pill(static_cast<lv_obj_t*>(lv_event_get_target(e)), a->cfg_.ui_wave_anim);
        });
        add_toggle_row("Clean flash on open",
                       "Clears ghosting automatically on screen change.",
                       cfg_.one_flash_nav, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.one_flash_nav = !a->cfg_.one_flash_nav;
            a->mark_config_dirty();
            set_onoff_pill(static_cast<lv_obj_t*>(lv_event_get_target(e)), a->cfg_.one_flash_nav);
        });

        // Image Contrast Card
        lv_obj_t* icard = make_card();
        add_stepper(icard, "Image & Cover Contrast", icons::ICON_SLIDERS, cfg_.image_contrast,
                    std::to_string(cfg_.image_contrast) + " / 10", 2, refs);

        // VCOM White Level & Swatches Card
        lv_obj_t* vcard = make_card();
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
        lv_obj_set_user_data(vg, refs);
        refs->vcom_pills = vg;
        auto on_vcom_mode = [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            auto* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
            const bool want_auto = (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)) != 0);
            a->cfg_.vcom_auto = want_auto;
            a->hal_.set_vcom_auto_mode(want_auto);
            if (want_auto) {
                const int16_t fmv = a->hal_.get_factory_vcom_mv();
                a->cfg_.vcom_mv = fmv;
                a->hal_.set_vcom_mv(fmv);
            } else {
                a->hal_.set_vcom_mv(a->cfg_.vcom_mv);
            }
            a->hal_.request_full_refresh();
            a->save_config();
            if (auto* r = static_cast<StepperRefs*>(lv_obj_get_user_data(lv_obj_get_parent(btn)))) {
                const int mv = a->cfg_.vcom_auto ? a->hal_.get_vcom_mv() : a->cfg_.vcom_mv;
                if (r->vcom_pills) sync_pill_group(r->vcom_pills, want_auto ? 0u : 1u, &a->st_btn_solid_, &a->st_row_);
                if (r->vcom_status_lbl) {
                    char mb[48];
                    std::snprintf(mb, sizeof(mb), "Active VCOM: %d mV%s", mv, want_auto ? " (Factory)" : "");
                    lv_label_set_text(r->vcom_status_lbl, mb);
                }
                if (r->vcom_box) {
                    sync_stepper_box(r->vcom_box, std::clamp((mv + 2400) / 120 + 1, 1, 10),
                                     std::to_string(mv) + " mV");
                }
            }
        };
        mk_pill_btn(vg, "Auto (Factory)", cfg_.vcom_auto, 1, on_vcom_mode);
        mk_pill_btn(vg, "Manual", !cfg_.vcom_auto, 0, on_vcom_mode);

        // 3-Swatch Calibration Bar
        lv_obj_t* sw_row = lv_obj_create(vcard);
        lv_obj_set_size(sw_row, kContentW - 36, 62);
        lv_obj_add_style(sw_row, &st_flat_, 0);
        lv_obj_clear_flag(sw_row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(sw_row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(sw_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        auto add_swatch = [&](const char* lbl, lv_color_t bg, lv_color_t fg) {
            lv_obj_t* box = lv_obj_create(sw_row);
            lv_obj_set_size(box, (kContentW - 56) / 3, 58);
            lv_obj_set_style_bg_color(box, bg, 0);
            lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(box, dc_ink(), 0);
            lv_obj_set_style_border_width(box, 2, 0);
            lv_obj_set_style_radius(box, 10, 0);
            lv_obj_set_style_shadow_width(box, 0, 0);
            lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_center(d_label(box, lbl, f_xs(), fg));
        };
        add_swatch("White", lv_color_hex(0xFFFFFF), dc_ink());
        add_swatch("50% Gray", lv_color_hex(0x888888), dc_paper());
        add_swatch("Deep Black", lv_color_hex(0x000000), dc_paper());

        int active_mv = cfg_.vcom_auto ? hal_.get_vcom_mv() : cfg_.vcom_mv;
        char mv_buf[48];
        std::snprintf(mv_buf, sizeof(mv_buf), "Active VCOM: %d mV%s", active_mv,
                      cfg_.vcom_auto ? " (Factory)" : "");

        lv_obj_t* vfoot = lv_obj_create(vcard);
        lv_obj_set_size(vfoot, kContentW - 36, 42);
        lv_obj_add_style(vfoot, &st_flat_, 0);
        lv_obj_clear_flag(vfoot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(vfoot, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(vfoot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        refs->vcom_status_lbl = d_label(vfoot, mv_buf, f_xs(), dc_ink());

        lv_obj_t* vbtns = lv_obj_create(vfoot);
        lv_obj_set_size(vbtns, LV_SIZE_CONTENT, 42);
        lv_obj_add_style(vbtns, &st_flat_, 0);
        lv_obj_clear_flag(vbtns, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(vbtns, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(vbtns, 8, 0);
        lv_obj_set_user_data(vbtns, refs);
        mk_pill_btn(vbtns, "Flash now", false, 0, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->hal_.request_full_refresh();
        });
        mk_pill_btn(vbtns, "Reset", false, 1, on_vcom_mode);

        int vcom_boxes = std::clamp((active_mv + 2400) / 120 + 1, 1, 10);
        char vval[24];
        std::snprintf(vval, sizeof(vval), "%d mV", active_mv);
        refs->vcom_box = add_stepper(vcard, "Manual VCOM (20 mV steps)", icons::ICON_SUN, vcom_boxes, vval, 3, refs);
    }
}

}  // namespace avocado

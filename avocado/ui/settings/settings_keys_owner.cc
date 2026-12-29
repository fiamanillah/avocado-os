#include "avocado/ui/settings/settings_internal.h"

namespace avocado {

void AvocadoApp::render_keys_haptics_settings() {
    if (key_edit_idx_ >= 0 && key_edit_idx_ < static_cast<int>(KeyBindings::kPhysicalCount)) {
        // Per-Button Editor: Short | Long | Double press action picker with icons
        const auto hk = static_cast<HardwareKey>(key_edit_idx_);
        const auto slot = keys_.get(hk);
        build_title_bar(root_, hardware_key_name(hk), "Edit Key");

        lv_obj_t* body = lv_obj_create(root_);
        lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 20);
        lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
        lv_obj_add_style(body, &st_flat_, 0);
        lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(body, 14, 0);

        // Press Type Tabs: Short | Hold (Long) | Double Press
        lv_obj_t* ptabs = lv_obj_create(body);
        lv_obj_set_size(ptabs, kContentW, 52);
        lv_obj_add_style(ptabs, &st_flat_, 0);
        lv_obj_clear_flag(ptabs, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(ptabs, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(ptabs, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        const char* pnames[3] = {"Short Press", "Hold (Long)", "Double Press"};
        for (int p = 0; p < 3; ++p) {
            bool act = (key_edit_press_ == p);
            lv_obj_t* b = lv_button_create(ptabs);
            lv_obj_set_size(b, (kContentW - 20) / 3, 48);
            lv_obj_add_style(b, act ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_border_color(b, sc_ink(), 0);
            lv_obj_set_style_radius(b, 10, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_center(s_label(b, pnames[p], f_xs(), act ? sc_paper() : sc_ink()));
            lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(p)));
            lv_obj_add_event_cb(b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                a->key_edit_press_ = static_cast<int>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->key_err_msg_.clear();
                a->show_screen(ScreenId::SettingsDetail, 2);
            }, LV_EVENT_CLICKED, this);
        }

        const KeyAction cur_act = (key_edit_press_ == 0)
                                      ? slot.short_action
                                      : (key_edit_press_ == 1 ? slot.long_action : slot.double_action);

        // Current Summary Card
        lv_obj_t* sum = lv_obj_create(body);
        lv_obj_set_size(sum, kContentW, 64);
        lv_obj_add_style(sum, &st_card_, 0);
        lv_obj_clear_flag(sum, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_hor(sum, 18, 0);
        if (font_icon_sm_) lv_obj_align(s_icon(sum, action_icon(cur_act), font_icon_sm_, sc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
        std::string cur_s = std::string(pnames[key_edit_press_]) + ": " + KeyBindings::action_name(cur_act);
        lv_obj_align(s_label(sum, cur_s.c_str(), f_sm(), sc_ink()), LV_ALIGN_LEFT_MID, 38, 0);

        if (!key_err_msg_.empty()) {
            lv_obj_t* el = s_label(body, ("Safety guardrail: " + key_err_msg_).c_str(), f_xs(), sc_ink());
            lv_label_set_long_mode(el, LV_LABEL_LONG_WRAP);
            lv_obj_set_width(el, kContentW);
        }

        make_section_hdr(body, "SELECT ACTION", f_xs(), kContentW);

        // 2-Column Tactile Action Grid with Icons
        lv_obj_t* grid = lv_obj_create(body);
        lv_obj_set_size(grid, kContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(grid, &st_flat_, 0);
        lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(grid, 12, 0);
        lv_obj_set_style_pad_row(grid, 10, 0);

        const int aw = (kContentW - 12) / 2;
        for (int ai = 0; ai < static_cast<int>(KeyAction::Count); ++ai) {
            auto act_enum = static_cast<KeyAction>(ai);
            const bool selected = (cur_act == act_enum);
            lv_obj_t* ab = lv_button_create(grid);
            lv_obj_set_size(ab, aw, 64);
            lv_obj_add_style(ab, selected ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_width(ab, 2, 0);
            lv_obj_set_style_border_color(ab, sc_ink(), 0);
            lv_obj_set_style_radius(ab, 10, 0);
            lv_obj_set_style_pad_hor(ab, 14, 0);
            lv_obj_set_style_pad_ver(ab, 0, 0);
            lv_obj_set_flex_flow(ab, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(ab, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(ab, 10, 0);
            lv_color_t fg = selected ? sc_paper() : sc_ink();
            if (font_icon_xs_) s_icon(ab, action_icon(act_enum), font_icon_xs_, fg);
            s_label(ab, KeyBindings::action_name(act_enum), f_sm(), fg);
            lv_obj_set_user_data(ab, reinterpret_cast<void*>(static_cast<uintptr_t>(ai)));
            lv_obj_add_event_cb(ab, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                auto cand = static_cast<KeyAction>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                auto hk_e = static_cast<HardwareKey>(a->key_edit_idx_);
                auto pt = static_cast<KeyPressType>(a->key_edit_press_);
                std::string err;
                if (a->keys_.set(hk_e, pt, cand, &err)) {
                    a->sync_key_binding_masks();
                    a->key_err_msg_.clear();
                    a->keys_dirty_ = true;
                    a->save_config();
                    a->haptic(HapticEvent::Confirm, HapticSource::Any);
                } else {
                    a->key_err_msg_ = err;
                }
                a->show_screen(ScreenId::SettingsDetail, 2);
            }, LV_EVENT_CLICKED, this);
        }

        lv_obj_t* done_b = lv_button_create(body);
        lv_obj_set_size(done_b, kContentW, 50);
        lv_obj_add_style(done_b, &st_btn_, 0);
        lv_obj_center(s_label(done_b, "Done · Back to All Keys", f_sm(), sc_ink()));
        lv_obj_add_event_cb(done_b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->key_edit_idx_ = -1;
            a->key_err_msg_.clear();
            a->show_screen(ScreenId::SettingsDetail, 2);
        }, LV_EVENT_CLICKED, this);
        return;
    }

    // Main Keys & Haptics Overview
    auto haptics_subtitle = [](const DeviceConfig& cfg) -> std::string {
        if (!cfg.button_haptics_enabled && !cfg.touch_haptics_enabled) return "Quiet";
        if (cfg.button_haptics_enabled && cfg.touch_haptics_enabled) {
            return haptic_strength_name(cfg.haptic_strength);
        }
        return std::string(cfg.button_haptics_enabled ? "Buttons · " : "Screen · ") +
               haptic_strength_name(cfg.haptic_strength);
    };
    const std::string sub_str = haptics_subtitle(cfg_);
    build_title_bar(root_, "Keys & Haptics", sub_str.c_str());

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 16);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 10, 0);

    // 1. Haptics Card (Separate Button & Screen Click Toggles + Strength Pills)
    lv_obj_t* hcard = lv_obj_create(body);
    lv_obj_set_size(hcard, kContentW, LV_SIZE_CONTENT);
    lv_obj_add_style(hcard, &st_card_, 0);
    lv_obj_clear_flag(hcard, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(hcard, 16, 0);
    lv_obj_set_style_pad_ver(hcard, 12, 0);
    lv_obj_set_flex_flow(hcard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(hcard, 8, 0);

    auto apply_pill_style = [](AvocadoApp* a, lv_obj_t* pill, bool on, bool enabled = true,
                               const char* text = nullptr) {
        if (!pill) return;
        lv_obj_remove_style(pill, &a->st_btn_solid_, 0);
        lv_obj_remove_style(pill, &a->st_row_, 0);
        lv_obj_add_style(pill, (on && enabled) ? &a->st_btn_solid_ : &a->st_row_, 0);
        lv_obj_set_style_border_color(pill, enabled ? sc_ink() : sc_rule(), 0);
        lv_color_t fg = (on && enabled) ? sc_paper() : (enabled ? sc_ink() : sc_muted());
        const uint32_t cnt = lv_obj_get_child_count(pill);
        for (uint32_t ci = 0; ci < cnt; ++ci) {
            lv_obj_set_style_text_color(lv_obj_get_child(pill, ci), fg, 0);
        }
        if (text && cnt > 0) {
            lv_label_set_text(lv_obj_get_child(pill, cnt - 1), text);
        }
    };
    auto sync_hcard_ui = [apply_pill_style](AvocadoApp* a, lv_obj_t* card) {
        if (!card) return;
        const bool any_on = (a->cfg_.button_haptics_enabled || a->cfg_.touch_haptics_enabled);
        a->cfg_.haptics_enabled = any_on;
        for (int ri = 0; ri < 2; ++ri) {
            lv_obj_t* r = lv_obj_get_child(card, static_cast<uint32_t>(ri));
            if (!r || lv_obj_get_child_count(r) == 0) continue;
            const bool en = (ri == 0) ? a->cfg_.button_haptics_enabled : a->cfg_.touch_haptics_enabled;
            apply_pill_style(a, lv_obj_get_child(r, lv_obj_get_child_count(r) - 1), en, true, en ? "ON" : "OFF");
        }
        if (lv_obj_t* sr = lv_obj_get_child(card, 2)) {
            for (int lv = 1; lv <= 3; ++lv) {
                apply_pill_style(a, lv_obj_get_child(sr, static_cast<uint32_t>(lv - 1)),
                                 a->cfg_.haptic_strength == lv, any_on);
            }
        }
    };

    auto add_haptic_toggle_row = [&](const char* label_txt, bool on, bool is_button) {
        lv_obj_t* hrow = lv_obj_create(hcard);
        lv_obj_set_size(hrow, kContentW - 36, 40);
        lv_obj_add_style(hrow, &st_flat_, 0);
        lv_obj_set_style_bg_opa(hrow, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(hrow, LV_OBJ_FLAG_SCROLLABLE);
        if (font_icon_sm_) lv_obj_align(s_icon(hrow, icons::ICON_POINTER, font_icon_sm_, sc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_align(s_label(hrow, label_txt, f_sm(), sc_ink()), LV_ALIGN_LEFT_MID, 32, 0);
        lv_obj_t* pill = make_toggle_pill(hrow, on, f_xs(), &st_btn_solid_, &st_row_, nullptr, nullptr, 82, 36);
        lv_obj_align(pill, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_set_user_data(pill, reinterpret_cast<void*>(static_cast<uintptr_t>(is_button ? 0 : 1)));
        lv_obj_add_event_cb(pill, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            lv_obj_t* trig = static_cast<lv_obj_t*>(lv_event_get_target(e));
            const bool is_btn = (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(trig)) == 0);
            bool& flag = is_btn ? a->cfg_.button_haptics_enabled : a->cfg_.touch_haptics_enabled;
            flag = !flag;
            a->cfg_.haptics_enabled = (a->cfg_.button_haptics_enabled || a->cfg_.touch_haptics_enabled);
            if (flag) {
                if (a->cfg_.haptic_strength == 0) a->cfg_.haptic_strength = 2;
                const uint8_t lvl = is_btn ? a->cfg_.haptic_strength
                                           : (a->cfg_.haptic_strength > 1 ? static_cast<uint8_t>(a->cfg_.haptic_strength - 1) : 1);
                a->hal_.trigger_haptic_level(lvl);
            }
            a->save_config();
            lv_obj_t* card = lv_obj_get_parent(lv_obj_get_parent(trig));
            const bool any_on = a->cfg_.haptics_enabled;
            lv_obj_t* rr = lv_obj_get_child(card, is_btn ? 0u : 1u);
            if (rr && lv_obj_get_child_count(rr) > 0) {
                lv_obj_t* pp = lv_obj_get_child(rr, lv_obj_get_child_count(rr) - 1);
                lv_obj_remove_style(pp, &a->st_btn_solid_, 0);
                lv_obj_remove_style(pp, &a->st_row_, 0);
                lv_obj_add_style(pp, flag ? &a->st_btn_solid_ : &a->st_row_, 0);
                lv_obj_set_style_border_color(pp, sc_ink(), 0);
                if (lv_obj_t* l = lv_obj_get_child(pp, 0)) {
                    lv_label_set_text(l, flag ? "ON" : "OFF");
                    lv_obj_set_style_text_color(l, flag ? sc_paper() : sc_ink(), 0);
                }
            }
            if (lv_obj_t* sr = lv_obj_get_child(card, 2)) {
                for (int lv = 1; lv <= 3; ++lv) {
                    lv_obj_t* b = lv_obj_get_child(sr, static_cast<uint32_t>(lv - 1));
                    const bool act = any_on && (a->cfg_.haptic_strength == lv);
                    lv_obj_remove_style(b, &a->st_btn_solid_, 0);
                    lv_obj_remove_style(b, &a->st_row_, 0);
                    lv_obj_add_style(b, act ? &a->st_btn_solid_ : &a->st_row_, 0);
                    lv_obj_set_style_border_color(b, any_on ? sc_ink() : sc_rule(), 0);
                    if (lv_obj_t* l = lv_obj_get_child(b, 0)) {
                        lv_obj_set_style_text_color(l, act ? sc_paper() : (any_on ? sc_ink() : sc_muted()), 0);
                    }
                }
            }
        }, LV_EVENT_CLICKED, this);
    };

    add_haptic_toggle_row("Button Haptics", cfg_.button_haptics_enabled, true);
    add_haptic_toggle_row("Screen Click Haptics", cfg_.touch_haptics_enabled, false);
    (void)sync_hcard_ui;

    // Strength Pills: Soft | Medium | Strong | Test Buzz
    lv_obj_t* srow = lv_obj_create(hcard);
    lv_obj_set_size(srow, kContentW - 36, 42);
    lv_obj_add_style(srow, &st_flat_, 0);
    lv_obj_set_style_bg_opa(srow, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(srow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(srow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(srow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    const bool any_hap_on = (cfg_.button_haptics_enabled || cfg_.touch_haptics_enabled);
    const char* lvls[3] = {"Soft", "Medium", "Strong"};
    for (int lv = 1; lv <= 3; ++lv) {
        bool act = any_hap_on && (cfg_.haptic_strength == lv);
        lv_obj_t* b = lv_button_create(srow);
        lv_obj_set_size(b, 140, 40);
        lv_obj_add_style(b, act ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, any_hap_on ? sc_ink() : sc_rule(), 0);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_center(s_label(b, lvls[lv - 1], f_xs(), act ? sc_paper() : (any_hap_on ? sc_ink() : sc_muted())));
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(lv)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_target(e));
            uint8_t lvl = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(target)));
            if (!a->cfg_.button_haptics_enabled && !a->cfg_.touch_haptics_enabled) {
                a->cfg_.button_haptics_enabled = true;
                a->cfg_.touch_haptics_enabled = true;
            }
            a->cfg_.haptics_enabled = (a->cfg_.button_haptics_enabled || a->cfg_.touch_haptics_enabled);
            a->cfg_.haptic_strength = lvl;
            a->hal_.trigger_haptic_level(lvl);
            a->save_config();
            lv_obj_t* sr = lv_obj_get_parent(target);
            lv_obj_t* card = lv_obj_get_parent(sr);
            for (int r = 0; r < 2; ++r) {
                bool on = (r == 0) ? a->cfg_.button_haptics_enabled : a->cfg_.touch_haptics_enabled;
                if (lv_obj_t* rr = lv_obj_get_child(card, static_cast<uint32_t>(r))) {
                    lv_obj_t* pp = lv_obj_get_child(rr, lv_obj_get_child_count(rr) - 1);
                    lv_obj_remove_style(pp, &a->st_btn_solid_, 0);
                    lv_obj_remove_style(pp, &a->st_row_, 0);
                    lv_obj_add_style(pp, on ? &a->st_btn_solid_ : &a->st_row_, 0);
                    lv_obj_set_style_border_color(pp, sc_ink(), 0);
                    if (lv_obj_t* l = lv_obj_get_child(pp, 0)) {
                        lv_label_set_text(l, on ? "ON" : "OFF");
                        lv_obj_set_style_text_color(l, on ? sc_paper() : sc_ink(), 0);
                    }
                }
            }
            for (int lvi = 1; lvi <= 3; ++lvi) {
                lv_obj_t* sib = lv_obj_get_child(sr, static_cast<uint32_t>(lvi - 1));
                const bool act_i = (a->cfg_.haptic_strength == lvi);
                lv_obj_remove_style(sib, &a->st_btn_solid_, 0);
                lv_obj_remove_style(sib, &a->st_row_, 0);
                lv_obj_add_style(sib, act_i ? &a->st_btn_solid_ : &a->st_row_, 0);
                lv_obj_set_style_border_color(sib, sc_ink(), 0);
                if (lv_obj_t* l = lv_obj_get_child(sib, 0)) {
                    lv_obj_set_style_text_color(l, act_i ? sc_paper() : sc_ink(), 0);
                }
            }
        }, LV_EVENT_CLICKED, this);
    }

    lv_obj_t* tb = lv_button_create(srow);
    lv_obj_set_size(tb, 124, 40);
    lv_obj_add_style(tb, &st_btn_, 0);
    lv_obj_set_style_pad_all(tb, 0, 0);
    lv_obj_center(s_label(tb, "Test Buzz", f_xs(), sc_ink()));
    lv_obj_add_event_cb(tb, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->hal_.trigger_haptic_level(a->cfg_.haptic_strength > 0 ? a->cfg_.haptic_strength : 2);
    }, LV_EVENT_CLICKED, this);

    // 2. Quick Behavior Pills: Volume Keys Turn Pages | Horizontal Swipes
    lv_obj_t* qrow = lv_obj_create(body);
    lv_obj_set_size(qrow, kContentW, 46);
    lv_obj_add_style(qrow, &st_flat_, 0);
    lv_obj_clear_flag(qrow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(qrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(qrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto add_qpill = [&](const char* ic, const char* txt, bool on, lv_event_cb_t cb) {
        lv_obj_t* b = lv_button_create(qrow);
        lv_obj_set_size(b, (kContentW - 16) / 3, 44);
        lv_obj_add_style(b, on ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, sc_ink(), 0);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 6, 0);
        lv_color_t fg = on ? sc_paper() : sc_ink();
        if (font_icon_xs_) s_icon(b, ic, font_icon_xs_, fg);
        s_label(b, txt, f_xs(), fg);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
    };
    add_qpill(icons::ICON_VOLUME, cfg_.volume_keys_turn ? "Vol: Turn" : "Vol: Audio",
              cfg_.volume_keys_turn, [](lv_event_t* e) {
                  auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                  a->cfg_.volume_keys_turn = !a->cfg_.volume_keys_turn;
                  a->save_config();
                  lv_obj_t* b = static_cast<lv_obj_t*>(lv_event_get_target(e));
                  const bool on = a->cfg_.volume_keys_turn;
                  lv_obj_remove_style(b, &a->st_btn_solid_, 0);
                  lv_obj_remove_style(b, &a->st_row_, 0);
                  lv_obj_add_style(b, on ? &a->st_btn_solid_ : &a->st_row_, 0);
                  lv_obj_set_style_border_color(b, sc_ink(), 0);
                  lv_color_t fg = on ? sc_paper() : sc_ink();
                  if (lv_obj_t* ic_o = lv_obj_get_child(b, 0)) lv_obj_set_style_text_color(ic_o, fg, 0);
                  if (lv_obj_t* tx_o = lv_obj_get_child(b, 1)) {
                      lv_label_set_text(tx_o, on ? "Vol: Turn" : "Vol: Audio");
                      lv_obj_set_style_text_color(tx_o, fg, 0);
                  }
              });
    add_qpill(icons::ICON_SYNC_ARROWS, cfg_.swipe_gestures ? "Swipes: ON" : "Swipes: OFF",
              cfg_.swipe_gestures, [](lv_event_t* e) {
                  auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                  a->cfg_.swipe_gestures = !a->cfg_.swipe_gestures;
                  a->save_config();
                  lv_obj_t* b = static_cast<lv_obj_t*>(lv_event_get_target(e));
                  const bool on = a->cfg_.swipe_gestures;
                  lv_obj_remove_style(b, &a->st_btn_solid_, 0);
                  lv_obj_remove_style(b, &a->st_row_, 0);
                  lv_obj_add_style(b, on ? &a->st_btn_solid_ : &a->st_row_, 0);
                  lv_obj_set_style_border_color(b, sc_ink(), 0);
                  lv_color_t fg = on ? sc_paper() : sc_ink();
                  if (lv_obj_t* ic_o = lv_obj_get_child(b, 0)) lv_obj_set_style_text_color(ic_o, fg, 0);
                  if (lv_obj_t* tx_o = lv_obj_get_child(b, 1)) {
                      lv_label_set_text(tx_o, on ? "Swipes: ON" : "Swipes: OFF");
                      lv_obj_set_style_text_color(tx_o, fg, 0);
                  }
              });
    const bool tilt_on = cfg_.shake_to_turn && !is_power_saver();
    add_qpill(icons::ICON_BOOK_OPEN, tilt_on ? "Tilt Turn: ON" : "Tilt Turn: OFF",
              tilt_on, [](lv_event_t* e) {
                  auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                  a->cfg_.shake_to_turn = !a->cfg_.shake_to_turn;
                  a->sync_accel_power();
                  a->save_config();
                  lv_obj_t* b = static_cast<lv_obj_t*>(lv_event_get_target(e));
                  const bool on = a->cfg_.shake_to_turn && !a->is_power_saver();
                  lv_obj_remove_style(b, &a->st_btn_solid_, 0);
                  lv_obj_remove_style(b, &a->st_row_, 0);
                  lv_obj_add_style(b, on ? &a->st_btn_solid_ : &a->st_row_, 0);
                  lv_obj_set_style_border_color(b, sc_ink(), 0);
                  lv_color_t fg = on ? sc_paper() : sc_ink();
                  if (lv_obj_t* ic_o = lv_obj_get_child(b, 0)) lv_obj_set_style_text_color(ic_o, fg, 0);
                  if (lv_obj_t* tx_o = lv_obj_get_child(b, 1)) {
                      lv_label_set_text(tx_o, on ? "Tilt Turn: ON" : "Tilt Turn: OFF");
                      lv_obj_set_style_text_color(tx_o, fg, 0);
                  }
              });

    make_section_hdr(body, "BUTTON MAPPING (TAP ANY KEY FOR SHORT / HOLD / DOUBLE)", f_xs(), kContentW);

    // 3. All 7 Physical & Bezel Keys with Icons & Status Badges
    for (int k = 0; k < static_cast<int>(KeyBindings::kPhysicalCount); ++k) {
        auto hk = static_cast<HardwareKey>(k);
        auto b = keys_.get(hk);
        lv_obj_t* row = lv_button_create(body);
        lv_obj_set_size(row, kContentW, 68);
        lv_obj_add_style(row, &st_row_, 0);
        lv_obj_set_style_border_color(row, sc_ink(), 0);
        lv_obj_set_style_pad_hor(row, 16, 0);
        lv_obj_set_style_pad_ver(row, 0, 0);

        if (font_icon_sm_) lv_obj_align(s_icon(row, key_icon(hk), font_icon_sm_, sc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_align(s_label(row, hardware_key_name(hk), f_sm(), sc_ink()), LV_ALIGN_TOP_LEFT, 36, 10);

        std::string status = std::string("1x ") + short_action_label(b.short_action) +
                             "  ·  Hold " + short_action_label(b.long_action) +
                             "  ·  2x " + short_action_label(b.double_action);
        lv_obj_align(s_label(row, status.c_str(), f_xs(), sc_muted()), LV_ALIGN_BOTTOM_LEFT, 36, -8);

        if (font_icon_sm_) lv_obj_align(s_icon(row, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, sc_muted()), LV_ALIGN_RIGHT_MID, 0, 0);

        lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<uintptr_t>(k)));
        lv_obj_add_event_cb(row, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->key_edit_idx_ = static_cast<int>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            a->key_edit_press_ = 0;
            a->key_err_msg_.clear();
            a->show_screen(ScreenId::SettingsDetail, 2);
        }, LV_EVENT_CLICKED, this);
    }

    // 4. Reset All Defaults button
    lv_obj_t* rst = lv_button_create(body);
    lv_obj_set_size(rst, kContentW, 46);
    lv_obj_add_style(rst, &st_btn_, 0);
    lv_obj_set_style_pad_all(rst, 0, 0);
    lv_obj_center(s_label(rst, "Reset All 7 Keys to Defaults", f_xs(), sc_ink()));
    lv_obj_add_event_cb(rst, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->keys_.reset_defaults();
        a->sync_key_binding_masks();
        a->key_err_msg_.clear();
        a->keys_dirty_ = true;
        a->save_config();
        a->show_screen(ScreenId::SettingsDetail, 2);
    }, LV_EVENT_CLICKED, this);
}

// ============================================================================
// 4. OWNER INFORMATION SETTINGS (Category 5)
// ============================================================================
void AvocadoApp::render_owner_settings() {
    build_title_bar(root_, "Owner Info", cfg_.lock_show_owner ? "Visible" : "Hidden");

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 20);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 16, 0);

    // Toggle: Show Owner Info on Lock Screen
    lv_obj_t* trow = lv_obj_create(body);
    lv_obj_set_size(trow, kContentW, 82);
    lv_obj_add_style(trow, &st_card_, 0);
    lv_obj_clear_flag(trow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(trow, 18, 0);
    lv_obj_set_style_pad_ver(trow, 0, 0);
    if (font_icon_sm_) lv_obj_align(s_icon(trow, icons::ICON_LOCK, font_icon_sm_, sc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(s_label(trow, "Show on Lock Screen", f_sm(), sc_ink()), LV_ALIGN_TOP_LEFT, 36, 14);
    lv_obj_align(s_label(trow, "Displays owner message while sleeping", f_xs(), sc_muted()), LV_ALIGN_BOTTOM_LEFT, 36, -12);
    lv_obj_t* ltog = make_toggle_pill(trow, cfg_.lock_show_owner, f_xs(), &st_btn_solid_, &st_row_, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->cfg_.lock_show_owner = !a->cfg_.lock_show_owner;
        a->save_config();
        a->show_screen(ScreenId::SettingsDetail, 5);
    }, this, 84, 38);
    lv_obj_align(ltog, LV_ALIGN_RIGHT_MID, 0, 0);

    make_section_hdr(body, "OWNER DETAILS (TAP TO EDIT)", f_xs(), kContentW);

    auto add_field = [&](const char* ic, const char* title, const std::string& val,
                         const char* empty_hint, int field_id) {
        lv_obj_t* r = lv_button_create(body);
        lv_obj_set_size(r, kContentW, 88);
        lv_obj_add_style(r, &st_row_, 0);
        lv_obj_set_style_border_color(r, sc_ink(), 0);
        lv_obj_set_style_pad_hor(r, 18, 0);
        lv_obj_set_style_pad_ver(r, 0, 0);
        if (font_icon_sm_) lv_obj_align(s_icon(r, ic, font_icon_sm_, sc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_align(s_label(r, title, f_sm(), sc_ink()), LV_ALIGN_TOP_LEFT, 38, 12);
        lv_obj_t* vl = s_label(r, val.empty() ? empty_hint : val.c_str(), f_xs(), val.empty() ? sc_muted() : sc_ink());
        lv_label_set_long_mode(vl, LV_LABEL_LONG_DOT);
        lv_obj_set_size(vl, kContentW - 110, 24);
        lv_obj_align(vl, LV_ALIGN_BOTTOM_LEFT, 38, -12);
        if (font_icon_sm_) lv_obj_align(s_icon(r, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, sc_muted()), LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_set_user_data(r, reinterpret_cast<void*>(static_cast<uintptr_t>(field_id)));
        lv_obj_add_event_cb(r, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            int fid = static_cast<int>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            KeyboardConfig kc;
            kc.submit_label = "Save";
            if (fid == 0) {
                kc.title = "Owner Name";
                kc.placeholder = "Your name...";
                kc.initial_text = a->cfg_.owner_name;
                kc.max_length = 48;
            } else if (fid == 1) {
                kc.title = "Contact Information";
                kc.placeholder = "Email or phone number...";
                kc.initial_text = a->cfg_.owner_contact;
                kc.max_length = 64;
            } else {
                kc.title = "Owner Message";
                kc.placeholder = "If found, please return to...";
                kc.initial_text = a->cfg_.owner_message;
                kc.max_length = 96;
            }
            kc.on_submit = [a, fid](const std::string& txt) {
                if (fid == 0) a->cfg_.owner_name = txt;
                else if (fid == 1) a->cfg_.owner_contact = txt;
                else a->cfg_.owner_message = txt;
                a->cfg_.owner_info = a->cfg_.formatted_owner_line();
                if (!a->cfg_.owner_info.empty()) a->cfg_.lock_show_owner = true;
                a->save_config();
                a->show_screen(ScreenId::SettingsDetail, 5);
            };
            a->open_keyboard(kc);
        }, LV_EVENT_CLICKED, this);
    };

    add_field(icons::ICON_USER, "Owner Name", cfg_.owner_name, "Tap to set your name", 0);
    add_field(icons::ICON_INFO, "Contact Info", cfg_.owner_contact, "Tap to add email or phone", 1);
    add_field(icons::ICON_FILE_TEXT, "Owner Message", cfg_.owner_message, "Tap to add a custom note or lost-device message", 2);

    make_section_hdr(body, "LOCK SCREEN PREVIEW", f_xs(), kContentW);

    lv_obj_t* prev = lv_obj_create(body);
    lv_obj_set_size(prev, kContentW, 130);
    lv_obj_add_style(prev, &st_card_, 0);
    lv_obj_clear_flag(prev, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(prev, 20, 0);
    lv_obj_set_flex_flow(prev, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(prev, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(prev, 8, 0);

    std::string preview_line = cfg_.formatted_owner_line();
    s_label(prev, cfg_.lock_show_owner ? "SHOWN ON SLEEP SCREEN" : "LOCK SCREEN OVERLAY IS OFF", f_xs(), sc_muted());
    lv_obj_t* pl = s_label(prev, preview_line.empty() ? "(No owner information entered yet)" : preview_line.c_str(),
                           f_sm(), sc_ink());
    lv_label_set_long_mode(pl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(pl, kContentW - 44);
    lv_obj_set_style_text_align(pl, LV_TEXT_ALIGN_CENTER, 0);
}

// ============================================================================
// 5. STORAGE & USB SETTINGS (Category 10)
// ============================================================================
void AvocadoApp::render_storage_usb_settings() {
    const bool usb_on = (hal_.usb_msc_state() == UsbMscState::ConnectedHost ||
                         hal_.usb_msc_state() == UsbMscState::LocalIdle);
    if (!storage_stats_valid_) {
        start_storage_stats_async();
        build_title_bar(root_, "Storage & USB", usb_on ? "USB ON" : "Scanning...");
        lv_obj_t* wrap = render_loading_content(root_, icons::ICON_HARD_DRIVE,
                                                "Calculating Storage...",
                                                "Scanning SD card usage in background",
                                                "Back remains responsive", kContentW);
        lv_obj_align(wrap, LV_ALIGN_CENTER, 0, 12);
        return;
    }

    build_title_bar(root_, "Storage & USB", usb_on ? "USB ON" : "SD Card");

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 16);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 12, 0);

    // 1. Overall SD Storage Bar Card
    lv_obj_t* scard = lv_obj_create(body);
    lv_obj_set_size(scard, kContentW, 128);
    lv_obj_add_style(scard, &st_card_, 0);
    lv_obj_clear_flag(scard, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(scard, 18, 0);

    int used_pct = 0;
    if (storage_stats_.total_bytes > 0) {
        used_pct = static_cast<int>(
            std::min<uint64_t>(100, (storage_stats_.used_bytes * 100ull + storage_stats_.total_bytes / 2) /
                                        storage_stats_.total_bytes));
        if (used_pct == 0 && storage_stats_.used_bytes > 0) used_pct = 1;
    }
    if (font_icon_md_) lv_obj_align(s_icon(scard, icons::ICON_HARD_DRIVE, font_icon_md_, sc_ink()), LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_align(s_label(scard, "microSD Storage", f_md(), sc_ink()), LV_ALIGN_TOP_LEFT, 38, 0);
    char pct_buf[32];
    if (storage_stats_.total_bytes > 0) {
        std::snprintf(pct_buf, sizeof(pct_buf), "%d%% used", used_pct);
    } else if (usb_on) {
        std::snprintf(pct_buf, sizeof(pct_buf), "USB Drive Active");
    } else {
        std::snprintf(pct_buf, sizeof(pct_buf), "Unavailable");
    }
    lv_obj_align(s_label(scard, pct_buf, f_sm(), sc_ink()), LV_ALIGN_TOP_RIGHT, 0, 2);

    lv_obj_t* bar = lv_bar_create(scard);
    lv_obj_set_size(bar, kContentW - 40, 14);
    lv_bar_set_range(bar, 0, 100);
    lv_bar_set_value(bar, used_pct, LV_ANIM_OFF);
    lv_obj_align(bar, LV_ALIGN_TOP_LEFT, 0, 48);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0xDCDCDC), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(bar, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(bar, lv_color_hex(0x888888), LV_PART_MAIN);
    lv_obj_set_style_border_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, sc_ink(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, 7, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 7, LV_PART_INDICATOR);

    std::string cap_line;
    if (storage_stats_.total_bytes > 0) {
        cap_line = fmt_bytes(storage_stats_.used_bytes) + " used  ·  " +
                   fmt_bytes(storage_stats_.free_bytes) + " free  ·  " +
                   fmt_bytes(storage_stats_.total_bytes) + " total";
    } else if (usb_on) {
        cap_line = "microSD card is mounted on your computer (turn USB OFF to inspect)";
    } else {
        cap_line = "SD card unavailable";
    }
    lv_obj_align(s_label(scard, cap_line.c_str(), f_xs(), sc_muted()), LV_ALIGN_BOTTOM_LEFT, 0, 0);

    // 2. Folder Breakdown Cards (2-Column Grid)
    make_section_hdr(body, "CONTENT OVERVIEW", f_xs(), kContentW);

    lv_obj_t* grid = lv_obj_create(body);
    lv_obj_set_size(grid, kContentW, LV_SIZE_CONTENT);
    lv_obj_add_style(grid, &st_flat_, 0);
    lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, 12, 0);
    lv_obj_set_style_pad_row(grid, 10, 0);

    struct StatTile { const char* icon; const char* name; size_t count; const char* unit; uint64_t bytes; };
    const StatTile tiles[] = {
        {icons::ICON_BOOK, "Books", storage_stats_.books.count, "book(s)", storage_stats_.books.bytes},
        {icons::ICON_HEADPHONES, "Music & Audio", storage_stats_.music.count, "track(s)", storage_stats_.music.bytes},
        {icons::ICON_TYPE, "Fonts", storage_stats_.fonts.count, "font(s)", storage_stats_.fonts.bytes},
        {icons::ICON_BOOK_A, "Dictionaries", storage_stats_.dictionaries.count, "pack(s)", storage_stats_.dictionaries.bytes},
        {icons::ICON_AUDIO_LINES, "Recordings", storage_stats_.recordings.count, "clip(s)", storage_stats_.recordings.bytes},
        {icons::ICON_FOLDER, "Thumb Cache", storage_stats_.cache.count, "cached", storage_stats_.cache.bytes},
    };
    const int tw = (kContentW - 12) / 2;
    for (const auto& t : tiles) {
        lv_obj_t* c = lv_obj_create(grid);
        lv_obj_set_size(c, tw, 92);
        lv_obj_add_style(c, &st_row_, 0);
        lv_obj_set_style_border_color(c, sc_ink(), 0);
        lv_obj_set_style_pad_hor(c, 16, 0);
        lv_obj_set_style_pad_ver(c, 12, 0);
        lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
        if (font_icon_sm_) lv_obj_align(s_icon(c, t.icon, font_icon_sm_, sc_ink()), LV_ALIGN_TOP_LEFT, 0, 2);
        lv_obj_align(s_label(c, t.name, f_sm(), sc_ink()), LV_ALIGN_TOP_LEFT, 34, 0);
        char det[64];
        std::snprintf(det, sizeof(det), "%zu %s · %s", t.count, t.unit, fmt_bytes(t.bytes).c_str());
        lv_obj_align(s_label(c, det, f_xs(), sc_muted()), LV_ALIGN_BOTTOM_LEFT, 0, 0);
    }

    // Clear Cache button
    lv_obj_t* clr = lv_button_create(body);
    lv_obj_set_size(clr, kContentW, 48);
    lv_obj_add_style(clr, &st_btn_, 0);
    lv_obj_set_style_pad_all(clr, 0, 0);
    lv_obj_set_flex_flow(clr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(clr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(clr, 8, 0);
    if (font_icon_xs_) s_icon(clr, icons::ICON_TRASH, font_icon_xs_, sc_ink());
    s_label(clr, "Clear Cover & Wallpaper Thumbnail Cache", f_xs(), sc_ink());
    lv_obj_add_event_cb(clr, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->cover_cache_.clear_pins();
        a->cover_cache_.clear_memory_cache();
        uint64_t freed = a->paths_.clear_thumbnail_cache();
        a->storage_stats_valid_ = false;
        a->storage_status_ = "Cleared thumbnail cache (" + fmt_bytes(freed) + " freed).";
        a->show_screen(ScreenId::SettingsDetail, 10);
    }, LV_EVENT_CLICKED, this);

    // 3. USB Drive Mode (MSC) Card
    make_section_hdr(body, "USB CABLE DRIVE MODE (MSC)", f_xs(), kContentW);

    lv_obj_t* ucard = lv_obj_create(body);
    lv_obj_set_size(ucard, kContentW, LV_SIZE_CONTENT);
    lv_obj_add_style(ucard, &st_card_, 0);
    lv_obj_clear_flag(ucard, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(ucard, 16, 0);
    lv_obj_set_flex_flow(ucard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(ucard, 10, 0);

    lv_obj_t* utop = lv_obj_create(ucard);
    lv_obj_set_size(utop, kContentW - 36, 42);
    lv_obj_add_style(utop, &st_flat_, 0);
    lv_obj_set_style_bg_opa(utop, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(utop, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(s_label(utop, usb_on ? "USB Drive Active (PC Connected)" : "Expose SD Card as USB Drive",
                         f_sm(), sc_ink()),
                 LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t* utog = make_toggle_pill(utop, usb_on, f_xs(), &st_btn_solid_, &st_row_, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        bool next = (a->hal_.usb_msc_state() == UsbMscState::Off || a->hal_.usb_msc_state() == UsbMscState::Error);
        if (next) {
            a->enable_usb_msc(true);
            a->show_screen(ScreenId::SettingsDetail, 10);
        } else {
            a->eject_usb_msc_async(ScreenId::SettingsDetail, 10);
        }
    }, this, 84, 38);
    lv_obj_align(utog, LV_ALIGN_RIGHT_MID, 0, 0);

    lv_obj_t* udesc = s_label(
        ucard,
        usb_on ? "Device is mounted as a USB mass-storage drive. Eject safely on your PC, then toggle OFF to re-scan new books."
               : "Turn ON and plug in USB-C to copy books, fonts, dictionaries, and music directly from any computer.",
        f_xs(), sc_muted());
    lv_label_set_long_mode(udesc, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(udesc, kContentW - 36);

    if (!storage_status_.empty()) {
        s_label(body, storage_status_.c_str(), f_xs(), sc_muted());
    }
}


}  // namespace avocado

#include "avocado/ui/settings/settings_internal.h"

namespace avocado {

void AvocadoApp::render_wifi_settings() {
    if (is_power_saver()) {
        build_title_bar(root_, "Wi-Fi", "Light Mode");
        lv_obj_t* card = lv_obj_create(root_);
        lv_obj_set_size(card, kContentW, 290);
        lv_obj_align(card, LV_ALIGN_TOP_MID, 0, kBodyTop + 36);
        lv_obj_add_style(card, &st_card_, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(card, 28, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(card, 14, 0);
        if (font_icon_lg_) s_icon(card, icons::ICON_WIFI_OFF, font_icon_lg_, sc_ink());
        s_label(card, "Wi-Fi Disabled in Light Mode", f_md(), sc_ink());
        lv_obj_t* d = s_label(card,
                              "Light Mode keeps Wi-Fi completely off to maximize battery life while keeping reading at full speed.",
                              f_sm(), sc_muted());
        lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(d, kContentW - 64);
        lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t* sw = lv_button_create(card);
        lv_obj_set_size(sw, kContentW - 64, 54);
        lv_obj_add_style(sw, &st_btn_solid_, 0);
        lv_obj_set_style_pad_ver(sw, 0, 0);
        lv_obj_center(s_label(sw, "Switch to Full Mode & Enable Wi-Fi", f_sm(), sc_paper()));
        lv_obj_add_event_cb(sw, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->set_power_mode(CpuPowerMode::Normal);
            a->hal_.set_wifi_enabled(true);
            a->wifi_status_ = "Scanning nearby networks...";
            a->start_wifi_scan_async(false);
            a->refresh_status_bar();
            a->show_screen(ScreenId::SettingsDetail, 3, false);
        }, LV_EVENT_CLICKED, this);
        return;
    }

    const bool on = hal_.wifi_enabled();
    const std::string cur_ssid = hal_.wifi_ssid();
    const std::string cur_ip = hal_.local_ip();

    build_title_bar(root_, "Wi-Fi", on ? "ON" : "OFF");

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 20);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 14, 0);

    // Master Wi-Fi Toggler Card
    lv_obj_t* top_card = lv_obj_create(body);
    lv_obj_set_size(top_card, kContentW, on ? 142 : 96);
    lv_obj_add_style(top_card, &st_card_, 0);
    lv_obj_clear_flag(top_card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(top_card, 20, 0);
    lv_obj_set_style_pad_ver(top_card, 14, 0);

    if (font_icon_md_) {
        const char* wic = on ? (cur_ip.empty() ? icons::ICON_WIFI_LOW : icons::ICON_WIFI) : icons::ICON_WIFI_OFF;
        lv_obj_align(s_icon(top_card, wic, font_icon_md_, sc_ink()),
                     LV_ALIGN_TOP_LEFT, 0, 8);
    }
    lv_obj_align(s_label(top_card, on ? (cur_ssid.empty() ? "Wi-Fi Enabled" : cur_ssid.c_str()) : "Wi-Fi Off",
                         f_md(), sc_ink()),
                 LV_ALIGN_TOP_LEFT, 42, 4);
    std::string sub_txt = on ? (cur_ip.empty() ? "Not connected · Select a network" : ("Connected · IP " + cur_ip))
                             : "Radio off to maximize battery life";
    lv_obj_align(s_label(top_card, sub_txt.c_str(), f_xs(), sc_muted()), LV_ALIGN_TOP_LEFT, 42, 38);

    lv_obj_t* tog = make_toggle_pill(top_card, on, f_sm(), &st_btn_solid_, &st_row_, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        bool next = !a->hal_.wifi_enabled();
        if (next) {
            a->wifi_page_ = 0;
            a->wifi_scan_attempted_ = true;
            a->wifi_status_ = "Enabling Wi-Fi & scanning...";
            a->start_wifi_scan_async(true);
        } else {
            a->hal_.set_wifi_enabled(false);
            a->wifi_networks_.clear();
            a->wifi_page_ = 0;
            a->wifi_scan_attempted_ = false;
            a->wifi_status_ = "Wi-Fi radio turned off.";
        }
        a->refresh_status_bar();
        a->show_screen(ScreenId::SettingsDetail, 3, false);
    }, this, 92, 42);
    lv_obj_set_ext_click_area(tog, 8);
    lv_obj_align(tog, LV_ALIGN_TOP_RIGHT, 0, 6);

    if (on && !cur_ssid.empty()) {
        lv_obj_t* fg = lv_button_create(top_card);
        lv_obj_set_size(fg, 180, 44);
        lv_obj_align(fg, LV_ALIGN_BOTTOM_LEFT, 42, 4);
        lv_obj_clear_flag(fg, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(fg, 10);
        lv_obj_add_style(fg, &st_row_, 0);
        lv_obj_set_style_border_color(fg, sc_ink(), 0);
        lv_obj_set_style_radius(fg, 22, 0);
        lv_obj_set_style_pad_all(fg, 0, 0);
        lv_obj_center(s_label(fg, "Forget Network", f_xs(), sc_ink()));
        lv_obj_add_event_cb(fg, [](lv_event_t* e) {
            lv_event_stop_bubbling(e);
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            std::string old = a->hal_.wifi_ssid();
            a->hal_.forget_wifi(old);
            if (a->wifi_last_failed_saved_ssid_ == old) {
                a->wifi_last_failed_saved_ssid_.clear();
            }
            if (a->cfg_.wifi_ssid == old) {
                a->cfg_.wifi_ssid.clear();
                a->cfg_.wifi_pass.clear();
                a->save_config();
            }
            a->wifi_status_ = "Forgot " + old;
            a->refresh_status_bar();
            a->show_screen(ScreenId::SettingsDetail, 3, false);
        }, LV_EVENT_CLICKED, this);
    }

    // Action Bar: Rescan + Join New Network
    lv_obj_t* arow = lv_obj_create(body);
    lv_obj_set_size(arow, kContentW, 54);
    lv_obj_add_style(arow, &st_flat_, 0);
    lv_obj_clear_flag(arow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(arow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(arow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto add_abtn = [&](const char* ic, const char* txt, bool solid, lv_event_cb_t cb) {
        lv_obj_t* b = lv_button_create(arow);
        lv_obj_set_size(b, (kContentW - 14) / 2, 50);
        lv_obj_add_style(b, solid ? &st_btn_solid_ : &st_btn_, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 10, 0);
        lv_color_t fg = solid ? sc_paper() : sc_ink();
        if (font_icon_xs_) s_icon(b, ic, font_icon_xs_, fg);
        s_label(b, txt, f_sm(), fg);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
    };

    add_abtn(icons::ICON_REFRESH, "Rescan Networks", false, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->wifi_scan_attempted_ = true;
        a->wifi_status_ = "Scanning nearby networks...";
        a->start_wifi_scan_async(true);
        a->refresh_status_bar();
        a->show_screen(ScreenId::SettingsDetail, 3, false);
    });
    add_abtn(icons::ICON_PLUS, "Join New Wi-Fi", true, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        KeyboardConfig kc;
        kc.title = "Join Hidden / New Wi-Fi (SSID)";
        kc.placeholder = "Enter network name...";
        kc.initial_text = a->cfg_.wifi_ssid;
        kc.submit_label = "Next";
        kc.max_length = 32;
        kc.on_submit = [a](const std::string& ssid) {
            if (ssid.empty() || ssid.size() > 32) return;
            KeyboardConfig pc;
            pc.title = "Password · " + ssid;
            pc.placeholder = "WPA2/WPA3 password (leave empty if open)...";
            pc.submit_label = "Connect";
            pc.password_mode = true;
            pc.max_length = 63;
            pc.on_submit = [a, ssid](const std::string& pass) {
                if (pass.size() > 63) return;
                a->start_wifi_connect_async(ssid, pass, true, false);
                a->show_screen(ScreenId::SettingsDetail, 3, false);
            };
            a->open_keyboard(pc);
        };
        a->open_keyboard(kc);
    });

    if (!wifi_status_.empty()) {
        s_label(body, wifi_status_.c_str(), f_xs(), sc_muted());
    }

    make_section_hdr(body, "AVAILABLE NETWORKS", f_xs(), kContentW);

    const bool scanning_now = wifi_scan_job_.active.load(std::memory_order_relaxed) || wifi_connecting_;
    if (!on && !scanning_now) {
        lv_obj_t* empty = lv_obj_create(body);
        lv_obj_set_size(empty, kContentW, 120);
        lv_obj_add_style(empty, &st_row_, 0);
        lv_obj_clear_flag(empty, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_center(s_label(empty, "Turn Wi-Fi ON or tap Rescan to discover networks.", f_sm(), sc_muted()));
    } else if (scanning_now) {
        lv_obj_t* lw = render_loading_content(
            body, icons::ICON_WIFI,
            wifi_connecting_ ? "Connecting to Wi-Fi..." : "Scanning nearby Wi-Fi...",
            wifi_connecting_ ? "Completing WPA handshake & IP setup"
                             : "Searching 2.4 GHz access points (may take 3-5 sec)",
            "", kContentW);
        lv_obj_set_style_pad_top(lw, 48, 0);
        lv_obj_set_style_pad_bottom(lw, 48, 0);
    } else {
        if (wifi_networks_.empty() && !wifi_scan_attempted_) {
            wifi_scan_attempted_ = true;
            wifi_status_ = "Scanning nearby networks...";
            start_wifi_scan_async(false);
            lv_obj_t* lw = render_loading_content(
                body, icons::ICON_WIFI, "Scanning nearby Wi-Fi...",
                "Searching 2.4 GHz access points", "", kContentW);
            lv_obj_set_style_pad_top(lw, 48, 0);
            lv_obj_set_style_pad_bottom(lw, 48, 0);
        } else if (wifi_networks_.empty()) {
            lv_obj_t* empty = lv_obj_create(body);
            lv_obj_set_size(empty, kContentW, 110);
            lv_obj_add_style(empty, &st_row_, 0);
            lv_obj_clear_flag(empty, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_center(s_label(empty, "No networks found — tap Rescan Networks to try again.", f_sm(), sc_muted()));
        }
        constexpr int kPerPage = 5;
        wifi_total_pages_ = std::max(1, static_cast<int>((wifi_networks_.size() + kPerPage - 1) / kPerPage));
        wifi_page_ = std::clamp(wifi_page_, 0, wifi_total_pages_ - 1);
        const size_t start = static_cast<size_t>(wifi_page_ * kPerPage);
        const size_t end = std::min(wifi_networks_.size(), start + kPerPage);

        const auto saved_list = hal_.saved_wifi_ssids();
        for (size_t i = start; i < end; ++i) {
            const auto& net = wifi_networks_[i];
            const bool connected = (!cur_ssid.empty() && cur_ssid == net.ssid);
            bool saved = (!cfg_.wifi_ssid.empty() && cfg_.wifi_ssid == net.ssid);
            if (!saved) {
                for (const auto& s : saved_list) {
                    if (s == net.ssid) {
                        saved = true;
                        break;
                    }
                }
            }

            lv_obj_t* row = lv_button_create(body);
            lv_obj_set_size(row, kContentW, 74);
            lv_obj_add_style(row, connected ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_color(row, sc_ink(), 0);
            lv_obj_set_style_pad_hor(row, 18, 0);
            lv_obj_set_style_pad_ver(row, 0, 0);

            lv_color_t fg = connected ? sc_paper() : sc_ink();
            lv_color_t sub = connected ? sc_paper() : sc_muted();

            if (font_icon_sm_) lv_obj_align(s_icon(row, icons::ICON_WIFI, font_icon_sm_, fg), LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_t* nl = s_label(row, net.ssid.c_str(), f_sm(), fg);
            lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
            lv_obj_set_size(nl, (saved || connected) ? 240 : 320, 26);
            lv_obj_align(nl, LV_ALIGN_TOP_LEFT, 40, 12);

            std::string meta = std::string(rssi_quality(net.rssi)) + " (" + std::to_string(net.rssi) + " dBm)";
            if (net.secured) meta += " · WPA2/3";
            else meta += " · Open";
            if (saved && !connected) meta += " · Saved";
            lv_obj_align(s_label(row, meta.c_str(), f_xs(), sub), LV_ALIGN_BOTTOM_LEFT, 40, -10);

            auto attach_forget_btn = [&](lv_coord_t x_off) {
                lv_obj_t* fgb = lv_button_create(row);
                lv_obj_set_size(fgb, 92, 46);
                lv_obj_align(fgb, LV_ALIGN_RIGHT_MID, x_off, 0);
                lv_obj_clear_flag(fgb, LV_OBJ_FLAG_EVENT_BUBBLE);
                lv_obj_clear_flag(fgb, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_set_ext_click_area(fgb, 12);
                lv_obj_add_style(fgb, &st_row_, 0);
                lv_obj_set_style_border_color(fgb, connected ? sc_paper() : sc_ink(), 0);
                lv_obj_set_style_radius(fgb, 23, 0);
                lv_obj_set_style_pad_all(fgb, 0, 0);
                lv_obj_center(s_label(fgb, "Forget", f_xs(), sc_ink()));
                lv_obj_set_user_data(fgb, reinterpret_cast<void*>(i));
                lv_obj_add_event_cb(fgb, [](lv_event_t* e) {
                    lv_event_stop_bubbling(e);
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    size_t idx = reinterpret_cast<size_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                    if (idx >= a->wifi_networks_.size()) return;
                    const std::string target_ssid = a->wifi_networks_[idx].ssid;
                    a->hal_.forget_wifi(target_ssid);
                    if (a->wifi_last_failed_saved_ssid_ == target_ssid) {
                        a->wifi_last_failed_saved_ssid_.clear();
                    }
                    if (a->cfg_.wifi_ssid == target_ssid) {
                        a->cfg_.wifi_ssid.clear();
                        a->cfg_.wifi_pass.clear();
                        a->save_config();
                    }
                    a->wifi_status_ = "Forgot " + target_ssid;
                    a->refresh_status_bar();
                    a->show_screen(ScreenId::SettingsDetail, 3, false);
                }, LV_EVENT_CLICKED, this);
            };

            if (connected) {
                lv_obj_align(s_label(row, "Connected", f_xs(), sc_paper()), LV_ALIGN_RIGHT_MID, -104, 0);
                attach_forget_btn(0);
            } else {
                if (saved) {
                    attach_forget_btn(-28);
                } else if (net.secured && font_icon_xs_) {
                    lv_obj_align(s_icon(row, icons::ICON_LOCK, font_icon_xs_, sc_muted()), LV_ALIGN_RIGHT_MID, -28, 0);
                }
                if (font_icon_sm_) {
                    lv_obj_align(s_icon(row, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, sc_muted()), LV_ALIGN_RIGHT_MID, 0, 0);
                }
            }

            lv_obj_set_user_data(row, reinterpret_cast<void*>(i));
            lv_obj_add_event_cb(row, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                size_t idx = reinterpret_cast<size_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                if (idx >= a->wifi_networks_.size()) return;
                auto net = a->wifi_networks_[idx];
                if (!a->hal_.wifi_ssid().empty() && a->hal_.wifi_ssid() == net.ssid) {
                    a->wifi_status_ = "Already connected to " + net.ssid;
                    return;
                }
                if (!net.secured) {
                    a->start_wifi_connect_async(net.ssid, "", true, false);
                    a->show_screen(ScreenId::SettingsDetail, 3, false);
                    return;
                }
                // Connect directly without prompting unless the saved credential just failed
                if (a->is_wifi_saved(net.ssid) && a->wifi_last_failed_saved_ssid_ != net.ssid) {
                    const std::string fallback_pass = (a->cfg_.wifi_ssid == net.ssid) ? a->cfg_.wifi_pass : "";
                    a->start_wifi_connect_async(net.ssid, fallback_pass, false, /*from_saved=*/true);
                    a->show_screen(ScreenId::SettingsDetail, 3, false);
                    return;
                }
                KeyboardConfig pc;
                pc.title = "Password · " + net.ssid;
                pc.placeholder = "Enter Wi-Fi password...";
                pc.submit_label = "Connect";
                pc.password_mode = true;
                pc.max_length = 63;
                pc.on_submit = [a, net](const std::string& pass) {
                    if (pass.size() > 63) return;
                    a->start_wifi_connect_async(net.ssid, pass, true, false);
                    a->show_screen(ScreenId::SettingsDetail, 3, false);
                };
                a->open_keyboard(pc);
            }, LV_EVENT_CLICKED, this);
        }

        if (wifi_total_pages_ > 1) {
            lv_obj_t* prow = lv_obj_create(body);
            lv_obj_set_size(prow, kContentW, 48);
            lv_obj_add_style(prow, &st_flat_, 0);
            lv_obj_clear_flag(prow, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(prow, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(prow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

            auto mk_p = [&](const char* txt, int delta, bool enabled) {
                lv_obj_t* b = lv_button_create(prow);
                lv_obj_set_size(b, 150, 44);
                lv_obj_add_style(b, enabled ? &st_btn_ : &st_row_, 0);
                if (!enabled) {
                    lv_obj_set_style_bg_color(b, lv_color_hex(0xEBEBEB), 0);
                    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
                    lv_obj_set_style_border_width(b, 1, 0);
                    lv_obj_set_style_border_color(b, lv_color_hex(0xC2C2C2), 0);
                    lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
                } else {
                    lv_obj_set_style_border_color(b, sc_ink(), 0);
                }
                lv_obj_center(s_label(b, txt, f_sm(), enabled ? sc_ink() : lv_color_hex(0x969696)));
                if (enabled) {
                    lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
                    lv_obj_add_event_cb(b, [](lv_event_t* e) {
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        int d = static_cast<int>(reinterpret_cast<intptr_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                        if (a->turn_list_page(a->wifi_page_, a->wifi_total_pages_, d)) {
                            a->show_screen(ScreenId::SettingsDetail, 3, false);
                        }
                    }, LV_EVENT_CLICKED, this);
                }
            };
            mk_p("< Prev", -1, wifi_page_ > 0);
            char pbuf[24];
            std::snprintf(pbuf, sizeof(pbuf), "%d / %d", wifi_page_ + 1, wifi_total_pages_);
            s_label(prow, pbuf, f_sm(), sc_muted());
            mk_p("Next >", +1, wifi_page_ + 1 < wifi_total_pages_);
        }
    }

    make_section_hdr(body, "POWER & TRANSFER", f_xs(), kContentW);

    // Auto-Off on Sleep toggle row
    lv_obj_t* sleep_row = lv_obj_create(body);
    lv_obj_set_size(sleep_row, kContentW, 74);
    lv_obj_add_style(sleep_row, &st_row_, 0);
    lv_obj_set_style_border_color(sleep_row, sc_ink(), 0);
    lv_obj_set_style_pad_hor(sleep_row, 18, 0);
    lv_obj_set_style_pad_ver(sleep_row, 0, 0);
    lv_obj_clear_flag(sleep_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(s_label(sleep_row, "Auto-Off Wi-Fi on Sleep", f_sm(), sc_ink()), LV_ALIGN_TOP_LEFT, 0, 12);
    lv_obj_align(s_label(sleep_row, "De-initializes radio on standby for battery", f_xs(), sc_muted()),
                 LV_ALIGN_BOTTOM_LEFT, 0, -10);
    lv_obj_t* stog = make_toggle_pill(sleep_row, cfg_.wifi_auto_off_sleep, f_xs(), &st_btn_solid_, &st_row_,
                                      [](lv_event_t* e) {
                                          auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                                          a->cfg_.wifi_auto_off_sleep = !a->cfg_.wifi_auto_off_sleep;
                                          a->save_config();
                                          a->show_screen(ScreenId::SettingsDetail, 3);
                                      },
                                      this, 82, 38);
    lv_obj_align(stog, LV_ALIGN_RIGHT_MID, 0, 0);

    // Shortcut to File Transfer Hub
    lv_obj_t* xfer = lv_button_create(body);
    lv_obj_set_size(xfer, kContentW, 64);
    lv_obj_add_style(xfer, &st_btn_, 0);
    lv_obj_set_style_pad_hor(xfer, 18, 0);
    if (font_icon_sm_) lv_obj_align(s_icon(xfer, icons::ICON_SHARE, font_icon_sm_, sc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(s_label(xfer, "Open File Transfer (Wi-Fi · Hotspot · USB)", f_sm(), sc_ink()),
                 LV_ALIGN_LEFT_MID, 38, 0);
    if (font_icon_sm_) lv_obj_align(s_icon(xfer, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, sc_muted()), LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(xfer, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_transfer_mode(0);
    }, LV_EVENT_CLICKED, this);
}

// ============================================================================
// 2. BLUETOOTH SETTINGS (Category 4 — Unified 2-Tab: Audio Devices | BLE Turners)
// ============================================================================
void AvocadoApp::render_bluetooth_settings() {
    if (is_power_saver()) {
        build_title_bar(root_, "Bluetooth", "Light Mode");
        lv_obj_t* card = lv_obj_create(root_);
        lv_obj_set_size(card, kContentW, 290);
        lv_obj_align(card, LV_ALIGN_TOP_MID, 0, kBodyTop + 36);
        lv_obj_add_style(card, &st_card_, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(card, 28, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(card, 14, 0);
        if (font_icon_lg_) s_icon(card, icons::ICON_BLUETOOTH, font_icon_lg_, sc_ink());
        s_label(card, "Bluetooth Disabled in Light Mode", f_md(), sc_ink());
        lv_obj_t* d = s_label(card,
                              "BT Audio and BLE Page Turners stay off in Light Mode to save battery. Built-in speaker remains available.",
                              f_sm(), sc_muted());
        lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(d, kContentW - 64);
        lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t* sw = lv_button_create(card);
        lv_obj_set_size(sw, kContentW - 64, 54);
        lv_obj_add_style(sw, &st_btn_solid_, 0);
        lv_obj_set_style_pad_ver(sw, 0, 0);
        lv_obj_center(s_label(sw, "Switch to Full Mode", f_sm(), sc_paper()));
        lv_obj_add_event_cb(sw, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->set_power_mode(CpuPowerMode::Normal);
            a->show_screen(ScreenId::SettingsDetail, 4, false);
        }, LV_EVENT_CLICKED, this);
        return;
    }

    build_title_bar(root_, "Bluetooth", bt_tab_ == 0 ? "Audio" : "Page Turner");

    // 2-Tab Segmented Switcher
    lv_obj_t* tabs = lv_obj_create(root_);
    lv_obj_set_size(tabs, kContentW, 50);
    lv_obj_align(tabs, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(tabs, &st_flat_, 0);
    lv_obj_clear_flag(tabs, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(tabs, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tabs, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto add_btab = [&](const char* ic, const char* lbl, int idx) {
        bool act = (bt_tab_ == idx);
        lv_obj_t* b = lv_button_create(tabs);
        lv_obj_set_size(b, (kContentW - 12) / 2, 46);
        lv_obj_add_style(b, act ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, sc_ink(), 0);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_ext_click_area(b, 8);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 8, 0);
        lv_color_t fg = act ? sc_paper() : sc_ink();
        if (font_icon_xs_) s_icon(b, ic, font_icon_xs_, fg);
        s_label(b, lbl, f_sm(), fg);
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(idx)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            const int next = static_cast<int>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            if (a->bt_tab_ == next) return;
            a->bt_tab_ = next;
            a->bt_page_ = 0;
            a->show_screen(ScreenId::SettingsDetail, 4, false);
        }, LV_EVENT_CLICKED, this);
    };
    add_btab(icons::ICON_HEADPHONES, "Audio / Earbuds", 0);
    add_btab(icons::ICON_BLUETOOTH, "Page Turner (BLE)", 1);

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 74);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop + 62);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 12, 0);

    const bool bt_busy = bt_job_.active.load(std::memory_order_relaxed);

    if (bt_tab_ == 0) {
        const BtAudioMode cur_mode = hal_.bt_audio_mode();
        const std::string cur_dev = hal_.bt_audio_device();
        const std::string cur_addr = hal_.bt_audio_connected_addr();

        // Output Mode Card (Off / Speaker / BT Headphones)
        lv_obj_t* mcard = lv_obj_create(body);
        lv_obj_set_size(mcard, kContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(mcard, &st_card_, 0);
        lv_obj_clear_flag(mcard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(mcard, 14, 0);
        lv_obj_set_flex_flow(mcard, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(mcard, 10, 0);

        lv_obj_t* mhdr = lv_obj_create(mcard);
        lv_obj_set_size(mhdr, kContentW - 32, 28);
        lv_obj_add_style(mhdr, &st_flat_, 0);
        lv_obj_set_style_bg_opa(mhdr, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(mhdr, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(s_label(mhdr, "Audio Output", f_sm(), sc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
        std::string hdr_state = cur_dev.empty() ? std::string(bt_mode_label(cur_mode)) : ("Connected: " + cur_dev);
        lv_obj_align(s_label(mhdr, hdr_state.c_str(), f_xs(), sc_muted()), LV_ALIGN_RIGHT_MID, 0, 0);

        lv_obj_t* mrow = lv_obj_create(mcard);
        lv_obj_set_size(mrow, kContentW - 32, 46);
        lv_obj_add_style(mrow, &st_flat_, 0);
        lv_obj_set_style_bg_opa(mrow, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(mrow, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(mrow, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(mrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        for (int m = 0; m < 3; ++m) {
            bool act = (static_cast<int>(cur_mode) == m);
            lv_obj_t* b = lv_button_create(mrow);
            lv_obj_set_size(b, (kContentW - 52) / 3, 44);
            lv_obj_add_style(b, act ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_border_color(b, sc_ink(), 0);
            lv_obj_set_style_radius(b, 10, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_center(s_label(b, bt_mode_label(static_cast<BtAudioMode>(m)), f_xs(), act ? sc_paper() : sc_ink()));
            lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(m)));
            lv_obj_add_event_cb(b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                if (a->bt_job_.active.load(std::memory_order_relaxed)) return;
                auto mode = static_cast<BtAudioMode>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->bt_status_ = (mode == BtAudioMode::HeadphonesTx)
                                    ? "Enabling BT Headphones & scanning..."
                                    : (std::string("Switching to ") + bt_mode_label(mode) + "...");
                a->start_bt_mode_async(mode, mode == BtAudioMode::HeadphonesTx);
                a->show_screen(ScreenId::SettingsDetail, 4, false);
            }, LV_EVENT_CLICKED, this);
        }

        // Scan / Disconnect Bar
        lv_obj_t* srow = lv_obj_create(body);
        lv_obj_set_size(srow, kContentW, 50);
        lv_obj_add_style(srow, &st_flat_, 0);
        lv_obj_clear_flag(srow, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(srow, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(srow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t* scan_b = lv_button_create(srow);
        lv_obj_set_size(scan_b, (kContentW - 12) / 2, 48);
        lv_obj_add_style(scan_b, &st_btn_solid_, 0);
        lv_obj_set_style_pad_all(scan_b, 0, 0);
        lv_obj_set_flex_flow(scan_b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(scan_b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(scan_b, 8, 0);
        if (font_icon_xs_) s_icon(scan_b, icons::ICON_REFRESH, font_icon_xs_, sc_paper());
        s_label(scan_b, bt_busy ? "Working..." : "Scan Audio", f_sm(), sc_paper());
        lv_obj_add_event_cb(scan_b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (a->bt_job_.active.load(std::memory_order_relaxed)) return;
            a->bt_status_ = "Scanning nearby earbuds & speakers (up to 14s)...";
            a->start_bt_scan_async();
            a->show_screen(ScreenId::SettingsDetail, 4, false);
        }, LV_EVENT_CLICKED, this);

        lv_obj_t* disc_b = lv_button_create(srow);
        lv_obj_set_size(disc_b, (kContentW - 12) / 2, 48);
        lv_obj_add_style(disc_b, &st_btn_, 0);
        lv_obj_set_style_pad_all(disc_b, 0, 0);
        lv_obj_center(s_label(disc_b, "Disconnect & Off", f_sm(), sc_ink()));
        lv_obj_add_event_cb(disc_b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (a->bt_job_.active.load(std::memory_order_relaxed)) return;
            for (auto& d : a->bt_audio_devices_) d.connected = false;
            a->bt_status_ = "Disconnecting Bluetooth audio...";
            a->start_bt_mode_async(BtAudioMode::Off, false);
            a->show_screen(ScreenId::SettingsDetail, 4, false);
        }, LV_EVENT_CLICKED, this);

        if (!bt_status_.empty()) {
            lv_obj_t* st = s_label(body, bt_status_.c_str(), f_xs(), sc_muted());
            lv_obj_set_width(st, kContentW);
            lv_label_set_long_mode(st, LV_LABEL_LONG_WRAP);
        }

        make_section_hdr(body, "NEARBY & PAIRED EARBUDS / SPEAKERS", f_xs(), kContentW);
        // Never trigger blocking UART inquiry automatically on redraw; show saved paired device instead
        if (bt_audio_devices_.empty() && !cfg_.bt_audio_paired_addr.empty()) {
            BtDevice saved;
            saved.addr = cfg_.bt_audio_paired_addr;
            saved.name = cfg_.bt_audio_paired_name.empty() ? cfg_.bt_audio_paired_addr : cfg_.bt_audio_paired_name;
            saved.rssi = -60;
            saved.paired = true;
            saved.connected = (!cur_addr.empty() && cur_addr == saved.addr) ||
                              (!cur_dev.empty() && (cur_dev == saved.addr || cur_dev == saved.name));
            saved.is_audio = true;
            bt_audio_devices_.push_back(std::move(saved));
        }
        if (bt_audio_devices_.empty()) {
            lv_obj_t* tip = s_label(body,
                                    "Put your earbuds in pairing mode, then tap 'Scan Audio' above. "
                                    "Connected earbuds play Audiobooks automatically.",
                                    f_xs(), sc_muted());
            lv_obj_set_width(tip, kContentW);
            lv_label_set_long_mode(tip, LV_LABEL_LONG_WRAP);
        }

        constexpr int kPerPage = 5;
        bt_total_pages_ = std::max(1, static_cast<int>((bt_audio_devices_.size() + kPerPage - 1) / kPerPage));
        bt_page_ = std::clamp(bt_page_, 0, bt_total_pages_ - 1);
        const size_t start = static_cast<size_t>(bt_page_ * kPerPage);
        const size_t end = std::min(bt_audio_devices_.size(), start + kPerPage);

        for (size_t i = start; i < end; ++i) {
            const auto& dev = bt_audio_devices_[i];
            const bool active = dev.connected || (!cur_addr.empty() && cur_addr == dev.addr) ||
                                (!cur_dev.empty() && cur_dev == dev.name);

            lv_obj_t* row = lv_button_create(body);
            lv_obj_set_size(row, kContentW, 76);
            lv_obj_add_style(row, active ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_color(row, sc_ink(), 0);
            lv_obj_set_style_pad_hor(row, 16, 0);
            lv_obj_set_style_pad_ver(row, 0, 0);

            lv_color_t fg = active ? sc_paper() : sc_ink();
            lv_color_t sub = active ? sc_paper() : sc_muted();
            if (font_icon_sm_) lv_obj_align(s_icon(row, icons::ICON_HEADPHONES, font_icon_sm_, fg), LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_t* nlbl = s_label(row, dev.name.c_str(), f_sm(), fg);
            lv_obj_set_width(nlbl, kContentW - (dev.paired ? 210 : 155));
            lv_label_set_long_mode(nlbl, LV_LABEL_LONG_DOT);
            lv_obj_align(nlbl, LV_ALIGN_TOP_LEFT, 40, 10);
            std::string meta = dev.addr + (dev.paired ? " · Paired" : " · Nearby");
            lv_obj_align(s_label(row, meta.c_str(), f_xs(), sub), LV_ALIGN_BOTTOM_LEFT, 40, -10);
            lv_obj_align(s_label(row, active ? "Connected" : (dev.paired ? "Connect" : "Pair"), f_xs(), fg),
                         LV_ALIGN_RIGHT_MID, dev.paired ? -52 : 0, 0);

            if (dev.paired) {
                lv_obj_t* fb = lv_button_create(row);
                lv_obj_set_size(fb, 44, 44);
                lv_obj_align(fb, LV_ALIGN_RIGHT_MID, 0, 0);
                lv_obj_add_style(fb, &st_row_, 0);
                lv_obj_set_style_border_color(fb, active ? sc_paper() : sc_ink(), 0);
                lv_obj_set_style_radius(fb, 22, 0);
                lv_obj_set_style_pad_all(fb, 0, 0);
                lv_obj_set_ext_click_area(fb, 10);
                lv_obj_clear_flag(fb, LV_OBJ_FLAG_GESTURE_BUBBLE);
                if (font_icon_xs_) lv_obj_center(s_icon(fb, icons::ICON_TRASH, font_icon_xs_, sc_ink()));
                lv_obj_set_user_data(fb, reinterpret_cast<void*>(i));
                lv_obj_add_event_cb(fb, [](lv_event_t* e) {
                    lv_event_stop_bubbling(e);
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    if (a->bt_job_.active.load(std::memory_order_relaxed)) return;
                    size_t idx = reinterpret_cast<size_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                    if (idx >= a->bt_audio_devices_.size()) return;
                    auto dev = a->bt_audio_devices_[idx];
                    a->hal_.forget_bt_audio(dev.addr);
                    if (a->cfg_.bt_audio_paired_addr == dev.addr) {
                        a->cfg_.bt_audio_paired_addr.clear();
                        a->cfg_.bt_audio_paired_name.clear();
                        a->save_config();
                    }
                    a->bt_audio_devices_.erase(a->bt_audio_devices_.begin() + static_cast<ptrdiff_t>(idx));
                    a->bt_status_ = "Forgot " + dev.name;
                    a->refresh_status_bar();
                    a->show_screen(ScreenId::SettingsDetail, 4, false);
                }, LV_EVENT_CLICKED, this);
            }

            lv_obj_set_user_data(row, reinterpret_cast<void*>(i));
            lv_obj_add_event_cb(row, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                if (a->bt_job_.active.load(std::memory_order_relaxed)) return;
                size_t idx = reinterpret_cast<size_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                if (idx >= a->bt_audio_devices_.size()) return;
                auto dev = a->bt_audio_devices_[idx];
                a->bt_status_ = "Connecting to " + dev.name + "...";
                a->start_bt_connect_async(dev);
                a->show_screen(ScreenId::SettingsDetail, 4, false);
            }, LV_EVENT_CLICKED, this);
        }

        if (bt_total_pages_ > 1) {
            lv_obj_t* prow = lv_obj_create(body);
            lv_obj_set_size(prow, kContentW, 44);
            lv_obj_add_style(prow, &st_flat_, 0);
            lv_obj_clear_flag(prow, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_t* prev_b = lv_button_create(prow);
            lv_obj_set_size(prev_b, 120, 40);
            lv_obj_align(prev_b, LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_add_style(prev_b, &st_row_, 0);
            lv_obj_center(s_label(prev_b, "< Prev", f_xs(), sc_ink()));
            lv_obj_add_event_cb(prev_b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                if (a->turn_list_page(a->bt_page_, a->bt_total_pages_, -1)) {
                    a->show_screen(ScreenId::SettingsDetail, 4, false);
                }
            }, LV_EVENT_CLICKED, this);

            std::string pl = std::to_string(bt_page_ + 1) + " / " + std::to_string(bt_total_pages_);
            lv_obj_align(s_label(prow, pl.c_str(), f_xs(), sc_muted()), LV_ALIGN_CENTER, 0, 0);

            lv_obj_t* next_b = lv_button_create(prow);
            lv_obj_set_size(next_b, 120, 40);
            lv_obj_align(next_b, LV_ALIGN_RIGHT_MID, 0, 0);
            lv_obj_add_style(next_b, &st_row_, 0);
            lv_obj_center(s_label(next_b, "Next >", f_xs(), sc_ink()));
            lv_obj_add_event_cb(next_b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                if (a->turn_list_page(a->bt_page_, a->bt_total_pages_, +1)) {
                    a->show_screen(ScreenId::SettingsDetail, 4, false);
                }
            }, LV_EVENT_CLICKED, this);
        }
    } else {
        // Tab 1: BLE Page Turners & HID Devices (NOT for audio/headphones)
        const bool ble_on = hal_.ble_pager_enabled();
        const std::string cur_ble = hal_.ble_pager_name();

        lv_obj_t* bcard = lv_obj_create(body);
        lv_obj_set_size(bcard, kContentW, 98);
        lv_obj_add_style(bcard, &st_card_, 0);
        lv_obj_clear_flag(bcard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_hor(bcard, 20, 0);
        lv_obj_set_style_pad_ver(bcard, 14, 0);
        if (font_icon_md_) lv_obj_align(s_icon(bcard, icons::ICON_BLUETOOTH, font_icon_md_, sc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_align(s_label(bcard, ble_on ? "BLE Page Turner: ON" : "BLE Page Turner: OFF", f_md(), sc_ink()),
                     LV_ALIGN_TOP_LEFT, 42, 4);
        lv_obj_align(s_label(bcard, ble_on ? (cur_ble.empty() ? "For remote clickers (Free2/Free3-R/KeyKey)" : ("Connected: " + cur_ble)).c_str()
                                           : "Off (0 mA). Use Audio tab for earbuds/speakers.",
                             f_xs(), sc_muted()),
                     LV_ALIGN_BOTTOM_LEFT, 42, -4);
        lv_obj_t* btog = make_toggle_pill(bcard, ble_on, f_sm(), &st_btn_solid_, &st_row_, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (a->bt_job_.active.load(std::memory_order_relaxed)) return;
            bool next = !a->hal_.ble_pager_enabled();
            a->bt_status_ = next ? "Enabling BLE & scanning..." : "Turning BLE off...";
            a->start_ble_toggle_async(next);
            a->show_screen(ScreenId::SettingsDetail, 4, false);
        }, this, 92, 42);
        lv_obj_set_ext_click_area(btog, 8);
        lv_obj_align(btog, LV_ALIGN_RIGHT_MID, 0, 0);

        lv_obj_t* scan_ble = lv_button_create(body);
        lv_obj_set_size(scan_ble, kContentW, 48);
        lv_obj_add_style(scan_ble, &st_btn_solid_, 0);
        lv_obj_set_style_pad_all(scan_ble, 0, 0);
        lv_obj_set_flex_flow(scan_ble, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(scan_ble, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(scan_ble, 10, 0);
        if (font_icon_xs_) s_icon(scan_ble, icons::ICON_REFRESH, font_icon_xs_, sc_paper());
        s_label(scan_ble, bt_busy ? "Scanning..." : "Scan BLE Page Turners", f_sm(), sc_paper());
        lv_obj_add_event_cb(scan_ble, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (a->bt_job_.active.load(std::memory_order_relaxed)) return;
            a->bt_status_ = "Scanning BLE page turners...";
            a->start_ble_scan_async();
            a->show_screen(ScreenId::SettingsDetail, 4, false);
        }, LV_EVENT_CLICKED, this);

        if (!bt_status_.empty()) {
            lv_obj_t* st = s_label(body, bt_status_.c_str(), f_xs(), sc_muted());
            lv_obj_set_width(st, kContentW);
            lv_label_set_long_mode(st, LV_LABEL_LONG_WRAP);
        }

        make_section_hdr(body, "BLE PAGE TURNERS", f_xs(), kContentW);
        if (!ble_on) {
            lv_obj_t* em = lv_obj_create(body);
            lv_obj_set_size(em, kContentW, 100);
            lv_obj_add_style(em, &st_row_, 0);
            lv_obj_clear_flag(em, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_center(s_label(em, "Turn BLE ON or tap Scan to pair a page turner.", f_sm(), sc_muted()));
        } else if (ble_devices_.empty()) {
            lv_obj_t* em = lv_obj_create(body);
            lv_obj_set_size(em, kContentW, 100);
            lv_obj_add_style(em, &st_row_, 0);
            lv_obj_clear_flag(em, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_center(s_label(em,
                                  bt_busy ? "Scanning for nearby BLE page turners..."
                                          : "No page turners found yet. Tap Scan above.",
                                  f_sm(), sc_muted()));
        } else {
            for (size_t i = 0; i < std::min<size_t>(ble_devices_.size(), 5); ++i) {
                const auto& dev = ble_devices_[i];
                const bool active = dev.connected || (!cur_ble.empty() && cur_ble == dev.name);

                lv_obj_t* row = lv_button_create(body);
                lv_obj_set_size(row, kContentW, 76);
                lv_obj_add_style(row, active ? &st_btn_solid_ : &st_row_, 0);
                lv_obj_set_style_border_color(row, sc_ink(), 0);
                lv_obj_set_style_pad_hor(row, 16, 0);
                lv_obj_set_style_pad_ver(row, 0, 0);

                lv_color_t fg = active ? sc_paper() : sc_ink();
                lv_color_t sub = active ? sc_paper() : sc_muted();
                if (font_icon_sm_) lv_obj_align(s_icon(row, icons::ICON_BLUETOOTH, font_icon_sm_, fg), LV_ALIGN_LEFT_MID, 0, 0);
                lv_obj_align(s_label(row, dev.name.c_str(), f_sm(), fg), LV_ALIGN_TOP_LEFT, 40, 10);
                std::string meta = dev.addr + " · " + rssi_quality(dev.rssi) + (dev.paired ? " · Paired" : " · Tap to pair");
                lv_obj_align(s_label(row, meta.c_str(), f_xs(), sub), LV_ALIGN_BOTTOM_LEFT, 40, -10);
                lv_obj_align(s_label(row, active ? "Connected" : "Pair", f_xs(), fg),
                             LV_ALIGN_RIGHT_MID, dev.paired ? -52 : 0, 0);

                if (dev.paired) {
                    lv_obj_t* fb = lv_button_create(row);
                    lv_obj_set_size(fb, 44, 44);
                    lv_obj_align(fb, LV_ALIGN_RIGHT_MID, 0, 0);
                    lv_obj_add_style(fb, &st_row_, 0);
                    lv_obj_set_style_border_color(fb, active ? sc_paper() : sc_ink(), 0);
                    lv_obj_set_style_radius(fb, 22, 0);
                    lv_obj_set_style_pad_all(fb, 0, 0);
                    lv_obj_set_ext_click_area(fb, 10);
                    lv_obj_clear_flag(fb, LV_OBJ_FLAG_GESTURE_BUBBLE);
                    if (font_icon_xs_) lv_obj_center(s_icon(fb, icons::ICON_TRASH, font_icon_xs_, sc_ink()));
                    lv_obj_set_user_data(fb, reinterpret_cast<void*>(i));
                    lv_obj_add_event_cb(fb, [](lv_event_t* e) {
                        lv_event_stop_bubbling(e);
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        if (a->bt_job_.active.load(std::memory_order_relaxed)) return;
                        size_t idx = reinterpret_cast<size_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                        if (idx >= a->ble_devices_.size()) return;
                        auto dev = a->ble_devices_[idx];
                        a->hal_.forget_ble_device(dev.addr);
                        if (a->cfg_.ble_pager_paired_addr == dev.addr) {
                            a->cfg_.ble_pager_paired_addr.clear();
                            a->cfg_.ble_pager_paired_name.clear();
                            a->save_config();
                        }
                        a->ble_devices_.erase(a->ble_devices_.begin() + static_cast<ptrdiff_t>(idx));
                        a->bt_status_ = "Forgot " + dev.name;
                        a->show_screen(ScreenId::SettingsDetail, 4, false);
                    }, LV_EVENT_CLICKED, this);
                }

                lv_obj_set_user_data(row, reinterpret_cast<void*>(i));
                lv_obj_add_event_cb(row, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    if (a->bt_job_.active.load(std::memory_order_relaxed)) return;
                    size_t idx = reinterpret_cast<size_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                    if (idx >= a->ble_devices_.size()) return;
                    auto dev = a->ble_devices_[idx];
                    a->bt_status_ = "Pairing " + dev.name + "...";
                    a->start_ble_connect_async(dev);
                    a->show_screen(ScreenId::SettingsDetail, 4, false);
                }, LV_EVENT_CLICKED, this);
            }
        }
    }
}


}  // namespace avocado

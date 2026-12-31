#include "avocado/ui/avocado_app.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/book_cache.h"
#include "avocado/ui/avocado_ui_helpers.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "avocado/ui/theme/avocado_icons.h"

namespace fs = std::filesystem;

namespace avocado {

void AvocadoApp::process_transfer_start_tick(uint32_t now_ms) {
    if (transfer_start_pending_ && screen_ == ScreenId::Transfer &&
        (transfer_mode_ == 1 || transfer_mode_ == 2)) {
        const uint32_t elapsed = (now_ms >= transfer_start_requested_ms_)
                                     ? (now_ms - transfer_start_requested_ms_)
                                     : 0u;
        if ((elapsed >= 60u && !hal_.epd_busy()) || elapsed >= 2500u) {
            transfer_start_pending_ = false;
            if (transfer_start_job_.worker.joinable()) transfer_start_job_.worker.join();
            const int mode = transfer_mode_;
            const std::string saved_ssid = cfg_.wifi_ssid;
            const std::string saved_pass = cfg_.wifi_pass;
            transfer_start_job_.cancel.store(false, std::memory_order_relaxed);
            transfer_start_job_.done.store(false, std::memory_order_relaxed);
            transfer_start_job_.mode = mode;
            transfer_start_job_.radio_ok = false;
            transfer_start_job_.server_ok = false;
            transfer_start_job_.error.clear();
            transfer_start_job_.active.store(true, std::memory_order_release);
            transfer_start_job_.worker = std::thread([this, mode, saved_ssid, saved_pass]() {
                bool radio_ok = false;
                bool server_ok = false;
                std::string err;
                if (mode == 1) {
                    radio_ok = hal_.set_wifi_hotspot(true, "Avocado-EInk4");
                    if (!radio_ok) {
                        err = "Failed to start Wi-Fi Hotspot (AP). Try Same-Wi-Fi Transfer or USB.";
                    }
                } else {
                    if (!hal_.local_ip().empty()) {
                        radio_ok = true;
                    } else if (!saved_ssid.empty()) {
                        if (!saved_pass.empty()) {
                            radio_ok = hal_.connect_wifi(saved_ssid, saved_pass);
                        } else {
                            radio_ok = hal_.connect_saved_wifi(saved_ssid) ||
                                       hal_.connect_wifi(saved_ssid, "");
                        }
                        if (!radio_ok) {
                            err = "Could not connect to '" + saved_ssid + "'. Check Wi-Fi in Settings.";
                        }
                    } else {
                        hal_.set_wifi_enabled(true);
                        radio_ok = hal_.wifi_enabled();
                        if (!radio_ok) {
                            err = "Could not enable Wi-Fi. Open Wi-Fi Settings to connect.";
                        }
                    }
                }
                if (radio_ok && !transfer_start_job_.cancel.load(std::memory_order_relaxed)) {
                    server_ok = start_web_drop_server();
                    if (!server_ok) {
                        err = "Failed to start local transfer server (port 8080).";
                    }
                }
                transfer_start_job_.radio_ok = radio_ok;
                transfer_start_job_.server_ok = server_ok;
                transfer_start_job_.error = std::move(err);
                transfer_start_job_.done.store(true, std::memory_order_release);
            });
        }
    }

    if (transfer_start_job_.done.load(std::memory_order_acquire) && !hal_.epd_busy()) {
        if (transfer_start_job_.worker.joinable()) transfer_start_job_.worker.join();
        transfer_start_job_.done.store(false, std::memory_order_release);
        transfer_start_job_.active.store(false, std::memory_order_release);
        const bool cancelled = transfer_start_job_.cancel.load(std::memory_order_relaxed);
        if (!cancelled && screen_ == ScreenId::Transfer && transfer_mode_ == transfer_start_job_.mode) {
            if (transfer_start_job_.radio_ok && transfer_start_job_.server_ok) {
                transfer_status_.clear();
            } else if (!transfer_start_job_.error.empty()) {
                transfer_status_ = transfer_start_job_.error;
            }
            last_transfer_ip_poll_ms_ = now_ms;
            refresh_status_bar();
            show_screen(ScreenId::Transfer, -1, false);
        }
    }
}

void AvocadoApp::open_transfer_mode(int mode) {
    if (is_power_saver() && (mode == 1 || mode == 2 || mode == 3)) {
        transfer_mode_ = 0;
        transfer_status_ = "Wireless transfer is disabled in Light Mode. Switch to Full Mode or use USB.";
        show_screen(ScreenId::Transfer, -1, false);
        return;
    }
    const bool keep_usb = (mode == 4 && transfer_mode_ == 4);
    if (!keep_usb) stop_transfer_services();
    transfer_mode_ = mode;
    transfer_status_.clear();
    last_transfer_ip_poll_ms_ = 0;

    if (mode == 1 || mode == 2) {
        // Flush UI-owned stores safely on the UI thread BEFORE starting any background radio/HTTP task.
        flush_pending_saves(true);
        stats_store_.save();
        library_index_.save();
        category_store_.save();
        save_config_now();
        last_web_status_ms_ = 0;
#ifdef AVOCADO_TARGET_ESP32S31
        if (mode == 2 && !hal_.local_ip().empty()) {
            // Wi-Fi already connected -> start HTTP server immediately with zero radio churn
            if (!start_web_drop_server()) {
                transfer_status_ = "Failed to start local transfer server (port 8080).";
            }
        } else {
            // Paint transfer screen first, then bring up Wi-Fi/AP off the UI thread after EPD is idle
            transfer_start_pending_ = true;
            transfer_start_requested_ms_ = last_tick_ms_;
            transfer_status_ = (mode == 1)
                                   ? "Starting Wi-Fi Hotspot (Avocado-EInk4)..."
                                   : "Starting Wi-Fi & local server...";
        }
#else
        bool radio_ok = true;
        if (mode == 1) {
            radio_ok = hal_.set_wifi_hotspot(true, "Avocado-EInk4");
            if (!radio_ok) {
                transfer_status_ = "Failed to start Wi-Fi Hotspot (AP). Try Same-Wi-Fi Transfer or USB.";
            }
        } else {
            hal_.set_wifi_enabled(true);
        }
        if (radio_ok) {
            if (!start_web_drop_server()) {
                transfer_status_ = "Failed to start local transfer server (port 8080).";
            }
        }
#endif
    } else if (mode == 3) {
        gdrive_stack_.clear();
        gdrive_files_.clear();
        gdrive_page_ = 0;
        gdrive_downloading_id_.clear();
        if (cfg_.gdrive_folders.empty() && !cfg_.gdrive_folder_id.empty()) {
            cfg_.add_gdrive_folder("Google Drive", GDriveClient::extract_folder_id(cfg_.gdrive_folder_id));
        }
        if (cfg_.gdrive_folders.size() == 1) {
            gdrive_stack_.push_back(cfg_.gdrive_folders[0]);
            gdrive_refresh_current();
        }
    }
    show_screen(ScreenId::Transfer);
}

void AvocadoApp::render_transfer() {
    if (transfer_mode_ == 1 || transfer_mode_ == 2) {
        const bool is_ap = (transfer_mode_ == 1);
        build_title_bar(root_, is_ap ? "Wi-Fi Hotspot (AP)" : "Same-Wi-Fi Drop", "Live");

        lv_obj_t* box = lv_obj_create(root_);
        lv_obj_set_size(box, ui::kShellContentW, kDisplayHeight - ui::kShellBodyTop - 20);
        lv_obj_align(box, LV_ALIGN_TOP_MID, 0, ui::kShellBodyTop);
        lv_obj_add_style(box, &st_flat_, 0);
        lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(box, 18, 0);

        if (is_ap) {
            ui::label(box, "1. Connect phone/laptop to Wi-Fi: Avocado-EInk4", f_sm(), ui::ink());
            const std::string ap_pass = hal_.hotspot_password();
            if (!ap_pass.empty()) {
                ui::label(box, ("Password (WPA2): " + ap_pass).c_str(), f_sm(), ui::ink());
            }
        } else {
            ui::label(box, "1. Connect phone/laptop to the same Wi-Fi network", f_sm(), ui::ink());
        }

        std::string url;
        std::string host = is_ap ? "192.168.4.1" : hal_.local_ip();
        if (!is_ap) last_transfer_ip_ = host;
        const uint16_t port = web_drop_.is_running() ? web_drop_.port() : 8080;
        if (!host.empty()) {
            url = "http://" + host + (port == 80 ? "/" : (":" + std::to_string(port) + "/"));
        } else {
            url = web_drop_.is_running() ? web_drop_.url() : "http://192.168.4.1/";
        }
        std::string qr_url = url;
        if (web_drop_.is_running() && web_drop_.auth_required() && !web_drop_.auth_token().empty() &&
            qr_url.find("token=") == std::string::npos) {
            qr_url += "?token=" + web_drop_.auth_token();
        }
        if (!transfer_status_.empty()) {
            lv_obj_t* err_l = ui::label(box, transfer_status_.c_str(), f_sm(), ui::ink());
            lv_label_set_long_mode(err_l, LV_LABEL_LONG_WRAP);
            lv_obj_set_width(err_l, ui::kShellContentW - 16);
            lv_obj_set_style_text_align(err_l, LV_TEXT_ALIGN_CENTER, 0);
        }
        const bool starting = transfer_start_pending_ || transfer_start_job_.active.load(std::memory_order_relaxed);
        if (!is_ap && host.empty()) {
            if (starting) {
                ui::label(box, "Connecting to Wi-Fi...", f_sm(), ui::ink());
            } else {
                lv_obj_t* wl = ui::label(box, "Not connected to Wi-Fi yet. Open Wi-Fi Settings to connect.",
                                          f_sm(), ui::ink());
                lv_label_set_long_mode(wl, LV_LABEL_LONG_WRAP);
                lv_obj_set_width(wl, ui::kShellContentW - 16);
                lv_obj_set_style_text_align(wl, LV_TEXT_ALIGN_CENTER, 0);

                lv_obj_t* wbtn = lv_button_create(box);
                lv_obj_add_style(wbtn, &st_btn_, 0);
                ui::label(wbtn, "Open Wi-Fi Settings", f_sm(), ui::ink());
                lv_obj_add_event_cb(wbtn, [](lv_event_t* e) {
                    static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_wifi_settings_from_transfer();
                }, LV_EVENT_CLICKED, this);
            }
        } else if (web_drop_.is_running()) {
            ui::label(box, ("2. Scan QR or open: " + url).c_str(), f_md(), ui::ink());
            if (web_drop_.auth_required() && !web_drop_.auth_token().empty()) {
                ui::label(box, ("Pairing PIN: " + web_drop_.auth_token()).c_str(), f_sm(), ui::muted());
            }
            if (!cfg_.paired_devices.empty()) {
                std::string pnames;
                for (size_t i = 0; i < cfg_.paired_devices.size(); ++i) {
                    if (i > 0) pnames += ", ";
                    pnames += cfg_.paired_devices[i].name;
                }
                lv_obj_t* prow = lv_obj_create(box);
                lv_obj_set_size(prow, ui::kShellContentW, 42);
                lv_obj_add_style(prow, &st_flat_, 0);
                lv_obj_clear_flag(prow, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_set_flex_flow(prow, LV_FLEX_FLOW_ROW);
                lv_obj_set_flex_align(prow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
                lv_obj_set_style_pad_column(prow, 12, 0);
                ui::label(prow, ("Remembered: " + pnames + " (auto-connect)").c_str(), f_xs(), ui::muted());
                lv_obj_t* fbtn = lv_button_create(prow);
                lv_obj_add_style(fbtn, &st_row_, 0);
                lv_obj_set_style_border_color(fbtn, ui::ink(), 0);
                lv_obj_set_style_pad_hor(fbtn, 10, 0);
                lv_obj_set_style_pad_ver(fbtn, 4, 0);
                ui::label(fbtn, "Forget", f_xs(), ui::ink());
                lv_obj_add_event_cb(fbtn, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    {
                        std::lock_guard<std::mutex> lk(a->cfg_snap_mu_);
                        a->companion_cfg_snapshot_.paired_devices.clear();
                        a->companion_forget_pending_ = false;
                        a->web_drop_.set_trusted_tokens({});
                    }
                    {
                        std::lock_guard<std::mutex> ilk(a->incoming_mu_);
                        a->incoming_cfg_.erase(
                            std::remove_if(a->incoming_cfg_.begin(), a->incoming_cfg_.end(),
                                           [](const auto& kv) { return kv.first == "__pair_device__"; }),
                            a->incoming_cfg_.end());
                    }
                    a->cfg_.paired_devices.clear();
                    a->mark_config_dirty();
                    a->save_config_now();
                    a->show_screen(ScreenId::Transfer, -1, false);
                }, LV_EVENT_CLICKED, this);
            }
        }

        // Real scannable QR code rendered via LVGL built-in qrcodegen
        if (web_drop_.is_running() && (is_ap || !host.empty())) {
            lv_obj_t* qr_wrap = lv_obj_create(box);
            lv_obj_set_size(qr_wrap, 288, 288);
            lv_obj_add_style(qr_wrap, &st_btn_, 0);
            lv_obj_clear_flag(qr_wrap, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_t* qr = lv_qrcode_create(qr_wrap);
            lv_qrcode_set_size(qr, 240);
            lv_qrcode_set_quiet_zone(qr, true);
            lv_qrcode_set_dark_color(qr, ui::ink());
            lv_qrcode_set_light_color(qr, ui::paper());
            lv_qrcode_update(qr, qr_url.c_str(), static_cast<uint32_t>(qr_url.size()));
            lv_obj_center(qr);
        }

        char ubuf[96];
        std::snprintf(ubuf, sizeof(ubuf), "Files received this session: %d", web_drop_.upload_count());
        ui::label(box, ubuf, f_sm(), ui::muted());
        ui::label(box, "Also lets you set Google Drive & KoSync from your browser.", f_sm(), ui::muted());
        ui::label(box, "Leaving this screen automatically stops the server & Wi-Fi.", f_sm(), ui::muted());

        lv_obj_t* stop_b = lv_button_create(box);
        lv_obj_set_size(stop_b, ui::kShellContentW, 56);
        lv_obj_set_ext_click_area(stop_b, 8);
        lv_obj_add_style(stop_b, &st_btn_solid_, 0);
        lv_obj_center(ui::label(stop_b, "Stop Transfer & Turn Wi-Fi Off", f_sm(), ui::paper()));
        lv_obj_add_event_cb(stop_b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->stop_transfer_services_async(ScreenId::Transfer);
        }, LV_EVENT_CLICKED, this);
        return;
    }

    if (transfer_mode_ == 3) {
        render_gdrive_transfer();
        return;
    }

    if (transfer_mode_ == 4) {
        const UsbMscState ust = hal_.usb_msc_state();
        const bool usb_connected = (ust == UsbMscState::ConnectedHost);
        const bool usb_on = (usb_connected || ust == UsbMscState::LocalIdle);
        const bool usb_err = (ust == UsbMscState::Error);
        const char* badge = usb_connected ? "USB ON" : (usb_on ? "READY" : (usb_err ? "ERROR" : "OFF"));
        build_title_bar(root_, "USB Drive Mode (MSC)", badge);
        lv_obj_t* box = lv_obj_create(root_);
        lv_obj_set_size(box, ui::kShellContentW, kDisplayHeight - ui::kShellBodyTop - 20);
        lv_obj_align(box, LV_ALIGN_TOP_MID, 0, ui::kShellBodyTop);
        lv_obj_add_style(box, &st_flat_, 0);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(box, 18, 0);

        lv_obj_t* ucard = lv_obj_create(box);
        lv_obj_set_size(ucard, ui::kShellContentW, 240);
        lv_obj_add_style(ucard, &st_card_, 0);
        lv_obj_clear_flag(ucard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(ucard, 24, 0);
        lv_obj_set_flex_flow(ucard, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(ucard, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(ucard, 12, 0);
        if (font_icon_lg_) ui::icon(ucard, icons::ICON_HARD_DRIVE, font_icon_lg_, ui::ink());
        const char* u_title = usb_connected ? "Connected to Computer"
                              : (usb_on ? "USB Drive Ready"
                                        : (usb_err ? "USB Drive Failed" : "USB Drive Mode Ready"));
        const char* u_desc = usb_connected
                                 ? "Copy EPUB/TXT/MP3/TTF/Dict files directly to microSD.\nEject safely on your computer when done."
                                 : (usb_on
                                        ? "Plug a USB-C data cable into your computer\nto mount the microSD card as a drive."
                                        : (usb_err
                                               ? "Could not start USB Drive Mode.\nCheck microSD card and USB-C data cable."
                                               : "Connect a USB-C data cable and turn ON below\nto mount the microSD card on your computer."));
        ui::label(ucard, u_title, f_lg(), ui::ink());
        lv_obj_t* st_l = ui::label(ucard, u_desc, f_sm(), ui::muted());
        lv_label_set_long_mode(st_l, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(st_l, ui::kShellContentW - 56);
        lv_obj_set_style_text_align(st_l, LV_TEXT_ALIGN_CENTER, 0);

        lv_obj_t* tbtn = lv_button_create(box);
        lv_obj_set_size(tbtn, ui::kShellContentW, 64);
        lv_obj_add_style(tbtn, usb_on ? &st_btn_ : &st_btn_solid_, 0);
        lv_obj_center(ui::label(tbtn, usb_on ? "Eject USB Drive & Re-Scan Books" : "Turn ON USB Drive Mode",
                                 f_md(), usb_on ? ui::ink() : ui::paper()));
        lv_obj_add_event_cb(tbtn, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            bool next = (a->hal_.usb_msc_state() == UsbMscState::Off || a->hal_.usb_msc_state() == UsbMscState::Error);
            if (next) {
                a->enable_usb_msc(true);
                a->show_screen(ScreenId::Transfer);
            } else {
                a->eject_usb_msc_async(ScreenId::Transfer);
            }
        }, LV_EVENT_CLICKED, this);

        std::string info_txt =
            "Target folders on USB drive:\n"
            "  /books/       EPUB & TXT books\n"
            "  /music/       MP3 audiobooks & music\n"
            "  /fonts/       Custom TTF / OTF fonts\n"
            "  /dict/        Offline StarDict packs\n"
            "  /wallpapers/  Sleep screen images\n\n"
            "SD path: " + hal_.sd_root();
        lv_obj_t* m = ui::label(box, info_txt.c_str(), f_sm(), ui::muted());
        lv_label_set_long_mode(m, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(m, ui::kShellContentW - 8);
        if (!storage_status_.empty()) ui::label(box, storage_status_.c_str(), f_xs(), ui::ink());
        return;
    }

    build_title_bar(root_, "File Transfer", is_power_saver() ? "USB Only" : "4 methods");

    lv_obj_t* box = lv_obj_create(root_);
    lv_obj_set_size(box, ui::kShellContentW, kDisplayHeight - ui::kShellBodyTop - 20);
    lv_obj_align(box, LV_ALIGN_TOP_MID, 0, ui::kShellBodyTop);
    lv_obj_add_style(box, &st_flat_, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(box, 14, 0);

    if (is_power_saver()) {
        lv_obj_t* lban = lv_obj_create(box);
        lv_obj_set_size(lban, ui::kShellContentW, 74);
        lv_obj_add_style(lban, &st_row_, 0);
        lv_obj_set_style_border_color(lban, ui::ink(), 0);
        lv_obj_set_style_pad_hor(lban, 16, 0);
        lv_obj_set_style_pad_ver(lban, 0, 0);
        lv_obj_clear_flag(lban, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(ui::label(lban, "Light Mode: Wireless OFF", f_sm(), ui::ink()), LV_ALIGN_TOP_LEFT, 0, 12);
        lv_obj_align(ui::label(lban, "USB Disk works offline · Switch for Wi-Fi", f_xs(), ui::muted()),
                     LV_ALIGN_BOTTOM_LEFT, 0, -10);
        lv_obj_t* fmb = lv_button_create(lban);
        lv_obj_set_size(fmb, 134, 42);
        lv_obj_align(fmb, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_style(fmb, &st_btn_solid_, 0);
        lv_obj_set_style_pad_all(fmb, 0, 0);
        lv_obj_center(ui::label(fmb, "Full Mode", f_xs(), ui::paper()));
        lv_obj_add_event_cb(fmb, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->set_power_mode(CpuPowerMode::Normal);
            a->show_screen(ScreenId::Transfer, -1, false);
        }, LV_EVENT_CLICKED, this);
    }

    struct Mode { const char* icon; const char* title; const char* desc; int id; bool wireless; };
    const Mode modes[] = {
        {icons::ICON_RADIO, "Wi-Fi Hotspot (AP Mode)", "Creates Avocado-EInk4 hotspot + QR code", 1, true},
        {icons::ICON_WIFI, "Same-Wi-Fi Transfer (LAN)", "Live browser drag-and-drop over local Wi-Fi", 2, true},
        {icons::ICON_CLOUD, "Google Drive Cloud", "Browse & download from your Drive folder", 3, true},
        {icons::ICON_HARD_DRIVE, "USB Disk Mode (MSC)", "Exposes microSD directly over USB-C (offline)", 4, false},
    };
    const int card_h = is_power_saver() ? 132 : 148;
    for (const auto& m : modes) {
        const bool locked = is_power_saver() && m.wireless;
        lv_obj_t* c = lv_button_create(box);
        lv_obj_set_size(c, ui::kShellContentW, card_h);
        lv_obj_add_style(c, &st_card_, 0);
        if (locked) {
            lv_obj_set_style_bg_color(c, lv_color_hex(0xE8E8E8), 0);
            lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(c, 1, 0);
            lv_obj_set_style_border_color(c, lv_color_hex(0xB8B8B8), 0);
            lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_set_style_border_color(c, ui::ink(), 0);
        }
        lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(c, 20, 0);
        const lv_color_t fg = locked ? lv_color_hex(0x888888) : ui::ink();
        const lv_color_t sfg = locked ? lv_color_hex(0x969696) : ui::muted();
        if (font_icon_lg_) lv_obj_align(ui::icon(c, m.icon, font_icon_lg_, fg), LV_ALIGN_TOP_LEFT, 0, 0);
        lv_obj_align(ui::label(c, m.title, f_md(), fg), LV_ALIGN_TOP_LEFT, 48, 2);
        lv_obj_t* d = ui::label(c, locked ? "Disabled in Light Mode — tap Full Mode above" : m.desc, f_sm(), sfg);
        lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(d, ui::kShellContentW - 96);
        lv_obj_align(d, LV_ALIGN_BOTTOM_LEFT, 48, 0);
        if (!locked && font_icon_sm_) {
            lv_obj_align(ui::icon(c, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, ui::muted()), LV_ALIGN_RIGHT_MID, 0, 0);
        }

        if (!locked) {
            lv_obj_set_user_data(c, reinterpret_cast<void*>(static_cast<uintptr_t>(m.id)));
            lv_obj_add_event_cb(c, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int mid = static_cast<int>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->open_transfer_mode(mid);
            }, LV_EVENT_CLICKED, this);
        }
    }
}


}  // namespace avocado

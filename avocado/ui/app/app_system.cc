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

bool AvocadoApp::enable_usb_msc(bool on) {
    if (on) {
        flush_pending_saves(true);
        save_current_progress();
        stats_store_.save();
        save_config_now();
        // Close EVERY open /sdcard file handle (including LVGL FreeType UI/icon fonts & PageRenderer FT_Faces)
        // so CloudZao's SdAccessTransition sees s_pending == 0 and succeeds immediately!
        release_all_sd_handles();
        bool ok = hal_.set_usb_msc_enabled(true);
        last_usb_msc_state_ = hal_.usb_msc_state();
        if (ok && last_usb_msc_state_ == UsbMscState::ConnectedHost) {
            storage_status_ = "USB Drive connected to computer. Copy files, then eject.";
            refresh_status_bar();
        } else if (ok && last_usb_msc_state_ == UsbMscState::LocalIdle) {
            storage_status_ = "USB Drive ready. Connect USB-C data cable to your computer.";
            refresh_status_bar();
        } else {
            // Enable failed — restore fonts & dictionary so normal UI works seamlessly
            reload_icon_fonts();
            reload_ui_fonts();
            dict_attempted_ = false;
            storage_status_ = "USB Drive Mode failed. Check microSD card & USB-C cable.";
        }
        return ok;
    } else {
        hal_.set_usb_msc_enabled(false);
        last_usb_msc_state_ = hal_.usb_msc_state();
        invalidate_font_path_cache();
        reload_icon_fonts();
        reload_ui_fonts();
        dict_attempted_ = false;
        library_cache_valid_ = false;
        wallpapers_cache_valid_ = false;
        progress_store_.invalidate_cache();
        progress_store_.preload_dir();
        refresh_library_cache(true);
        category_store_.load(true);
        cached_audio_count_ = paths_.list_audiobooks().size();
        audio_cache_valid_ = false;
        storage_stats_valid_ = false;
        queue_uncached_media_precache();
        size_t queued = precache_jobs_.size();
        storage_status_ = queued > 0
                              ? ("USB ejected. Caching " + std::to_string(queued) + " new cover(s) in background.")
                              : "USB Drive ejected. Library & cache up to date.";
        return true;
    }
}

void AvocadoApp::eject_usb_msc_async(ScreenId return_screen, int return_detail) {
    show_loading_screen(icons::ICON_HARD_DRIVE, "Ejecting USB Drive…",
                        "Remounting SD card & scanning library",
                        [this, return_screen, return_detail]() {
                            enable_usb_msc(false);
                            show_screen(return_screen, return_detail, false);
                        });
}

void AvocadoApp::load_battery_health_state() {
    std::string raw;
    if (!read_file_str(paths_.settings_dir() + "/battery_health.csv", raw)) return;
    std::string last;
    for_each_line(raw, [&](const std::string& line) {
        if (!line.empty() && line[0] != '#' && line.find(',') != std::string::npos) {
            last = line;
        }
    });
    auto comma = last.rfind(',');
    if (comma != std::string::npos) {
        bat_sw_cycles_x100_ = static_cast<uint32_t>(std::strtoul(last.c_str() + comma + 1, nullptr, 10));
    }
}

void AvocadoApp::log_battery_health_event(const BatteryState& b, const char* event_name) {
    if (is_usb_msc_active()) return;
    const std::string csv_path = paths_.settings_dir() + "/battery_health.csv";
    std::error_code ec;
    fs::create_directories(paths_.settings_dir(), ec);
    const bool need_hdr = !fs::exists(csv_path, ec);
    const auto t = hal_.get_time();
    StrBuf sb;
    if (need_hdr) {
        sb.add("# timestamp,event,soc_pct,mv,full_mah,design_mah,soh_pct,hw_cycles,sw_cycles_x100\n");
    }
    sb.fmt("%04d-%02d-%02d %02d:%02d,%s,%d,%u,%u,%u,%d,%u,%u\n",
           t.year, t.month, t.day, t.hour, t.minute,
           event_name ? event_name : "log",
           static_cast<int>(b.percent), static_cast<unsigned>(b.millivolts),
           static_cast<unsigned>(b.full_mah), static_cast<unsigned>(b.design_mah),
           static_cast<int>(b.soh_pct), static_cast<unsigned>(b.cycle_count),
           static_cast<unsigned>(bat_sw_cycles_x100_));
    (void)write_file_str(csv_path, sb.str(), true);
}

bool AvocadoApp::ensure_wifi_connected_brief(bool& turned_on_out) {
    turned_on_out = false;
    if (!hal_.wifi_enabled()) {
        hal_.set_wifi_enabled(true);
        turned_on_out = true;
    }
#ifdef AVOCADO_TARGET_ESP32S31
    uint32_t waited = 0;
    while (hal_.local_ip().empty() && waited < 8000u) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        waited += 250u;
    }
    return !hal_.local_ip().empty();
#else
    return true;
#endif
}

void AvocadoApp::run_scheduled_rtc_sync() {
    // Silent low-power daily sync: display stays FROZEN (0 flashes!)
    hal_.log("rtc_sync", "Scheduled daily RTC wake -> brief Wi-Fi NTP + KoSync");
    if (sleep_sd_parked_) {
        hal_.restore_sd_after_sleep();
        sleep_sd_parked_ = false;
    }
    if (!is_power_saver()) {
        bool turned_on = false;
        if (ensure_wifi_connected_brief(turned_on)) {
            if (hal_.sync_time_ntp()) {
                stats_store_.reconcile_clock_shift(hal_.get_time(), true);
            }
            if (cfg_.kosync_enabled && !cfg_.kosync_user.empty() && !cfg_.current_book_path.empty()) {
                KoSyncProgress kp;
                kp.document_hash = cfg_.kosync_match_filename
                                       ? KoSyncClient::document_filename_md5(cfg_.current_book_path)
                                       : KoSyncClient::document_partial_md5(cfg_.current_book_path);
                kp.percentage = static_cast<float>(cfg_.current_book_progress) / 100.0f;
                kp.progress_xpath = "ch" + std::to_string(book_prog_.chapter_idx) + "p" + std::to_string(book_prog_.page_idx);
                KoSyncClient::push_progress(hal_, cfg_.kosync_url, cfg_.kosync_user, cfg_.kosync_pass, kp);
            }
        }
        if (turned_on) hal_.set_wifi_enabled(false);
    }
    if (cfg_.scheduled_sync_enabled) {
        hal_.set_rtc_sync_alarm(true, cfg_.scheduled_sync_hour, cfg_.scheduled_sync_min);
    }
    save_config_now();
    release_all_sd_handles();
    if (hal_.park_sd_for_sleep()) {
        sleep_sd_parked_ = true;
    }
}

void AvocadoApp::adjust_frontlight(uint8_t channel, uint8_t code) {
    auto fl = hal_.get_frontlight();
    if (channel == 0) {
        if (code == 2) {
            if (fl.enabled && fl.brightness > 0) {
                prev_brightness_ = fl.brightness;
                fl.enabled = false;
            } else {
                fl.enabled = true;
                fl.brightness = (prev_brightness_ > 0) ? prev_brightness_ : 35;
            }
        } else {
            int v = fl.enabled ? fl.brightness : 0;
            v = (code == 0) ? std::max(0, v - 5)
                            : (code == 1 ? std::min(100, v + 5) : (static_cast<int>(code) - 10) * 10);
            fl.brightness = static_cast<uint8_t>(std::clamp(v, 0, 100));
            fl.enabled = (fl.brightness > 0);
            if (fl.brightness > 0) prev_brightness_ = fl.brightness;
        }
    } else if (channel == 1) {
        if (code == 2) {
            fl.warmth = (fl.warmth >= 50) ? 0 : 100;
        } else {
            int v = fl.warmth;
            v = (code == 0) ? std::max(0, v - 10)
                            : (code == 1 ? std::min(100, v + 10) : (static_cast<int>(code) - 10) * 10);
            fl.warmth = static_cast<uint8_t>(std::clamp(v, 0, 100));
        }
    }
    fl_idle_dimmed_ = false;
    cfg_.frontlight = fl;
    hal_.set_frontlight(fl);
    mark_config_dirty();
}

void AvocadoApp::trigger_screenshot() {
    if (is_usb_msc_active()) return;
    std::error_code ec;
    const std::string dir = hal_.sd_root() + "/screenshots";
    fs::create_directories(dir, ec);
    const auto t = hal_.get_time();
    char fname[64];
    std::snprintf(fname, sizeof(fname), "SHOT_%04d%02d%02d_%02d%02d%02d.bmp",
                  t.year, t.month, t.day, t.hour, t.minute, t.second);
    const std::string full = dir + "/" + fname;
    if (hal_.capture_screenshot_bmp(full)) {
        haptic(HapticEvent::Confirm);
        if (vol_toast_) { lv_obj_delete(vol_toast_); vol_toast_ = nullptr; }
        vol_toast_ = lv_obj_create(lv_layer_top());
        lv_obj_set_size(vol_toast_, 260, 48);
        lv_obj_align(vol_toast_, LV_ALIGN_TOP_MID, 0, ui::kShellStatusH + 14);
        lv_obj_add_style(vol_toast_, &st_btn_solid_, 0);
        lv_obj_set_style_radius(vol_toast_, 24, 0);
        lv_obj_set_style_pad_all(vol_toast_, 0, 0);
        lv_obj_clear_flag(vol_toast_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_center(ui::label(vol_toast_, "Screenshot saved", f_sm(), ui::paper()));
        vol_toast_hide_ms_ = last_tick_ms_ + 1800u;
    }
}


}  // namespace avocado

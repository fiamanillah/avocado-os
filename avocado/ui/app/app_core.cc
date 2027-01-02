#include "avocado/ui/avocado_app.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/book_cache.h"
#include "avocado/ui/apps/plugin_lvgl_host.h"
#include "avocado/ui/avocado_ui_helpers.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "avocado/ui/theme/avocado_icons.h"

namespace fs = std::filesystem;

namespace avocado {

AvocadoApp::AvocadoApp(Hal& hal)
    : hal_(hal),
      paths_(hal.sd_root()),
      stats_store_(paths_.settings_dir()),
      progress_store_(paths_.settings_dir()),
#ifdef AVOCADO_TARGET_ESP32S31
      cover_cache_(hal.sd_root() + "/metalio/e-ink/temp/books/cache", 48),
#else
      cover_cache_(hal.sd_root() + "/metalio/e-ink/temp/books/cache", 18),
#endif
      library_index_(hal.sd_root() + "/metalio/e-ink/temp/books/library_index.tsv"),
      category_store_(paths_.settings_dir()),
      vocab_store_(paths_.settings_dir()),
      audio_player_(hal, paths_.settings_dir()),
      recorder_(hal) {}

uint32_t AvocadoApp::app_now_ms() const {
    const uint32_t hw_ms = hal_.monotonic_ms();
    return (hw_ms != 0) ? hw_ms : lv_tick_get();
}

void AvocadoApp::wait_wifi_off_worker() {
    if (wifi_off_worker_.joinable()) {
        wifi_off_worker_.join();
    }
    wifi_off_busy_.store(false, std::memory_order_release);
}

void AvocadoApp::request_wifi_off_async() {
    if (!hal_.wifi_enabled()) return;
    if (wifi_off_busy_.exchange(true, std::memory_order_acq_rel)) return;
    if (wifi_off_worker_.joinable()) {
        wifi_off_worker_.join();
    }
    wifi_off_worker_ = std::thread([this]() {
        if (hal_.wifi_enabled()) {
            hal_.set_wifi_enabled(false);
        }
        wifi_off_done_.store(true, std::memory_order_release);
        wifi_off_busy_.store(false, std::memory_order_release);
    });
}

void AvocadoApp::log_event(const char* tag, const std::string& msg) {
    hal_.log(tag, msg);
    diag_.log_auto(tag, msg, last_tick_ms_ / 1000u);
}

void AvocadoApp::notify_user_activity(uint32_t now_ms) {
    last_activity_ms_ = now_ms;
    if (screen_ == ScreenId::Reader) reader_last_turn_ms_ = now_ms;
    if (fl_idle_dimmed_ && screen_ != ScreenId::Sleep) {
        fl_idle_dimmed_ = false;
        if (cfg_.frontlight.enabled && cfg_.frontlight.brightness > 0) {
            hal_.set_frontlight(cfg_.frontlight);
        }
    }
}

void AvocadoApp::set_power_mode(CpuPowerMode mode) {
    cfg_.cpu_mode = mode;
    hal_.set_cpu_power_mode(mode);
    if (mode == CpuPowerMode::PowerSaving) {
        // Light Mode: keep full active rendering speed, genuinely disable wireless & sync features
        cfg_.epd_rail_autocut = true;
        hal_.set_epd_rail_autocut(true);
        if (web_drop_.is_running()) {
            web_drop_.stop();
            if (transfer_mode_ == 1 || transfer_mode_ == 2) transfer_mode_ = 0;
        }
        if (hal_.wifi_enabled()) {
            if (hal_.epd_busy()) pending_wifi_off_ = true;
            else request_wifi_off_async();
        }
        if (hal_.ble_pager_enabled()) {
            hal_.set_ble_pager_enabled(false);
        }
        if (hal_.bt_audio_mode() == BtAudioMode::HeadphonesTx) {
            hal_.set_bt_audio_mode(audio_player_.state().playing ? BtAudioMode::Speaker : BtAudioMode::Off);
        }
        reader_auto_turn_active_ = false;
        log_event("power", "Switched to Light Mode (Full UI speed; Wi-Fi, BT/BLE & Sync disabled)");
    } else {
        log_event("power", "Switched to Full Mode (All radios, sync & wireless transfer enabled)");
    }
    sync_accel_power();
    mark_config_dirty();
    refresh_status_bar();
}

void AvocadoApp::flush_pending_haptic() {
    if (pending_haptic_ >= 0) {
        const auto ev = static_cast<HapticEvent>(pending_haptic_);
        const auto src = pending_haptic_source_;
        pending_haptic_ = -1;
        pending_haptic_source_ = HapticSource::Button;
        haptic(ev, src);
    }
}

void AvocadoApp::haptic(HapticEvent ev, HapticSource src) {
    if (cfg_.haptic_strength == 0) return;
    if (src == HapticSource::Button && !cfg_.button_haptics_enabled) return;
    if (src == HapticSource::Touch && !cfg_.touch_haptics_enabled) return;
    if (src == HapticSource::Any && !cfg_.button_haptics_enabled && !cfg_.touch_haptics_enabled) return;
    if (src == HapticSource::Touch && ev == HapticEvent::Tap) {
        if (last_tick_ms_ != 0 && last_touch_tap_haptic_ms_ != 0 &&
            (last_tick_ms_ - last_touch_tap_haptic_ms_) < 55u) {
            return;
        }
        last_touch_tap_haptic_ms_ = last_tick_ms_;
    }
    const uint8_t s = std::clamp<uint8_t>(cfg_.haptic_strength, 1, 3);
    // Screen clicks use lighter level (35ms on Soft/Med, 50ms on Strong) for crisp, smooth taps;
    // hardware buttons keep full calibrated levels (35/50/70ms + boosted LongPress/Confirm).
    if (src == HapticSource::Touch) {
        switch (ev) {
            case HapticEvent::Tap:
                hal_.trigger_haptic_level(s > 1 ? static_cast<uint8_t>(s - 1) : 1);
                break;
            case HapticEvent::PageTurn:
            case HapticEvent::LongPress:
            case HapticEvent::Confirm:
                hal_.trigger_haptic_level(s);
                break;
        }
        return;
    }
    switch (ev) {
        case HapticEvent::Tap:       hal_.trigger_haptic_level(s); break;
        case HapticEvent::PageTurn:  hal_.trigger_haptic_level(s); break;
        case HapticEvent::LongPress: hal_.trigger_haptic_level(static_cast<uint8_t>(std::min<int>(3, s + 1))); break;
        case HapticEvent::Confirm:   hal_.trigger_haptic_level(static_cast<uint8_t>(std::min<int>(3, s + 1))); break;
    }
}

void AvocadoApp::sync_accel_power() {
    // SC7A20H is powered strictly while reading when Tilt Page-Turn is enabled in Full Mode,
    // or at low rate (200 ms) while awake when Face-Down Auto-Sleep is enabled.
    // Pedometer / speedometer alerts are never enabled.
    const bool want_accel = (screen_ == ScreenId::Reader && cfg_.shake_to_turn && !is_power_saver());
    hal_.set_accel_mode(want_accel ? AccelMode::TiltPageTurn : AccelMode::Off);
    const bool want_face_down =
        cfg_.face_down_sleep && screen_ != ScreenId::Boot && screen_ != ScreenId::Sleep && !is_usb_msc_active();
    hal_.set_face_down_sleep(want_face_down);
}

uint64_t AvocadoApp::rtc_epoch_sec() const {
    const auto t = hal_.get_time();
    const int64_t days = ReadingStatsStore::date_to_serial(t.year, t.month, t.day);
    const int64_t local_sec = days * 86400ll +
                              static_cast<int64_t>(t.hour) * 3600ll +
                              static_cast<int64_t>(t.minute) * 60ll +
                              static_cast<int64_t>(t.second);
    const int64_t utc_sec = local_sec - static_cast<int64_t>(cfg_.timezone_offset_hours) * 3600ll;
    return utc_sec > 0 ? static_cast<uint64_t>(utc_sec) : 0ull;
}

void AvocadoApp::sync_companion_cfg_snapshot() {
    std::lock_guard<std::mutex> lk(cfg_snap_mu_);
    std::vector<PairedDeviceEntry> pending_paired;
    if (!companion_forget_pending_) {
        for (const auto& pd : companion_cfg_snapshot_.paired_devices) {
            bool known = false;
            for (const auto& c : cfg_.paired_devices) {
                if (!pd.token.empty() && c.token == pd.token) {
                    known = true;
                    break;
                }
            }
            if (!known) pending_paired.push_back(pd);
        }
    }
    companion_cfg_snapshot_ = cfg_;
    if (companion_forget_pending_) {
        companion_cfg_snapshot_.paired_devices.clear();
    } else {
        for (const auto& pd : pending_paired) {
            companion_cfg_snapshot_.add_paired_device(pd.id, pd.name, pd.token);
        }
    }
}

void AvocadoApp::save_config() {
    mark_config_dirty();
}

void AvocadoApp::save_config_now() {
    sync_companion_cfg_snapshot();
    if (is_usb_msc_active()) {
        config_dirty_ = true;
        return;
    }
    config_dirty_ = false;
    save_device_config(paths_.settings_dir(), cfg_);
    if (keys_dirty_) {
        keys_dirty_ = false;
        keys_.save(paths_.settings_dir());
    }
}

void AvocadoApp::finish_wake_from_sleep(bool restore_frontlight) {
    ScopedCpuWorkBoost cpu_boost(hal_);
    sleep_entered_ms_ = 0;
    const bool was_sd_parked = sleep_sd_parked_;
    if (sleep_hw_entered_ || sleep_sd_parked_) {
        hal_.exit_sleep();
        sleep_hw_entered_ = false;
    }
    if (was_sd_parked) {
        sleep_sd_parked_ = false;
        reload_icon_fonts();
        reload_ui_fonts();
        dict_attempted_ = false;
    }
    sd_park_retry_ms_ = 0;
    sd_park_fail_streak_ = 0;
    sleep_resume_book_path_.clear();
    sleep_is_preview_ = false;
    sleep_is_poweroff_ = false;
    poweroff_pending_ = false;
    hal_.set_preserve_sleep_on_poweroff(false);
    sleep_hw_enter_pending_ = false;
    fl_idle_dimmed_ = false;
    face_down_since_ms_ = 0;
    last_face_down_poll_ms_ = 0;
    last_bat_poll_ms_ = 0;
    if (sleep_restore_bt_tx_) {
        sleep_restore_bt_tx_ = false;
        if (!audio_player_.state().playing && hal_.bt_audio_mode() == BtAudioMode::Off) {
            hal_.set_bt_audio_mode(BtAudioMode::HeadphonesTx);
        }
    }
    if (restore_frontlight) {
        hal_.set_frontlight(cfg_.frontlight);
    }
}

void AvocadoApp::begin_power_off() {
    if (poweroff_pending_) return;
    recorder_.stop_all();
    if (hal_.usb_msc_state() != UsbMscState::Off) enable_usb_msc(false);
    if (!sleep_sd_parked_) {
        flush_pending_saves(true);
    } else {
        // Remount SD + fonts so the power-off wallpaper & message render cleanly before cutting power.
        hal_.exit_sleep();
        sleep_hw_entered_ = false;
        sleep_sd_parked_ = false;
        hal_.set_display_frozen(false);
        detach_all_ui_for_font_swap();
        reload_icon_fonts();
        reload_ui_fonts();
    }
    sleep_is_poweroff_ = true;
    sleep_is_preview_ = false;
    sleep_hw_enter_pending_ = false;
    hal_.set_preserve_sleep_on_poweroff(true);
    keyboard_.close();
    close_quickbar(false);
    close_reader_modal(false);
    show_screen(ScreenId::Sleep, -1, /*record_history=*/false);
    poweroff_pending_ = true;
    poweroff_requested_ms_ = last_tick_ms_;
}

void AvocadoApp::mark_config_dirty() {
    sync_companion_cfg_snapshot();
    config_dirty_ = true;
    config_dirty_ms_ = last_tick_ms_;
}

void AvocadoApp::mark_progress_dirty() {
    progress_dirty_ = true;
    progress_dirty_ms_ = last_tick_ms_;
}

void AvocadoApp::flush_pending_saves(bool force) {
    if (is_usb_msc_active()) return;
    if (!force && hal_.epd_busy()) return;
    if (force && reader_active_ms_ >= 1000u) {
        const uint32_t secs = (reader_active_ms_ + 500u) / 1000u;
        reader_active_ms_ = 0;
        if (!stats_store_.is_dirty()) stats_dirty_ms_ = last_tick_ms_;
        stats_store_.record_seconds(hal_.get_time(), secs);
        cfg_.reading_minutes_today = stats_store_.summarize(hal_.get_time(), cfg_.daily_goal_min).today_minutes;
        if (book_.is_open()) {
            book_prog_.reading_seconds += secs;
            if (!progress_dirty_) progress_dirty_ms_ = last_tick_ms_;
            progress_dirty_ = true;
        }
    }
    if (progress_dirty_ &&
        (force || static_cast<int32_t>(last_tick_ms_ - progress_dirty_ms_) >= 1500)) {
        save_current_progress();
    }
    if ((config_dirty_ || keys_dirty_) &&
        (force || static_cast<int32_t>(last_tick_ms_ - config_dirty_ms_) >= 800)) {
        save_config_now();
    }
    if (vocab_dirty_ &&
        (force || static_cast<int32_t>(last_tick_ms_ - vocab_dirty_ms_) >= 1500)) {
        vocab_dirty_ = false;
        vocab_dirty_ms_ = 0;
        vocab_store_.save();
    }
    if (stats_store_.is_dirty() &&
        (force || static_cast<int32_t>(last_tick_ms_ - stats_dirty_ms_) >= 5000)) {
        std::unique_lock<std::mutex> clk(companion_mu_, std::defer_lock);
        if (force) clk.lock();
        else (void)clk.try_lock();
        if (clk.owns_lock()) {
            if (stats_store_.save()) {
                stats_dirty_ms_ = 0;
            } else {
                stats_dirty_ms_ = last_tick_ms_;  // Back off 5 s on transient SD error
            }
        }
    }
    if (clippings_dirty_ &&
        (force || static_cast<int32_t>(last_tick_ms_ - clippings_dirty_ms_) >= 1500)) {
        std::unique_lock<std::mutex> clk(companion_mu_, std::defer_lock);
        if (force) clk.lock();
        else (void)clk.try_lock();
        if (clk.owns_lock()) {
            clippings_dirty_ = false;
            clippings_dirty_ms_ = 0;
            progress_store_.sync_book_clippings_files(hal_.sd_root(),
                                                      book_.is_open() ? book_.meta().path : std::string(),
                                                      book_prog_);
        }
    }
    if (my_clippings_dirty_.load(std::memory_order_acquire) &&
        (force || (last_tick_ms_ >= last_http_burst_ms_ && (last_tick_ms_ - last_http_burst_ms_) >= 1500u &&
                   static_cast<int32_t>(last_tick_ms_ - my_clippings_dirty_ms_.load(std::memory_order_relaxed)) >= 1500))) {
        std::unique_lock<std::mutex> clk(companion_mu_, std::defer_lock);
        if (force) clk.lock();
        else (void)clk.try_lock();
        if (clk.owns_lock()) {
            my_clippings_dirty_.store(false, std::memory_order_release);
            progress_store_.export_my_clippings(hal_.sd_root() + "/My Clippings.txt");
        }
    }
}

void AvocadoApp::init() {
    paths_.ensure_directories();
    diag_.init(paths_.settings_dir(), true);
    boot_session_id_ = static_cast<uint32_t>(std::hash<std::string>{}(WebDropServer::mint_device_token())) | 1u;
    load_device_config(paths_.settings_dir(), cfg_);
    // Configure timezone BEFORE converting any legacy-local RTC registers, and load reading stats safely.
    hal_.set_timezone_offset(cfg_.timezone_offset_hours);
    hal_.set_ntp_auto_sync(cfg_.ntp_auto_sync);
    keys_.load(paths_.settings_dir());
    sync_key_binding_masks();
    stats_store_.load();
    stats_store_.reconcile_clock_shift(hal_.get_time(), hal_.time_is_trusted());
    cfg_.reading_minutes_today = stats_store_.summarize(hal_.get_time(), cfg_.daily_goal_min).today_minutes;
    hal_.set_frontlight(cfg_.frontlight);
    hal_.set_refresh_mode(cfg_.refresh_mode);
    hal_.set_vcom_auto_mode(cfg_.vcom_auto);
    if (!cfg_.vcom_auto) {
        hal_.set_vcom_mv(cfg_.vcom_mv);
    } else {
        int16_t fmv = hal_.get_factory_vcom_mv();
        hal_.set_vcom_mv(fmv);
        cfg_.vcom_mv = hal_.get_vcom_mv();
    }
    hal_.set_epd_rail_autocut(cfg_.epd_rail_autocut);
    // Reconcile legacy configs where aa_scope and anti_aliasing disagreed (e.g. v0.8.26 default 0 + false -> 1 + false).
    cfg_.aa_scope = std::min<uint8_t>(cfg_.aa_scope, 3);
    if ((cfg_.aa_scope == 0 || cfg_.aa_scope == 2) != cfg_.anti_aliasing) {
        const bool ui_on = (cfg_.aa_scope == 0 || cfg_.aa_scope == 1);
        cfg_.aa_scope = cfg_.anti_aliasing ? (ui_on ? 0 : 2) : (ui_on ? 1 : 3);
    }
    hal_.set_reader_aa_mode(reader_aa_enabled());
    sync_glyph_aa_mode();
    sync_companion_cfg_snapshot();
    hal_.set_full_refresh_interval(cfg_.full_refresh_interval);
    hal_.set_preserve_sleep_on_poweroff(cfg_.sleep_style == 0 || cfg_.sleep_style == 1);
    hal_.set_cpu_power_mode(cfg_.cpu_mode);
    hal_.set_charge_limit_ma(cfg_.charge_limit_ma);
    reader_orient_ = 0;
    hal_.set_display_orient(0);
    hal_.set_orientation_auto(false);
    hal_.set_rtc_sync_alarm(cfg_.scheduled_sync_enabled, cfg_.scheduled_sync_hour, cfg_.scheduled_sync_min);
    hal_.set_audio_volume(cfg_.audio_volume);
    vocab_store_.load();
    load_battery_health_state();
    cover_cache_.set_contrast_level(cfg_.image_contrast);
    log_event("boot", std::string("Avocado OS init (") +
                          (is_power_saver() ? "Light Mode" : "Full Mode") + ")");
    if (diag_.has_crash_report()) {
        hal_.log("crash", "Previous crash_report.txt found in /settings/crash_report.txt");
    }
    init_styles();
    load_fonts();
    configure_page_renderer();

    // Lazy-load offline StarDict dictionary on first lookup / Dictionary open for faster cold boot
    dict_attempted_ = false;

    // Fast cold-boot index load; start async probe AFTER resolving hero metadata cleanly
    category_store_.load();
    progress_store_.preload_dir();
    refresh_library_cache(false);
    cached_audio_count_ = paths_.list_audiobooks().size();

    // Ensure Home hero points to an existing book BEFORE starting background probe thread
    std::error_code ec;
    if (cfg_.current_book_path.empty() || !fs::exists(cfg_.current_book_path, ec)) {
        if (!cached_library_books_.empty()) {
            BookMeta meta;
            {
                std::lock_guard<std::mutex> clk(companion_mu_);
                meta = library_index_.get_or_probe(cached_library_books_[0].full_path,
                                                   cached_library_books_[0].size_bytes,
                                                   cached_library_books_[0].mtime_sec);
            }
            cfg_.current_book_path = meta.path;
            cfg_.current_book_title = meta.title;
            cfg_.current_book_author = meta.author;
            BookProgress bp;
            cfg_.current_book_progress = progress_store_.load(meta.path, bp) ? bp.progress_pct : 0;
        }
    } else {
        BookProgress bp;
        if (progress_store_.load(cfg_.current_book_path, bp)) {
            cfg_.current_book_progress = bp.progress_pct;
        }
    }

    start_cover_worker();
    start_library_probe_async(/*refresh_dir_scan=*/false, /*open_library_on_done=*/false);
    if (!library_probe_job_.active.load(std::memory_order_relaxed)) {
        queue_uncached_media_precache();
    }

    root_ = lv_screen_active();
    lv_obj_add_style(root_, &st_flat_, 0);
    lv_obj_clear_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    init_global_chrome();
    boot_started_ms_ = 0;
    show_screen(ScreenId::Boot);
}

void AvocadoApp::tick(uint32_t now_ms) {
    flush_pending_haptic();
    const uint32_t dt_ms = (last_tick_ms_ > 0 && now_ms >= last_tick_ms_) ? (now_ms - last_tick_ms_) : 0;
    last_tick_ms_.store(now_ms, std::memory_order_relaxed);
    DiagLogger::set_uptime_sec(now_ms / 1000u);
    if (last_activity_ms_ == 0 && now_ms > 0) last_activity_ms_ = now_ms;

    if (screen_ == ScreenId::Boot) {
        if (boot_started_ms_ == 0) boot_started_ms_ = now_ms;
        if (now_ms - boot_started_ms_ >= 1200) {
            last_activity_ms_ = now_ms;
            show_screen(ScreenId::Home);
        }
    }

    // Track active reading minutes while on Reader (ignore idle > 3 min so stats stay genuine)
    if (screen_ == ScreenId::Reader && book_.is_open() && dt_ms > 0 && dt_ms <= 180000u) {
        if (reader_last_turn_ms_ == 0) reader_last_turn_ms_ = now_ms;
        if (now_ms - reader_last_turn_ms_ <= 180000u) {
            reader_active_ms_ += dt_ms;
            if (reader_active_ms_ >= 60000u) {
                uint32_t mins = reader_active_ms_ / 60000u;
                reader_active_ms_ %= 60000u;
                if (!stats_store_.is_dirty()) stats_dirty_ms_ = now_ms;
                const auto dt = hal_.get_time();
                stats_store_.record_seconds(dt, mins * 60u);
                book_prog_.reading_seconds += mins * 60u;
                if (!progress_dirty_) progress_dirty_ms_ = now_ms;
                progress_dirty_ = true;
                cfg_.reading_minutes_today = stats_store_.summarize(dt, cfg_.daily_goal_min).today_minutes;
            }
        }
    }

    // Shared deferred frame wait for Styled Loading & BookLoading screens.
    auto poll_deferred_load = [&](bool active, uint32_t& started_ms, uint32_t wait_ms, auto&& action) -> bool {
        if (!active) return false;
        if (started_ms == 0) {
            started_ms = now_ms;
            return false;
        }
        if (now_ms >= started_ms + wait_ms && !hal_.epd_busy()) {
            action();
            return true;
        }
        return false;
    };
    if (screen_ == ScreenId::Loading && loading_task_) {
        if (poll_deferred_load(true, loading_started_ms_, 50u, [&]() {
                auto fn = std::move(loading_task_);
                loading_task_ = nullptr;
                fn();
            })) {
            return;
        }
    }
    if (screen_ == ScreenId::BookLoading && pending_open_book_active_) {
        if (poll_deferred_load(true, pending_open_book_started_ms_, 40u, [&]() {
                pending_open_book_active_ = false;
                std::string target = pending_open_book_path_;
                if (!open_book_path(target)) {
                    if (reader_orient_ != 0) {
                        reader_orient_ = 0;
                        hal_.set_display_orient(0);
                    }
                    show_screen(ScreenId::Library, -1, false);
                }
            })) {
            return;
        }
    }

    // Deferred OTA reboot: wait ~1.2 s so WebDropServer finishes sending HTTP 200 to the client.
    if (ota_reboot_pending_.load(std::memory_order_acquire)) {
        uint32_t req_ms = ota_reboot_requested_ms_.load(std::memory_order_relaxed);
        if (req_ms == 0) {
            ota_reboot_requested_ms_.store(now_ms, std::memory_order_relaxed);
        } else if (now_ms >= req_ms && now_ms - req_ms >= 1200u) {
            ota_reboot_pending_.store(false, std::memory_order_release);
            hal_.reboot();
        }
    }

    // Deferred power-off commit: wait until the Powered Off wallpaper finishes painting to EPD.
    if (poweroff_pending_) {
        const uint32_t elapsed = (now_ms >= poweroff_requested_ms_) ? (now_ms - poweroff_requested_ms_) : 0u;
        if (elapsed >= 350u && (!hal_.epd_busy() || elapsed >= 4000u)) {
            poweroff_pending_ = false;
            release_all_sd_handles(/*suspend_book_only=*/false);
            (void)hal_.park_sd_for_sleep();
            hal_.power_off();
        }
        return;
    }

    // Debounced reader font-size / layout repagination or in-place refresh (zero UI stall while tapping rapidly)
    if ((reader_repaginate_pending_ || reader_refresh_only_pending_) &&
        static_cast<int32_t>(now_ms - reader_repaginate_at_ms_) >= 0) {
        flush_pending_reader_repaginate();
    }

    // Track HTTP traffic on ALL screens so precache_jobs_ yields during Companion sync,
    // without blocking frontlight auto-off, and apply the 5-minute Transfer timeout on ScreenId::Transfer.
    if (web_drop_.is_running()) {
        const uint32_t req_cnt = web_drop_.request_count();
        if (req_cnt != last_web_drop_req_count_) {
            last_web_drop_req_count_ = req_cnt;
            last_http_burst_ms_ = now_ms;
        }
        if (screen_ == ScreenId::Transfer && transfer_mode_ != 0 && transfer_mode_ != 4 &&
            !gdrive_job_.active.load(std::memory_order_relaxed) &&
            last_activity_ms_ > 0 && now_ms > last_activity_ms_ &&
            (now_ms - last_activity_ms_) >= 300000u &&
            (last_http_burst_ms_ == 0 || now_ms < last_http_burst_ms_ ||
             (now_ms - last_http_burst_ms_) >= 300000u)) {
            log_event("power", "Transfer idle 5 min -> Wi-Fi & server stopped");
            stop_transfer_services_async(ScreenId::Home);
            return;
        }
    }
    if (library_retry_render_ && screen_ == ScreenId::Library && !hal_.epd_busy()) {
        std::unique_lock<std::mutex> lk(companion_mu_, std::try_to_lock);
        if (lk.owns_lock()) {
            library_retry_render_ = false;
            lk.unlock();
            show_screen(ScreenId::Library, -1, false);
            return;
        }
    }

    // Frontlight idle auto-off (user-configurable; delayed until Auto-Sleep while reading by default)
    if (screen_ != ScreenId::Boot && screen_ != ScreenId::Sleep &&
        cfg_.fl_auto_off && cfg_.fl_timeout_sec > 0 &&
        !(screen_ == ScreenId::Reader && cfg_.fl_keep_on_reading) &&
        cfg_.frontlight.enabled && cfg_.frontlight.brightness > 0 &&
        !fl_idle_dimmed_ && last_activity_ms_ > 0 && now_ms > last_activity_ms_ &&
        (now_ms - last_activity_ms_) >= static_cast<uint32_t>(cfg_.fl_timeout_sec) * 1000u) {
        fl_idle_dimmed_ = true;
        hal_.set_frontlight(FrontlightState{false, cfg_.frontlight.brightness, cfg_.frontlight.warmth});
    }

    // Auto-standby idle sleep (battery-critical on ESP32-S31; respects active audio/transfer/recording/USB MSC)
    if (screen_ != ScreenId::Boot && screen_ != ScreenId::Sleep && cfg_.standby_timeout_sec >= 30 &&
        !is_usb_msc_active() &&
        !audio_player_.state().playing && !web_drop_.is_running() &&
        !transfer_start_pending_ && !transfer_start_job_.active.load(std::memory_order_relaxed) &&
        !gdrive_job_.active.load(std::memory_order_relaxed) &&
        recorder_.state() == RecorderState::Idle && last_activity_ms_ > 0 &&
        now_ms > last_activity_ms_ &&
        (now_ms - last_activity_ms_) >= static_cast<uint32_t>(cfg_.standby_timeout_sec) * 1000u) {
        log_event("power", "Auto-standby timeout reached -> entering Sleep");
        execute_key_action(KeyAction::SleepWake);
        return;
    }

    // Cache battery charging status during Sleep without hammering I2C every tick.
    const bool sleep_active = (screen_ == ScreenId::Sleep && !audio_player_.state().playing &&
                               sleep_entered_ms_ > 0 && now_ms > sleep_entered_ms_);
    bool sleep_on_battery = false;
    if (sleep_active) {
        if (last_bat_poll_ms_ == 0 || now_ms - last_bat_poll_ms_ >= 90000u) {
            last_bat_poll_ms_ = now_ms;
            last_bat_charging_ = hal_.get_battery().charging;
        }
        sleep_on_battery = !last_bat_charging_;
    }

    // Auto Power-Off while sleeping (cuts quiescent drain after extended standby; skips audio/charging)
    if (sleep_active && cfg_.poweroff_timeout_min >= 5 && sleep_on_battery) {
        const uint64_t limit_ms = static_cast<uint64_t>(cfg_.poweroff_timeout_min) * 60000ull;
        if (static_cast<uint64_t>(now_ms - sleep_entered_ms_) >= limit_ms) {
            log_event("power", "Auto Power-Off timeout reached during Sleep -> powering off");
            begin_power_off();
            return;
        }
    }

    // Single-shot low-power standby entry after full GC16 lock screen finishes committing
    if (screen_ == ScreenId::Sleep && !sleep_is_preview_ && sleep_hw_enter_pending_ &&
        static_cast<int32_t>(now_ms - sleep_hw_enter_at_ms_) >= 0) {
        const bool timed_out = (sleep_entered_ms_ > 0 && now_ms > sleep_entered_ms_ &&
                                (now_ms - sleep_entered_ms_) >= 6000u);
        if (!hal_.epd_busy() || timed_out) {
            sleep_hw_enter_pending_ = false;
            if (!audio_player_.state().playing) {
                hal_.enter_sleep();
                sleep_hw_entered_ = true;
            }
        }
    }

    // Hardware light-sleep standby loop (grace window keeps SD + fonts + book live for quick wakes)
    if (sleep_active && !sleep_is_preview_ && sleep_hw_entered_ &&
        !is_usb_msc_active() && !hal_.epd_busy() &&
        (now_ms - sleep_entered_ms_) >= 15000u && sleep_on_battery) {
        if (!sleep_sd_parked_) {
            if (sd_park_retry_ms_ > 0 && static_cast<int32_t>(now_ms - sd_park_retry_ms_) < 0) {
                return;
            }
            sleep_resume_book_path_ =
                (prev_screen_ == ScreenId::Reader && !cfg_.current_book_path.empty())
                    ? cfg_.current_book_path
                    : "";
            flush_pending_saves(true);
            wait_wifi_off_worker();
            // CRITICAL: Freeze LVGL->EPD flushing BEFORE lv_obj_clean(root_) so timer wakes never paint white!
            hal_.set_display_frozen(true);
            release_all_sd_handles(/*suspend_book_only=*/true);
            if (!hal_.park_sd_for_sleep()) {
                ++sd_park_fail_streak_;
                if (sd_park_fail_streak_ >= 3u) {
                    sd_park_retry_ms_ = UINT32_MAX;
                } else {
                    const uint32_t shift = sd_park_fail_streak_ - 1u;
                    sd_park_retry_ms_ = now_ms + (5000u << shift);
                }
                detach_all_ui_for_font_swap();
                reload_icon_fonts();
                reload_ui_fonts();
                dict_attempted_ = false;
                if (book_.is_suspended_for_sleep()) (void)book_.resume_from_sleep();
                // Keep display frozen until awake so the wallpaper stays intact on screen.
                return;
            }
            sd_park_fail_streak_ = 0;
            sd_park_retry_ms_ = 0;
            sleep_sd_parked_ = true;
        }
        for (int sleep_step_iter = 0; sleep_step_iter < 24; ++sleep_step_iter) {
            uint32_t chunk_ms = 3600000u;  // 1h max standby slice (zero needless 5-min wakeups all night)
            if (cfg_.scheduled_sync_enabled) {
                const auto t = hal_.get_time();
                int cur_s = t.hour * 3600 + t.minute * 60 + t.second;
                int tgt_s = cfg_.scheduled_sync_hour * 3600 + cfg_.scheduled_sync_min * 60;
                int delta_s = tgt_s - cur_s;
                if (delta_s <= 0) delta_s += 86400;
                chunk_ms = std::min<uint32_t>(chunk_ms, static_cast<uint32_t>(std::max(1, delta_s)) * 1000u);
            }
            if (cfg_.poweroff_timeout_min >= 5) {
                const uint64_t limit_ms = static_cast<uint64_t>(cfg_.poweroff_timeout_min) * 60000ull;
                const uint64_t elapsed_ms = static_cast<uint64_t>(now_ms - sleep_entered_ms_);
                if (elapsed_ms < limit_ms) {
                    const uint64_t rem = limit_ms - elapsed_ms;
                    chunk_ms = static_cast<uint32_t>(std::min<uint64_t>(rem, static_cast<uint64_t>(chunk_ms)));
                } else {
                    chunk_ms = 1000u;
                }
            }
            const StandbyWakeReason wr = hal_.standby_sleep_step(chunk_ms);
            if (wr == StandbyWakeReason::Key) {
                last_activity_ms_ = last_tick_ms_;
                sleep_toggle_guard_ms_ = 0;  // ensure wake executes immediately
                execute_key_action(KeyAction::SleepWake);
                return;
            }
            if (wr == StandbyWakeReason::Timer) {
                now_ms += chunk_ms;
                last_tick_ms_ = now_ms;
            }
            if (cfg_.scheduled_sync_enabled &&
                (wr == StandbyWakeReason::RtcAlarm || wr == StandbyWakeReason::Timer)) {
                const auto dt = hal_.get_time();
                const std::string ymd = ReadingStatsStore::date_key(dt.year, dt.month, dt.day);
                const bool in_window = (wr == StandbyWakeReason::RtcAlarm) ||
                                       (dt.hour == cfg_.scheduled_sync_hour &&
                                        std::abs(dt.minute - cfg_.scheduled_sync_min) <= 2);
                if (in_window && last_scheduled_sync_ymd_ != ymd) {
                    last_scheduled_sync_ymd_ = ymd;
                    run_scheduled_rtc_sync();
                }
            }
            if (wr != StandbyWakeReason::Timer) break;
            if (cfg_.poweroff_timeout_min >= 5) {
                const uint64_t limit_ms = static_cast<uint64_t>(cfg_.poweroff_timeout_min) * 60000ull;
                if (static_cast<uint64_t>(now_ms - sleep_entered_ms_) >= limit_ms &&
                    !hal_.get_battery().charging) {
                    log_event("power", "Auto Power-Off timeout reached during Sleep -> powering off");
                    begin_power_off();
                    return;
                }
            }
            if (hal_.input_pending() || is_usb_msc_active() || audio_player_.state().playing) break;
        }
    }

    if (pending_wifi_off_ && !hal_.epd_busy()) {
        pending_wifi_off_ = false;
        request_wifi_off_async();
    }
    if (wifi_off_done_.exchange(false, std::memory_order_acq_rel)) {
        refresh_status_bar();
    }
    audio_player_.tick(now_ms);
    const bool now_playing = audio_player_.state().playing;
    const int now_track = audio_player_.is_open() ? audio_player_.state().track_idx : -1;
    if (now_playing != last_audio_playing_ || now_track != last_audio_track_idx_) {
        const bool track_changed = (now_track != last_audio_track_idx_);
        last_audio_playing_ = now_playing;
        last_audio_track_idx_ = now_track;
        refresh_status_bar();
        if (quickbar_open()) {
            open_quickbar();
        } else if (screen_ == ScreenId::AudiobookPlayer && track_changed) {
            show_screen(ScreenId::AudiobookPlayer, -1, false);
        }
    }
    const RecorderState prev_rec_st = recorder_.state();
    recorder_.tick(now_ms);
    if (screen_ == ScreenId::Recorder && prev_rec_st != recorder_.state()) {
        if (prev_rec_st == RecorderState::Recording && recorder_.state() == RecorderState::Idle) {
            refresh_recordings_list();
        }
        show_screen(ScreenId::Recorder, -1, false);
    } else if (screen_ == ScreenId::Recorder &&
               (recorder_.state() == RecorderState::Recording || recorder_.state() == RecorderState::Playing) &&
               now_ms - last_rec_ui_ms_ >= 1000) {
        last_rec_ui_ms_ = now_ms;
        if (rec_time_lbl_) {
            std::string ts = ui::format_mmss(static_cast<int>(recorder_.elapsed_sec()));
            if (recorder_.state() == RecorderState::Playing && recorder_.playback_duration_sec() > 0) {
                ts += " / " + ui::format_mmss(static_cast<int>(recorder_.playback_duration_sec()));
            }
            lv_label_set_text(rec_time_lbl_, ts.c_str());
        }
        const uint8_t meter_pct = (recorder_.state() == RecorderState::Playing)
                                      ? recorder_.playback_progress_pct()
                                      : recorder_.level_pct();
        const int lit = static_cast<int>((meter_pct * 12 + 50) / 100);
        for (int i = 0; i < 12; ++i) {
            if (rec_vu_bars_[i]) {
                lv_obj_set_style_bg_color(rec_vu_bars_[i], (i < lit) ? ui::ink() : ui::paper(), 0);
            }
        }
    }
    if (screen_ == ScreenId::AudiobookPlayer && now_playing &&
        now_ms - last_audio_ui_ms_ >= 2000u) {
        last_audio_ui_ms_ = now_ms;
        update_audio_live_labels();
    }
    // Auto-dismiss transient volume toast pill
    if (vol_toast_ && static_cast<int32_t>(now_ms - vol_toast_hide_ms_) >= 0) {
        lv_obj_delete(vol_toast_);
        vol_toast_ = nullptr;
    }
    // Keep LVGL/UiShaper 1-bit glyph thresholding in sync on Reader if keyboard closes itself.
    if (screen_ == ScreenId::Reader) sync_glyph_aa_mode();
    // Minute-aligned live clock updates (throttled to >=500 ms so fast wake ticks don't hammer RTC/hal).
    if (screen_ != ScreenId::Sleep &&
        (last_clock_poll_ms_ == 0 || now_ms < last_clock_poll_ms_ || (now_ms - last_clock_poll_ms_) >= 500u)) {
        last_clock_poll_ms_ = now_ms;
        const auto rt = hal_.get_time();
        last_clock_sec_ = rt.second;
        if (rt.minute != last_clock_min_ || rt.hour != last_clock_hour_) {
            if (!hal_.epd_busy()) {
                last_clock_min_ = rt.minute;
                last_clock_hour_ = rt.hour;
                std::string clk = format_clock();
                if (clk != last_clock_str_) {
                    last_clock_str_ = clk;
                    if (clock_label_) lv_label_set_text(clock_label_, last_clock_str_.c_str());
                }
                if (screen_ == ScreenId::Reader && cfg_.reader_status.has_clock() &&
                    reader_modal_ == ReaderModal::None && !quickbar_open() && !keyboard_.is_open() &&
                    !reader_highlight_mode_ && !reader_selection_active()) {
                    update_reader_footer_only();
                } else {
                    sync_datetime_ui_if_open();
                    if (screen_ == ScreenId::Home) {
                        update_home_prayer_banner();
                    } else if (screen_ == ScreenId::Calculator && !active_plugin_id_.empty()) {
                        PluginLvglHost::instance().dispatch_minute_tick();
                    }
                }
            }
        }
    }
    if (screen_ == ScreenId::Calculator && !active_plugin_id_.empty() && !hal_.epd_busy()) {
        const uint32_t plugin_wait = PluginLvglHost::instance().next_tick_wait_ms();
        if (plugin_wait < 60000u &&
            (last_plugin_tick_ms_ == 0 || now_ms < last_plugin_tick_ms_ ||
             (now_ms - last_plugin_tick_ms_) >= plugin_wait)) {
            last_plugin_tick_ms_ = now_ms;
            hal_.tick_plugin();
        }
    }
    // Real-time battery & charger refresh every 60s while awake (including Reader so footer % stays fresh)
    if (screen_ != ScreenId::Sleep && !hal_.epd_busy() &&
        (last_bat_poll_ms_ == 0 || now_ms - last_bat_poll_ms_ >= 60000u)) {
        last_bat_poll_ms_ = now_ms;
        auto bat = hal_.get_battery();
        if (!bat_health_inited_) {
            bat_health_inited_ = true;
            bat_was_charging_ = bat.charging;
            bat_last_logged_pct_ = bat.percent;
        } else if (bat.charging != bat_was_charging_) {
            const char* ev = bat.charging ? "usb_plug" : "usb_unplug";
            bat_was_charging_ = bat.charging;
            log_battery_health_event(bat, ev);
            bat_last_logged_pct_ = bat.percent;
        } else if (bat.charging && bat.percent >= bat_last_logged_pct_ + 5) {
            bat_sw_cycles_x100_ += static_cast<uint32_t>(bat.percent - bat_last_logged_pct_);
            log_battery_health_event(bat, "charge_step");
            bat_last_logged_pct_ = bat.percent;
        }
        if (bat.percent != last_bat_pct_ || bat.charging != last_bat_charging_) {
            last_bat_pct_ = bat.percent;
            last_bat_charging_ = bat.charging;
            if (screen_ == ScreenId::Reader && reader_modal_ == ReaderModal::None && !quickbar_open() &&
                !keyboard_.is_open() && !reader_highlight_mode_ && !reader_selection_active()) {
                update_reader_footer_only();
            } else if (screen_ != ScreenId::Reader) {
                refresh_status_bar();
            }
        }
    }
    // Face-down auto-sleep (SC7A20H Z-axis sustained >= 1.2s after 2.5s post-wake grace; locks touch & bezel keys via Sleep)
    const uint32_t guard_cur_ms = app_now_ms();
    const bool face_down_grace_ok =
        (sleep_toggle_guard_ms_ == 0 || guard_cur_ms < sleep_toggle_guard_ms_ ||
         (guard_cur_ms - sleep_toggle_guard_ms_) >= 2500u);
    if (cfg_.face_down_sleep && screen_ != ScreenId::Boot && screen_ != ScreenId::Sleep &&
        !is_usb_msc_active() && !hal_.epd_busy() && face_down_grace_ok &&
        (now_ms - last_face_down_poll_ms_) >= 1500u) {
        last_face_down_poll_ms_ = now_ms;
        if (hal_.poll_face_down()) {
            if (face_down_since_ms_ == 0) {
                face_down_since_ms_ = now_ms;
            } else if (now_ms > face_down_since_ms_ && (now_ms - face_down_since_ms_) >= 1200u) {
                face_down_since_ms_ = 0;
                log_event("power", "Face-down detected -> entering Sleep");
                execute_key_action(KeyAction::SleepWake);
                return;
            }
        } else {
            face_down_since_ms_ = 0;
        }
    }
    // Reader-only SC7A20H auto-rotate (strictly off on all non-Reader screens to save battery)
    if (screen_ == ScreenId::Reader && cfg_.orientation_auto &&
        reader_modal_ == ReaderModal::None && !hal_.epd_busy() &&
        (now_ms - last_orient_poll_ms_) >= 600u) {
        last_orient_poll_ms_ = now_ms;
        const int mode = hal_.poll_orientation_mode();
        if (mode >= 0 && mode <= 2 && mode != reader_orient_) {
            apply_reader_orientation(mode, true);
        }
    }
    // Live USB MSC cable plug/unplug state polling on USB Drive & Storage Settings screens
    if (((screen_ == ScreenId::Transfer && transfer_mode_ == 4) ||
         (screen_ == ScreenId::SettingsDetail && settings_detail_ == 10)) &&
        now_ms - last_usb_poll_ms_ >= 500u) {
        last_usb_poll_ms_ = now_ms;
        UsbMscState ust = hal_.usb_msc_state();
        if (ust != last_usb_msc_state_) {
            last_usb_msc_state_ = ust;
            show_screen(screen_, settings_detail_, false);
        }
    }
    // SC7A20H accelerometer polling strictly for Reader tilt page-turn / shake refresh (adaptive backoff)
    const uint32_t tilt_poll_ms = (last_activity_ms_ > 0 && now_ms >= last_activity_ms_ &&
                                   (now_ms - last_activity_ms_) < 4000u)
                                      ? 160u
                                      : 380u;
    if (screen_ == ScreenId::Reader && hal_.accel_mode() == AccelMode::TiltPageTurn &&
        reader_modal_ == ReaderModal::None && !keyboard_.is_open() && !quickbar_open() &&
        !hal_.epd_busy() &&
        now_ms - last_accel_poll_ms_ >= tilt_poll_ms) {
        last_accel_poll_ms_ = now_ms;
        AccelGesture ag = hal_.poll_accel_gesture();
        if (ag == AccelGesture::TiltNext) {
            haptic(HapticEvent::PageTurn);
            reader_turn_page(+1);
        } else if (ag == AccelGesture::TiltPrev) {
            haptic(HapticEvent::PageTurn);
            reader_turn_page(-1);
        } else if (ag == AccelGesture::ShakeRefresh) {
            haptic(HapticEvent::Confirm);
            hal_.request_full_refresh();
        }
    }
    // External Bluetooth Audio (UART1) idle release after 180s when disconnected & not playing
    if (last_bt_poll_ms_ == 0 || now_ms < last_bt_poll_ms_ || (now_ms - last_bt_poll_ms_) >= 1000u) {
        last_bt_poll_ms_ = now_ms;
        last_bt_connected_cache_ = hal_.bt_audio_is_connected();
    }
    const bool bt_connected = last_bt_connected_cache_;
    const bool bt_in_use = (now_playing || recorder_.state() != RecorderState::Idle ||
                            bt_connected || bt_job_.active.load(std::memory_order_relaxed) ||
                            (screen_ == ScreenId::SettingsDetail && settings_detail_ == 4));
    if (hal_.bt_audio_mode() != BtAudioMode::Off && !bt_in_use) {
        if (bt_idle_since_ms_ == 0) bt_idle_since_ms_ = now_ms;
        else if (now_ms > bt_idle_since_ms_ && now_ms - bt_idle_since_ms_ >= 180000u) {
            hal_.set_bt_audio_mode(BtAudioMode::Off);
            bt_idle_since_ms_ = 0;
            refresh_status_bar();
            log_event("power", "BT audio idle 180s -> idle (PA off)");
        }
    } else {
        bt_idle_since_ms_ = 0;
    }
    // On-demand Wi-Fi auto-off after 90s idle outside Transfer / Sync / Wi-Fi Settings / active net jobs
    const bool wifi_in_use = (web_drop_.is_running() ||
                              wifi_scan_job_.active.load(std::memory_order_relaxed) ||
                              wifi_connect_job_.active.load(std::memory_order_relaxed) ||
                              ntp_job_.active.load(std::memory_order_relaxed) ||
                              kosync_pull_job_.active.load(std::memory_order_relaxed) ||
                              kosync_push_job_.active.load(std::memory_order_relaxed) ||
                              plugin_job_.active.load(std::memory_order_relaxed) ||
                              PluginLvglHost::instance().is_download_active() ||
                              gdrive_list_job_.active.load(std::memory_order_relaxed) ||
                              gdrive_job_.active.load(std::memory_order_relaxed) ||
                              screen_ == ScreenId::Transfer ||
                              screen_ == ScreenId::ReadingSync ||
                              (screen_ == ScreenId::SettingsDetail && settings_detail_ == 3));
    if (hal_.wifi_enabled() && !wifi_in_use) {
        if (wifi_idle_since_ms_ == 0) wifi_idle_since_ms_ = now_ms;
        else if (now_ms > wifi_idle_since_ms_ && now_ms - wifi_idle_since_ms_ >= 90000u) {
            request_wifi_off_async();
            wifi_idle_since_ms_ = 0;
            log_event("power", "Wi-Fi idle 90s -> de-initializing in background");
        }
    } else {
        wifi_idle_since_ms_ = 0;
    }
    if (screen_ == ScreenId::Reader && reader_auto_turn_active_ && cfg_.auto_turn_sec > 0 &&
        reader_modal_ == ReaderModal::None && !keyboard_.is_open() && !quickbar_open()) {
        if (last_auto_turn_ms_ == 0) last_auto_turn_ms_ = now_ms;
        if (now_ms - last_auto_turn_ms_ >= static_cast<uint32_t>(cfg_.auto_turn_sec) * 1000u) {
            last_auto_turn_ms_ = now_ms;
            reader_turn_page(+1);
        }
    }
    process_incoming_transfers_tick();
    flush_pending_saves(false);
    process_transfer_start_tick(now_ms);
    if (screen_ == ScreenId::Transfer && transfer_mode_ == 2 &&
        !web_drop_.is_running() &&
        !transfer_start_pending_ && !transfer_start_job_.active.load(std::memory_order_relaxed) &&
        !hal_.epd_busy() &&
        (last_transfer_ip_poll_ms_ == 0 || now_ms - last_transfer_ip_poll_ms_ >= 1500u)) {
        last_transfer_ip_poll_ms_ = now_ms;
        std::string cur_ip = hal_.local_ip();
        if (cur_ip != last_transfer_ip_) {
            last_transfer_ip_ = cur_ip;
            if (!cur_ip.empty() && !web_drop_.is_running()) {
                if (start_web_drop_server()) {
                    transfer_status_.clear();
                } else {
                    transfer_status_ = "Failed to start local transfer server (port 8080).";
                }
            }
            show_screen(ScreenId::Transfer, -1, false);
        }
    }
    process_gdrive_list_tick();
    process_gdrive_download_tick(now_ms);
    process_async_radio_jobs_tick(now_ms);
    if (screen_ == ScreenId::Calculator && !active_plugin_id_.empty() && hal_.consume_plugin_exit_request()) {
        open_plugin_store();
    }
    process_kosync_pull_tick();
    process_kosync_push_tick();
    process_lazy_covers_tick();
    // Priority-ordered reader pre-render (+1, -1, +2, -2) & current-chapter pagination (strictly gated on idle EPD + no pending input).
    // Fills all 4 adjacent pages inside the post-turn 320 MHz burst, then lets CPU drop to 40-53 MHz idle.
    if (screen_ == ScreenId::Reader && book_.is_open() && !hal_.epd_busy() && !hal_.input_pending() &&
        reader_modal_ == ReaderModal::None && !reader_selection_active() && !reader_highlight_mode_ &&
        (now_ms - reader_last_turn_ms_) >= 80u && reader_has_pending_cache_work()) {
        ScopedCpuWorkBoost cpu_boost(hal_);
        auto finish_chapter_pagination_check = [&]() {
            if (renderer_.pagination_complete()) {
                set_chapter_page_count(cur_chapter_, static_cast<int>(cur_pages_.size()));
                pidx_dirty_ = true;
                update_current_progress_in_memory();
                if (reader_foot_bar_ && reader_modal_ == ReaderModal::None) {
                    update_reader_bars_in_place();
                }
            }
        };
        auto should_yield = [](void* ctx) -> bool {
            return static_cast<Hal*>(ctx)->input_pending();
        };
        const bool recent_input =
            (last_activity_ms_ > 0 && now_ms >= last_activity_ms_ && (now_ms - last_activity_ms_) < 1200u) ||
            (reader_last_turn_ms_ > 0 && now_ms >= reader_last_turn_ms_ && (now_ms - reader_last_turn_ms_) < 800u);
        // 1) Ensure cur_page_ + 2 exists so +1 and +2 can be pre-rendered immediately even in long chapters.
        if (!renderer_.pagination_complete() &&
            static_cast<int>(cur_pages_.size()) <= cur_page_ + 2) {
            renderer_.paginate_step(cur_pages_, 1, should_yield, &hal_);
            finish_chapter_pagination_check();
        } else {
            const int n_pages = static_cast<int>(cur_pages_.size());
            static constexpr int kOffsets[4] = {+1, -1, +2, -2};
            int target_pg = -1;
            for (int off : kOffsets) {
                const int tp = cur_page_ + off;
                if (tp < 0 || tp >= n_pages) continue;
                if (find_page_cache_slot(cur_chapter_, tp) < 0) {
                    target_pg = tp;
                    break;
                }
            }
            if (target_pg >= 0) {
                // Pick an empty slot or evict the slot farthest from cur_page_ (keep preloaded next-chapter p0 if near end).
                const bool keep_next_ch_p0 = (cur_page_ + 3 >= n_pages || n_pages <= 4);
                const int victim = find_page_cache_victim(cur_chapter_, keep_next_ch_p0);
                if (victim >= 0) {
                    std::unordered_set<int> hl_lines;
                    std::vector<std::pair<int, int>> hl_word_ranges;
                    collect_page_highlights(cur_chapter_, target_pg,
                                            &cur_pages_[static_cast<size_t>(target_pg)],
                                            &cur_paragraphs_, hl_word_ranges, hl_lines);
                    if (renderer_.render_page_to_buffer(
                            cur_pages_[static_cast<size_t>(target_pg)],
                            page_cache_[victim].pixels, page_cache_[victim].words,
                            hl_lines.empty() ? nullptr : &hl_lines,
                            hl_word_ranges.empty() ? nullptr : &hl_word_ranges)) {
                        page_cache_[victim].chapter = cur_chapter_;
                        page_cache_[victim].page = target_pg;
                    }
                }
            } else if (!renderer_.pagination_complete()) {
                // 3) All nearby pages cached: finish paginating the current chapter incrementally.
                renderer_.paginate_step(cur_pages_, recent_input ? 1 : 2, should_yield, &hal_);
                finish_chapter_pagination_check();
            } else if ((cur_page_ + 3 >= n_pages || n_pages <= 4) &&
                       cur_chapter_ + 1 < book_.chapter_count()) {
                // 4) Near chapter end: preload next chapter paragraphs, pre-paginate p0, and pre-render p0 into page_cache_!
                const int next_ch = cur_chapter_ + 1;
                if (preloaded_chapter_idx_ != next_ch) {
                    preloaded_chapter_paras_.clear();
                    preloaded_chapter_page0_ready_ = false;
                    preloaded_chapter_pages_.clear();
                    renderer_.clear_preloaded_chapter();
                    if (!book_.load_chapter(next_ch, preloaded_chapter_paras_) ||
                        preloaded_chapter_paras_.empty()) {
                        preloaded_chapter_idx_ = next_ch;
                        preloaded_chapter_page0_ready_ = true;
                    } else {
                        preloaded_chapter_idx_ = next_ch;
                    }
                } else if (!preloaded_chapter_page0_ready_) {
                    preloaded_chapter_page0_ready_ = true;
                    if (!renderer_.preload_chapter_first_page(preloaded_chapter_paras_, preloaded_chapter_pages_)) {
                        preloaded_chapter_pages_.clear();
                    }
                } else if (!preloaded_chapter_pages_.empty() &&
                           find_page_cache_slot(next_ch, 0) < 0) {
                    const int victim = find_page_cache_victim(cur_chapter_, false);
                    if (victim >= 0) {
                        std::unordered_set<int> hl_lines;
                        std::vector<std::pair<int, int>> hl_word_ranges;
                        collect_page_highlights(next_ch, 0, &preloaded_chapter_pages_[0],
                                                &preloaded_chapter_paras_, hl_word_ranges, hl_lines);
                        if (renderer_.render_page_to_buffer(
                                preloaded_chapter_pages_[0],
                                page_cache_[victim].pixels, page_cache_[victim].words,
                                hl_lines.empty() ? nullptr : &hl_lines,
                                hl_word_ranges.empty() ? nullptr : &hl_word_ranges)) {
                            page_cache_[victim].chapter = next_ch;
                            page_cache_[victim].page = 0;
                        }
                    }
                }
            }
        }
    }
}

bool AvocadoApp::ensure_dict_open() {
    if (dict_.is_open()) return true;
    if (dict_attempted_) return false;
    dict_attempted_ = true;
    auto dicts = paths_.list_dictionaries();
    if (!dicts.empty() && dict_.open(dicts[0].full_path)) {
        hal_.log("dict", "Loaded '" + dict_.name() + "' (" + std::to_string(dict_.word_count()) + " words)");
        return true;
    }
    return false;
}

std::string AvocadoApp::format_clock() const {
    auto t = hal_.get_time();
    char buf[24];
    if (cfg_.clock_24h) {
        std::snprintf(buf, sizeof(buf), "%02d:%02d", t.hour, t.minute);
    } else {
        int h12 = t.hour % 12;
        std::snprintf(buf, sizeof(buf), "%d:%02d %s", h12 ? h12 : 12, t.minute, t.hour >= 12 ? "PM" : "AM");
    }
    return buf;
}

uint32_t AvocadoApp::suggested_idle_ms() const {
    if (hal_.input_pending()) return 10u;
    if (poweroff_pending_) return 20u;
    if (screen_ == ScreenId::Sleep && sleep_hw_entered_ && !audio_player_.state().playing) {
        if (!sleep_sd_parked_ && sd_park_retry_ms_ == UINT32_MAX) {
            return 30000u;
        }
        if (!sleep_sd_parked_ && sd_park_retry_ms_ > last_tick_ms_) {
            return std::clamp<uint32_t>(sd_park_retry_ms_ - last_tick_ms_, 200u, 30000u);
        }
        if (!sleep_sd_parked_ && sleep_entered_ms_ > 0 && last_tick_ms_ >= sleep_entered_ms_) {
            const uint32_t el = last_tick_ms_ - sleep_entered_ms_;
            if (el < 15000u) {
                return std::clamp<uint32_t>(15000u - el, 200u, 5000u);
            }
            return 30000u;
        }
        return sleep_sd_parked_ ? 30000u : 1000u;
    }
    if (!hal_.epd_busy() && !hal_.input_pending() && reader_has_pending_cache_work()) return 15u;
    const bool cover_ready = cover_ready_flag_.load(std::memory_order_relaxed);
    if (screen_ == ScreenId::Boot || screen_ == ScreenId::BookLoading || screen_ == ScreenId::Loading ||
        recorder_.state() != RecorderState::Idle ||
        reader_repaginate_pending_ || reader_refresh_only_pending_ ||
        cover_ready || library_retry_render_ ||
        transfer_start_pending_) {
        return 10u;
    }
    if (!pending_covers_.empty()) return 45u;
    const bool any_net_job =
        transfer_start_job_.active.load(std::memory_order_relaxed) ||
        gdrive_job_.active.load(std::memory_order_relaxed) ||
        gdrive_list_job_.active.load(std::memory_order_relaxed) ||
        wifi_scan_job_.active.load(std::memory_order_relaxed) ||
        wifi_connect_job_.active.load(std::memory_order_relaxed) ||
        bt_job_.active.load(std::memory_order_relaxed) ||
        ntp_job_.active.load(std::memory_order_relaxed) ||
        kosync_pull_job_.active.load(std::memory_order_relaxed) ||
        kosync_push_job_.active.load(std::memory_order_relaxed) ||
        plugin_job_.active.load(std::memory_order_relaxed);
    if (any_net_job) return 80u;
    if (audio_player_.state().playing) {
        const uint32_t q_ms = hal_.audio_queued_ms();
        uint32_t w = (q_ms > 1000u) ? std::clamp<uint32_t>(q_ms - 1000u, 150u, 700u) : 150u;
        if (audio_player_.state().sleep_timer_sec > 0) w = std::min<uint32_t>(w, 500u);
        return w;
    }
    // Wake cleanly at the exact next minute boundary while awake (zero idle 500 ms polling).
    const uint32_t sec = static_cast<uint32_t>(std::clamp(last_clock_sec_, 0, 59));
    uint32_t wait_ms = (60u - sec) * 1000u + 50u;
    if (progress_dirty_ || config_dirty_ || keys_dirty_ || vocab_dirty_ || stats_store_.is_dirty() ||
        clippings_dirty_ || my_clippings_dirty_.load(std::memory_order_relaxed)) {
        wait_ms = std::min<uint32_t>(wait_ms, 500u);
    }
    if (vol_toast_ ||
        (screen_ == ScreenId::Transfer && transfer_mode_ == 2 && !web_drop_.is_running() &&
         hal_.wifi_enabled() && last_transfer_ip_.empty()) ||
        (screen_ == ScreenId::SettingsDetail && settings_detail_ == 10) ||
        (screen_ == ScreenId::SettingsDetail && settings_detail_ == 4)) {
        wait_ms = std::min<uint32_t>(wait_ms, 500u);
    }
    if (storage_stats_job_.active.load(std::memory_order_relaxed) ||
        library_probe_job_.active.load(std::memory_order_relaxed)) {
        wait_ms = std::min<uint32_t>(wait_ms, 50u);
    }
    if (screen_ == ScreenId::Reader && reader_auto_turn_active_ && cfg_.auto_turn_sec > 0) {
        wait_ms = std::min<uint32_t>(wait_ms, static_cast<uint32_t>(cfg_.auto_turn_sec) * 1000u);
    }
    if (screen_ == ScreenId::Reader && hal_.accel_mode() == AccelMode::TiltPageTurn) {
        const uint32_t tilt_wait = (last_activity_ms_ > 0 && last_tick_ms_ >= last_activity_ms_ &&
                                    (last_tick_ms_ - last_activity_ms_) < 4000u)
                                       ? 160u
                                       : 380u;
        wait_ms = std::min<uint32_t>(wait_ms, tilt_wait);
    }
    if (screen_ == ScreenId::Reader && cfg_.orientation_auto) {
        wait_ms = std::min<uint32_t>(wait_ms, 600u);
    }
    if (screen_ == ScreenId::Calculator && !active_plugin_id_.empty()) {
        wait_ms = std::min<uint32_t>(wait_ms, PluginLvglHost::instance().next_tick_wait_ms());
    }
    if (cfg_.face_down_sleep && face_down_since_ms_ != 0 &&
        screen_ != ScreenId::Boot && screen_ != ScreenId::Sleep && !is_usb_msc_active()) {
        wait_ms = std::min<uint32_t>(wait_ms, 1250u);
    }
    if (last_activity_ms_ > 0 && last_tick_ms_ >= last_activity_ms_) {
        const uint32_t idle_elapsed = last_tick_ms_ - last_activity_ms_;
        if (cfg_.fl_auto_off && cfg_.fl_timeout_sec > 0 && !fl_idle_dimmed_ &&
            !(screen_ == ScreenId::Reader && cfg_.fl_keep_on_reading) &&
            cfg_.frontlight.enabled && cfg_.frontlight.brightness > 0) {
            const uint32_t fl_lim = static_cast<uint32_t>(cfg_.fl_timeout_sec) * 1000u;
            if (fl_lim > idle_elapsed) wait_ms = std::min<uint32_t>(wait_ms, fl_lim - idle_elapsed + 20u);
            else wait_ms = std::min<uint32_t>(wait_ms, 50u);
        }
        if (cfg_.standby_timeout_sec >= 30) {
            const uint32_t st_lim = static_cast<uint32_t>(cfg_.standby_timeout_sec) * 1000u;
            if (st_lim > idle_elapsed) wait_ms = std::min<uint32_t>(wait_ms, st_lim - idle_elapsed + 20u);
            else wait_ms = std::min<uint32_t>(wait_ms, 50u);
        }
    }
    return std::max<uint32_t>(wait_ms, 50u);
}


}  // namespace avocado

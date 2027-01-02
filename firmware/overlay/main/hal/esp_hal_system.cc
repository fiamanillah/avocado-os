#include "hal/esp_hal_internal.h"
#include "infra/storage/settings.h"
#include <esp_sleep.h>
#include <sys/time.h>

namespace avocado {

using namespace esp_hal_internal;

bool nvs_get_secret(const char* key, std::string& out) {
    if (!key || !key[0]) return false;
    Settings sec("avocado_sec", false);
    out = sec.GetString(key);
    return true;
}

bool nvs_set_secret(const char* key, const std::string& val) {
    if (!key || !key[0]) return false;
    Settings sec("avocado_sec", true);
    if (val.empty()) return sec.EraseKey(key);
    return sec.SetString(key, val);
}

// ============================================================================
// USB Mass Storage (TinyUSB HS MSC)
// ============================================================================

bool EspHal::set_usb_msc_enabled(bool on) {
    auto& msc = UsbVirtualDisk::GetInstance();
    if (!msc.IsSupported()) return false;
    if (on) {
        ESP_LOGI(kTag, "USB MSC enable requested (SdAccessIsIdle=%d)", SdAccessIsIdle() ? 1 : 0);
        if (!msc.IsGadgetActive() && !msc.IsBusy()) {
            msc.Toggle();
        }
        // Outlast SdAccessTransition's 5 s drain window cleanly
        for (int i = 0; i < 280; ++i) {
            if (!msc.IsBusy()) break;
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        const bool active = msc.IsGadgetActive();
        invalidate_battery_cache();
        ESP_LOGI(kTag, "USB MSC enable done: active=%d hint=%d idle=%d",
                 active ? 1 : 0, static_cast<int>(msc.GetUiHint()), SdAccessIsIdle() ? 1 : 0);
        return active;
    } else {
        ESP_LOGI(kTag, "USB MSC disable requested");
        msc.DisableIfActive();
        for (int i = 0; i < 200; ++i) {
            if (!msc.IsBusy() && !msc.IsGadgetActive()) break;
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        struct stat st{};
        const bool remount_ok = !msc.IsGadgetActive() && SdmmcStorage_Ok() && (::stat("/sdcard", &st) == 0);
        invalidate_battery_cache();
        ESP_LOGI(kTag, "USB MSC disable done: active=%d sd_ok=%d remount_ok=%d",
                 msc.IsGadgetActive() ? 1 : 0, SdmmcStorage_Ok() ? 1 : 0, remount_ok ? 1 : 0);
        if (!remount_ok) {
            ESP_LOGW(kTag, "SD remount incomplete after USB eject -> clean reboot fallback");
            vTaskDelay(pdMS_TO_TICKS(200));
            esp_restart();
        }
        return true;
    }
}

UsbMscState EspHal::usb_msc_state() const {
    auto& msc = UsbVirtualDisk::GetInstance();
    if (!msc.IsSupported()) return UsbMscState::Off;
    auto hint = msc.GetUiHint();
    if (!msc.IsGadgetActive()) {
        if (hint == UsbVirtualDisk::UiHint::EnableFailed ||
            hint == UsbVirtualDisk::UiHint::NoSdCard ||
            hint == UsbVirtualDisk::UiHint::FormatRequired ||
            hint == UsbVirtualDisk::UiHint::HostBusy ||
            hint == UsbVirtualDisk::UiHint::DisableFailed ||
            hint == UsbVirtualDisk::UiHint::CameraHostBusy) {
            return UsbMscState::Error;
        }
        return UsbMscState::Off;
    }
    if (msc.IsSdExportedToHost()) return UsbMscState::ConnectedHost;
    return UsbMscState::LocalIdle;
}

// ============================================================================
// RTC, Battery, Haptics, CPU DFS & Low-Power Sleep / Shutdown
// ============================================================================

RtcDateTime EspHal::get_time() const {
    std::time_t now = std::time(nullptr);
    std::tm lt{};
    localtime_r(&now, &lt);
    RtcDateTime dt;
    dt.year = lt.tm_year + 1900;
    dt.month = lt.tm_mon + 1;
    dt.day = lt.tm_mday;
    dt.hour = lt.tm_hour;
    dt.minute = lt.tm_min;
    dt.second = lt.tm_sec;
    return dt;
}

bool EspHal::set_time(const RtcDateTime& dt) {
    bool rtc_ok = false;
    const bool prev_auto = TimeServiceAutoTimeEnabled();
    if (prev_auto) TimeServiceSetAutoTimeEnabled(false);
    const bool ok = TimeServiceSetLocalCivilTime(
        dt.year, dt.month, dt.day, dt.hour, dt.minute,
        static_cast<int>(tz_offset_hours_) * 3600, &rtc_ok);
    // Preserve user's ntp_auto_sync_ setting instead of blindly forcing auto-time back on!
    const bool restore_auto = ntp_auto_sync_.load(std::memory_order_relaxed);
    TimeServiceSetAutoTimeEnabled(restore_auto);
    if (ok && dt.year >= 2024) {
        clock_trusted_.store(true, std::memory_order_release);
        deferred_legacy_rtc_restore_ = false;
    }
    ESP_LOGI(kTag, "set_time %04d-%02d-%02d %02d:%02d tz=UTC%+d ok=%d rtc_ok=%d auto=%d",
             dt.year, dt.month, dt.day, dt.hour, dt.minute,
             static_cast<int>(tz_offset_hours_), ok, rtc_ok, restore_auto ? 1 : 0);
    return ok;
}

void EspHal::restore_or_seed_rtc() {
    const bool restored = TimeServiceRestoreRtc() && get_time().year >= 2024;
    clock_trusted_.store(restored, std::memory_order_release);
    if (!restored) {
        ESP_LOGW(kTag, "RTC time invalid (<2024 or VL set), seeding temporary untrusted clock 2026-12-20 14:20");
        struct tm ftm{};
        ftm.tm_year = 2026 - 1900;
        ftm.tm_mon = 12 - 1;
        ftm.tm_mday = 20;
        ftm.tm_hour = 14;
        ftm.tm_min = 20;
        timeval tv{mktime(&ftm), 0};
        settimeofday(&tv, nullptr);
    }
}

uint32_t EspHal::monotonic_ms() const {
    return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
}

void EspHal::set_timezone_offset(int8_t offset_hours) {
    tz_offset_hours_ = static_cast<int8_t>(std::clamp<int>(offset_hours, -12, 14));
    const int offset_sec = static_cast<int>(tz_offset_hours_) * 3600;
    NtpServer::GetInstance().SetTimezone(offset_sec, "");
    if (deferred_legacy_rtc_restore_) {
        deferred_legacy_rtc_restore_ = false;
        restore_or_seed_rtc();
    }
    ESP_LOGI(kTag, "Timezone set to UTC%+d (%d s)", static_cast<int>(tz_offset_hours_), offset_sec);
}

void EspHal::set_ntp_auto_sync(bool on) {
    ntp_auto_sync_.store(on, std::memory_order_release);
    TimeServiceSetAutoTimeEnabled(on);
    TimeServiceSaveAutoTimeSetting();
}

void EspHal::set_rtc_sync_alarm(bool enabled, uint8_t hour, uint8_t minute) {
    s_rtc_alarm_armed_flag.store(enabled, std::memory_order_release);
    auto& rtc = Pcf8563::GetInstance();
    if (!rtc.IsReady()) return;
    if (enabled) {
        int utc_min = static_cast<int>(hour) * 60 + static_cast<int>(minute) - static_cast<int>(tz_offset_hours_) * 60;
        utc_min = ((utc_min % 1440) + 1440) % 1440;
        rtc.SetDailyAlarm(static_cast<uint8_t>(utc_min / 60), static_cast<uint8_t>(utc_min % 60));
    } else {
        rtc.ClearAlarm();
    }
}

void EspHal::maybe_trigger_auto_ntp_sync() {
    if (!ntp_auto_sync_.load(std::memory_order_acquire) ||
        !WifiStation::GetInstance().IsConnected() || !TimeServiceAutoTimeEnabled()) {
        return;
    }
    const int64_t now_us = esp_timer_get_time();
    const int64_t last_us = last_ntp_sync_us_.load(std::memory_order_acquire);
    if (last_us != 0 && (now_us - last_us) < 30LL * 60 * 1000000) return;
    const int64_t last_attempt_us = last_ntp_attempt_us_.load(std::memory_order_acquire);
    if (last_attempt_us != 0 && (now_us - last_attempt_us) < 5LL * 60 * 1000000) return;
    if (ntp_sync_in_flight_.exchange(true, std::memory_order_acq_rel)) return;
    last_ntp_attempt_us_.store(now_us, std::memory_order_release);
    auto spawned = FirmwareCreateTask([](void*) {
        if (s_instance_ && TimeServiceAutoTimeEnabled()) {
            if (s_instance_->sync_time_ntp()) {
                s_instance_->last_ntp_sync_us_.store(esp_timer_get_time(), std::memory_order_release);
            }
        }
        if (s_instance_) {
            s_instance_->ntp_sync_in_flight_.store(false, std::memory_order_release);
        }
        vTaskDelete(nullptr);
    }, "avocado_ntp", 6144, nullptr, 3, nullptr, 0, 0);
    if (spawned != pdPASS) {
        ntp_sync_in_flight_.store(false, std::memory_order_release);
    }
}

bool EspHal::sync_time_ntp() {
    if (!WifiStation::GetInstance().IsConnected()) {
        ESP_LOGW(kTag, "NTP sync skipped: Wi-Fi not connected");
        return false;
    }
    timeval tv{};
    if (!NtpServer::GetInstance().SyncTime(tv)) {
        ESP_LOGW(kTag, "NTP sync failed");
        return false;
    }
    const bool applied = TimeServiceApplyNetworkTime(tv, TimeServiceClockRevision(), /*force=*/true);
    if (applied) {
        clock_trusted_.store(true, std::memory_order_release);
        deferred_legacy_rtc_restore_ = false;
        const bool rtc_ok = TimeServiceStoreRtc();
        last_ntp_sync_us_.store(esp_timer_get_time(), std::memory_order_release);
        const auto dt = get_time();
        ESP_LOGI(kTag, "NTP synced: %04d-%02d-%02d %02d:%02d:%02d tz=UTC%+d rtc_ok=%d",
                 dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second,
                 static_cast<int>(tz_offset_hours_), rtc_ok);
        return true;
    }
    return false;
}

void EspHal::invalidate_battery_cache() {
    std::lock_guard<std::mutex> lk(battery_mu_);
    last_bat_poll_us_ = 0;
}

BatteryState EspHal::get_battery() const {
    std::lock_guard<std::mutex> lk(battery_mu_);
    const int64_t now_us = esp_timer_get_time();
    const bool cache_fresh = (last_bat_poll_us_ != 0 && (now_us - last_bat_poll_us_) < 30000000LL);
    const bool fail_backoff = (last_bat_fail_us_ != 0 && (now_us - last_bat_fail_us_) < 5000000LL);
    if (!cache_fresh && !fail_backoff) {
        BatteryState b{};
        b.percent = 0;
        b.millivolts = 0;
        b.gauge_model = cached_bat_.gauge_model;
        int lvl = 0;
        bool chg = false, dis = false;
        BatteryGauge::Sample sample{};
        auto& gauge = BatteryGauge::GetInstance();
        bool gauge_ok = false;
        if (gauge.GetBatteryLevel(lvl, chg, dis, &sample)) {
            gauge_ok = true;
            b.percent = static_cast<uint8_t>(std::clamp(lvl, 0, 100));
            if (sample.mv > 2500) b.millivolts = sample.mv;
            b.current_ma = sample.ma;
            b.remaining_mah = sample.remaining_mah;
            b.full_mah = sample.full_mah;
            b.design_mah = sample.design_mah;
            b.cycle_count = sample.cycle_count;
            b.soh_pct = static_cast<uint8_t>(std::min<uint16_t>(sample.soh_pct, 100));
        } else if (gauge.GetCachedBatteryLevel(lvl, chg, dis)) {
            gauge_ok = gauge.IsReady();
            b.percent = static_cast<uint8_t>(std::clamp(lvl, 0, 100));
        }
        if (const char* mdl = gauge.GetModelName()) b.gauge_model = mdl;
        if (!gauge_ok && b.current_ma == 0 && gauge.IsReady()) {
            int16_t ma = 0;
            if (gauge.ReadCurrentMa(ma)) b.current_ma = ma;
        }
        if (b.millivolts <= 2500) {
            uint16_t mv = 0;
            if (gauge.ReadVoltageMv(mv) && mv > 2500) {
                b.millivolts = mv;
                gauge_ok = true;
            }
        }
        if (cx25601n_is_ready()) {
            uint8_t st1 = 0;
            if (cx25601n_read_reg(0x1E, &st1) == ESP_OK) {
                const uint8_t chg_stat = static_cast<uint8_t>((st1 >> 3) & 0x03);
                const uint8_t vbus_stat = static_cast<uint8_t>(st1 & 0x07);
                if (chg_stat == CX25601N_CHG_STAT_CC ||
                    chg_stat == CX25601N_CHG_STAT_CV ||
                    chg_stat == CX25601N_CHG_STAT_TOPOFF) {
                    chg = true;
                } else if (vbus_stat > 0 && vbus_stat != 7 && b.percent < 100) {
                    chg = true;
                }
            }
        }
        b.charging = chg;
        b.charge_limit_ma = static_cast<uint16_t>(ChargerControl_GetChargeCurrentMa());
        cached_bat_ = b;
        // Avoid pinning 0% for 30s at early boot while backing off transient gauge I2C failures by 5s.
        if (gauge_ok && (gauge.IsReady() || b.millivolts > 2500)) {
            last_bat_poll_us_ = now_us;
            last_bat_fail_us_ = 0;
        } else {
            last_bat_fail_us_ = now_us;
        }
    }
    return cached_bat_;
}

void EspHal::trigger_haptic(uint16_t ms) {
    if (ms == 0) return;
    // Always dispatch asynchronously on priority-12 VibrationWorker (zero I2C stall on UI thread!)
    uint8_t idx = (ms <= 30) ? 0 : (ms <= 50 ? 1 : 2);
    Vibration_PulseFeedback(idx);
}

void EspHal::trigger_haptic_level(uint8_t level) {
    if (level == 0) return;
    uint8_t idx = static_cast<uint8_t>(std::min<uint8_t>(level, 3) - 1);
    Vibration_PulseFeedback(idx);
}

void EspHal::enter_sleep() {
    if (in_sleep_standby_) return;
    in_sleep_standby_ = true;
    // Never overwrite crystal PCF8563 with drifted ESP32 RC time on sleep entry!
    Frontlight::GetInstance().ForceAllLow();
    if (!audio_running_.load(std::memory_order_relaxed)) {
        BluetoothAudio_SetPa(false);
    }
    Accelerometer_SetReadingTracking(false, false);
    Accelerometer_ReleaseIntLine();
    if (AvocadoIsBlePagerActive()) BlePageTurnerSetStandby(true);
    if (wifi_on_ || wifi_ap_on_) {
        WifiRadio::GetInstance().PauseForSleep(true);
    }
    touch_input_set_hibernate(true);
    // Drop CPU to lowest power ceiling (DFS + CONFIG_PM_RTOS_IDLE_OPT idles automatically).
    PowerPolicy::GetInstance().SetCpuMode(PowerCpuMode::Saving);
    ESP_LOGI(kTag, "Entered low-power standby (touch/radios/FL off, CPU saving, keys live)");
}

void EspHal::exit_sleep() {
    (void)ExpanderButtonInput_ResumeAfterSleep();
    if (sd_parked_for_sleep_) {
        restore_sd_after_sleep();
    }
    if (!in_sleep_standby_) return;
    in_sleep_standby_ = false;
    if (rtc_dirty_after_sleep_) {
        TimeServiceRestoreRtc();
        rtc_dirty_after_sleep_ = false;
    }
    PowerPolicy::GetInstance().NotifyCpuActivity();
    set_cpu_power_mode(cpu_mode_);
    touch_locked_ = false;
    ::TouchLockSet(false);
    touch_input_set_hibernate(false);
    sync_accel_tracking();
    BatteryGauge::GetInstance().ResumeFromStandby();
    invalidate_battery_cache();
    (void)WifiRadio::GetInstance().ResumeFromSleep();
    if (AvocadoIsBlePagerActive()) BlePageTurnerSetStandby(false);
    ESP_LOGI(kTag, "Exited low-power standby (320 MHz burst + touch restored)");
}

bool EspHal::park_sd_for_sleep() {
    if (sd_parked_for_sleep_) return true;
    SdAccessQuiesce();
    for (int i = 0; i < 20 && !SdAccessIsIdle(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    const esp_err_t err = power_hw_sd_park();
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "park_sd_for_sleep failed: %s (idle=%d)", esp_err_to_name(err), SdAccessIsIdle() ? 1 : 0);
        SdAccessResume();
        return false;
    }
    sd_parked_for_sleep_ = true;
    return true;
}

void EspHal::restore_sd_after_sleep() {
    if (!sd_parked_for_sleep_) return;
    esp_err_t err = power_hw_sd_restore();
    if (err != ESP_OK || !SdmmcStorage_Ok()) {
        ESP_LOGW(kTag, "restore_sd_after_sleep retry: err=%s sd_ok=%d", esp_err_to_name(err), SdmmcStorage_Ok() ? 1 : 0);
        vTaskDelay(pdMS_TO_TICKS(50));
        (void)SdmmcStorage_Init();
    }
    SdAccessResume();
    sd_parked_for_sleep_ = false;
}

StandbyWakeReason EspHal::standby_sleep_step(uint32_t max_sleep_ms) {
    if (!in_sleep_standby_ || !sd_parked_for_sleep_ || epd_busy() ||
        audio_running_.load(std::memory_order_relaxed) || rec_active_) {
        return StandbyWakeReason::None;
    }
    const uint64_t sleep_us = static_cast<uint64_t>(std::max<uint32_t>(max_sleep_ms, 1000u)) * 1000ULL;
    const bool cut_bt_rail = (bt_mode_.load(std::memory_order_relaxed) == BtAudioMode::Off);
    const int wake_rc = avocado_s31_standby_sleep_once(sleep_us, cut_bt_rail);
    if (wake_rc == 2) {
        rtc_dirty_after_sleep_ = false;
        TimeServiceRestoreRtc();
        return StandbyWakeReason::RtcAlarm;
    }
    if (wake_rc == 1) {
        rtc_dirty_after_sleep_ = false;
        TimeServiceRestoreRtc();
        return StandbyWakeReason::Key;
    }
    if (wake_rc == 0) {
        rtc_dirty_after_sleep_ = true;
        return StandbyWakeReason::Timer;
    }
    return StandbyWakeReason::None;
}

void EspHal::drain_wakeup_keys() {
    (void)InputTakePowerClick();
    InputEvent ev{};
    while (InputTakeEvent(&ev)) {}
}

void EspHal::power_off() {
    // Never overwrite crystal PCF8563 with drifted ESP32 RC time on power-off!
    Frontlight::GetInstance().ForceAllLow();
    audio_stop();
    set_bt_audio_mode(BtAudioMode::Off);
    if (wifi_ap_on_) set_wifi_hotspot(false);
    set_wifi_enabled(false);
    set_ble_pager_enabled(false);
    if (standby_inhibit_held_) {
        PowerPolicy::GetInstance().Release(PowerNeed::StandbyInhibit);
        standby_inhibit_held_ = false;
    }
    // AvocadoApp already painted its Powered Off screen; cut hardware rails directly without CloudZao's ShowPoweredOffScreen().
    if (!s_preserve_sleep_on_poweroff.load(std::memory_order_acquire)) {
        restore_sd_after_sleep();
    }
    (void)power_hw_prepare_power_off();
    vTaskDelay(pdMS_TO_TICKS(80));
    for (int i = 0; i < 3; ++i) {
        (void)power_hw_power_off_pulse();
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    // If PMIC latch didn't drop SYS rail (e.g., on battery with pulse miss), force deep-sleep floor.
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_deep_sleep_start();
}

void EspHal::set_cpu_power_mode(CpuPowerMode mode) {
    cpu_mode_ = mode;
    // BOARD_CPU_SAVING_MHZ = {320, 320, 53}: keeps 320 MHz burst on active/EPD and drops cleanly to 40-53 MHz idle.
    PowerPolicy::GetInstance().SetCpuMode(
        mode == CpuPowerMode::PowerSaving ? PowerCpuMode::Saving : PowerCpuMode::Normal);
}

CpuPowerMode EspHal::cpu_power_mode() const { return cpu_mode_; }

void EspHal::set_cpu_work_boost(bool active) {
    auto& p = PowerPolicy::GetInstance();
    if (active) {
        bool acquired = false;
        (void)p.AcquireCpuWork(PowerCpuState::Active, acquired);
    } else {
        p.ReleaseCpuWork(PowerCpuState::Active);
    }
}

void EspHal::set_charge_limit_ma(uint16_t ma) {
    ChargerControl_SetChargeCurrentMa(static_cast<int>(ma));
}

uint16_t EspHal::charge_limit_ma() const {
    return static_cast<uint16_t>(ChargerControl_GetChargeCurrentMa());
}


}  // namespace avocado

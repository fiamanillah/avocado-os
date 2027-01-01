#include "hal/esp_hal_internal.h"
#include "infra/storage/settings.h"
#include <sys/time.h>

namespace avocado::esp_hal_internal {
std::atomic<bool> s_preserve_sleep_on_poweroff{true};
std::atomic<bool> s_rtc_alarm_armed_flag{false};
}  // namespace avocado::esp_hal_internal

bool AvocadoShouldPreserveSleepOnPowerOff() {
    return avocado::esp_hal_internal::s_preserve_sleep_on_poweroff.load(std::memory_order_acquire);
}
bool AvocadoRtcAlarmArmed() {
    return avocado::esp_hal_internal::s_rtc_alarm_armed_flag.load(std::memory_order_acquire);
}
void AvocadoDispatchBtUartRx(const std::vector<uint8_t>& data) {
    if (avocado::EspHal::s_instance_) {
        avocado::EspHal::s_instance_->on_bt_uart_rx(data);
    }
}

bool AvocadoIsEpdBusy() {
    return EpdGetStats().busy;
}

void AvocadoNotifyCpuActivity() {
    PowerPolicy::GetInstance().NotifyCpuActivity();
}

void AvocadoRequestFullRefresh() {
    if (auto* epd = LvAdapterEpdiy::Instance()) {
        epd->RequestFullOnNextCommit();
    } else {
        EpdRequestScreenChange(/*full_gc=*/true);
    }
}


namespace avocado {

using namespace esp_hal_internal;

EspHal* EspHal::s_instance_ = nullptr;

EspHal::EspHal() {
    s_instance_ = this;
    vcom_mv_ = std::clamp<int16_t>(static_cast<int16_t>(EpdGetVcomMv()), -2400, -1200);
    // Instant single-pass DU / GL16 refreshes (zero animation transitions, zero UI ghosting).
    EpdSetScreenEffect(EpdEffect::None);
    EpdSetReaderEffect(EpdEffect::None);
    // Full 100% PWM duty ensures crisp 35/50/70 ms coin-motor pulses every single tap!
    Vibration_SetIntensity(3);
    // Keep accelerometer pedometer off.
    Accelerometer_SetReadingTracking(false, false);
    // Initialize timezone from saved NVS without clobbering user setting; AvocadoApp::init()
    // applies SD cfg_.timezone_offset_hours + cfg_.ntp_auto_sync right after loading config.
    NtpServer::GetInstance().Initialize();
    tz_offset_hours_ = static_cast<int8_t>(std::clamp(NtpServer::GetInstance().UtcOffset() / 3600, -12, 14));
    const bool rtc_is_utc = Settings("clock").GetBool("rtc_utc");
    if (rtc_is_utc) {
        restore_or_seed_rtc();
    } else {
        // Legacy-local PCF8563 registers must wait until cfg_.timezone_offset_hours is applied
        // in AvocadoApp::init() before converting local->UTC, so NVS reset cannot shift dates.
        deferred_legacy_rtc_restore_ = true;
        clock_trusted_.store(false, std::memory_order_release);
    }
    // Prevent CloudZao's legacy 300s StandbyPresentation from hijacking Avocado OS sleep/standby.
    PowerPolicy::GetInstance().Acquire(PowerNeed::StandbyInhibit);
    standby_inhibit_held_ = true;
    // Initialize UART1 + BluetoothAudio lazily on demand (saves BT chip quiescent draw during reading).
    // PA stays OFF and I2S DMA stays unallocated until playback/recording/BT opens!
}

EspHal::~EspHal() {
    audio_stop();
    audio_rec_stop();
    if (audio_done_sem_) {
        vSemaphoreDelete(audio_done_sem_);
        audio_done_sem_ = nullptr;
    }
    if (rec_done_sem_) {
        vSemaphoreDelete(rec_done_sem_);
        rec_done_sem_ = nullptr;
    }
    if (wifi_ap_on_) {
        WifiRadio::GetInstance().StopAccessPoint(false);
        wifi_ap_on_ = false;
    }
    if (wifi_ap_power_held_) {
        PowerPolicy::GetInstance().Release(PowerNeed::UiKeepNet);
        wifi_ap_power_held_ = false;
    }
    if (wifi_power_held_) {
        PowerPolicy::GetInstance().Release(PowerNeed::ForegroundNetwork);
        wifi_power_held_ = false;
    }
    if (standby_inhibit_held_) {
        PowerPolicy::GetInstance().Release(PowerNeed::StandbyInhibit);
        standby_inhibit_held_ = false;
    }
    if (s_instance_ == this) s_instance_ = nullptr;
}


// ============================================================================
// Display & Frontlight (ED047TC2 + TPS65185 + Dual PWM)
// ============================================================================

void EspHal::set_frontlight(const FrontlightState& fl) {
    fl_ = fl;
    fl_.brightness = std::min<uint8_t>(fl_.brightness, 100);
    fl_.warmth = std::min<uint8_t>(fl_.warmth, 100);
    auto& drv = Frontlight::GetInstance();
    if (!drv.initialized()) return;
    if (!fl_.enabled || fl_.brightness == 0) {
        drv.SetEnabled(false);
        drv.ForceAllLow();
        return;
    }
    drv.SetWarmth(fl_.warmth);
    drv.SetEnabled(true);
    drv.SetBrightness(fl_.brightness, false);
}

FrontlightState EspHal::get_frontlight() const {
    return fl_;
}

static void wake_lvgl_refresh() {
    if (lv_display_t* disp = lv_display_get_default()) {
        if (lv_timer_t* rt = lv_display_get_refr_timer(disp)) {
            lv_timer_ready(rt);
        }
    }
}

void EspHal::request_full_refresh() {
    // Mark LVGL's next display commit as a clean full GC16 refresh and force LVGL to flush even on idle screens.
    if (auto* epd = LvAdapterEpdiy::Instance()) {
        epd->RequestFullOnNextCommit();
    } else {
        EpdRequestScreenChange(/*full_gc=*/true);
    }
    if (lv_obj_t* scr = lv_screen_active()) {
        lv_obj_invalidate(scr);
    }
    wake_lvgl_refresh();
}

void EspHal::request_clean_full_refresh() {
    // Physically clear leftover text polarization before painting grayscale covers/screens.
    EpdRequestCleanClearNextCommit();
    request_full_refresh();
}

void EspHal::set_refresh_mode(RefreshMode mode) {
    EpdRefreshProfile prof = EpdRefreshProfile::Balanced;
    if (mode == RefreshMode::Clear) prof = EpdRefreshProfile::Clear;
    else if (mode == RefreshMode::Fast) prof = EpdRefreshProfile::Fast;
    EpdSetRefreshProfile(prof);
}

void EspHal::set_vcom_mv(int16_t mv) {
    // Non-negotiable hardware safety guardrail: clamp strictly to [-2400, -1200] mV
    // and round to 10 mV steps required by EpdSetVcomMv().
    const int rounded = ((mv >= 0 ? mv + 5 : mv - 5) / 10) * 10;
    vcom_mv_ = static_cast<int16_t>(std::clamp(rounded, -2400, -1200));
    EpdSetVcomMv(static_cast<int>(vcom_mv_));
}

int16_t EspHal::get_vcom_mv() const {
    const int cur = EpdGetVcomMv();
    if (cur <= -1200 && cur >= -2400) {
        return static_cast<int16_t>(cur);
    }
    return vcom_mv_;
}

int16_t EspHal::get_factory_vcom_mv() const {
    const int st_mv = PanelVcomGetState().vcom_mv;
    if (st_mv <= -1200 && st_mv >= -2400) {
        return static_cast<int16_t>(st_mv);
    }
    const int cached = AvocadoGetCachedFactoryVcomMv();
    if (cached <= -1200 && cached >= -2400) {
        return static_cast<int16_t>(cached);
    }
    return -1600;
}

void EspHal::set_vcom_auto_mode(bool auto_mode) {
    AvocadoSetVcomManualOverride(!auto_mode);
}

void EspHal::set_epd_rail_autocut(bool on) {
    // Hardware rail shutoff is enforced unconditionally by epd_refresh.cc (epd_poweroff() after every waveform).
    ESP_LOGI(kTag, "TPS65185 rail auto-cut is always ON in hardware (requested=%s)", on ? "ON" : "OFF");
}

void EspHal::set_display_frozen(bool frozen) {
    if (frozen) {
        Display::WaitPanelIdle(1500);
    }
    if (auto* epd = LvAdapterEpdiy::Instance()) {
        epd->FreezeFlush(frozen);
    }
}

void EspHal::set_preserve_sleep_on_poweroff(bool preserve) {
    s_preserve_sleep_on_poweroff.store(preserve, std::memory_order_release);
}

void EspHal::set_reader_aa_mode(bool on) {
    EpdSetReaderAaEnabled(on);
}

void EspHal::set_page_image_role(void* lv_img, bool grayscale_aa, bool has_illustration) {
    if (!lv_img) return;
    EpdSetContentRole(static_cast<lv_obj_t*>(lv_img),
                      has_illustration
                          ? EpdContentRole::Illustration
                          : (grayscale_aa ? EpdContentRole::ReaderAntialias : EpdContentRole::Monochrome));
}

void EspHal::set_full_refresh_interval(uint8_t n) {
    EpdSetFullRefreshCount(static_cast<int>(n));
}

void EspHal::request_screen_change(bool full_gc, int direction, bool effect, bool clean_clear) {
    EpdSetScreenEffect(EpdEffect::None);
    EpdRequestScreenChange(full_gc, direction, effect, clean_clear);
    wake_lvgl_refresh();
}

void EspHal::request_ui_page_turn(int direction, bool effect) {
    EpdSetScreenEffect(EpdEffect::None);
    EpdRequestScreenChange(false, direction, effect);
    wake_lvgl_refresh();
}

void EspHal::request_page_turn(int direction, bool wave_effect) {
    EpdSetReaderEffect(EpdEffect::None);
    if (direction != 0) {
        EpdPageTurnArea area{};
        EpdRequestPageTurn(direction, area, wave_effect);
    }
    wake_lvgl_refresh();
}

void EspHal::set_display_inverted(bool inv) {
    set_display_orient(inv ? 3 : 0);
}

bool EspHal::display_inverted() const {
    return display_orient_ == 3;
}

void EspHal::set_display_orient(int orient) {
    orient = (orient == 1 || orient == 2 || orient == 3) ? orient : 0;
    if (display_orient_ == orient) return;
    display_orient_ = orient;
    int ui_orient = kDisplayUiPortrait;
    if (orient == 1) ui_orient = kDisplayUiLandLeft;
    else if (orient == 2) ui_orient = kDisplayUiLandRight;
    else if (orient == 3) ui_orient = kDisplayUiPortraitDown;
    DisplayUiSetOrient(ui_orient);
    if (lv_display_t* disp = lv_display_get_default()) {
        lv_display_send_event(disp, LV_EVENT_REFRESH, nullptr);
    }
    request_screen_change(true);
}

int EspHal::display_orient() const {
    return display_orient_;
}

void EspHal::sync_accel_tracking() {
    const bool need_accel = (accel_mode_ == AccelMode::TiltPageTurn) || orient_auto_ || face_down_sleep_;
    Accelerometer_SetReadingTracking(need_accel, /*rapid=*/(accel_mode_ == AccelMode::TiltPageTurn));
}

void EspHal::set_orientation_auto(bool on) {
    if (orient_auto_ == on) return;
    orient_auto_ = on;
    orient_pending_state_ = -1;
    orient_pending_since_us_ = 0;
    sync_accel_tracking();
}

void EspHal::set_face_down_sleep(bool on) {
    if (face_down_sleep_ == on) return;
    face_down_sleep_ = on;
    sync_accel_tracking();
}

bool EspHal::poll_face_down() {
    if (!face_down_sleep_ || !Accelerometer_Ok()) return false;
    int x = 0, y = 0, z = 0;
    if (!Accelerometer_GetReadingGravity(&x, &y, &z)) return false;
    // Flat face-down: on Metalio E-Ink 4 Plus SC7A20H, face-up reads z ~ -1000 mg and face-down reads z ~ +1000 mg.
    return (z > 750) && std::abs(x) < 450 && std::abs(y) < 450;
}

int EspHal::poll_orientation_mode() {
    if (!orient_auto_ || !Accelerometer_Ok()) return -1;
    int x = 0, y = 0, z = 0;
    if (!Accelerometer_GetReadingGravity(&x, &y, &z)) return -1;
    // SC7A20H on Metalio E-Ink 4 Plus: |X| dominates in Portrait, |Y| dominates in Landscape.
    int target = -1;
    if (std::abs(y) > 600 && std::abs(y) > std::abs(x)) {
        target = (y > 0) ? 1 : 2;
    } else if (std::abs(x) > 600 && std::abs(x) >= std::abs(y)) {
        target = 0;
    }
    if (target < 0 || target == display_orient_) {
        orient_pending_state_ = -1;
        orient_pending_since_us_ = 0;
        return -1;
    }
    const int64_t now_us = esp_timer_get_time();
    if (orient_pending_state_ != target) {
        orient_pending_state_ = target;
        orient_pending_since_us_ = now_us;
        return -1;
    }
    if (now_us - orient_pending_since_us_ >= 600000LL) {
        orient_pending_state_ = -1;
        orient_pending_since_us_ = 0;
        return target;
    }
    return -1;
}

bool EspHal::capture_screenshot_bmp(const std::string& path) {
    Display::WaitPanelIdle(1500);
    const EpdFrameBuffer fb = EpdGetFrameBuffer();
    if (!fb.pixels || fb.width < 1216 || fb.height < 684) {
        ESP_LOGW(kTag, "capture_screenshot_bmp: framebuffer unavailable");
        return false;
    }
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;
    std::vector<char> io_buf(16384);
    (void)std::setvbuf(fp, io_buf.data(), _IOFBF, io_buf.size());

    constexpr uint32_t kW = 684;
    constexpr uint32_t kH = 1216;
    constexpr uint32_t kRowStride = ((kW + 1) / 2 + 3) & ~3u;  // 344 bytes (4-byte aligned)
    constexpr uint32_t kPixelBytes = kRowStride * kH;
    constexpr uint32_t kHeaderSize = 14 + 40 + 64;
    constexpr uint32_t kFileSize = kHeaderSize + kPixelBytes;

    auto put16 = [](uint8_t* p, uint16_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; };
    auto put32 = [](uint8_t* p, uint32_t v) {
        p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF;
    };
    uint8_t hdr[14 + 40] = {};
    hdr[0] = 'B'; hdr[1] = 'M';
    put32(hdr + 2, kFileSize);
    put32(hdr + 10, kHeaderSize);
    put32(hdr + 14, 40);
    put32(hdr + 18, kW);
    put32(hdr + 22, kH);
    put16(hdr + 26, 1);
    put16(hdr + 28, 4);
    put32(hdr + 34, kPixelBytes);
    uint8_t pal[64] = {};
    for (int i = 0; i < 16; ++i) {
        uint8_t g = static_cast<uint8_t>(i * 17);
        pal[i * 4 + 0] = g;
        pal[i * 4 + 1] = g;
        pal[i * 4 + 2] = g;
        pal[i * 4 + 3] = 0;
    }
    bool ok = (std::fwrite(hdr, 1, sizeof(hdr), fp) == sizeof(hdr)) &&
              (std::fwrite(pal, 1, sizeof(pal), fp) == sizeof(pal));

    uint8_t row[kRowStride];
    const int log_w = std::max(1, DisplayUiLogW());
    const int log_h = std::max(1, DisplayUiLogH());
    const int off_x = (static_cast<int>(kW) - log_w) / 2;
    const int off_y = (static_cast<int>(kH) - log_h) / 2;
    const int max_lx = log_w - 1;
    const int max_ly = log_h - 1;

    // Sample linear panel-mapping origin and steps once so the 831k-pixel loop avoids virtual/transform calls.
    int px0 = 0, py0 = 0, px_x1 = 0, py_x1 = 0, px_y1 = 0, py_y1 = 0, px_far = 0, py_far = 0;
    DisplayUiLogicalToPanel(0, 0, &px0, &py0);
    DisplayUiLogicalToPanel(max_lx > 0 ? 1 : 0, 0, &px_x1, &py_x1);
    DisplayUiLogicalToPanel(0, max_ly > 0 ? 1 : 0, &px_y1, &py_y1);
    DisplayUiLogicalToPanel(max_lx, max_ly, &px_far, &py_far);
    const int dpx_dx = max_lx > 0 ? (px_x1 - px0) : 0;
    const int dpy_dx = max_lx > 0 ? (py_x1 - py0) : 0;
    const int dpx_dy = max_ly > 0 ? (px_y1 - px0) : 0;
    const int dpy_dy = max_ly > 0 ? (py_y1 - py0) : 0;
    const bool affine_fast = (px0 + max_lx * dpx_dx + max_ly * dpx_dy == px_far) &&
                             (py0 + max_lx * dpy_dx + max_ly * dpy_dy == py_far);

    auto read_panel_nibble = [&](int px, int py) -> uint8_t {
        if (px < 0 || px >= fb.width || py < 0 || py >= fb.height) return 0x0F;
        const uint8_t byte = fb.pixels[py * fb.stride + (px >> 1)];
        return static_cast<uint8_t>((px & 1) ? ((byte >> 4) & 0x0F) : (byte & 0x0F));
    };

    auto read_nibble_exact = [&](int clx, int cly) -> uint8_t {
        int px = 0, py = 0;
        DisplayUiLogicalToPanel(clx, cly, &px, &py);
        return read_panel_nibble(px, py);
    };

    for (int y = static_cast<int>(kH) - 1; y >= 0 && ok; --y) {
        std::memset(row, 0xFF, sizeof(row));
        const int cly = std::clamp(y - off_y, 0, max_ly);
        if (affine_fast) {
            const int row_px0 = px0 + cly * dpx_dy;
            const int row_py0 = py0 + cly * dpy_dy;
            for (int x = 0; x < static_cast<int>(kW); x += 2) {
                const int clx0 = std::clamp(x - off_x, 0, max_lx);
                const int clx1 = std::clamp(x + 1 - off_x, 0, max_lx);
                const uint8_t hi = read_panel_nibble(row_px0 + clx0 * dpx_dx, row_py0 + clx0 * dpy_dx);
                const uint8_t lo = read_panel_nibble(row_px0 + clx1 * dpx_dx, row_py0 + clx1 * dpy_dx);
                row[x >> 1] = static_cast<uint8_t>((hi << 4) | (lo & 0x0F));
            }
        } else {
            for (int x = 0; x < static_cast<int>(kW); x += 2) {
                const int clx0 = std::clamp(x - off_x, 0, max_lx);
                const int clx1 = std::clamp(x + 1 - off_x, 0, max_lx);
                const uint8_t hi = read_nibble_exact(clx0, cly);
                const uint8_t lo = read_nibble_exact(clx1, cly);
                row[x >> 1] = static_cast<uint8_t>((hi << 4) | (lo & 0x0F));
            }
        }
        if (std::fwrite(row, 1, kRowStride, fp) != kRowStride) ok = false;
    }
    std::fflush(fp);
    std::fclose(fp);
    if (!ok) {
        std::remove(path.c_str());
        return false;
    }
    ESP_LOGI(kTag, "Saved 4-bit screenshot BMP -> %s (%u bytes)", path.c_str(), static_cast<unsigned>(kFileSize));
    return true;
}

bool EspHal::epd_busy() const {
    return EpdGetStats().busy;
}

bool EspHal::touch_active() const {
    return ::TouchUiFingerIsDown() || ::TouchUiHasPendingEdges();
}

void EspHal::set_touch_locked(bool locked) {
    if (touch_locked_ == locked) return;
    touch_locked_ = locked;
    ::TouchLockSet(locked);
}

bool EspHal::input_pending() const {
    return touch_active() || ::InputHasPendingEvents();
}


}  // namespace avocado

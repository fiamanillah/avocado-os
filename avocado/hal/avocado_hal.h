#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace avocado {

// Exact 4.7" Metalio E-Ink 4 Plus portrait dimensions (ED047TC2)
inline constexpr int kDisplayWidth = 684;
inline constexpr int kDisplayHeight = 1216;

// All 7 physical/bezel keys on Metalio E-Ink 4 Plus + BLE Page Turner inputs
enum class HardwareKey : uint8_t {
    Power = 0,      // Side Power (TCA9555 P1.7)
    Boot,           // Side Boot / AI key
    VolumeUp,       // Side Volume + (TCA9555 P1.0)
    VolumeDown,     // Side Volume - (TCA9555 P1.1)
    BezelPrev,      // Bottom-left cover capacitive key
    BezelHome,      // Bottom-center cover capacitive key
    BezelNext,      // Bottom-right cover capacitive key
    BlePrev,        // Paired BLE page turner Prev
    BleNext,        // Paired BLE page turner Next
    ScreenshotCombo,// Simultaneous Vol+ + Vol- hardware chord
    Count
};

enum class KeyPressType : uint8_t {
    Short = 0,
    Long,
    Double,
    HoldStart,
    HoldRelease,
};

enum class RefreshMode : uint8_t {
    Clear = 0,
    Balanced,
    Fast,
};

enum class BtAudioMode : uint8_t {
    Off = 0,        // AT+MODE=4 low-power sleep
    Speaker,        // AT+MODE=1 onboard speaker
    HeadphonesTx,   // AT+MODE=2 external BT A2DP transmit
};

enum class CpuPowerMode : uint8_t {
    PowerSaving = 0,
    Normal,
};

struct FrontlightState {
    bool enabled = true;
    uint8_t brightness = 35;  // 0..100
    uint8_t warmth = 45;      // 0 (cool) .. 100 (warm)
};

struct BatteryState {
    uint8_t percent = 84;
    uint16_t millivolts = 4020;
    int16_t current_ma = 0;  // Negative = discharging, positive = charging, 0 = unknown/sim
    bool charging = false;
    uint16_t charge_limit_ma = 1000;  // CX25601N: 500 or 1000 mA
    uint16_t remaining_mah = 0;
    uint16_t full_mah = 0;
    uint16_t design_mah = 0;
    uint16_t cycle_count = 0;
    uint8_t soh_pct = 0;
    std::string gauge_model;
};

enum class StandbyWakeReason : uint8_t {
    None = 0,   // No hardware sleep entered (sim / charging / busy)
    Timer,      // Timed wakeup (e.g. Auto Power-Off check)
    Key,        // Physical key woke device from light sleep
    RtcAlarm,   // PCF8563 scheduled daily sync alarm woke device
};

struct RtcDateTime {
    int year = 2026;
    int month = 12;
    int day = 19;
    int hour = 15;
    int minute = 45;
    int second = 0;
};

struct HttpResponse {
    int status_code = 0;
    std::string body;
    std::string error;
};

struct WifiNetwork {
    std::string ssid;
    int8_t rssi = -60;
    bool secured = true;
};

struct BtDevice {
    std::string name;
    std::string addr;
    int8_t rssi = -60;
    bool paired = false;
    bool connected = false;
    bool is_audio = true;  // true=BT A2DP Audio, false=BLE HID Page Turner
};

enum class UsbMscState : uint8_t {
    Off = 0,
    ConnectedHost,  // Exported to PC over USB-C (local SD access paused)
    LocalIdle,      // Armed, waiting for USB host mount
    Error,
};

enum class AccelMode : uint8_t {
    Off = 0,          // SC7A20H powered down (pedometer/step-counter NEVER enabled)
    TiltPageTurn,     // Active only in Reader when tilt page-turn is enabled
};

enum class AccelGesture : uint8_t {
    None = 0,
    TiltNext,
    TiltPrev,
    ShakeRefresh,
};

struct OtaInfo {
    std::string running_version = "0.8.67";
    std::string running_partition = "ota_0";
    uint32_t max_ota_bytes = 5u * 1024u * 1024u;  // 5 MB slot (16m.csv)
    bool ota_supported = true;
};

using TransferProgressCb = std::function<void(uint64_t downloaded_bytes, uint64_t total_bytes)>;

struct Hal {
    // Display & E-Ink frontlight
    virtual void set_frontlight(const FrontlightState& fl) = 0;
    virtual FrontlightState get_frontlight() const = 0;
    virtual void request_full_refresh() = 0;
    virtual void request_clean_full_refresh() { request_full_refresh(); }
    virtual void request_screen_change(bool full_gc = false, int direction = 0, bool effect = false,
                                       bool clean_clear = false) {
        (void)direction;
        (void)effect;
        if (clean_clear) request_clean_full_refresh();
        else if (full_gc) request_full_refresh();
    }
    virtual void request_ui_page_turn(int direction, bool effect = false) {
        (void)direction;
        (void)effect;
    }
    virtual void request_page_turn(int direction, bool effect = false) {
        (void)direction;
        (void)effect;
    }
    virtual void set_refresh_mode(RefreshMode mode) = 0;
    // TPS65185 PMIC VCOM white-level calibration (ED047TC2 safe range: -2400..-1200 mV)
    virtual void set_vcom_mv(int16_t mv) { (void)mv; }
    virtual int16_t get_vcom_mv() const { return -1600; }
    virtual int16_t get_factory_vcom_mv() const { return -1600; }
    virtual void set_vcom_auto_mode(bool auto_mode) { (void)auto_mode; }
    virtual void set_epd_rail_autocut(bool on) { (void)on; }
    virtual void set_display_frozen(bool frozen) { (void)frozen; }
    virtual void set_preserve_sleep_on_poweroff(bool preserve) { (void)preserve; }
    virtual void set_reader_aa_mode(bool on) { (void)on; }
    virtual void set_page_image_role(void* lv_img, bool grayscale_aa, bool has_illustration = false) {
        (void)lv_img; (void)grayscale_aa; (void)has_illustration;
    }
    virtual void set_full_refresh_interval(uint8_t n) { (void)n; }
    virtual void set_display_inverted(bool inv) { (void)inv; }
    virtual bool display_inverted() const { return false; }
    // Reader-only orientation: 0=Portrait, 1=LandscapeLeft, 2=LandscapeRight
    virtual void set_display_orient(int orient) { set_display_inverted(orient == 3); }
    virtual int display_orient() const { return display_inverted() ? 3 : 0; }
    // Returns -1 (no change / disabled), 0 (Portrait), 1 (LandscapeLeft), or 2 (LandscapeRight)
    virtual int poll_orientation_mode() { return -1; }
    virtual void set_orientation_auto(bool on) { (void)on; }
    virtual void set_face_down_sleep(bool on) { (void)on; }
    virtual bool poll_face_down() { return false; }
    virtual bool capture_screenshot_bmp(const std::string& path) { (void)path; return false; }
    virtual bool epd_busy() const { return false; }
    virtual bool touch_active() const { return false; }
    virtual void set_touch_locked(bool locked) { (void)locked; }
    virtual bool touch_locked() const { return false; }
    virtual bool input_pending() const { return touch_active(); }

    // Connectivity & Bluetooth
    virtual void set_wifi_enabled(bool on) = 0;
    virtual bool wifi_enabled() const = 0;
    virtual bool set_wifi_hotspot(bool on, const std::string& ssid = "Avocado-EInk4") {
        (void)ssid;
        set_wifi_enabled(on);
        return on;
    }
    virtual bool wifi_hotspot_active() const { return false; }
    virtual std::string hotspot_password() const { return ""; }
    virtual std::string wifi_ssid() const = 0;
    virtual std::string local_ip() const = 0;
    virtual std::vector<WifiNetwork> scan_wifi() { return {}; }
    virtual std::vector<std::string> saved_wifi_ssids() const { return {}; }
    virtual bool connect_wifi(const std::string& ssid, const std::string& password) {
        (void)ssid; (void)password;
        return false;
    }
    virtual bool connect_saved_wifi(const std::string& ssid) {
        (void)ssid;
        return false;
    }
    virtual void cancel_wifi_connect() {}
    virtual bool forget_wifi(const std::string& ssid) {
        (void)ssid;
        return false;
    }

    virtual void set_bt_audio_mode(BtAudioMode mode) = 0;
    virtual BtAudioMode bt_audio_mode() const = 0;
    virtual std::string bt_audio_device() const = 0;
    virtual std::string bt_audio_connected_addr() const { return ""; }
    virtual bool bt_audio_is_connected() const {
        return !bt_audio_connected_addr().empty() || !bt_audio_device().empty();
    }
    virtual std::vector<BtDevice> scan_bt_audio() { return {}; }
    virtual std::vector<BtDevice> peek_bt_audio_scan() const { return {}; }
    virtual bool connect_bt_audio(const std::string& addr) { (void)addr; return false; }
    virtual void disconnect_bt_audio() {}
    virtual bool forget_bt_audio(const std::string& addr) { (void)addr; return false; }

    virtual void set_ble_pager_enabled(bool on) = 0;
    virtual bool ble_pager_enabled() const = 0;
    virtual std::string ble_pager_name() const = 0;
    virtual std::vector<BtDevice> scan_ble_devices() { return {}; }
    virtual bool connect_ble_device(const std::string& addr) { (void)addr; return false; }
    virtual bool forget_ble_device(const std::string& addr) { (void)addr; return false; }

    // USB Mass Storage (TinyUSB HS MSC on ESP32-S31)
    virtual bool set_usb_msc_enabled(bool on) { (void)on; return false; }
    virtual UsbMscState usb_msc_state() const { return UsbMscState::Off; }

    // Storage root (real: "/sdcard", simulator: "./simulator/sim_sdcard")
    virtual std::string sd_root() const = 0;

    // RTC, Battery, Haptics & Power
    virtual RtcDateTime get_time() const = 0;
    virtual bool set_time(const RtcDateTime& dt) = 0;
    virtual bool time_is_trusted() const { return true; }
    virtual uint32_t monotonic_ms() const { return 0; }
    virtual void set_timezone_offset(int8_t offset_hours) { (void)offset_hours; }
    virtual void set_ntp_auto_sync(bool on) { (void)on; }
    virtual bool sync_time_ntp() { return false; }
    virtual void set_rtc_sync_alarm(bool enabled, uint8_t hour, uint8_t minute) {
        (void)enabled; (void)hour; (void)minute;
    }
    virtual BatteryState get_battery() const = 0;
    virtual void invalidate_battery_cache() {}
    virtual void trigger_haptic(uint16_t ms) = 0;
    virtual void trigger_haptic_level(uint8_t level) {
        static constexpr uint16_t kPulseMs[4] = {0, 35, 50, 70};
        if (level > 0 && level <= 3) trigger_haptic(kPulseMs[level]);
    }
    virtual void enter_sleep() = 0;
    virtual void exit_sleep() {}
    virtual bool park_sd_for_sleep() { return true; }
    virtual void restore_sd_after_sleep() {}
    virtual StandbyWakeReason standby_sleep_step(uint32_t max_sleep_ms) {
        (void)max_sleep_ms;
        return StandbyWakeReason::None;
    }
    virtual void drain_wakeup_keys() {}
    virtual void power_off() = 0;
    virtual void set_cpu_power_mode(CpuPowerMode mode) { (void)mode; }
    virtual CpuPowerMode cpu_power_mode() const { return CpuPowerMode::PowerSaving; }
    virtual void set_cpu_work_boost(bool active) { (void)active; }
    virtual void set_charge_limit_ma(uint16_t ma) { (void)ma; }
    virtual uint16_t charge_limit_ma() const { return 1000; }

    // Audio PCM output (Simulator: SDL2 audio; ESP32-S31: I2S -> Speaker / UART1 BT)
    virtual bool audio_open(int sample_rate, int channels) { (void)sample_rate; (void)channels; return false; }
    virtual void audio_set_speed(int speed_x100) { (void)speed_x100; }
    virtual void audio_queue_pcm(const int16_t* samples, size_t count) { (void)samples; (void)count; }
    virtual uint32_t audio_queued_bytes() const { return 0; }
    virtual uint32_t audio_queued_ms() const { return 0; }
    virtual uint32_t audio_free_input_frames() const { return 65536u; }
    virtual void audio_clear_queue() {}
    virtual void audio_pause(bool paused) { (void)paused; }
    virtual void audio_stop() {}
    virtual void set_audio_volume(uint8_t pct) { (void)pct; }
    virtual uint8_t audio_volume() const { return 80; }

    // Audio PCM microphone capture (16 kHz mono; ESP32-S31: I2S DIN GPIO45)
    virtual bool audio_rec_start(int sample_rate) { (void)sample_rate; return false; }
    virtual size_t audio_rec_read_pcm(int16_t* dst, size_t max_samples) {
        (void)dst; (void)max_samples;
        return 0;
    }
    virtual void audio_rec_stop() {}

    // Portable HTTPS client (Simulator: libcurl; ESP32-S31: esp_http_client)
    virtual HttpResponse http_request(const std::string& method, const std::string& url,
                                      const std::vector<std::string>& headers,
                                      const std::string& body) {
        (void)method; (void)url; (void)headers; (void)body;
        return {0, "", "HTTP client not implemented"};
    }
    virtual bool http_download_file(const std::string& url,
                                    const std::vector<std::string>& headers,
                                    const std::string& dest_path,
                                    std::string* err_out = nullptr,
                                    TransferProgressCb progress_cb = nullptr,
                                    const std::atomic<bool>* cancel_flag = nullptr) {
        (void)url; (void)headers; (void)dest_path; (void)progress_cb; (void)cancel_flag;
        if (err_out) *err_out = "HTTP download not implemented";
        return false;
    }

    // Accelerometer (SC7A20H: strictly page-turn/refresh when enabled; NO pedometer/speedometer)
    virtual void set_accel_mode(AccelMode mode) { (void)mode; }
    virtual AccelMode accel_mode() const { return AccelMode::Off; }
    virtual AccelGesture poll_accel_gesture() { return AccelGesture::None; }

    // Firmware OTA Update (ESP32-S31 dual 5 MB ota_0 / ota_1 slots)
    virtual OtaInfo get_ota_info() const { return OtaInfo{}; }
    virtual bool ota_apply_file(const std::string& bin_path, std::string* err_out = nullptr) {
        (void)bin_path;
        if (err_out) *err_out = "OTA not implemented on this HAL";
        return false;
    }
    virtual void reboot() {}

    // SD-card RISC-V ELF plugins (ESP32-S31 esp_elf loader)
    struct PluginTextPrompt {
        std::string title;
        std::string placeholder;
        std::string initial;
        int max_len = 64;
        std::function<void(const std::string&)> on_submit;
    };
    virtual void set_plugin_fonts(const void* xs, const void* sm, const void* md, const void* lg,
                                  const void* icon_sm = nullptr, const void* xl = nullptr,
                                  const void* icon_lg = nullptr, bool clock_24h = false) {
        (void)xs; (void)sm; (void)md; (void)lg; (void)icon_sm; (void)xl; (void)icon_lg; (void)clock_24h;
    }
    virtual void set_plugin_prompt_handler(std::function<void(PluginTextPrompt)> fn) { (void)fn; }
    virtual bool launch_plugin(const std::string& elf_path, void* lv_root, int w, int h,
                               std::string* err_out = nullptr) {
        (void)elf_path; (void)lv_root; (void)w; (void)h;
        if (err_out) *err_out = "ELF plugins run on ESP32-S31 hardware";
        return false;
    }
    virtual void close_plugin() {}
    virtual void tick_plugin() {}
    virtual bool consume_plugin_exit_request() { return false; }

    // Diagnostics / HUD log
    virtual void log(const char* tag, const std::string& msg) = 0;

    virtual ~Hal() = default;
};

struct ScopedCpuWorkBoost {
    Hal& hal;
    explicit ScopedCpuWorkBoost(Hal& h) : hal(h) { hal.set_cpu_work_boost(true); }
    ~ScopedCpuWorkBoost() { hal.set_cpu_work_boost(false); }
    ScopedCpuWorkBoost(const ScopedCpuWorkBoost&) = delete;
    ScopedCpuWorkBoost& operator=(const ScopedCpuWorkBoost&) = delete;
};

const char* hardware_key_name(HardwareKey key);

}  // namespace avocado

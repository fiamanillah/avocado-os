#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "avocado/hal/avocado_hal.h"

void AvocadoDispatchBtUartRx(const std::vector<uint8_t>& data);

namespace avocado {

// Hardware Abstraction Layer for Metalio E-Ink 4 Plus (ESP32-S31, 470-global).
// Binds all portable Avocado OS subsystems cleanly to verified board drivers
// while enforcing low-power defaults and TPS65185 VCOM voltage safety limits.
class EspHal final : public Hal {
public:
    EspHal();
    ~EspHal() override;

    // Display & E-Ink frontlight (ED047TC2 + TPS65185 + Dual PWM Cool/Warm)
    void set_frontlight(const FrontlightState& fl) override;
    FrontlightState get_frontlight() const override;
    void request_full_refresh() override;
    void request_clean_full_refresh() override;
    void request_screen_change(bool full_gc = false, int direction = 0, bool effect = false,
                               bool clean_clear = false) override;
    void request_ui_page_turn(int direction, bool effect = false) override;
    void request_page_turn(int direction, bool wave_effect) override;
    void set_refresh_mode(RefreshMode mode) override;
    void set_vcom_mv(int16_t mv) override;
    int16_t get_vcom_mv() const override;
    int16_t get_factory_vcom_mv() const override;
    void set_vcom_auto_mode(bool auto_mode) override;
    void set_epd_rail_autocut(bool on) override;
    void set_display_frozen(bool frozen) override;
    void set_preserve_sleep_on_poweroff(bool preserve) override;
    void set_reader_aa_mode(bool on) override;
    void set_page_image_role(void* lv_img, bool grayscale_aa, bool has_illustration = false) override;
    void set_full_refresh_interval(uint8_t n) override;
    void set_display_inverted(bool inv) override;
    bool display_inverted() const override;
    void set_display_orient(int orient) override;
    int display_orient() const override;
    void set_orientation_auto(bool on) override;
    int poll_orientation_mode() override;
    void set_face_down_sleep(bool on) override;
    bool poll_face_down() override;
    bool capture_screenshot_bmp(const std::string& path) override;
    bool epd_busy() const override;
    bool touch_active() const override;
    void set_touch_locked(bool locked) override;
    bool touch_locked() const override { return touch_locked_; }
    bool input_pending() const override;

    // Connectivity & Bluetooth (strictly OFF by default; on-demand only)
    void set_wifi_enabled(bool on) override;
    bool wifi_enabled() const override;
    bool set_wifi_hotspot(bool on, const std::string& ssid = "Avocado-EInk4") override;
    bool wifi_hotspot_active() const override;
    std::string hotspot_password() const override;
    std::string wifi_ssid() const override;
    std::string local_ip() const override;
    std::vector<WifiNetwork> scan_wifi() override;
    std::vector<std::string> saved_wifi_ssids() const override;
    bool connect_wifi(const std::string& ssid, const std::string& password) override;
    bool connect_saved_wifi(const std::string& ssid) override;
    void cancel_wifi_connect() override;
    bool forget_wifi(const std::string& ssid) override;

    void set_bt_audio_mode(BtAudioMode mode) override;
    BtAudioMode bt_audio_mode() const override;
    std::string bt_audio_device() const override;
    std::string bt_audio_connected_addr() const override;
    bool bt_audio_is_connected() const override;
    std::vector<BtDevice> scan_bt_audio() override;
    std::vector<BtDevice> peek_bt_audio_scan() const override;
    bool connect_bt_audio(const std::string& addr) override;
    void disconnect_bt_audio() override;
    bool forget_bt_audio(const std::string& addr) override;

    void set_ble_pager_enabled(bool on) override;
    bool ble_pager_enabled() const override;
    std::string ble_pager_name() const override;
    std::vector<BtDevice> scan_ble_devices() override;
    bool connect_ble_device(const std::string& addr) override;
    bool forget_ble_device(const std::string& addr) override;

    // USB Mass Storage (TinyUSB HS MSC on ESP32-S31 UTMI PHY)
    bool set_usb_msc_enabled(bool on) override;
    UsbMscState usb_msc_state() const override;

    // Storage root (SDMMC 4-bit FATFS)
    std::string sd_root() const override { return "/sdcard"; }

    // RTC (PCF8563), Battery (BQ27220/CX2271 + CX25601N), Haptics & Power
    RtcDateTime get_time() const override;
    bool set_time(const RtcDateTime& dt) override;
    bool time_is_trusted() const override { return clock_trusted_.load(std::memory_order_acquire); }
    uint32_t monotonic_ms() const override;
    void set_timezone_offset(int8_t offset_hours) override;
    void set_ntp_auto_sync(bool on) override;
    bool sync_time_ntp() override;
    void set_rtc_sync_alarm(bool enabled, uint8_t hour, uint8_t minute) override;
    BatteryState get_battery() const override;
    void invalidate_battery_cache() override;
    void trigger_haptic(uint16_t ms) override;
    void trigger_haptic_level(uint8_t level) override;
    void enter_sleep() override;
    void exit_sleep() override;
    bool park_sd_for_sleep() override;
    void restore_sd_after_sleep() override;
    StandbyWakeReason standby_sleep_step(uint32_t max_sleep_ms) override;
    void drain_wakeup_keys() override;
    void power_off() override;
    void set_cpu_power_mode(CpuPowerMode mode) override;
    CpuPowerMode cpu_power_mode() const override;
    void set_cpu_work_boost(bool active) override;
    void set_charge_limit_ma(uint16_t ma) override;
    uint16_t charge_limit_ma() const override;

    // Audio PCM output (I2S Duplex -> Speaker / UART1 BT Audio)
    bool audio_open(int sample_rate, int channels) override;
    void audio_set_speed(int speed_x100) override;
    void audio_queue_pcm(const int16_t* samples, size_t count) override;
    uint32_t audio_queued_bytes() const override;
    uint32_t audio_queued_ms() const override;
    uint32_t audio_free_input_frames() const override;
    void audio_clear_queue() override;
    void audio_pause(bool paused) override;
    void audio_stop() override;
    void set_audio_volume(uint8_t pct) override;
    uint8_t audio_volume() const override;

    // Audio PCM microphone capture (16 kHz mono I2S DIN GPIO45)
    bool audio_rec_start(int sample_rate) override;
    size_t audio_rec_read_pcm(int16_t* dst, size_t max_samples) override;
    void audio_rec_stop() override;

    // HTTPS Client & Streaming Download (esp_http_client + mbedTLS cert bundle)
    HttpResponse http_request(const std::string& method, const std::string& url,
                              const std::vector<std::string>& headers,
                              const std::string& body) override;
    bool http_download_file(const std::string& url,
                            const std::vector<std::string>& headers,
                            const std::string& dest_path,
                            std::string* err_out = nullptr,
                            TransferProgressCb progress_cb = nullptr,
                            const std::atomic<bool>* cancel_flag = nullptr) override;

    // Accelerometer (SC7A20H: Tilt Page-Turn / Shake Refresh ONLY; pedometer permanently OFF)
    void set_accel_mode(AccelMode mode) override;
    AccelMode accel_mode() const override;
    AccelGesture poll_accel_gesture() override;

    // Dual 5 MB OTA Firmware Update (esp_ota_ops + automatic rollback)
    OtaInfo get_ota_info() const override;
    bool ota_apply_file(const std::string& bin_path, std::string* err_out = nullptr) override;
    void reboot() override;

    // SD-card RISC-V ELF plugins
    void set_plugin_fonts(const void* xs, const void* sm, const void* md, const void* lg,
                          const void* icon_sm = nullptr, const void* xl = nullptr,
                          const void* icon_lg = nullptr, bool clock_24h = false) override;
    void set_plugin_prompt_handler(std::function<void(PluginTextPrompt)> fn) override;
    bool launch_plugin(const std::string& elf_path, void* lv_root, int w, int h,
                       std::string* err_out = nullptr) override;
    void close_plugin() override;
    void tick_plugin() override;
    bool consume_plugin_exit_request() override;

    // Diagnostics logging (ESP_LOGI)
    void log(const char* tag, const std::string& msg) override;

private:
    static void audio_tx_task_entry(void* arg);
    void audio_tx_loop();
    static void audio_rx_task_entry(void* arg);
    void audio_rx_loop();
    void stop_audio_task_only();
    bool start_audio_task();
    bool stop_wifi_sta_locked();
    bool stop_wifi_ap_locked();
    void ensure_bt_audio_init();
    void send_bt_uart_at(const char* cmd);
    void on_bt_uart_rx(const std::vector<uint8_t>& data);
    bool recover_bt_chip_once();
    void sync_accel_tracking();
    void maybe_trigger_auto_ntp_sync();
    friend void ::AvocadoDispatchBtUartRx(const std::vector<uint8_t>& data);
    static EspHal* s_instance_;

    FrontlightState fl_{};
    int16_t vcom_mv_ = -1600;

    struct WifiApCacheEntry {
        std::string ssid;
        int8_t rssi = -127;
        uint8_t channel = 0;
        uint8_t authmode = 0;
        bool multi_bssid = false;
        int64_t seen_us = 0;
    };

    mutable std::mutex wifi_mu_;
    std::vector<WifiApCacheEntry> wifi_scan_cache_;
    std::string hotspot_pass_;
    std::atomic<bool> wifi_abort_{false};
    std::atomic<bool> wifi_on_{false};
    std::atomic<bool> wifi_power_held_{false};
    std::atomic<bool> wifi_ap_on_{false};
    std::atomic<bool> wifi_ap_power_held_{false};
    std::atomic<bool> bt_audio_inited_{false};
    std::once_flag bt_init_once_;
    std::atomic<bool> bt_reset_attempted_{false};
    std::atomic<bool> bt_tx_mode_ready_{false};
    std::atomic<bool> bt_tx_connected_{false};
    std::atomic<bool> bt_connect_failed_{false};
    std::atomic<bool> bt_mode_err_{false};
    std::atomic<bool> bt_inq_started_{false};
    std::atomic<bool> bt_scan_done_{false};
    mutable std::mutex bt_rx_mu_;
    mutable std::recursive_mutex bt_mode_mu_;
    std::string bt_rx_line_;
    std::vector<BtDevice> bt_scan_results_;
    std::atomic<BtAudioMode> bt_mode_{BtAudioMode::Off};
    bool bt_chip_in_tx_mode_ = false;
    bool rtc_dirty_after_sleep_ = false;
    std::string bt_audio_addr_;
    std::string bt_audio_name_;
    CpuPowerMode cpu_mode_ = CpuPowerMode::PowerSaving;
    int8_t tz_offset_hours_ = 6;  // Default UTC+6 (overridden by saved NVS / SD config)
    std::atomic<bool> clock_trusted_{false};
    bool deferred_legacy_rtc_restore_ = false;
    std::atomic<bool> ntp_auto_sync_{false};
    std::atomic<bool> ntp_sync_in_flight_{false};
    std::atomic<int64_t> last_ntp_sync_us_{0};
    std::atomic<int64_t> last_ntp_attempt_us_{0};
    int display_orient_ = 0;  // 0=Portrait, 1=LandLeft, 2=LandRight
    bool orient_auto_ = false;
    bool face_down_sleep_ = false;
    bool touch_locked_ = false;
    int orient_pending_state_ = -1;
    int64_t orient_pending_since_us_ = 0;
    AccelMode accel_mode_ = AccelMode::Off;
    int64_t last_accel_gesture_us_ = 0;
    bool accel_armed_ = false;
    mutable int64_t last_bat_poll_us_ = 0;
    mutable int64_t last_bat_fail_us_ = 0;
    mutable BatteryState cached_bat_{};
    mutable std::mutex battery_mu_;

    void restore_or_seed_rtc();
    void release_codec_if_idle(bool ignore_audio_task = false);
    void release_speaker_power_if_idle();

    // Bounded flat PCM playback ring buffer for smooth background I2S streaming
    mutable std::mutex audio_mu_;
    mutable std::mutex audio_resampler_mu_;
    mutable std::mutex codec_hw_mu_;
    std::vector<int16_t> pcm_ring_;
    size_t pcm_head_ = 0;
    size_t pcm_tail_ = 0;
    size_t pcm_count_ = 0;
    uint32_t audio_resample_pos_q16_ = 0;
    std::vector<int16_t> audio_mono_scratch_;
    std::vector<int16_t> audio_resample_carry_;
    std::vector<int16_t> audio_out_scratch_;
    std::vector<int16_t> audio_sinc_q15_;
    int audio_sinc_rate_ = 0;
    int audio_sinc_speed_ = 100;
    int audio_src_rate_ = 0;
    int audio_src_ch_ = 1;
    std::atomic<int> audio_speed_x100_{100};
    std::atomic<uint16_t> audio_fade_in_rem_{0};
    std::atomic<bool> audio_running_{false};
    std::atomic<bool> audio_paused_{false};
    std::atomic<uint8_t> audio_volume_{80};
    std::atomic<TaskHandle_t> audio_task_{nullptr};
    SemaphoreHandle_t audio_done_sem_ = nullptr;

    // Bounded mono mic capture ring buffer fed by background avocado_mic task (zero UI stall!)
    mutable std::mutex rec_mu_;
    std::vector<int16_t> rec_ring_;
    size_t rec_head_ = 0;
    size_t rec_tail_ = 0;
    size_t rec_count_ = 0;
    std::atomic<bool> rec_running_{false};
    std::atomic<TaskHandle_t> rec_task_{nullptr};
    SemaphoreHandle_t rec_done_sem_ = nullptr;
    std::atomic<bool> rec_active_{false};
    bool rec_local_mic_held_ = false;
    bool rec_was_tx_ = false;
    bool in_sleep_standby_ = false;
    bool sd_parked_for_sleep_ = false;
    bool standby_inhibit_held_ = false;
};

}  // namespace avocado

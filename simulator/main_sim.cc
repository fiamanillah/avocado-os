#include <SDL2/SDL.h>
#include <curl/curl.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iostream>
#include <string>
#include <vector>

#include "lvgl.h"
#include "avocado/hal/avocado_hal.h"
#include "avocado/ui/avocado_app.h"
#include "avocado/ui/apps/plugin_lvgl_host.h"

namespace avocado {
void sim_close_native_plugin();
bool sim_run_native_plugin(const std::string& elf_path, avocado_plugin_api_t* api, std::string* err_out);
}

namespace {

using namespace avocado;

struct SimDisplay {
    int w = kDisplayWidth;
    int h = kDisplayHeight;
    std::vector<uint32_t> raw_argb;       // LVGL rendered XRGB8888
    std::vector<uint32_t> eink_argb;      // Quantized 16-level grayscale + warm/cool tint
    bool dirty = true;
};

SimDisplay g_disp;

bool save_4bit_gray_bmp(const std::string& path, const std::vector<uint32_t>& argb, bool invert180) {
    if (argb.size() < static_cast<size_t>(kDisplayWidth) * static_cast<size_t>(kDisplayHeight)) return false;
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;
    const uint32_t w = static_cast<uint32_t>(kDisplayWidth);
    const uint32_t h = static_cast<uint32_t>(kDisplayHeight);
    const uint32_t row_bytes = ((w + 1u) / 2u + 3u) & ~3u;
    const uint32_t img_size = row_bytes * h;
    const uint32_t off_bits = 14u + 40u + 16u * 4u;
    const uint32_t file_size = off_bits + img_size;

    auto wr16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, fp); };
    auto wr32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, fp); };
    // BITMAPFILEHEADER (14 bytes)
    std::fputc('B', fp); std::fputc('M', fp);
    wr32(file_size); wr16(0); wr16(0); wr32(off_bits);
    // BITMAPINFOHEADER (40 bytes)
    wr32(40u); wr32(w); wr32(h); wr16(1u); wr16(4u); wr32(0u); wr32(img_size);
    wr32(11693u); wr32(11693u); wr32(16u); wr32(16u);
    // 16-entry grayscale palette
    for (int i = 0; i < 16; ++i) {
        uint8_t c = static_cast<uint8_t>(i * 17);
        uint8_t entry[4] = {c, c, c, 0};
        std::fwrite(entry, 4, 1, fp);
    }
    std::vector<uint8_t> row(row_bytes, 0);
    for (int y = kDisplayHeight - 1; y >= 0; --y) {
        std::fill(row.begin(), row.end(), 0);
        for (int x = 0; x < kDisplayWidth; ++x) {
            const int sx = invert180 ? (kDisplayWidth - 1 - x) : x;
            const int sy = invert180 ? (kDisplayHeight - 1 - y) : y;
            uint32_t px = argb[static_cast<size_t>(sy) * w + static_cast<size_t>(sx)];
            uint8_t r = (px >> 16) & 0xFF;
            uint8_t g = (px >> 8) & 0xFF;
            uint8_t b = px & 0xFF;
            uint8_t nib = static_cast<uint8_t>((((r * 77 + g * 150 + b * 29) >> 8) + 8) / 17);
            if (nib > 15) nib = 15;
            if ((x & 1) == 0) row[static_cast<size_t>(x >> 1)] |= static_cast<uint8_t>(nib << 4);
            else row[static_cast<size_t>(x >> 1)] |= nib;
        }
        std::fwrite(row.data(), 1, row_bytes, fp);
    }
    const bool ok = (std::ferror(fp) == 0);
    std::fclose(fp);
    return ok;
}

class SimHal : public Hal {
public:
    explicit SimHal(std::string sd_root, bool headless = false)
        : sd_root_(std::move(sd_root)), headless_(headless) {
        bat_.remaining_mah = 1650;
        bat_.full_mah = 1940;
        bat_.design_mah = 2000;
        bat_.cycle_count = 12;
        bat_.soh_pct = 97;
        bat_.gauge_model = "BQ27220 (Sim)";
    }

    ~SimHal() override {
        close_plugin();
        audio_stop();
    }

    void set_frontlight(const FrontlightState& fl) override {
        fl_ = fl;
        log("frontlight", "enabled=" + std::to_string(fl.enabled) +
                              " brightness=" + std::to_string(fl.brightness) +
                              "% warmth=" + std::to_string(fl.warmth) + "%");
    }
    FrontlightState get_frontlight() const override { return fl_; }

    void request_full_refresh() override {
        full_refresh_until_ms_ = SDL_GetTicks() + 140;
        log("epd", "TPS65185 full refresh wave + rail cut");
    }
    void set_refresh_mode(RefreshMode mode) override {
        log("epd", "refresh mode=" + std::to_string(static_cast<int>(mode)));
    }
    void set_vcom_mv(int16_t mv) override {
        vcom_mv_ = std::clamp<int16_t>(mv, -2400, -1200);
        log("epd", "TPS65185 VCOM=" + std::to_string(vcom_mv_) + " mV");
    }
    int16_t get_vcom_mv() const override { return vcom_mv_; }
    void set_epd_rail_autocut(bool enabled) override {
        log("epd", std::string("TPS65185 rail auto-cut=") + (enabled ? "ON (power save)" : "OFF"));
    }

    void set_wifi_enabled(bool on) override {
        if (on) ap_on_ = false;
        wifi_on_ = on;
        log("wifi", on ? ("STA up (" + wifi_ssid_ + ", 192.168.1.42)") : "Wi-Fi fully de-initialized");
    }
    bool wifi_enabled() const override { return wifi_on_ || ap_on_; }
    bool set_wifi_hotspot(bool on, const std::string& ssid = "Avocado-EInk4") override {
        if (on) {
            wifi_on_ = false;
            ap_ssid_ = ssid.empty() ? "Avocado-EInk4" : ssid;
        }
        ap_on_ = on;
        log("wifi-ap", on ? ("SoftAP up (" + ap_ssid_ + ", 192.168.4.1)") : "SoftAP stopped");
        return true;
    }
    bool wifi_hotspot_active() const override { return ap_on_; }
    std::string wifi_ssid() const override { return ap_on_ ? ap_ssid_ : (wifi_on_ ? wifi_ssid_ : ""); }
    std::string local_ip() const override { return wifi_on_ ? "192.168.1.42" : ""; }
    std::vector<WifiNetwork> scan_wifi() override {
        return {
            {"HomeWiFi_5G", -46, true},
            {"StudyRoom_2.4G", -58, true},
            {"Library_Guest", -68, false},
        };
    }
    bool connect_wifi(const std::string& ssid, const std::string& password) override {
        if (ssid.empty() || ssid.size() > 32 || password.size() > 63) return false;
        wifi_ssid_ = ssid;
        wifi_on_ = true;
        log("wifi", "Connected to '" + ssid + "' (192.168.1.42)");
        return true;
    }
    bool forget_wifi(const std::string& ssid) override {
        if (wifi_ssid_ == ssid) wifi_ssid_.clear();
        log("wifi", "Forgot network '" + ssid + "'");
        return true;
    }

    void set_bt_audio_mode(BtAudioMode mode) override {
        bt_mode_ = mode;
        const char* at = (mode == BtAudioMode::Off)
                             ? "AT+MODE=4 (low-power sleep)"
                             : (mode == BtAudioMode::Speaker ? "AT+RX=2 -> AT+MODE=1 (speaker)"
                                                             : "AT+TX=1 -> AT+MODE=2 (BT headphones)");
        log("uart1-bt", at);
    }
    BtAudioMode bt_audio_mode() const override { return bt_mode_; }
    std::string bt_audio_device() const override {
        return bt_mode_ == BtAudioMode::HeadphonesTx ? bt_audio_connected_name_ : "";
    }
    std::vector<BtDevice> scan_bt_audio() override {
        if (sim_bt_audio_.empty()) {
            sim_bt_audio_ = {
                {"Sony WH-1000XM5", "4C:87:5D:21:A0:11", -48, true, false, true},
                {"AirPods Pro", "A8:66:7F:90:3B:22", -54, false, false, true},
                {"Anker Soundcore Q30", "E8:EE:CC:41:09:33", -66, false, false, true},
            };
        }
        for (auto& d : sim_bt_audio_) {
            d.connected = (bt_mode_ == BtAudioMode::HeadphonesTx && d.name == bt_audio_connected_name_);
        }
        return sim_bt_audio_;
    }
    bool connect_bt_audio(const std::string& addr) override {
        if (sim_bt_audio_.empty()) scan_bt_audio();
        for (auto& d : sim_bt_audio_) {
            if (d.addr == addr) {
                d.paired = true;
                d.connected = true;
                bt_audio_connected_name_ = d.name;
                set_bt_audio_mode(BtAudioMode::HeadphonesTx);
                log("uart1-bt", "Paired & connected BT audio: " + d.name);
                return true;
            }
        }
        return false;
    }
    void disconnect_bt_audio() override {
        bt_audio_connected_name_.clear();
        for (auto& d : sim_bt_audio_) d.connected = false;
        log("uart1-bt", "Disconnected BT audio");
    }
    bool forget_bt_audio(const std::string& addr) override {
        for (auto& d : sim_bt_audio_) {
            if (d.addr == addr) {
                if (d.name == bt_audio_connected_name_) disconnect_bt_audio();
                d.paired = false;
                log("uart1-bt", "Forgot BT audio: " + d.name);
                return true;
            }
        }
        return false;
    }

    void set_ble_pager_enabled(bool on) override {
        ble_on_ = on;
        log("ble", on ? "BLE init -> 30s scan for Free2/Free3-R/KeyKey" : "BLE stack fully de-initialized");
    }
    bool ble_pager_enabled() const override { return ble_on_; }
    std::string ble_pager_name() const override { return ble_on_ ? ble_connected_name_ : ""; }
    std::vector<BtDevice> scan_ble_devices() override {
        if (sim_ble_devs_.empty()) {
            sim_ble_devs_ = {
                {"Free2-R", "D4:12:43:88:01:AA", -52, true, false, false},
                {"Free3-R", "D4:12:43:88:02:BB", -61, false, false, false},
                {"KeyKey Mini BLE1", "C0:28:8D:11:03:CC", -69, false, false, false},
            };
        }
        for (auto& d : sim_ble_devs_) {
            d.connected = (ble_on_ && d.name == ble_connected_name_);
        }
        return sim_ble_devs_;
    }
    bool connect_ble_device(const std::string& addr) override {
        if (sim_ble_devs_.empty()) scan_ble_devices();
        for (auto& d : sim_ble_devs_) {
            if (d.addr == addr) {
                d.paired = true;
                d.connected = true;
                ble_on_ = true;
                ble_connected_name_ = d.name;
                log("ble", "Paired & connected BLE turner: " + d.name);
                return true;
            }
        }
        return false;
    }
    bool forget_ble_device(const std::string& addr) override {
        for (auto& d : sim_ble_devs_) {
            if (d.addr == addr) {
                if (d.name == ble_connected_name_) ble_connected_name_.clear();
                d.paired = false;
                d.connected = false;
                log("ble", "Forgot BLE device: " + d.name);
                return true;
            }
        }
        return false;
    }

    bool set_usb_msc_enabled(bool on) override {
        usb_msc_state_ = on ? UsbMscState::ConnectedHost : UsbMscState::Off;
        log("usb-msc", on ? ("TinyUSB HS MSC mounted (" + sd_root_ + " exposed to PC)")
                          : "TinyUSB HS MSC unmounted (local SD restored)");
        return true;
    }
    UsbMscState usb_msc_state() const override { return usb_msc_state_; }

    std::string sd_root() const override { return sd_root_; }

    RtcDateTime get_time() const override {
        const std::time_t now = std::time(nullptr) + rtc_offset_sec_;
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
    bool set_time(const RtcDateTime& dt) override {
        std::tm tm{};
        tm.tm_year = dt.year - 1900;
        tm.tm_mon = dt.month - 1;
        tm.tm_mday = dt.day;
        tm.tm_hour = dt.hour;
        tm.tm_min = dt.minute;
        tm.tm_sec = dt.second;
        tm.tm_isdst = -1;
        const std::time_t want = std::mktime(&tm);
        if (want != static_cast<std::time_t>(-1)) {
            rtc_offset_sec_ = want - std::time(nullptr);
        }
        log("rtc", "PCF8563 updated");
        return true;
    }
    BatteryState get_battery() const override { return bat_; }

    void trigger_haptic(uint16_t ms) override {
        log("haptic", "pulse " + std::to_string(ms) + " ms");
    }
    void enter_sleep() override {
        log("power", "Entered low-power standby (touch/radios/FL off, CPU saving, keys live)");
    }
    void exit_sleep() override {
        log("power", "Exited low-power standby (320 MHz burst + touch restored)");
    }
    void power_off() override {
        log("power", "Long-press Power -> pulsing TCA9555 P1.3 PWR_KEY_PULSE (exiting simulator)");
        quit_requested_ = true;
    }
    void set_cpu_power_mode(CpuPowerMode mode) override {
        cpu_mode_ = mode;
        log("power", mode == CpuPowerMode::PowerSaving
                         ? "Power mode: Light Mode (Full UI speed; Wi-Fi, BT/BLE & Sync OFF)"
                         : "Power mode: Full Mode (All radios & sync enabled)");
    }
    CpuPowerMode cpu_power_mode() const override { return cpu_mode_; }
    void set_charge_limit_ma(uint16_t ma) override {
        bat_.charge_limit_ma = (ma <= 500) ? 500 : 1000;
        log("power", "CX25601N charge limit=" + std::to_string(bat_.charge_limit_ma) + " mA");
    }
    uint16_t charge_limit_ma() const override { return bat_.charge_limit_ma; }

    bool audio_open(int sample_rate, int channels) override {
        audio_stop();
        audio_sr_ = std::max(1, sample_rate);
        audio_ch_ = std::max(1, channels);
        audio_speed_ = 100;
        if (headless_) return true;
        SDL_AudioSpec want{}, have{};
        want.freq = sample_rate;
        want.format = AUDIO_S16SYS;
        want.channels = static_cast<Uint8>(channels);
        want.samples = 2048;
        audio_dev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (audio_dev_ == 0) {
            log("audio", std::string("SDL_OpenAudioDevice failed: ") + SDL_GetError());
            return false;
        }
        return true;
    }
    void audio_set_speed(int speed_x100) override {
        const int spd = std::clamp(speed_x100, 50, 300);
        if (spd == audio_speed_) return;
        audio_speed_ = spd;
        if (audio_stream_) {
            SDL_FreeAudioStream(audio_stream_);
            audio_stream_ = nullptr;
        }
        if (!headless_ && spd != 100 && audio_sr_ > 0 && audio_ch_ > 0) {
            audio_stream_ = SDL_NewAudioStream(
                AUDIO_S16SYS, static_cast<Uint8>(audio_ch_), (audio_sr_ * spd) / 100,
                AUDIO_S16SYS, static_cast<Uint8>(audio_ch_), audio_sr_);
        }
    }
    void audio_queue_pcm(const int16_t* samples, size_t count) override {
        if (headless_ || audio_dev_ == 0 || !samples || count == 0) return;
        const int16_t* src = samples;
        size_t src_count = count;
        std::vector<int16_t> stretched;
        if (audio_stream_) {
            if (SDL_AudioStreamPut(audio_stream_, samples, static_cast<int>(count * sizeof(int16_t))) == 0) {
                const int avail = SDL_AudioStreamAvailable(audio_stream_);
                if (avail >= static_cast<int>(sizeof(int16_t))) {
                    stretched.resize(static_cast<size_t>(avail) / sizeof(int16_t));
                    const int got = SDL_AudioStreamGet(audio_stream_, stretched.data(), avail);
                    if (got <= 0) return;
                    src = stretched.data();
                    src_count = static_cast<size_t>(got) / sizeof(int16_t);
                } else {
                    return;
                }
            }
        }
        if (audio_vol_ >= 100) {
            SDL_QueueAudio(audio_dev_, src, static_cast<Uint32>(src_count * sizeof(int16_t)));
            return;
        }
        int16_t buf[512];
        size_t pos = 0;
        const int32_t vol = audio_vol_;
        while (pos < src_count) {
            size_t n = std::min<size_t>(512, src_count - pos);
            for (size_t i = 0; i < n; ++i) {
                buf[i] = static_cast<int16_t>((static_cast<int32_t>(src[pos + i]) * vol) / 100);
            }
            SDL_QueueAudio(audio_dev_, buf, static_cast<Uint32>(n * sizeof(int16_t)));
            pos += n;
        }
    }
    void set_audio_volume(uint8_t pct) override {
        audio_vol_ = std::min<uint8_t>(pct, 100);
        log("audio", "Volume=" + std::to_string(audio_vol_) + "%");
    }
    uint8_t audio_volume() const override { return audio_vol_; }
    uint32_t audio_queued_bytes() const override {
        if (headless_ || audio_dev_ == 0) return 0;
        return SDL_GetQueuedAudioSize(audio_dev_);
    }
    uint32_t audio_queued_ms() const override {
        if (headless_ || audio_dev_ == 0) return 0;
        const uint64_t bps = static_cast<uint64_t>(audio_sr_) * static_cast<uint64_t>(audio_ch_) * 2u;
        return bps > 0 ? static_cast<uint32_t>((static_cast<uint64_t>(SDL_GetQueuedAudioSize(audio_dev_)) * 1000u) / bps) : 0;
    }
    uint32_t audio_free_input_frames() const override {
        if (headless_ || audio_dev_ == 0) return 65536u;
        const uint64_t bps = static_cast<uint64_t>(audio_sr_) * static_cast<uint64_t>(audio_ch_) * 2u;
        const uint64_t q = SDL_GetQueuedAudioSize(audio_dev_);
        const uint64_t cap = bps * 2u;  // Keep sim queue capped at ~2 s
        if (q >= cap) return 0;
        const uint64_t out_frames = (cap - q) / (static_cast<uint64_t>(audio_ch_) * 2u);
        return static_cast<uint32_t>((out_frames * static_cast<uint64_t>(audio_speed_)) / 100u);
    }
    void audio_clear_queue() override {
        if (audio_stream_) SDL_AudioStreamClear(audio_stream_);
        if (audio_dev_ != 0) SDL_ClearQueuedAudio(audio_dev_);
    }
    void audio_pause(bool paused) override {
        if (audio_dev_ != 0) SDL_PauseAudioDevice(audio_dev_, paused ? 1 : 0);
    }
    void audio_stop() override {
        if (audio_stream_) {
            SDL_FreeAudioStream(audio_stream_);
            audio_stream_ = nullptr;
        }
        if (audio_dev_ != 0) {
            SDL_CloseAudioDevice(audio_dev_);
            audio_dev_ = 0;
        }
    }

    bool audio_rec_start(int sample_rate) override {
        rec_active_ = true;
        rec_sr_ = std::max(8000, sample_rate);
        rec_phase_ = 0;
        log("mic", "16 kHz mono mic stream started (simulated)");
        return true;
    }
    size_t audio_rec_read_pcm(int16_t* dst, size_t max_samples) override {
        if (!rec_active_ || !dst || max_samples == 0) return 0;
        size_t n = std::min<size_t>(max_samples, 320);  // 20 ms chunk at 16 kHz
        for (size_t i = 0; i < n; ++i) {
            double t = static_cast<double>(rec_phase_++) / static_cast<double>(rec_sr_);
            dst[i] = static_cast<int16_t>(6000.0 * std::sin(2.0 * 3.1415926535 * 440.0 * t));
        }
        return n;
    }
    void audio_rec_stop() override {
        if (rec_active_) {
            rec_active_ = false;
            log("mic", "Mic stream stopped");
        }
    }

    HttpResponse http_request(const std::string& method, const std::string& url,
                              const std::vector<std::string>& headers,
                              const std::string& body) override {
        HttpResponse out;
        CURL* curl = curl_easy_init();
        if (!curl) { out.error = "curl init failed"; return out; }

        curl_slist* hlist = nullptr;
        for (const auto& h : headers) hlist = curl_slist_append(hlist, h.c_str());

        auto write_cb = +[](char* ptr, size_t size, size_t nmemb, void* userdata) -> size_t {
            static_cast<std::string*>(userdata)->append(ptr, size * nmemb);
            return size * nmemb;
        };

        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hlist);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 12L);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out.body);

        if (method == "PUT") {
            curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
        } else if (method == "POST") {
            curl_easy_setopt(curl, CURLOPT_POST, 1L);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
        }

        CURLcode rc = curl_easy_perform(curl);
        if (rc != CURLE_OK) {
            out.error = curl_easy_strerror(rc);
        } else {
            long code = 0;
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
            out.status_code = static_cast<int>(code);
        }
        curl_slist_free_all(hlist);
        curl_easy_cleanup(curl);
        return out;
    }

    bool http_download_file(const std::string& url, const std::vector<std::string>& headers,
                            const std::string& dest_path, std::string* err_out = nullptr,
                            TransferProgressCb progress_cb = nullptr,
                            const std::atomic<bool>* cancel_flag = nullptr) override {
        FILE* fp = std::fopen(dest_path.c_str(), "wb");
        if (!fp) { if (err_out) *err_out = "cannot open dest"; return false; }

        CURL* curl = curl_easy_init();
        if (!curl) { std::fclose(fp); if (err_out) *err_out = "curl init failed"; return false; }
        curl_slist* hlist = nullptr;
        for (const auto& h : headers) hlist = curl_slist_append(hlist, h.c_str());

        struct DlCtx {
            FILE* fp = nullptr;
            CURL* curl = nullptr;
            TransferProgressCb cb;
            const std::atomic<bool>* cancel = nullptr;
            uint64_t written = 0;
            uint64_t last_reported = 0;
        };
        DlCtx ctx{fp, curl, std::move(progress_cb), cancel_flag, 0, 0};

        auto fwrite_cb = +[](void* ptr, size_t size, size_t nmemb, void* stream) -> size_t {
            auto* c = static_cast<DlCtx*>(stream);
            if (!c || !c->fp) return 0;
            if (c->cancel && c->cancel->load(std::memory_order_relaxed)) return 0;
            size_t got = std::fwrite(ptr, size, nmemb, c->fp);
            c->written += got * size;
            if (c->cb && c->written >= c->last_reported + 4096) {
                curl_off_t clen = -1;
                curl_easy_getinfo(c->curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &clen);
                uint64_t tot_u = clen > 0 ? static_cast<uint64_t>(clen) : 0;
                c->last_reported = c->written;
                c->cb(c->written, tot_u);
            }
            return got;
        };
        auto xfer_cb = +[](void* clientp, curl_off_t dltotal, curl_off_t dlnow,
                           curl_off_t /*ultotal*/, curl_off_t /*ulnow*/) -> int {
            auto* c = static_cast<DlCtx*>(clientp);
            if (!c) return 0;
            if (c->cancel && c->cancel->load(std::memory_order_relaxed)) return 1;
            if (!c->cb || dlnow <= 0) return 0;
            uint64_t now_u = std::max(c->written, static_cast<uint64_t>(dlnow));
            uint64_t tot_u = dltotal > 0 ? static_cast<uint64_t>(dltotal) : 0;
            if (now_u >= c->last_reported + 4096 || (tot_u > 0 && now_u >= tot_u && now_u != c->last_reported)) {
                c->last_reported = now_u;
                c->cb(now_u, tot_u);
            }
            return 0;
        };

        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hlist);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, fwrite_cb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
        if (ctx.cb || ctx.cancel) {
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xfer_cb);
            curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);
        }

        CURLcode rc = curl_easy_perform(curl);
        long code = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
        if (rc == CURLE_OK && code >= 200 && code < 300 && ctx.cb && ctx.written > 0) {
            curl_off_t clen = -1;
            curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &clen);
            uint64_t tot_u = clen > 0 ? static_cast<uint64_t>(clen) : ctx.written;
            ctx.cb(ctx.written, tot_u);
        }
        curl_slist_free_all(hlist);
        curl_easy_cleanup(curl);
        std::fclose(fp);

        if (ctx.cancel && ctx.cancel->load(std::memory_order_relaxed)) {
            if (err_out) *err_out = "Cancelled";
            return false;
        }
        if (rc != CURLE_OK || code < 200 || code >= 300) {
            if (err_out) *err_out = (rc != CURLE_OK) ? curl_easy_strerror(rc) : ("HTTP " + std::to_string(code));
            return false;
        }
        return true;
    }

    void set_accel_mode(AccelMode mode) override {
        if (accel_mode_ == mode) return;
        accel_mode_ = mode;
        log("accel", mode == AccelMode::Off
                         ? "SC7A20H powered OFF (zero pedometer/speedometer drain)"
                         : "SC7A20H armed: Tilt Page-Turn ONLY (pedometer OFF)");
    }
    AccelMode accel_mode() const override { return accel_mode_; }
    AccelGesture poll_accel_gesture() override {
        AccelGesture g = pending_accel_;
        pending_accel_ = AccelGesture::None;
        return g;
    }
    void set_touch_locked(bool locked) override { touch_locked_ = locked; }
    bool touch_locked() const override { return touch_locked_; }
    void set_display_inverted(bool inv) override {
        set_display_orient(inv ? 3 : 0);
    }
    bool display_inverted() const override { return disp_orient_ == 3; }
    void set_display_orient(int orient) override {
        orient = (orient == 1 || orient == 2 || orient == 3) ? orient : 0;
        if (disp_orient_ == orient) return;
        disp_orient_ = orient;
        const int nw = (orient == 1 || orient == 2) ? kDisplayHeight : kDisplayWidth;
        const int nh = (orient == 1 || orient == 2) ? kDisplayWidth : kDisplayHeight;
        g_disp.w = nw;
        g_disp.h = nh;
        g_disp.raw_argb.assign(static_cast<size_t>(nw) * static_cast<size_t>(nh), 0xFFFFFFFF);
        g_disp.eink_argb.assign(static_cast<size_t>(nw) * static_cast<size_t>(nh), 0xFFFFFFFF);
        g_disp.dirty = true;
        if (lv_display_t* d = lv_display_get_default()) {
            lv_display_set_resolution(d, nw, nh);
        }
        log("epd", (orient == 1 || orient == 2) ? "Display orientation: Landscape" : "Display orientation: Portrait");
    }
    int display_orient() const override { return disp_orient_; }
    bool capture_screenshot_bmp(const std::string& path) override {
        return save_4bit_gray_bmp(path, g_disp.raw_argb, disp_orient_ == 3);
    }
    void set_ntp_auto_sync(bool enabled) override {
        ntp_auto_sync_ = enabled;
        log("rtc", std::string("NTP auto-sync=") + (enabled ? "ON" : "OFF"));
    }
    void set_rtc_sync_alarm(bool enabled, uint8_t hour, uint8_t minute) override {
        rtc_alarm_en_ = enabled;
        char buf[64];
        std::snprintf(buf, sizeof(buf), "PCF8563 daily alarm=%s %02u:%02u",
                      enabled ? "ON" : "OFF", hour, minute);
        log("rtc", buf);
    }
    OtaInfo get_ota_info() const override {
        return OtaInfo{"0.8.2", "ota_0", 5u * 1024u * 1024u, true};
    }
    bool ota_apply_file(const std::string& bin_path, std::string* err_out = nullptr) override {
        FILE* f = std::fopen(bin_path.c_str(), "rb");
        if (!f) {
            if (err_out) *err_out = "OTA image file missing";
            return false;
        }
        uint8_t magic = 0;
        bool rd_ok = (std::fread(&magic, 1, 1, f) == 1);
        std::fseek(f, 0, SEEK_END);
        long sz = std::ftell(f);
        std::fclose(f);
        if (!rd_ok || magic != 0xE9 || sz < 64 || static_cast<uint64_t>(sz) > 5ull * 1024ull * 1024ull) {
            if (err_out) *err_out = "Invalid ESP32 firmware image header (expected 0xE9, <= 5 MB)";
            return false;
        }
        log("ota", "Validated ESP32 firmware image (" + std::to_string(sz) +
                       " bytes) -> staged for ota_1 slot");
        return true;
    }

    void set_plugin_fonts(const void* xs, const void* sm, const void* md, const void* lg,
                          const void* icon_sm = nullptr, const void* xl = nullptr,
                          const void* icon_lg = nullptr, bool clock_24h = false) override {
        PluginLvglHost::instance().set_fonts(xs, sm, md, lg, icon_sm, xl, icon_lg, clock_24h);
    }
    void set_plugin_prompt_handler(std::function<void(PluginTextPrompt)> fn) override {
        PluginLvglHost::instance().set_prompt_handler(std::move(fn));
    }
    bool launch_plugin(const std::string& elf_path, void* lv_root, int w, int h,
                       std::string* err_out = nullptr) override {
        avocado_plugin_api_t* api = nullptr;
        if (!PluginLvglHost::instance().prepare_session(this, elf_path, lv_root, w, h, &api)) {
            if (err_out) *err_out = "Missing UI container";
            return false;
        }
        if (!sim_run_native_plugin(elf_path, api, err_out)) {
            PluginLvglHost::instance().mark_failed();
            return false;
        }
        log("plugin", "Launched native simulator plugin: " + elf_path);
        return true;
    }
    void close_plugin() override {
        PluginLvglHost::instance().cleanup_session(true);
        sim_close_native_plugin();
    }
    void tick_plugin() override {
        PluginLvglHost::instance().dispatch_tick();
    }
    bool consume_plugin_exit_request() override {
        return PluginLvglHost::instance().consume_exit_request();
    }

    void log(const char* tag, const std::string& msg) override {
        std::printf("[avocado:%-10s] %s\n", tag, msg.c_str());
        std::fflush(stdout);
    }

    bool full_refresh_active(uint32_t now_ms) const { return now_ms < full_refresh_until_ms_; }
    bool quit_requested() const { return quit_requested_; }

private:
    std::string sd_root_;
    bool headless_ = false;
    SDL_AudioDeviceID audio_dev_ = 0;
    SDL_AudioStream* audio_stream_ = nullptr;
    int audio_sr_ = 16000;
    int audio_ch_ = 1;
    int audio_speed_ = 100;
    uint8_t audio_vol_ = 80;
    FrontlightState fl_{};
    int16_t vcom_mv_ = -1600;
    bool wifi_on_ = false;
    bool ap_on_ = false;
    std::string ap_ssid_ = "Avocado-EInk4";
    std::string wifi_ssid_ = "HomeWiFi_5G";
    BtAudioMode bt_mode_ = BtAudioMode::Off;
    std::string bt_audio_connected_name_ = "Sony WH-1000XM5";
    std::vector<BtDevice> sim_bt_audio_;
    bool ble_on_ = false;
    std::string ble_connected_name_ = "Free2-R";
    std::vector<BtDevice> sim_ble_devs_;
    UsbMscState usb_msc_state_ = UsbMscState::Off;
    bool rec_active_ = false;
    int rec_sr_ = 16000;
    uint64_t rec_phase_ = 0;
    std::time_t rtc_offset_sec_ = 0;
    BatteryState bat_{};
    CpuPowerMode cpu_mode_ = CpuPowerMode::PowerSaving;
    AccelMode accel_mode_ = AccelMode::Off;
    AccelGesture pending_accel_ = AccelGesture::None;
    uint32_t full_refresh_until_ms_ = 0;
    int disp_orient_ = 0;
    bool ntp_auto_sync_ = true;
    bool rtc_alarm_en_ = false;
    bool touch_locked_ = false;
    bool quit_requested_ = false;
};

int g_mouse_x = 0;
int g_mouse_y = 0;
bool g_mouse_pressed = false;
float g_scale = 0.72f;

// Apply authentic 4-bit (16-level) e-ink grayscale + dual warm/cool frontlight tint
void apply_eink_postprocess(const SimHal& hal, uint32_t now_ms) {
    const auto fl = hal.get_frontlight();
    const bool flash = hal.full_refresh_active(now_ms);

    // Base ambient paper reflectivity + frontlight brightness boost
    const float br = fl.enabled ? (0.80f + 0.20f * (fl.brightness / 100.0f)) : 0.78f;
    const float warm = fl.enabled ? (fl.warmth / 100.0f) : 0.20f;

    // Warm/cool channel tint multipliers (subtle authentic paper feel)
    const float tint_r = br * (0.96f + 0.04f * warm);
    const float tint_g = br * (0.97f - 0.03f * warm);
    const float tint_b = br * (0.98f - 0.14f * warm);

    // TPS65185 VCOM simulation: factory optimal at -1600 mV; drifting off optimal dulls white/black
    const float vcom_delta = (hal.get_vcom_mv() - (-1600)) / 800.0f;  // [-1.0, +0.5]
    const float vcom_abs = std::min(1.0f, std::fabs(vcom_delta));
    const float black_floor = 18.0f + vcom_abs * 18.0f;
    const float white_ceil = 255.0f - vcom_abs * 24.0f + vcom_delta * 8.0f;

    const size_t n = g_disp.raw_argb.size();
    const bool inv180 = hal.display_inverted();
    for (size_t i = 0; i < n; ++i) {
        uint32_t px = g_disp.raw_argb[inv180 ? (n - 1 - i) : i];
        uint8_t r = (px >> 16) & 0xFF;
        uint8_t g = (px >> 8) & 0xFF;
        uint8_t b = px & 0xFF;
        uint8_t luma = static_cast<uint8_t>((r * 77 + g * 150 + b * 29) >> 8);
        // Quantize to 16 grayscale levels (ED047TC2 4-bit e-paper)
        uint8_t q = static_cast<uint8_t>(((luma + 8) / 17) * 17);
        if (flash) q = static_cast<uint8_t>(255 - q);

        // E-ink reflectance mapped between VCOM-dependent black floor and paper white ceiling
        float paper = black_floor + (q / 255.0f) * std::max(60.0f, white_ceil - black_floor);
        uint8_t out_r = static_cast<uint8_t>(std::clamp(paper * tint_r, 0.0f, 255.0f));
        uint8_t out_g = static_cast<uint8_t>(std::clamp(paper * tint_g, 0.0f, 255.0f));
        uint8_t out_b = static_cast<uint8_t>(std::clamp(paper * tint_b, 0.0f, 255.0f));
        g_disp.eink_argb[i] = (0xFFu << 24) | (out_r << 16) | (out_g << 8) | out_b;
    }
}

void lvgl_flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
    const int32_t w = lv_area_get_width(area);
    const int32_t h = lv_area_get_height(area);
    const auto* src = reinterpret_cast<const uint32_t*>(px_map);
    const int dw = g_disp.w;
    const int dh = g_disp.h;
    for (int32_t y = 0; y < h; ++y) {
        const int32_t dy = area->y1 + y;
        if (dy < 0 || dy >= dh) continue;
        const int32_t x0 = std::max<int32_t>(0, area->x1);
        const int32_t x1 = std::min<int32_t>(dw - 1, area->x2);
        if (x1 < x0) continue;
        std::memcpy(&g_disp.raw_argb[static_cast<size_t>(dy) * dw + x0],
                    &src[y * w + (x0 - area->x1)],
                    static_cast<size_t>(x1 - x0 + 1) * sizeof(uint32_t));
    }
    g_disp.dirty = true;
    lv_display_flush_ready(disp);
}

void lvgl_pointer_read_cb(lv_indev_t*, lv_indev_data_t* data) {
    data->point.x = g_mouse_x;
    data->point.y = g_mouse_y;
    data->state = g_mouse_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

bool save_bmp(const std::string& path, const std::vector<uint32_t>& argb) {
    SDL_Surface* surf = SDL_CreateRGBSurfaceFrom(
        const_cast<uint32_t*>(argb.data()), g_disp.w, g_disp.h, 32,
        g_disp.w * 4, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000);
    if (!surf) return false;
    bool ok = (SDL_SaveBMP(surf, path.c_str()) == 0);
    SDL_FreeSurface(surf);
    return ok;
}

void print_controls() {
    std::printf(
        "\n============================================================\n"
        "  Avocado OS — Metalio E-Ink 4 Plus Simulator (684x1216 297PPI)\n"
        "============================================================\n"
        "  Mouse click/drag : FT6336U Capacitive Touchscreen\n"
        "  Up / Down        : Side Volume + / - (Page Turn)\n"
        "  Left / H / Right : Bottom Bezel Prev / Home / Next\n"
        "  B or Q           : Side Boot/AI Key (Quick Frontlight Bar)\n"
        "  Shift + B        : Force E-Ink Full Refresh\n"
        "  P (Shift+P)      : Side Power Key (Sleep/Wake / Power Off)\n"
        "  [  /  ]          : Simulated BLE Page Turner Prev / Next\n"
        "  S                : Save 684x1216 screenshot (avocado_shot.bmp)\n"
        "  Esc              : Quit simulator\n"
        "============================================================\n\n");
    std::fflush(stdout);
}

}  // namespace

int main(int argc, char** argv) {
    bool headless_test = false;
    std::string sd_root = "simulator/sim_sdcard";
    std::string shot_path = "avocado_shot.bmp";

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--headless-test") headless_test = true;
        else if (arg == "--sd" && i + 1 < argc) sd_root = argv[++i];
        else if (arg == "--shot" && i + 1 < argc) shot_path = argv[++i];
    }

    if (!headless_test) print_controls();

    if (headless_test) SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
    Uint32 sdl_flags = SDL_INIT_VIDEO | SDL_INIT_TIMER | (headless_test ? 0u : SDL_INIT_AUDIO);
    if (SDL_Init(sdl_flags) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    SDL_Texture* tex = nullptr;

    if (!headless_test) {
        int win_w = static_cast<int>(kDisplayWidth * g_scale);
        int win_h = static_cast<int>(kDisplayHeight * g_scale);
        win = SDL_CreateWindow("Avocado OS · Metalio E-Ink 4 Plus Simulator (684x1216)",
                               SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               win_w, win_h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN);
        if (!win) {
            std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
            SDL_Quit();
            return 1;
        }
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        SDL_RenderSetLogicalSize(ren, kDisplayWidth, kDisplayHeight);
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                kDisplayWidth, kDisplayHeight);
    }

    lv_init();
    lv_tick_set_cb(SDL_GetTicks);

    g_disp.raw_argb.assign(kDisplayWidth * kDisplayHeight, 0xFFFFFFFF);
    g_disp.eink_argb.assign(kDisplayWidth * kDisplayHeight, 0xFFFFFFFF);

    lv_display_t* disp = lv_display_create(kDisplayWidth, kDisplayHeight);
    static std::vector<uint32_t> draw_buf(kDisplayWidth * kDisplayHeight);
    lv_display_set_buffers(disp, draw_buf.data(), nullptr,
                           draw_buf.size() * sizeof(uint32_t), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, lvgl_flush_cb);

    lv_indev_t* indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, lvgl_pointer_read_cb);
    lv_indev_set_scroll_limit(indev, 28);

    SimHal hal(sd_root, headless_test);
    AvocadoApp app(hal);
    app.init();

    if (headless_test) {
        // Automated self-check: exercise Boot -> Home (Recent Carousel) -> QuickBar -> Library -> Settings -> Sleep
        app.tick(1);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 1);
        save_bmp("build-sim/boot_preview.bmp", g_disp.eink_argb);

        app.tick(1500);
        lv_refr_now(disp);
        if (app.current_screen() != ScreenId::Home) {
            std::fprintf(stderr, "FAIL: expected Home screen after boot\n");
            return 2;
        }
        apply_eink_postprocess(hal, 1500);
        save_bmp(shot_path, g_disp.eink_argb);

        // Verify bottom bezel navigation keys cycle the recent books carousel on Home
        app.on_key(HardwareKey::BezelNext, KeyPressType::Short);
        if (app.current_screen() != ScreenId::Home || app.home_recent_index() != 1) return 29;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 1500);
        save_bmp("build-sim/home_recent2_preview.bmp", g_disp.eink_argb);
        app.on_key(HardwareKey::BezelPrev, KeyPressType::Short);
        if (app.home_recent_index() != 0) return 30;

        app.set_library_view(true, LibraryTab::Books, LibraryStatusFilter::All,
                             LibraryFormatFilter::Any, LibrarySort::Title, true);
        if (app.current_screen() != ScreenId::Library) return 3;
        // Exercise non-blocking frame-sliced lazy cover loading ticks (1 decode per tick)
        for (int t = 0; t < 12; ++t) {
            app.tick(1500 + t * 20);
            lv_refr_now(disp);
        }
        apply_eink_postprocess(hal, 1800);
        save_bmp("build-sim/library_grid_preview.bmp", g_disp.eink_argb);

        // Test hardware page-turn pagination inside Library (NextPage -> Page 2 -> PrevPage -> Page 1)
        if (app.library_total_pages() > 1) {
            app.on_key(HardwareKey::BezelNext, KeyPressType::Short);
            if (app.library_page() != 1) return 31;
            for (int t = 0; t < 8; ++t) app.tick(1900 + t * 20);
            lv_refr_now(disp);
            app.on_key(HardwareKey::BezelPrev, KeyPressType::Short);
            if (app.library_page() != 0) return 32;
        }

        // Open Filter & Sort bottom sheet, verify screenshot, and close via Back
        app.open_library_sheet();
        if (!app.library_sheet_open()) return 33;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 2100);
        save_bmp("build-sim/library_sheet_preview.bmp", g_disp.eink_argb);
        app.go_back();
        if (app.library_sheet_open()) return 34;

        // Editorial List view + lazy cover ticks
        app.set_library_view(false, LibraryTab::Books);
        for (int t = 0; t < 10; ++t) {
            app.tick(2200 + t * 20);
            lv_refr_now(disp);
        }
        apply_eink_postprocess(hal, 2400);
        save_bmp("build-sim/library_list_preview.bmp", g_disp.eink_argb);

        // Categories tab + Folders tab previews
        app.set_library_view(false, LibraryTab::Categories);
        for (int t = 0; t < 10; ++t) app.tick(2500 + t * 20);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 2700);
        save_bmp("build-sim/library_categories_preview.bmp", g_disp.eink_argb);

        app.set_library_view(true, LibraryTab::Folders);
        if (app.library_page_item_count() < 5) return 75;  // Bangla, Classics, English, Islamic, General
        for (int t = 0; t < 10; ++t) app.tick(2800 + t * 20);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3000);
        save_bmp("build-sim/library_folders_preview.bmp", g_disp.eink_argb);

        // Drill into a real subfolder ("English") right after boot and verify its 3 books render
        app.open_library_subdir("English");
        if (app.library_page_item_count() != 3) return 76;
        for (int t = 0; t < 10; ++t) app.tick(3010 + t * 20);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3040);
        save_bmp("build-sim/library_folder_english_preview.bmp", g_disp.eink_argb);

        // Test on-screen keyboard opening for Library Search + typing + filtering
        app.set_library_view(true, LibraryTab::Books);
        for (int t = 0; t < 10; ++t) app.tick(3050 + t * 20);
        app.open_library_search();
        if (!app.keyboard_open()) return 35;
        app.on_text_input("harry");
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3100);
        save_bmp("build-sim/keyboard_search_preview.bmp", g_disp.eink_argb);

        app.on_keyboard_enter();
        if (app.keyboard_open()) return 36;
        for (int t = 0; t < 6; ++t) app.tick(3200 + t * 20);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3300);
        save_bmp("build-sim/library_search_active_preview.bmp", g_disp.eink_argb);
        app.set_library_search("");

        // Test Wi-Fi & Bluetooth Settings previews in Full Mode
        app.set_power_mode(CpuPowerMode::Normal);
        hal.set_wifi_enabled(true);
        app.open_settings_category(3);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3350);
        save_bmp("build-sim/wifi_settings_preview.bmp", g_disp.eink_argb);
        hal.set_wifi_enabled(false);

        // Test Bluetooth Settings (Audio & BLE tabs), Keys & Haptics, Owner Info, Storage & USB
        app.open_bluetooth_tab(0);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3360);
        save_bmp("build-sim/bluetooth_audio_preview.bmp", g_disp.eink_argb);

        hal.set_ble_pager_enabled(true);
        app.open_bluetooth_tab(1);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3365);
        save_bmp("build-sim/bluetooth_ble_preview.bmp", g_disp.eink_argb);
        hal.set_ble_pager_enabled(false);

        app.open_keys_haptics(-1);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3370);
        save_bmp("build-sim/keys_haptics_preview.bmp", g_disp.eink_argb);

        app.open_keys_haptics(2, 2);  // Volume Up -> Double Press action picker
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3375);
        save_bmp("build-sim/keys_editor_preview.bmp", g_disp.eink_argb);
        app.open_keys_haptics(-1);

        app.open_owner_settings();
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3380);
        save_bmp("build-sim/owner_settings_preview.bmp", g_disp.eink_argb);

        app.open_storage_settings();
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3385);
        save_bmp("build-sim/storage_usb_preview.bmp", g_disp.eink_argb);

        // Seed 2 sample bilingual Bangla+English vocab cards before Apps Menu loads vocab_store_
        {
            VocabularyStore vs(sd_root + "/metalio/e-ink/settings");
            vs.load();
            if (vs.entries().empty()) {
                vs.add_word("ephemeral", "ক্ষণস্থায়ী — lasting for a very short time.\nExample: Ephemeral beauty fades quickly.");
                vs.add_word("perspicacious", "তীক্ষ্ণবুদ্ধিসম্পন্ন — having a ready insight into and understanding of things.");
            }
        }

        // Test Grouped 3-Column App Drawer Overlay (open + hardware keys + dismiss) + Reading Stats + Diagnostics + Power Saver
        app.open_apps_menu(0);
        if (!app.apps_drawer_open()) return 37;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3390);
        save_bmp("build-sim/apps_menu_preview.bmp", g_disp.eink_argb);

        app.on_key(HardwareKey::BezelNext, KeyPressType::Short);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3391);
        save_bmp("build-sim/apps_menu_p2_preview.bmp", g_disp.eink_argb);
        app.on_key(HardwareKey::BezelPrev, KeyPressType::Short);
        app.close_apps_menu(false);
        if (app.apps_drawer_open()) return 38;

        // Reading Stats & Goals App (seed sample 12-week history if fresh so heatmap + chart preview is rich)
        if (app.stats_store().day_count() == 0) {
            auto td = hal.get_time();
            int64_t ser = ReadingStatsStore::date_to_serial(td.year, td.month, td.day);
            const uint32_t sample_m[7] = {18, 35, 42, 12, 31, 48, 28};
            const uint32_t sample_p[7] = {14, 28, 36, 9, 25, 40, 22};
            for (int d = 83; d >= 7; --d) {
                if ((d * 17 + 3) % 5 == 0) continue;  // natural rest days
                RtcDateTime dt = td;
                ReadingStatsStore::serial_to_date(ser - d, dt.year, dt.month, dt.day);
                uint32_t m = ((d * 13) % 42) + 8;
                app.stats_store().record_minutes(dt, m);
                app.stats_store().record_pages(dt, m);
            }
            for (int i = 0; i < 7; ++i) {
                RtcDateTime d = td;
                ReadingStatsStore::serial_to_date(ser - (6 - i), d.year, d.month, d.day);
                app.stats_store().record_minutes(d, sample_m[i]);
                app.stats_store().record_pages(d, sample_p[i]);
            }
            app.stats_store().record_book_finished(td, "sample_finished_book_1");
            app.stats_store().save();
        }
        app.open_stats_app(0);
        if (app.current_screen() != ScreenId::Stats) return 56;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3391);
        save_bmp("build-sim/stats_overview_preview.bmp", g_disp.eink_argb);

        // Flashcards App previews (seeded before Apps Menu opened)
        app.open_flashcards_app(false);
        if (app.current_screen() != ScreenId::Flashcards) return 61;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3398);
        save_bmp("build-sim/flashcards_front_preview.bmp", g_disp.eink_argb);

        app.flashcard_flip();
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3399);
        save_bmp("build-sim/flashcards_back_preview.bmp", g_disp.eink_argb);

        app.flashcard_rate(1);  // Good
        app.flashcard_flip();
        app.flashcard_rate(2);  // Easy -> Caught Up!
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3400);
        save_bmp("build-sim/flashcards_done_preview.bmp", g_disp.eink_argb);

        // SD Plugin Store smoke test + preview (+ native Prayer plugin smoke preview)
        app.open_plugin_store();
        if (app.current_screen() != ScreenId::Calculator) return 63;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3401);
        save_bmp("build-sim/plugins_preview.bmp", g_disp.eink_argb);
        app.open_plugin_app("calculator");
        if (app.current_screen() == ScreenId::Calculator) {
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 3401);
            save_bmp("build-sim/calculator_preview.bmp", g_disp.eink_argb);
            app.open_plugin_store();
        }
        app.open_plugin_app("tasks");
        if (app.current_screen() == ScreenId::Calculator) {
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 3401);
            save_bmp("build-sim/tasks_preview.bmp", g_disp.eink_argb);
            auto click_task_btn = [&](const char* needle, const char* out_bmp) {
                std::vector<lv_obj_t*> st{lv_screen_active()};
                while (!st.empty()) {
                    lv_obj_t* o = st.back(); st.pop_back();
                    if (lv_obj_check_type(o, &lv_button_class) && lv_obj_get_child_count(o) > 0) {
                        lv_obj_t* ch = lv_obj_get_child(o, 0);
                        const char* txt = ch ? lv_label_get_text(ch) : nullptr;
                        if (txt && std::strcmp(txt, needle) == 0) {
                            lv_obj_send_event(o, LV_EVENT_CLICKED, nullptr);
                            lv_refr_now(disp);
                            apply_eink_postprocess(hal, 3401);
                            save_bmp(out_bmp, g_disp.eink_argb);
                            return true;
                        }
                    }
                    for (uint32_t ci = 0; ci < lv_obj_get_child_count(o); ++ci) {
                        st.push_back(lv_obj_get_child(o, ci));
                    }
                }
                return false;
            };
            click_task_btn("\xEE\x8A\xB9", "build-sim/tasks_cal_preview.bmp");
            app.open_plugin_store();
            app.open_plugin_app("tasks");
            click_task_btn("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2", "build-sim/tasks_menu_preview.bmp");
            app.open_plugin_store();
            app.open_plugin_app("tasks");
            click_task_btn("\xEE\x85\x94", "build-sim/tasks_options_preview.bmp");
            app.open_plugin_store();
        }
        app.open_plugin_app("prayer");
        if (app.current_screen() == ScreenId::Calculator) {
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 3401);
            save_bmp("build-sim/prayer_preview.bmp", g_disp.eink_argb);
            // Click "Zila: Dhaka" button to inspect Zila picker UI
            std::vector<lv_obj_t*> st{lv_screen_active()};
            while (!st.empty()) {
                lv_obj_t* o = st.back(); st.pop_back();
                if (lv_obj_check_type(o, &lv_button_class) && lv_obj_get_child_count(o) > 0) {
                    lv_obj_t* ch = lv_obj_get_child(o, 0);
                    const char* txt = ch ? lv_label_get_text(ch) : nullptr;
                    if (txt && std::strcmp(txt, "Dhaka") == 0) {
                        lv_obj_send_event(o, LV_EVENT_CLICKED, nullptr);
                        lv_refr_now(disp);
                        apply_eink_postprocess(hal, 3401);
                        save_bmp("build-sim/prayer_picker_preview.bmp", g_disp.eink_argb);
                        break;
                    }
                }
                for (uint32_t ci = 0; ci < lv_obj_get_child_count(o); ++ci) {
                    st.push_back(lv_obj_get_child(o, ci));
                }
            }
            // Return to main Prayer screen and click "Options" to verify Preferences UI
            app.open_plugin_store();
            app.open_plugin_app("prayer");
            std::vector<lv_obj_t*> st2{lv_screen_active()};
            while (!st2.empty()) {
                lv_obj_t* o = st2.back(); st2.pop_back();
                if (lv_obj_check_type(o, &lv_button_class) && lv_obj_get_child_count(o) > 0) {
                    lv_obj_t* ch = lv_obj_get_child(o, 0);
                    const char* txt = ch ? lv_label_get_text(ch) : nullptr;
                    if (txt && std::strcmp(txt, "\xEE\x85\x94") == 0) {
                        lv_obj_send_event(o, LV_EVENT_CLICKED, nullptr);
                        lv_refr_now(disp);
                        apply_eink_postprocess(hal, 3401);
                        save_bmp("build-sim/prayer_options_preview.bmp", g_disp.eink_argb);
                        break;
                    }
                }
                for (uint32_t ci = 0; ci < lv_obj_get_child_count(o); ++ci) {
                    st2.push_back(lv_obj_get_child(o, ci));
                }
            }
            app.open_plugin_store();
            app.open_plugin_app("prayer");
            std::vector<lv_obj_t*> st3{lv_screen_active()};
            while (!st3.empty()) {
                lv_obj_t* o = st3.back(); st3.pop_back();
                if (lv_obj_check_type(o, &lv_button_class) && lv_obj_get_child_count(o) > 0) {
                    lv_obj_t* ch = lv_obj_get_child(o, 0);
                    const char* txt = ch ? lv_label_get_text(ch) : nullptr;
                    if (txt && std::strcmp(txt, "\xEE\x8A\xB9") == 0) {
                        lv_obj_send_event(o, LV_EVENT_CLICKED, nullptr);
                        lv_refr_now(disp);
                        apply_eink_postprocess(hal, 3401);
                        save_bmp("build-sim/prayer_cal_preview.bmp", g_disp.eink_argb);
                        std::vector<lv_obj_t*> st4{lv_screen_active()};
                        while (!st4.empty()) {
                            lv_obj_t* d = st4.back(); st4.pop_back();
                            if (lv_obj_check_type(d, &lv_button_class) && lv_obj_get_child_count(d) > 0) {
                                lv_obj_t* dch = lv_obj_get_child(d, 0);
                                const char* dt = dch ? lv_label_get_text(dch) : nullptr;
                                if (dt && std::strcmp(dt, "15") == 0) {
                                    lv_obj_send_event(d, LV_EVENT_CLICKED, nullptr);
                                    lv_refr_now(disp);
                                    apply_eink_postprocess(hal, 3401);
                                    save_bmp("build-sim/prayer_date_preview.bmp", g_disp.eink_argb);
                                    break;
                                }
                            }
                            for (uint32_t ci = 0; ci < lv_obj_get_child_count(d); ++ci) {
                                st4.push_back(lv_obj_get_child(d, ci));
                            }
                        }
                        break;
                    }
                }
                for (uint32_t ci = 0; ci < lv_obj_get_child_count(o); ++ci) {
                    st3.push_back(lv_obj_get_child(o, ci));
                }
            }
            app.open_plugin_store();
        }

        // Footnote popup sheet preview over Reader (English + Bangla shaping)
        if (app.open_book_path(sd_root + "/books/English/Deep Work.epub")) {
            app.open_footnote_sheet("Footnote", "Historical note: বাংলা ব্যাখ্যা — this term originates from classical scholarship and appears across multiple chapters.", 0, 0);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 3401);
            save_bmp("build-sim/footnote_sheet_preview.bmp", g_disp.eink_argb);
        }

        // Reader page with real rendered in-page TOC links / footnote markers
        const std::string hp_path = sd_root + "/books/English/01 - Harry Potter and the Sorcerer's Stone.epub";
        const std::string q_path = sd_root + "/books/Islamic/The Clear Quran - A Thematic English Translation_ English with Arabic Text _ Side By Side.epub";
        if (app.open_book_path(hp_path)) {
            app.jump_to_chapter(3, 0);  // OPS/ch03.xhtml HTML TOC page with clickable chapter links
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 3402);
            save_bmp("build-sim/reader_links_preview.bmp", g_disp.eink_argb);
        }
        if (app.open_book_path(q_path)) {
            app.jump_to_chapter(15, 2);  // OEBPS/text00015.html page 3 with real <a class="noteref"> markers
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 3403);
            save_bmp("build-sim/reader_footnotes_preview.bmp", g_disp.eink_argb);
        }

        // Minimal Book Loading screen preview
        app.request_open_book(sd_root + "/books/English/Deep Work.epub", "Deep Work", "Cal Newport");
        if (app.current_screen() != ScreenId::BookLoading) return 62;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3404);
        save_bmp("build-sim/book_loading_preview.bmp", g_disp.eink_argb);

        // High-contrast inverted selection + floating Back pill auto-hide after 2 page turns
        if (app.open_book_path(hp_path)) {
            app.jump_to_anchor(4, 0, true);  // push back stack -> Back pill visible
            app.select_reader_word_at(2, false);
            app.select_reader_word_at(5, true);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 3405);
            save_bmp("build-sim/reader_selection_preview.bmp", g_disp.eink_argb);
            app.clear_reader_selection();
            app.on_key(HardwareKey::BezelNext, KeyPressType::Short);  // turn 1 (Back pill still up)
            app.on_key(HardwareKey::BezelNext, KeyPressType::Short);  // turn 2 (Back pill auto-hidden!)
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 3406);
            save_bmp("build-sim/reader_back_hidden_preview.bmp", g_disp.eink_argb);
        }

        app.open_stats_app(1);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3391);
        save_bmp("build-sim/stats_goals_preview.bmp", g_disp.eink_argb);

        // Light Mode (Power Saver) verification: disables Wi-Fi, BLE, Sync & wireless transfer
        hal.set_wifi_enabled(true);
        hal.set_ble_pager_enabled(true);
        app.set_power_mode(CpuPowerMode::PowerSaving);
        for (int w = 0; w < 250 && hal.wifi_enabled(); ++w) {
            app.tick(5);
            SDL_Delay(2);
        }
        if (hal.wifi_enabled() || hal.ble_pager_enabled()) return 58;
        app.open_settings_category(3);  // Wi-Fi screen in Light Mode (disabled state)
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3391);
        save_bmp("build-sim/wifi_light_preview.bmp", g_disp.eink_argb);

        app.open_settings_category(8);  // Power & Battery Settings preview
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3391);
        save_bmp("build-sim/power_settings_preview.bmp", g_disp.eink_argb);

        app.open_settings_category(9);  // System & About + Web OTA card preview
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3391);
        save_bmp("build-sim/about_ota_preview.bmp", g_disp.eink_argb);

        app.open_dictionary_app("institution");
        if (app.current_screen() != ScreenId::DictionaryApp) return 38;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3392);
        save_bmp("build-sim/dictionary_app_preview.bmp", g_disp.eink_argb);

        app.open_highlights_app(0);
        if (app.current_screen() != ScreenId::HighlightsApp) return 39;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3394);
        save_bmp("build-sim/highlights_app_preview.bmp", g_disp.eink_argb);

        app.open_reading_sync();
        if (app.current_screen() != ScreenId::ReadingSync) return 40;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3396);
        save_bmp("build-sim/reading_sync_preview.bmp", g_disp.eink_argb);

        // Book Details screen preview (long-press any book in Library)
        if (!app.open_book_detail(sd_root + "/books/English/Deep Work.epub")) return 59;
        if (app.current_screen() != ScreenId::BookDetail) return 60;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3397);
        save_bmp("build-sim/book_detail_preview.bmp", g_disp.eink_argb);

        app.open_recorder_app();
        if (app.current_screen() != ScreenId::Recorder) return 43;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3398);
        save_bmp("build-sim/recorder_app_preview.bmp", g_disp.eink_argb);

        // Live Voice Recorder recording state preview (VU meter + Pause/Stop & Save)
        if (app.recorder_start_demo()) {
            for (int t = 0; t < 55; ++t) app.tick(3400 + t * 20);  // ~1.1s simulated mic PCM
            app.open_recorder_app();
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 4550);
            save_bmp("build-sim/recorder_recording_preview.bmp", g_disp.eink_argb);
            std::string tmp_rec = app.recorder_stop_demo();
            if (!tmp_rec.empty()) {
                std::remove(tmp_rec.c_str());
            }
        }

        // Offline 4-bit BMP screenshot check + Library loading card preview
        {
            const std::string tmp_shot = "build-sim/tmp_4bit_shot.bmp";
            if (!hal.capture_screenshot_bmp(tmp_shot)) return 69;
            FILE* sf = std::fopen(tmp_shot.c_str(), "rb");
            if (!sf) return 70;
            std::fseek(sf, 0, SEEK_END);
            long ssz = std::ftell(sf);
            std::fclose(sf);
            std::remove(tmp_shot.c_str());
            if (ssz != static_cast<long>(118 + 344 * kDisplayHeight)) return 71;
        }
        app.request_open_library();
        if (app.current_screen() != ScreenId::Library) return 72;
        app.show_loading_screen(nullptr, "Opening Library...",
                                "Scanning books and reading progress...",
                                [&]() { app.request_open_library(); });
        if (app.current_screen() != ScreenId::Loading) return 72;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3399);
        save_bmp("build-sim/library_loading_preview.bmp", g_disp.eink_argb);
        app.tick(3400);
        app.tick(3500);

        app.open_transfer_mode(4);  // USB MSC Drive Mode preview
        app.enable_usb_msc(true);
        app.open_transfer_mode(4);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 3399);
        save_bmp("build-sim/transfer_usb_preview.bmp", g_disp.eink_argb);
        app.enable_usb_msc(false);
        app.go_back();
        // Verify Folders tab still lists all real SD folders after USB Drive eject cache refresh
        app.set_library_view(true, LibraryTab::Folders);
        if (app.library_page_item_count() < 5) return 77;
        app.go_back();

        // Google Drive Browser previews: HarfBuzz Bengali conjuncts, Arabic RTL, live 64% progress, pagination & filter
        {
            if (!needs_complex_shaping("প্যারাডক্সিক্যাল সাজিদ.epub")) return 61;
            if (needs_complex_shaping("Deep Work.epub")) return 62;
            std::vector<GDriveFolderEntry> gstack = {
                {"My Library", "ROOT_LIB_ID"},
                {"বাংলা বই · Bangla & Classics", "SUB_SCIFI_ID"},
            };
            std::vector<GDriveFile> gfiles = {
                {"dir1", "বাংলা সাহিত্য (Bangla Novels)", "application/vnd.google-apps.folder", 0},
                {"dir2", "Audiobooks MP3", "application/vnd.google-apps.folder", 0},
                {"f_sd", "1984 (George Orwell) (z-library.sk, 1lib.sk, z-lib.sk).epub", "application/epub+zip", 2158260},
                {"f_dl", "প্যারাডক্সিক্যাল সাজিদ (আরিফ আজাদ).epub", "application/epub+zip", 1420000},
                {"f_03", "القرآن الكريم - The Clear Quran.epub", "application/epub+zip", 1850000},
                {"f_04", "অরণ্যক - বিভূতিভূষণ বন্দ্যোপাধ্যায়.epub", "application/epub+zip", 640000},
                {"f_05", "Chapter 01 - Introduction.mp3", "audio/mpeg", 8400000},
                {"f_06", "Literata-Regular.ttf", "font/ttf", 312000},
                {"f_07", "Foundation.epub", "application/epub+zip", 920000},
                {"f_08", "Dune.epub", "application/epub+zip", 1640000},
                {"f_09", "Meditations.epub", "application/epub+zip", 540000},
            };
            app.open_gdrive_preview(gstack, gfiles, false, "f_dl", "প্যারাডক্সিক্যাল সাজিদ.epub", 64);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 3399);
            save_bmp("build-sim/gdrive_all_preview.bmp", g_disp.eink_argb);

            // Physical BezelNext paginates Google Drive to Page 2
            app.on_key(HardwareKey::BezelNext, KeyPressType::Short);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 3399);
            save_bmp("build-sim/gdrive_page2_preview.bmp", g_disp.eink_argb);

            // Not Downloaded filter view (hides already-on-SD black rows)
            app.open_gdrive_preview(gstack, gfiles, true, "", "");
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 3399);
            save_bmp("build-sim/gdrive_not_downloaded_preview.bmp", g_disp.eink_argb);
        }

        app.on_key(HardwareKey::BezelHome, KeyPressType::Long);  // Back to Home
        // Navigation back-stack regression test: Home -> App Drawer -> Settings -> Display -> Back x2 -> Home
        app.open_apps_menu();
        if (!app.apps_drawer_open() || app.current_screen() != ScreenId::Home) return 47;
        app.go_back();
        if (app.apps_drawer_open() || app.current_screen() != ScreenId::Home) return 51;
        app.open_apps_menu();
        app.open_settings();
        if (app.apps_drawer_open() || app.current_screen() != ScreenId::Settings) return 48;
        app.open_display_tab(0);
        if (app.current_screen() != ScreenId::SettingsDetail) return 49;
        app.go_back();
        if (app.current_screen() != ScreenId::Settings) return 50;
        app.go_back();
        if (app.current_screen() != ScreenId::Home) return 52;

        app.open_settings();
        lv_refr_now(disp);
        if (app.current_screen() != ScreenId::Settings) return 4;
        apply_eink_postprocess(hal, 3400);
        save_bmp("build-sim/settings_preview.bmp", g_disp.eink_argb);

        // Background audio + Quick Bar preview (shows top-docked panel, 3x 10-box steppers, mini-player & status icon)
        if (app.open_audiobook_path(sd_root + "/music/Quran - Mishari Rashid al-Afasy (Murattal)")) {
            app.toggle_audio_playback();
            for (int t = 0; t < 4; ++t) app.tick(3420 + t * 20);
            if (!app.audio_playing()) return 53;
            app.go_back();  // Back to Settings while audio continues in background!
            if (app.current_screen() != ScreenId::Settings || !app.audio_playing()) return 54;
        }

        app.on_key(HardwareKey::Boot, KeyPressType::Short);
        lv_refr_now(disp);
        if (!app.quickbar_open()) return 6;
        apply_eink_postprocess(hal, 1500);
        save_bmp("build-sim/quickbar_preview.bmp", g_disp.eink_argb);

        app.on_key(HardwareKey::BezelHome, KeyPressType::Short);
        if (app.quickbar_open()) return 7;
        app.go_back();
        if (app.current_screen() != ScreenId::Home) return 8;

        // Visual verification of full redesigned Reader Experience + multi-script EPUB rendering
        if (app.open_book_path(sd_root + "/books/English/Deep Work.epub")) {
            app.jump_to_chapter(6, 0);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_english.bmp", g_disp.eink_argb);
            save_bmp("build-sim/reader_clean_preview.bmp", g_disp.eink_argb);

            // 1. Center-tap Command Hub (Chapter stepper + 3x 10-box steppers + 5x3 Icon Grid)
            app.open_reader_controls();
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_controls_preview.bmp", g_disp.eink_argb);

            // 2. Display -> Text / Layout / Page / Page turn live sheets
            app.open_reader_display(0);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_display_text_preview.bmp", g_disp.eink_argb);

            app.open_reader_display(1);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_display_layout_preview.bmp", g_disp.eink_argb);

            app.open_reader_display(2);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_display_page_preview.bmp", g_disp.eink_argb);

            // Verify Reader-only Landscape mode & automatic Portrait restoration on exit
            app.apply_reader_orientation(1, false);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_landscape_preview.bmp", g_disp.eink_argb);
            app.apply_reader_orientation(0, false);

            app.open_reader_display(3);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_display_turn_preview.bmp", g_disp.eink_argb);

            // 3. Status Lines Customizer (numbered chips)
            app.open_reader_status_lines();
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_status_customizer_preview.bmp", g_disp.eink_argb);

            // 4. Paginated Contents (TOC)
            app.open_reader_toc();
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_contents_preview.bmp", g_disp.eink_argb);

            // 4b. Equal-height 3-tab Marks screen (Bookmarks | Highlights | Vocab)
            app.open_reader_marks(0);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_marks_preview.bmp", g_disp.eink_argb);

            // 5. Multi-word Text Selection + Adaptive Bottom & Top Action Panels
            if (app.reader_word_count() > 60) {
                // Select word in upper half -> extend downward -> Action Panel docks cleanly at BOTTOM
                app.select_reader_word_at(8, false);
                app.select_reader_word_at(22, true);
                if (!app.reader_selection_active() || app.selected_reader_text().empty()) return 41;
                lv_refr_now(disp);
                apply_eink_postprocess(hal, 1500);
                save_bmp("build-sim/reader_selection_bottom_preview.bmp", g_disp.eink_argb);

                // Select word in lower half -> extend upward -> Action Panel docks cleanly at TOP
                int nwords = app.reader_word_count();
                app.select_reader_word_at(nwords - 6, false);
                app.select_reader_word_at(nwords - 18, true);
                lv_refr_now(disp);
                apply_eink_postprocess(hal, 1500);
                save_bmp("build-sim/reader_selection_top_preview.bmp", g_disp.eink_argb);
                app.clear_reader_selection();
                if (app.reader_selection_active()) return 42;
            }

            // 6. Offline English-Bengali Dictionary with HarfBuzz Bangla rendering & + Vocabulary
            if (app.show_dictionary_lookup("institution")) {
                lv_refr_now(disp);
                apply_eink_postprocess(hal, 1500);
                save_bmp("build-sim/reader_dict_bangla_preview.bmp", g_disp.eink_argb);
            }
            app.go_back();
        }
        // Embedded EPUB images test (Harry Potter chapter with illustration + Cover)
        if (app.open_book_path(sd_root + "/books/English/01 - Harry Potter and the Sorcerer's Stone.epub")) {
            app.jump_to_chapter(0, 0);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_epub_image_preview.bmp", g_disp.eink_argb);
        }
        if (app.open_book_path(sd_root + "/books/Bangla/Paradoxical Sajid.epub")) {
            app.jump_to_chapter(3, 0);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_bangla.bmp", g_disp.eink_argb);
        }
        if (app.open_book_path(sd_root + "/books/Islamic/The Clear Quran - A Thematic English Translation_ English with Arabic Text _ Side By Side.epub")) {
            app.jump_to_chapter(15, 0);
            lv_refr_now(disp);
            apply_eink_postprocess(hal, 1500);
            save_bmp("build-sim/reader_quran.bmp", g_disp.eink_argb);

            // Stage 3: Offline StarDict lookup popup preview
            if (app.show_dictionary_lookup("cornerstone")) {
                lv_refr_now(disp);
                apply_eink_postprocess(hal, 1500);
                save_bmp("build-sim/dict_popup_preview.bmp", g_disp.eink_argb);
            }
        }

        // Stage 3/5: Library-style Audiobooks (Grid & Tracks List) + Balanced Player + Chapters Toggler
        app.open_audiobooks_view(true, AudioLibraryTab::All);
        for (int t = 0; t < 6; ++t) {
            app.tick(3500 + t * 20);
            lv_refr_now(disp);
        }
        apply_eink_postprocess(hal, 3620);
        save_bmp("build-sim/audiobooks_grid_preview.bmp", g_disp.eink_argb);

        app.open_audiobooks_view(false, AudioLibraryTab::Tracks);
        for (int t = 0; t < 8; ++t) {
            app.tick(3640 + t * 20);
            lv_refr_now(disp);
        }
        apply_eink_postprocess(hal, 3800);
        save_bmp("build-sim/audiobooks_list_preview.bmp", g_disp.eink_argb);

        if (app.open_audiobook_path(sd_root + "/music/Quran - Mishari Rashid al-Afasy (Murattal)")) {
            for (int t = 0; t < 4; ++t) {
                app.tick(3820 + t * 20);
                lv_refr_now(disp);
            }
            apply_eink_postprocess(hal, 3900);
            save_bmp("build-sim/audiobook_preview.bmp", g_disp.eink_argb);

            app.set_audio_chapters_open(true);
            for (int t = 0; t < 3; ++t) {
                app.tick(3920 + t * 20);
                lv_refr_now(disp);
            }
            apply_eink_postprocess(hal, 3980);
            save_bmp("build-sim/audiobook_chapters_preview.bmp", g_disp.eink_argb);

            app.go_back();  // Back from Chapters closes Chapters back to Player
            if (app.audio_chapters_open()) return 55;
            if (app.audio_playing()) app.toggle_audio_playback();  // Pause cleanly before sleep check
        }

        // Stage 4: Live Web Transfer QR preview (verifies Full Mode server start + QR + clean stop)
        app.set_power_mode(CpuPowerMode::Normal);
        app.open_transfer_mode(2);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 1500);
        save_bmp("build-sim/transfer_qr_preview.bmp", g_disp.eink_argb);
        app.go_back();
        app.set_power_mode(CpuPowerMode::PowerSaving);

        // Display & Frontlight (2 Tabs), Lock Screen Settings, Wallpaper Grid, and Global Fonts
        app.open_display_tab(0);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 1500);
        save_bmp("build-sim/display_frontlight_preview.bmp", g_disp.eink_argb);

        app.open_display_tab(1);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 1500);
        save_bmp("build-sim/display_calibration_vcom_preview.bmp", g_disp.eink_argb);

        app.open_lockscreen_settings();
        if (app.current_screen() != ScreenId::LockScreenSettings) return 45;
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 1500);
        save_bmp("build-sim/lockscreen_settings_preview.bmp", g_disp.eink_argb);

        app.open_wallpaper_picker();
        if (app.current_screen() != ScreenId::WallpaperPicker) return 46;
        for (int t = 0; t < 10; ++t) {
            app.tick(3600 + t * 20);
            lv_refr_now(disp);
        }
        apply_eink_postprocess(hal, 3800);
        save_bmp("build-sim/wallpaper_grid_preview.bmp", g_disp.eink_argb);

        // Global Fonts (Book Font tab shows active black row on Page 1 + multi-script preview)
        app.open_fonts_tab(0);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 1500);
        save_bmp("build-sim/fonts_settings_preview.bmp", g_disp.eink_argb);

        // Verify leak-free & UAF-free runtime UI font switch + restore
        app.set_ui_font("Lora-Medium.ttf");
        app.open_fonts_tab(1);
        lv_refr_now(disp);
        app.set_ui_font("NotoSans-Regular.ttf");
        app.open_fonts_tab(0);
        lv_refr_now(disp);

        // Verify Sleep Screen with Wallpaper + Redesigned Editorial Overlays
        app.select_wallpaper("islamic_arch_lantern.jpg", 1);
        app.on_key(HardwareKey::Power, KeyPressType::Short);
        lv_refr_now(disp);
        if (app.current_screen() != ScreenId::Sleep) return 5;
        apply_eink_postprocess(hal, 1500);
        save_bmp("build-sim/sleep_wallpaper_preview.bmp", g_disp.eink_argb);

        // Also preview Minimal Avocado Lock Screen (Style 3)
        app.on_key(HardwareKey::Power, KeyPressType::Short);
        app.select_wallpaper("", 3);
        app.on_key(HardwareKey::Power, KeyPressType::Short);
        lv_refr_now(disp);
        apply_eink_postprocess(hal, 1500);
        save_bmp("build-sim/sleep_minimal_preview.bmp", g_disp.eink_argb);
        app.select_wallpaper("islamic_arch_lantern.jpg", 1);  // Restore default wallpaper style

        app.on_key(HardwareKey::Power, KeyPressType::Short);
        lv_timer_handler();

        // Verify Powered Off screen renders Wallpaper + Powered Off message and defers power_off() until commit
        app.tick(5000);
        app.on_key(HardwareKey::Power, KeyPressType::Long);
        lv_refr_now(disp);
        if (app.current_screen() != ScreenId::Sleep) return 6;
        apply_eink_postprocess(hal, 5500);
        save_bmp("build-sim/poweroff_wallpaper_preview.bmp", g_disp.eink_argb);
        app.tick(5450);
        if (!hal.quit_requested()) return 7;
        std::printf("PASS: headless simulator smoke test succeeded (screenshot: %s)\n", shot_path.c_str());
        SDL_Quit();
        return 0;
    }

    bool running = true;
    bool was_flashing = false;
    bool vol_up_down = false;
    bool vol_down_down = false;
    bool bezel_prev_held = false;
    bool bezel_next_held = false;
    uint32_t bezel_prev_t0 = 0;
    uint32_t bezel_next_t0 = 0;
    SDL_StartTextInput();
    while (running && !hal.quit_requested()) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_TEXTINPUT && app.keyboard_open()) {
                app.on_text_input(ev.text.text);
            } else if ((ev.type == SDL_MOUSEMOTION || ev.type == SDL_MOUSEBUTTONDOWN ||
                        ev.type == SDL_MOUSEBUTTONUP) && !hal.touch_locked()) {
                if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                    g_mouse_pressed = true;
                    app.notify_user_activity(SDL_GetTicks());
                } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
                    g_mouse_pressed = false;
                }
                int mx = (ev.type == SDL_MOUSEMOTION) ? ev.motion.x : ev.button.x;
                int my = (ev.type == SDL_MOUSEMOTION) ? ev.motion.y : ev.button.y;
                if (hal.display_inverted()) {
                    mx = (kDisplayWidth - 1) - mx;
                    my = (kDisplayHeight - 1) - my;
                }
                g_mouse_x = std::clamp(mx, 0, kDisplayWidth - 1);
                g_mouse_y = std::clamp(my, 0, kDisplayHeight - 1);
            } else if (ev.type == SDL_KEYUP) {
                if (ev.key.keysym.sym == SDLK_UP) vol_up_down = false;
                else if (ev.key.keysym.sym == SDLK_DOWN) vol_down_down = false;
                else if (ev.key.keysym.sym == SDLK_LEFT) {
                    if (bezel_prev_held) app.on_key(HardwareKey::BezelPrev, KeyPressType::HoldRelease);
                    bezel_prev_held = false;
                    bezel_prev_t0 = 0;
                } else if (ev.key.keysym.sym == SDLK_RIGHT) {
                    if (bezel_next_held) app.on_key(HardwareKey::BezelNext, KeyPressType::HoldRelease);
                    bezel_next_held = false;
                    bezel_next_t0 = 0;
                }
            } else if (ev.type == SDL_KEYDOWN) {
                if (app.keyboard_open()) {
                    if (ev.key.keysym.sym == SDLK_BACKSPACE) app.on_keyboard_backspace();
                    else if (ev.key.keysym.sym == SDLK_RETURN || ev.key.keysym.sym == SDLK_KP_ENTER) app.on_keyboard_enter();
                    else if (ev.key.keysym.sym == SDLK_ESCAPE) app.on_keyboard_escape();
                    continue;
                }
                if (ev.key.repeat) {
                    const uint32_t now_r = SDL_GetTicks();
                    if (ev.key.keysym.sym == SDLK_LEFT && bezel_prev_t0 && !bezel_prev_held &&
                        (now_r - bezel_prev_t0) >= 450u) {
                        bezel_prev_held = true;
                        app.on_key(HardwareKey::BezelPrev, KeyPressType::HoldStart);
                    } else if (ev.key.keysym.sym == SDLK_RIGHT && bezel_next_t0 && !bezel_next_held &&
                               (now_r - bezel_next_t0) >= 450u) {
                        bezel_next_held = true;
                        app.on_key(HardwareKey::BezelNext, KeyPressType::HoldStart);
                    }
                    continue;
                }
                bool shift = (ev.key.keysym.mod & KMOD_SHIFT) != 0;
                bool ctrl = (ev.key.keysym.mod & KMOD_CTRL) != 0;
                auto ptype = ctrl ? KeyPressType::Double : (shift ? KeyPressType::Long : KeyPressType::Short);
                switch (ev.key.keysym.sym) {
                    case SDLK_ESCAPE: running = false; break;
                    case SDLK_UP:
                        vol_up_down = true;
                        if (vol_down_down) app.on_key(HardwareKey::ScreenshotCombo, KeyPressType::Short);
                        else app.on_key(HardwareKey::VolumeUp, ptype);
                        break;
                    case SDLK_DOWN:
                        vol_down_down = true;
                        if (vol_up_down) app.on_key(HardwareKey::ScreenshotCombo, KeyPressType::Short);
                        else app.on_key(HardwareKey::VolumeDown, ptype);
                        break;
                    case SDLK_F12:
                        app.on_key(HardwareKey::ScreenshotCombo, KeyPressType::Short);
                        break;
                    case SDLK_LEFT:
                        bezel_prev_t0 = SDL_GetTicks();
                        bezel_prev_held = false;
                        app.on_key(HardwareKey::BezelPrev, ptype);
                        break;
                    case SDLK_RIGHT:
                        bezel_next_t0 = SDL_GetTicks();
                        bezel_next_held = false;
                        app.on_key(HardwareKey::BezelNext, ptype);
                        break;
                    case SDLK_h: app.on_key(HardwareKey::BezelHome, ptype); break;
                    case SDLK_p: app.on_key(HardwareKey::Power, ptype); break;
                    case SDLK_b:
                    case SDLK_q: app.on_key(HardwareKey::Boot, ptype); break;
                    case SDLK_LEFTBRACKET: app.on_key(HardwareKey::BlePrev, ptype); break;
                    case SDLK_RIGHTBRACKET: app.on_key(HardwareKey::BleNext, ptype); break;
                    case SDLK_s:
                        apply_eink_postprocess(hal, SDL_GetTicks());
                        if (save_bmp(shot_path, g_disp.eink_argb)) {
                            hal.log("sim", "Saved screenshot to " + shot_path);
                        }
                        break;
                    default: break;
                }
            }
        }

        uint32_t now = SDL_GetTicks();
        app.tick(now);
        lv_timer_handler();

        const bool flashing = hal.full_refresh_active(now);
        if (g_disp.dirty || flashing || was_flashing) {
            apply_eink_postprocess(hal, now);
            SDL_UpdateTexture(tex, nullptr, g_disp.eink_argb.data(), kDisplayWidth * 4);
            SDL_RenderClear(ren);
            SDL_RenderCopy(ren, tex, nullptr, nullptr);
            SDL_RenderPresent(ren);
            g_disp.dirty = false;
            was_flashing = flashing;
        }
        SDL_Delay(8);
    }

    if (tex) SDL_DestroyTexture(tex);
    if (ren) SDL_DestroyRenderer(ren);
    if (win) SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

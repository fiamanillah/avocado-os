#include "hal/esp_hal_internal.h"

namespace avocado {

using namespace esp_hal_internal;

void EspHal::on_bt_uart_rx(const std::vector<uint8_t>& data) {
    static std::atomic<int> raw_rx_logs{0};
    if (!BluetoothAudio_ModeReady() && !data.empty()) {
        int nlog = raw_rx_logs.fetch_add(1, std::memory_order_relaxed);
        if (nlog < 8) {
            const size_t show = std::min<size_t>(data.size(), 32);
            char buf[32 * 3 + 2 + 32 + 1];
            size_t pos = 0;
            for (size_t i = 0; i < show && pos + 4 < sizeof(buf); ++i) {
                pos += std::snprintf(buf + pos, sizeof(buf) - pos, "%02X ", data[i]);
            }
            if (pos + 2 < sizeof(buf)) {
                buf[pos++] = '|';
                buf[pos++] = ' ';
            }
            for (size_t i = 0; i < show && pos + 2 < sizeof(buf); ++i) {
                uint8_t c = data[i];
                buf[pos++] = (c >= 32 && c < 127) ? static_cast<char>(c) : '.';
            }
            buf[pos] = '\0';
            ESP_LOGI(kTag, "BT UART1 RAW (%u B): %s", static_cast<unsigned>(data.size()), buf);
        }
    }
    auto handle_line = [this](const std::string& raw) {
        size_t a = 0;
        while (a < raw.size() && (raw[a] == ' ' || raw[a] == '\t')) ++a;
        size_t b = raw.size();
        while (b > a && (raw[b - 1] == ' ' || raw[b - 1] == '\t')) --b;
        if (b <= a) return;
        std::string line = raw.substr(a, b - a);
        if (line.rfind("AT+WDATA=", 0) != 0 && line.rfind("AT+RDATA=", 0) != 0 &&
            line.rfind("AT+FLUSHDATA=", 0) != 0) {
            ESP_LOGI(kTag, "BT UART1 RX: %s", line.c_str());
        }

        const BtUartEvent ev = avocado::parse_bt_uart_line(line);
        switch (ev.kind) {
            case BtUartEventKind::DeviceFound: {
                std::lock_guard<std::mutex> lk(bt_rx_mu_);
                bool found = false;
                for (auto& d : bt_scan_results_) {
                    if (d.addr == ev.addr) {
                        if (d.name == d.addr || ev.name != ev.addr) d.name = ev.name;
                        found = true;
                        break;
                    }
                }
                if (!found && bt_scan_results_.size() < 48) {
                    BtDevice d;
                    d.addr = ev.addr;
                    d.name = ev.name;
                    d.rssi = -60;
                    d.is_audio = true;
                    bt_scan_results_.push_back(std::move(d));
                }
                ESP_LOGI(kTag, "BT found: %s (%s)", ev.name.c_str(), ev.addr.c_str());
                break;
            }
            case BtUartEventKind::ModeError:
                bt_mode_err_.store(true, std::memory_order_release);
                ESP_LOGW(kTag, "BT chip mode error: %s", line.c_str());
                break;
            case BtUartEventKind::Mode2Ready:
                bt_tx_mode_ready_.store(true, std::memory_order_release);
                ESP_LOGI(kTag, "BT TX mode 2 confirmed ready");
                break;
            case BtUartEventKind::ModeNonTx:
                bt_tx_mode_ready_.store(false, std::memory_order_release);
                break;
            case BtUartEventKind::InqStart:
                bt_inq_started_.store(true, std::memory_order_release);
                ESP_LOGI(kTag, "BT inquiry started");
                break;
            case BtUartEventKind::InqComplete:
                bt_scan_done_.store(true, std::memory_order_release);
                ESP_LOGI(kTag, "BT inquiry complete");
                break;
            case BtUartEventKind::Disconnected:
                bt_tx_connected_.store(false, std::memory_order_release);
                ESP_LOGI(kTag, "BT audio disconnected: %s", line.c_str());
                break;
            case BtUartEventKind::ConnectFailed:
                bt_tx_connected_.store(false, std::memory_order_release);
                bt_connect_failed_.store(true, std::memory_order_release);
                ESP_LOGW(kTag, "BT audio connect failed: %s", line.c_str());
                break;
            case BtUartEventKind::Connected:
                bt_tx_connected_.store(true, std::memory_order_release);
                ESP_LOGI(kTag, "BT audio connected: %s", line.c_str());
                break;
            case BtUartEventKind::None:
                break;
        }
    };

    std::vector<std::string> lines;
    {
        std::lock_guard<std::mutex> lk(bt_rx_mu_);
        for (uint8_t c : data) {
            if (c == '\r' || c == '\n') {
                if (!bt_rx_line_.empty()) {
                    lines.push_back(std::move(bt_rx_line_));
                    bt_rx_line_.clear();
                }
            } else if (c >= 32 && bt_rx_line_.size() < 160) {
                bt_rx_line_.push_back(static_cast<char>(c));
            }
        }
    }
    for (const auto& line : lines) {
        handle_line(line);
    }
}

void EspHal::ensure_bt_audio_init() {
    if (bt_audio_inited_.load(std::memory_order_acquire)) return;
    std::call_once(bt_init_once_, [&]() {
        if (!SimpleUart::getInstance().isInitialized()) {
            auto uart_observer = +[](const std::vector<uint8_t>& data) {
                PanelCalibrationStorageOnUartData(data);
                if (s_instance_) s_instance_->on_bt_uart_rx(data);
            };
            // Ensure P14 (VOUT) is energized before initializing UART1/BluetoothAudio
            if (!epd_board_adapter_bt_rail_is_on()) {
                epd_board_adapter_bt_rail_set(true);
                vTaskDelay(pdMS_TO_TICKS(80));
            }
            // Always route FSUSB42 AUDIO_SEL to BT/I2S (never cellular)
            epd_board_adapter_audio_route_set(false);
            BluetoothAudio_Init({UART_NUM_1, false, epd_board_adapter_pa_set, uart_observer,
                                 "METALIO-E-INK4-PLUS"},
                                nullptr);
        }
        bt_audio_inited_.store(true, std::memory_order_release);
    });
}

void EspHal::send_bt_uart_at(const char* cmd) {
    if (!cmd) return;
    ensure_bt_audio_init();
    auto& uart = SimpleUart::getInstance();
    if (!uart.isInitialized()) return;
    std::lock_guard<std::recursive_timed_mutex> tx_lock(uart.commandMutex());
    uart.sendString(cmd);
}


// ============================================================================
// Wi-Fi (On-Demand Only)
// ============================================================================

void EspHal::cancel_wifi_connect() {
    wifi_abort_.store(true, std::memory_order_release);
}

void EspHal::set_wifi_enabled(bool on) {
    if (!on) wifi_abort_.store(true, std::memory_order_release);
    std::lock_guard<std::mutex> wlk(wifi_mu_);
    auto& ws = WifiStation::GetInstance();
    if (on) {
        wifi_abort_.store(false, std::memory_order_release);
        if (wifi_ap_on_.load(std::memory_order_acquire)) {
            if (wifi_ap_on_.exchange(false)) {
                WifiRadio::GetInstance().StopAccessPoint(/*resume_station=*/false);
            }
            if (wifi_ap_power_held_.exchange(false)) {
                PowerPolicy::GetInstance().Release(PowerNeed::UiKeepNet);
            }
        }
        esp_err_t net_err = esp_netif_init();
        if (net_err != ESP_OK && net_err != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(kTag, "esp_netif_init failed: %s", esp_err_to_name(net_err));
        }
        // Avoid LCD DMA underrun when bringing up Wi-Fi radio during EPD scan
        Display::WaitPanelIdle(1500);
        // Set user-enabled BEFORE acquiring ForegroundNetwork so PowerPolicy never queues PauseNetwork
        ws.SetUserEnabled(true);
        esp_err_t err = ws.Start();
        const bool started = (err == ESP_OK || ws.IsConnected() || ws.IsLinkInProgress());
        wifi_on_ = started;
        if (started) {
            if (!wifi_power_held_.exchange(true)) {
                PowerPolicy::GetInstance().Acquire(PowerNeed::ForegroundNetwork);
            }
        } else {
            ws.SetUserEnabled(false);
            if (wifi_power_held_.exchange(false)) {
                PowerPolicy::GetInstance().Release(PowerNeed::ForegroundNetwork);
            }
        }
        // Never block the UI thread in WaitForConnected(); link completion is polled asynchronously.
    } else {
        // Avoid LCD DMA underrun clear-flash when shutting down Wi-Fi radio during EPD scan
        Display::WaitPanelIdle(1500);
        ws.Stop();
        ws.SetUserEnabled(false);
        wifi_on_ = false;
        if (wifi_power_held_.exchange(false)) {
            PowerPolicy::GetInstance().Release(PowerNeed::ForegroundNetwork);
        }
    }
}

bool EspHal::wifi_enabled() const {
    auto& ws = WifiStation::GetInstance();
    return (wifi_on_.load(std::memory_order_acquire) && !ws.IsLpPaused()) ||
           wifi_ap_on_.load(std::memory_order_acquire) ||
           ws.IsConnected();
}

bool EspHal::set_wifi_hotspot(bool on, const std::string& ssid) {
    if (!on) wifi_abort_.store(true, std::memory_order_release);
    std::lock_guard<std::mutex> wlk(wifi_mu_);
    auto& ws = WifiStation::GetInstance();
    if (on) {
        wifi_abort_.store(false, std::memory_order_release);
        if (wifi_on_.load(std::memory_order_acquire) || ws.IsConnected() || ws.IsLinkInProgress()) {
            Display::WaitPanelIdle(1500);
            ws.Stop();
            ws.SetUserEnabled(false);
            wifi_on_ = false;
            if (wifi_power_held_.exchange(false)) {
                PowerPolicy::GetInstance().Release(PowerNeed::ForegroundNetwork);
            }
        }
        if (wifi_ap_on_.load(std::memory_order_acquire)) return true;
        esp_err_t net_err = esp_netif_init();
        if (net_err != ESP_OK && net_err != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(kTag, "esp_netif_init failed: %s", esp_err_to_name(net_err));
        }
        Display::WaitPanelIdle(1500);
        // Stop any idle STA instance cleanly BEFORE starting pure SoftAP (eliminates STA scan vs AP race).
        ws.Stop();
        if (!wifi_ap_power_held_.exchange(true)) {
            PowerPolicy::GetInstance().Acquire(PowerNeed::UiKeepNet);
        }
        const char* ap_ssid = ssid.empty() ? "Avocado-EInk4" : ssid.c_str();
        static constexpr char kPassChars[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
        uint8_t rnd[8]{};
        esp_fill_random(rnd, sizeof(rnd));
        std::string pass(8, 'A');
        for (size_t i = 0; i < pass.size(); ++i) {
            pass[i] = kPassChars[rnd[i] % (sizeof(kPassChars) - 1)];
        }
        WifiApStartResult res = WifiRadio::GetInstance().StartAccessPoint(ap_ssid);
        bool ap_ok = (res == WifiApStartResult::Ok);
        if (ap_ok) {
            wifi_config_t ap_cfg{};
            esp_err_t werr = esp_wifi_get_config(WIFI_IF_AP, &ap_cfg);
            if (werr == ESP_OK) {
                std::memset(ap_cfg.ap.password, 0, sizeof(ap_cfg.ap.password));
                std::memcpy(ap_cfg.ap.password, pass.data(), pass.size());
                ap_cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
                werr = esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
            }
            if (werr == ESP_OK) {
                hotspot_pass_ = std::move(pass);
            } else {
                ESP_LOGW(kTag, "SoftAP WPA2-PSK config failed (%s) -> aborting open AP", esp_err_to_name(werr));
                WifiRadio::GetInstance().StopAccessPoint(/*resume_station=*/false);
                hotspot_pass_.clear();
                ap_ok = false;
            }
        }
        wifi_ap_on_.store(ap_ok, std::memory_order_release);
        if (!ap_ok) {
            ESP_LOGW(kTag, "StartAccessPoint('%s') failed (%d)", ap_ssid, static_cast<int>(res));
            if (wifi_ap_power_held_.exchange(false)) {
                PowerPolicy::GetInstance().Release(PowerNeed::UiKeepNet);
            }
            return false;
        }
        ESP_LOGI(kTag, "Wi-Fi SoftAP WPA2 active: SSID='%s' IP=192.168.4.1", ap_ssid);
        return true;
    } else {
        // Avoid LCD DMA underrun clear-flash when tearing down SoftAP during EPD scan
        Display::WaitPanelIdle(1500);
        hotspot_pass_.clear();
        if (wifi_ap_on_.exchange(false)) {
            WifiRadio::GetInstance().StopAccessPoint(/*resume_station=*/false);
        }
        if (wifi_ap_power_held_.exchange(false)) {
            PowerPolicy::GetInstance().Release(PowerNeed::UiKeepNet);
        }
        return true;
    }
}

bool EspHal::wifi_hotspot_active() const {
    return wifi_ap_on_.load(std::memory_order_acquire);
}

std::string EspHal::hotspot_password() const {
    if (!wifi_ap_on_.load(std::memory_order_acquire)) return "";
    std::lock_guard<std::mutex> lk(wifi_mu_);
    return hotspot_pass_;
}

std::string EspHal::wifi_ssid() const {
    auto& ws = WifiStation::GetInstance();
    if (!ws.IsConnected()) return "";
    return ws.GetSsid();
}

std::string EspHal::local_ip() const {
    auto& ws = WifiStation::GetInstance();
    if (!ws.IsConnected()) return "";
    return ws.GetIpAddress();
}

std::vector<WifiNetwork> EspHal::scan_wifi() {
    std::vector<WifiNetwork> out;
    if (wifi_ap_on_) {
        set_wifi_hotspot(false);
    }
    if (!wifi_enabled() || WifiStation::GetInstance().IsLpPaused()) {
        set_wifi_enabled(true);
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    // Acquire global WifiScanLease so WifiStation::HandleScanResult() does NOT steal/clear AP records!
    bool leased = false;
    for (int i = 0; i < 12; ++i) {
        if (WifiScanLease::TryAcquire("avocado_scan")) {
            leased = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    struct LeaseGuard {
        bool held;
        ~LeaseGuard() {
            if (held) WifiScanLease::Release();
        }
    } guard{leased};
    if (!leased) {
        ESP_LOGW(kTag, "scan_wifi: WifiScanLease busy");
        return out;
    }

    auto& ws = WifiStation::GetInstance();
    ws.StopBackgroundScanTimer();
    (void)esp_wifi_scan_stop();
    if (!ws.IsConnected() && ws.IsLinkInProgress()) {
        (void)esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(80));
    }

    wifi_scan_config_t cfg{};
    cfg.show_hidden = false;
    cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    cfg.scan_time.active.min = 60;
    cfg.scan_time.active.max = 120;

    auto run_scan = [&cfg]() -> esp_err_t {
        esp_err_t e = ESP_FAIL;
        for (int attempt = 0; attempt < 3; ++attempt) {
            e = esp_wifi_scan_start(&cfg, true);
            if (e == ESP_OK) break;
            ESP_LOGW(kTag, "scan_wifi attempt %d failed: %s", attempt + 1, esp_err_to_name(e));
            if (e == ESP_ERR_WIFI_STATE) {
                (void)esp_wifi_scan_stop();
                vTaskDelay(pdMS_TO_TICKS(250));
            } else {
                break;
            }
        }
        return e;
    };

    esp_err_t err = run_scan();
    if (err != ESP_OK) return out;

    uint16_t count = 0;
    if (esp_wifi_scan_get_ap_num(&count) != ESP_OK || count == 0) {
        cfg.scan_time.active.min = 120;
        cfg.scan_time.active.max = 300;
        err = run_scan();
        if (err != ESP_OK) return out;
        if (esp_wifi_scan_get_ap_num(&count) != ESP_OK || count == 0) {
            ESP_LOGW(kTag, "scan_wifi completed with 0 APs");
            return out;
        }
    }
    count = std::min<uint16_t>(count, 64);
    std::vector<wifi_ap_record_t> recs(count);
    const esp_err_t rec_err = esp_wifi_scan_get_ap_records(&count, recs.data());
    (void)esp_wifi_clear_ap_list();
    if (rec_err != ESP_OK) {
        ESP_LOGW(kTag, "scan_wifi get_ap_records failed");
        return out;
    }

    // Sort strongest-first BEFORE deduplicating/truncating so weak distant APs never crowd out the user's router.
    std::sort(recs.begin(), recs.begin() + count, [](const wifi_ap_record_t& a, const wifi_ap_record_t& b) {
        return a.rssi > b.rssi;
    });

    const int64_t now_us = esp_timer_get_time();
    std::vector<WifiApCacheEntry> cache;
    cache.reserve(std::min<size_t>(count, 32));
    for (uint16_t i = 0; i < count; ++i) {
        std::string ssid(reinterpret_cast<const char*>(recs[i].ssid));
        if (ssid.empty()) continue;
        bool dup = false;
        for (size_t k = 0; k < out.size(); ++k) {
            if (out[k].ssid == ssid) {
                cache[k].multi_bssid = true;
                if (recs[i].rssi > out[k].rssi) {
                    out[k].rssi = recs[i].rssi;
                    cache[k].rssi = recs[i].rssi;
                    cache[k].channel = recs[i].primary;
                    cache[k].authmode = static_cast<uint8_t>(recs[i].authmode);
                }
                dup = true;
                break;
            }
        }
        if (!dup && out.size() < 24) {
            out.push_back({ssid, recs[i].rssi, recs[i].authmode != WIFI_AUTH_OPEN});
            cache.push_back({ssid, recs[i].rssi, recs[i].primary, static_cast<uint8_t>(recs[i].authmode), false, now_us});
        }
    }
    {
        std::lock_guard<std::mutex> wlk(wifi_mu_);
        wifi_scan_cache_ = std::move(cache);
    }
    ESP_LOGI(kTag, "scan_wifi found %u unique APs", static_cast<unsigned>(out.size()));
    return out;
}

bool EspHal::connect_wifi(const std::string& ssid, const std::string& password) {
    if (ssid.empty() || ssid.size() > 32 || password.size() > 64) return false;
    auto& ws = WifiStation::GetInstance();
    WifiApCacheEntry hint{};
    bool has_hint = false;
    {
        std::lock_guard<std::mutex> wlk(wifi_mu_);
        wifi_abort_.store(false, std::memory_order_release);
        if (wifi_ap_on_.exchange(false)) {
            Display::WaitPanelIdle(1500);
            WifiRadio::GetInstance().StopAccessPoint(/*resume_station=*/false);
            if (wifi_ap_power_held_.exchange(false)) {
                PowerPolicy::GetInstance().Release(PowerNeed::UiKeepNet);
            }
        }
        esp_err_t net_err = esp_netif_init();
        if (net_err != ESP_OK && net_err != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(kTag, "esp_netif_init failed: %s", esp_err_to_name(net_err));
        }
        Display::WaitPanelIdle(1500);
        if (ws.IsConnected() && ws.GetSsid() == ssid) {
            if (!wifi_power_held_.exchange(true)) {
                PowerPolicy::GetInstance().Acquire(PowerNeed::ForegroundNetwork);
            }
            wifi_on_ = true;
            return true;
        }
        const int64_t now_us = esp_timer_get_time();
        for (const auto& c : wifi_scan_cache_) {
            if (c.ssid == ssid && (now_us - c.seen_us) <= 120000000LL) {
                hint = c;
                has_hint = true;
                break;
            }
        }
        if (!wifi_power_held_.exchange(true)) {
            PowerPolicy::GetInstance().Acquire(PowerNeed::ForegroundNetwork);
        }
    }

    auto try_phase = [&](uint8_t channel, uint8_t authmode, bool compat_fallback, int max_slices) -> bool {
        {
            std::lock_guard<std::mutex> wlk(wifi_mu_);
            const esp_err_t err = ws.ConnectDirect(ssid, password, channel, authmode, compat_fallback);
            if (err != ESP_OK) {
                ESP_LOGE(kTag, "connect_wifi('%s') ConnectDirect(ch=%u compat=%d) failed: %s",
                         ssid.c_str(), static_cast<unsigned>(channel), compat_fallback ? 1 : 0, esp_err_to_name(err));
                return false;
            }
            wifi_on_ = true;
        }
        for (int slice = 0; slice < max_slices && !wifi_abort_.load(std::memory_order_acquire); ++slice) {
            if (ws.WaitForConnected(200)) {
                return true;
            }
            if (ws.IsConnectExhausted()) {
                break;
            }
        }
        return false;
    };

    // Phase 1: Targeted fast-scan connect on the scanned AP channel & authmode when available
    const uint8_t target_ch = (has_hint && !hint.multi_bssid) ? hint.channel : 0;
    const uint8_t target_auth = has_hint ? hint.authmode : 0;
    bool connected = try_phase(target_ch, target_auth, /*compat_fallback=*/false, 45);

    // Phase 2: All-channel compatibility fallback (relaxes PMF/SAE-H2E for home routers with mixed-mode quirks)
    if (!connected && !wifi_abort_.load(std::memory_order_acquire)) {
        ESP_LOGW(kTag, "connect_wifi('%s') phase1 failed (reason=%u) -> trying compatibility fallback",
                 ssid.c_str(), static_cast<unsigned>(ws.LastDisconnectReason()));
        connected = try_phase(/*channel=*/0, /*authmode=*/0, /*compat_fallback=*/true, 55);
    }

    if (wifi_abort_.load(std::memory_order_acquire)) connected = false;
    std::lock_guard<std::mutex> wlk(wifi_mu_);
    if (connected) {
        wifi_on_ = true;
        std::string s_copy = ssid;
        std::string p_copy = password;
        ws.AddAuth(std::move(s_copy), std::move(p_copy));
        maybe_trigger_auto_ntp_sync();
    } else {
        ESP_LOGE(kTag, "connect_wifi('%s') failed (abort=%d reason=%u)", ssid.c_str(),
                 wifi_abort_.load(std::memory_order_relaxed) ? 1 : 0,
                 static_cast<unsigned>(ws.LastDisconnectReason()));
        (void)esp_wifi_disconnect();
        if (wifi_abort_.load(std::memory_order_acquire)) {
            ws.Stop();
            ws.SetUserEnabled(false);
            wifi_on_ = false;
            if (wifi_power_held_.exchange(false)) {
                PowerPolicy::GetInstance().Release(PowerNeed::ForegroundNetwork);
            }
        }
    }
    return connected;
}

std::vector<std::string> EspHal::saved_wifi_ssids() const {
    std::vector<std::string> out;
    const auto list = SsidManager::GetInstance().GetSsidList();
    out.reserve(list.size());
    for (const auto& item : list) {
        if (!item.ssid.empty()) out.push_back(item.ssid);
    }
    return out;
}

bool EspHal::connect_saved_wifi(const std::string& ssid) {
    if (ssid.empty()) return false;
    const auto list = SsidManager::GetInstance().GetSsidList();
    for (const auto& item : list) {
        if (item.ssid == ssid) {
            SsidManager::GetInstance().SetDefaultSsid(item.ssid);
            return connect_wifi(item.ssid, item.password);
        }
    }
    return false;
}

bool EspHal::forget_wifi(const std::string& ssid) {
    auto& mgr = SsidManager::GetInstance();
    if (!ssid.empty()) {
        mgr.RemoveSsid(ssid);
    }
    auto& ws = WifiStation::GetInstance();
    const bool stop_cur = ssid.empty() || ws.GetSsid() == ssid;
    if (!stop_cur) return true;
    wifi_abort_.store(true, std::memory_order_release);
    std::lock_guard<std::mutex> wlk(wifi_mu_);
    ws.Stop();
    ws.SetUserEnabled(false);
    wifi_on_ = false;
    if (wifi_power_held_.exchange(false)) {
        PowerPolicy::GetInstance().Release(PowerNeed::ForegroundNetwork);
    }
    return true;
}

// ============================================================================
// Bluetooth Audio (UART1 GPIO 39/38) & BLE Page Turner (NimBLE)
// ============================================================================

bool EspHal::recover_bt_chip_once() {
    if (bt_reset_attempted_) return false;
    bt_reset_attempted_ = true;
    ESP_LOGW(kTag, "BT chip unresponsive (likely stuck in old AT+MODE=4 sleep) -> hardware rail reset");
    if (power_hw_bt_power_reset() == ESP_OK) {
        epd_board_adapter_audio_route_set(false);
        BluetoothAudio_RequestModeInit();
        return true;
    }
    return false;
}

void EspHal::set_bt_audio_mode(BtAudioMode mode) {
    std::lock_guard<std::recursive_mutex> bmlk(bt_mode_mu_);
    const BtAudioMode prev = bt_mode_.load(std::memory_order_acquire);
    if (prev == mode && (mode != BtAudioMode::HeadphonesTx || bt_tx_mode_ready_.load(std::memory_order_acquire))) {
        return;
    }
    if (prev != mode) {
        if (prev == BtAudioMode::Speaker) {
            PowerPolicy::GetInstance().Release(PowerNeed::LocalPlayback);
            PowerPolicy::GetInstance().Release(PowerNeed::StandbyInhibit);
        } else if (prev == BtAudioMode::HeadphonesTx) {
            PowerPolicy::GetInstance().Release(PowerNeed::BtAudio);
            PowerPolicy::GetInstance().Release(PowerNeed::StandbyInhibit);
        }
    }

    bt_mode_.store(mode, std::memory_order_release);
    if (mode == BtAudioMode::Off) {
        // NEVER send AT+MODE=4 on metalio-e-ink4-plus! It deep-sleeps the BT chip permanently
        // (dead UART) until a full hardware rail reset. Just mute PA, release I2S DMA, and stay idle.
        bt_tx_mode_ready_.store(false, std::memory_order_release);
        bt_tx_connected_.store(false, std::memory_order_release);
        epd_board_adapter_pa_set_suppressed(false);
        if (bt_audio_inited_) {
            BluetoothAudio_SetPa(false);
            if (!rec_active_.load(std::memory_order_acquire)) {
                stop_audio_task_only();
                release_codec_if_idle();
            }
            if (prev == BtAudioMode::HeadphonesTx) {
                send_bt_uart_at("AT+DISCON\r\n");
                {
                    std::lock_guard<std::mutex> lk(bt_rx_mu_);
                    bt_audio_addr_.clear();
                    bt_audio_name_.clear();
                }
                BluetoothAudio_OnPowerRestored();
                BluetoothAudio_RequestModeInit();
            }
        }
        ESP_LOGI(kTag, "BT audio -> Idle (PA OFF, I2S released, UART kept alive)");
    } else if (mode == BtAudioMode::Speaker) {
        epd_board_adapter_pa_set_suppressed(false);
        epd_board_adapter_audio_route_set(false);
        bt_tx_mode_ready_.store(false, std::memory_order_release);
        bt_tx_connected_.store(false, std::memory_order_release);
        if (prev != mode) {
            PowerPolicy::GetInstance().Acquire(PowerNeed::LocalPlayback);
            PowerPolicy::GetInstance().Acquire(PowerNeed::StandbyInhibit);
        }
        ensure_bt_audio_init();
        if (prev == BtAudioMode::HeadphonesTx) {
            send_bt_uart_at("AT+DISCON\r\n");
            {
                std::lock_guard<std::mutex> lk(bt_rx_mu_);
                bt_audio_addr_.clear();
                bt_audio_name_.clear();
            }
            vTaskDelay(pdMS_TO_TICKS(100));
            BluetoothAudio_OnPowerOff();
            BluetoothAudio_OnPowerRestored();
        }
        BluetoothAudio_RequestModeInit();
        ESP_LOGI(kTag, "BT audio -> Speaker (AT+MODE=1 state=%d)", static_cast<int>(BluetoothAudio_GetState()));
    } else {
        // Bluetooth TX Mode 2: suppress onboard speaker PA so audio routes strictly over A2DP!
        epd_board_adapter_pa_set_suppressed(true);
        epd_board_adapter_audio_route_set(false);
        if (prev != mode) {
            PowerPolicy::GetInstance().Acquire(PowerNeed::BtAudio);
            PowerPolicy::GetInstance().Acquire(PowerNeed::StandbyInhibit);
        }
        ensure_bt_audio_init();
        BluetoothAudio_SetPa(false);
        // CRITICAL: wait for BluetoothAudio's background ModeWorker to finish initial Mode 1 boot
        // handshake so it CANNOT race and overwrite our AT+MODE=2 back to AT+MODE=1!
        const auto boot_st = BluetoothAudio_GetState();
        if (boot_st == BluetoothAudioState::Initializing || boot_st == BluetoothAudioState::NotReady) {
            (void)BluetoothAudio_WaitModeReady(3500);
        }
        auto enter_mode2 = [this]() -> bool {
            bt_tx_mode_ready_.store(false, std::memory_order_release);
            bt_mode_err_.store(false, std::memory_order_release);
            auto& uart = SimpleUart::getInstance();
            if (uart.isInitialized()) {
                {
                    std::lock_guard<std::recursive_timed_mutex> tx_lock(uart.commandMutex());
                    uart.sendString("AT+TX=1\r\n");
                }
                vTaskDelay(pdMS_TO_TICKS(700));
                {
                    std::lock_guard<std::recursive_timed_mutex> tx_lock(uart.commandMutex());
                    uart.sendString("AT+MODE=2\r\n");
                }
            } else {
                send_bt_uart_at("AT+TX=1\r\n");
                vTaskDelay(pdMS_TO_TICKS(700));
                send_bt_uart_at("AT+MODE=2\r\n");
            }
            for (int i = 0; i < 50 && !bt_tx_mode_ready_.load(std::memory_order_acquire) &&
                            !bt_mode_err_.load(std::memory_order_acquire);
                 ++i) {
                vTaskDelay(pdMS_TO_TICKS(50));
            }
            return bt_tx_mode_ready_.load(std::memory_order_acquire);
        };
        if (!enter_mode2()) {
            ESP_LOGW(kTag, "BT Mode 2 no ACK on first try (err=%d) -> retrying",
                     bt_mode_err_.load(std::memory_order_relaxed) ? 1 : 0);
            vTaskDelay(pdMS_TO_TICKS(350));
            if (!enter_mode2()) {
                if (recover_bt_chip_once()) {
                    (void)BluetoothAudio_WaitModeReady(3500);
                    (void)enter_mode2();
                }
            }
        }
        if (bt_tx_mode_ready_.load(std::memory_order_acquire)) {
            vTaskDelay(pdMS_TO_TICKS(250));
            ESP_LOGI(kTag, "BT audio -> HeadphonesTx (AT+MODE=2 ready=1)");
        } else {
            ESP_LOGW(kTag, "BT Mode 2 unavailable -> rolling back to Idle so speaker PA is restored");
            set_bt_audio_mode(BtAudioMode::Off);
        }
    }
}

BtAudioMode EspHal::bt_audio_mode() const { return bt_mode_.load(std::memory_order_acquire); }
std::string EspHal::bt_audio_device() const {
    if (bt_mode_.load(std::memory_order_acquire) != BtAudioMode::HeadphonesTx) return "";
    if (!bt_tx_connected_.load(std::memory_order_acquire)) return "";
    std::lock_guard<std::mutex> lk(bt_rx_mu_);
    return bt_audio_name_.empty() ? bt_audio_addr_ : bt_audio_name_;
}
std::string EspHal::bt_audio_connected_addr() const {
    if (bt_mode_.load(std::memory_order_acquire) != BtAudioMode::HeadphonesTx) return "";
    if (!bt_tx_connected_.load(std::memory_order_acquire)) return "";
    std::lock_guard<std::mutex> lk(bt_rx_mu_);
    return bt_audio_addr_;
}
bool EspHal::bt_audio_is_connected() const {
    return bt_mode_.load(std::memory_order_acquire) == BtAudioMode::HeadphonesTx &&
           bt_tx_connected_.load(std::memory_order_acquire);
}

std::vector<BtDevice> EspHal::peek_bt_audio_scan() const {
    std::lock_guard<std::mutex> lk(bt_rx_mu_);
    std::vector<BtDevice> out = bt_scan_results_;
    const bool connected = bt_tx_connected_.load(std::memory_order_relaxed);
    for (auto& d : out) {
        d.connected = (connected && !bt_audio_addr_.empty() && d.addr == bt_audio_addr_);
    }
    return out;
}

std::vector<BtDevice> EspHal::scan_bt_audio() {
    if (bt_mode_.load(std::memory_order_acquire) != BtAudioMode::HeadphonesTx ||
        !bt_tx_mode_ready_.load(std::memory_order_acquire)) {
        set_bt_audio_mode(BtAudioMode::HeadphonesTx);
    }
    if (!bt_tx_mode_ready_.load(std::memory_order_acquire)) {
        ESP_LOGW(kTag, "scan_bt_audio: BT TX mode 2 not ready, aborting scan");
        return {};
    }
    {
        std::lock_guard<std::mutex> lk(bt_rx_mu_);
        bt_scan_results_.clear();
    }
    bt_scan_done_.store(false, std::memory_order_release);
    bt_inq_started_.store(false, std::memory_order_release);
    send_bt_uart_at("AT+INQUIRING\r\n");
    bool retried = false;
    // Classic BT inquiry takes ~8-14s on AC695N/KT1025A; exits early on INQ COMPLETE.
    for (int i = 0; i < 140 && !bt_scan_done_.load(std::memory_order_acquire); ++i) {
        vTaskDelay(pdMS_TO_TICKS(100));
        if (!retried && i == 25 && !bt_inq_started_.load(std::memory_order_acquire)) {
            bool any_found = false;
            {
                std::lock_guard<std::mutex> lk(bt_rx_mu_);
                any_found = !bt_scan_results_.empty();
            }
            if (!any_found) {
                retried = true;
                ESP_LOGW(kTag, "BT inquiry no start ACK at 2.5s -> re-sending AT+INQUIRING");
                send_bt_uart_at("AT+INQUIRING\r\n");
            }
        }
    }
    return peek_bt_audio_scan();
}

bool EspHal::connect_bt_audio(const std::string& addr) {
    if (addr.empty()) return false;
    std::string hex12;
    hex12.reserve(12);
    for (char ch : addr) {
        if (std::isxdigit(static_cast<unsigned char>(ch))) {
            hex12.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
        }
    }
    if (hex12.size() != 12) return false;

    if (bt_mode_.load(std::memory_order_acquire) != BtAudioMode::HeadphonesTx ||
        !bt_tx_mode_ready_.load(std::memory_order_acquire)) {
        set_bt_audio_mode(BtAudioMode::HeadphonesTx);
    }
    if (!bt_tx_mode_ready_.load(std::memory_order_acquire)) {
        ESP_LOGW(kTag, "connect_bt_audio: BT TX mode 2 not ready");
        return false;
    }
    std::string friendly = hex12;
    {
        std::lock_guard<std::mutex> lk(bt_rx_mu_);
        for (const auto& d : bt_scan_results_) {
            if (d.addr == hex12 && !d.name.empty()) {
                friendly = d.name;
                break;
            }
        }
    }
    bt_tx_connected_.store(false, std::memory_order_release);
    bt_connect_failed_.store(false, std::memory_order_release);
    std::string cmd = "AT+CONNECT=" + hex12 + "\r\n";
    send_bt_uart_at(cmd.c_str());
    // TWS earbuds (e.g. QCY MeloBuds) may take up to 15s for first A2DP handshake.
    for (int i = 0; i < 150 && !bt_tx_connected_.load(std::memory_order_acquire) &&
                    !bt_connect_failed_.load(std::memory_order_acquire);
         ++i) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    const bool ok = bt_tx_connected_.load(std::memory_order_acquire);
    if (ok) {
        {
            std::lock_guard<std::mutex> lk(bt_rx_mu_);
            bt_audio_addr_ = hex12;
            bt_audio_name_ = friendly;
        }
        // Prepare A2DP music profile cleanly (matches CloudZao BluetoothSetCallMode(false))
        send_bt_uart_at("AT+BTSCO=0\r\n");
        vTaskDelay(pdMS_TO_TICKS(150));
        send_bt_uart_at("AT+PP=1\r\n");
    }
    return ok;
}

void EspHal::disconnect_bt_audio() {
    send_bt_uart_at("AT+DISCON\r\n");
    bt_tx_connected_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(bt_rx_mu_);
        bt_audio_addr_.clear();
        bt_audio_name_.clear();
    }
    if (bt_mode_.load(std::memory_order_acquire) == BtAudioMode::HeadphonesTx) {
        set_bt_audio_mode(BtAudioMode::Off);
    }
}

bool EspHal::forget_bt_audio(const std::string& addr) {
    if (bt_tx_connected_.load(std::memory_order_acquire)) {
        send_bt_uart_at("AT+DISCON\r\n");
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    send_bt_uart_at("AT+DELALL\r\n");
    bt_tx_connected_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(bt_rx_mu_);
        if (addr.empty() || bt_audio_addr_.empty() || bt_audio_addr_ == addr) {
            bt_audio_addr_.clear();
            bt_audio_name_.clear();
        }
    }
    if (bt_mode_.load(std::memory_order_acquire) == BtAudioMode::HeadphonesTx) {
        set_bt_audio_mode(BtAudioMode::Off);
    }
    return true;
}

void EspHal::set_ble_pager_enabled(bool on) {
    if (on) {
        AvocadoEnsureBlePagerInit();
        AvocadoSetBlePagerActive(true);
    } else if (!AvocadoIsBlePagerInited()) {
        AvocadoSetBlePagerActive(false);
        return;
    } else {
        AvocadoSetBlePagerActive(false);
    }
    BlePageTurnerSetEnabled(on);
}

bool EspHal::ble_pager_enabled() const {
    if (!AvocadoIsBlePagerActive()) return false;
    auto snap = BlePageTurnerGetSnapshot();
    return snap.enabled || snap.state == BlePageTurnerState::kConnected;
}

std::string EspHal::ble_pager_name() const {
    if (!AvocadoIsBlePagerInited()) return "";
    auto snap = BlePageTurnerGetSnapshot();
    if (snap.state != BlePageTurnerState::kConnected) return "";
    const char* name = BlePageTurnerModelName(snap.target_model);
    return (name && name[0]) ? std::string(name) : std::string(snap.target_address);
}

std::vector<BtDevice> EspHal::scan_ble_devices() {
    AvocadoTriggerBleScan();
    // Wait up to 3.5s for NimBLE scan results to populate (check both manual scanning and auto searching).
    for (int i = 0; i < 35; ++i) {
        vTaskDelay(pdMS_TO_TICKS(100));
        auto s = BlePageTurnerGetSnapshot();
        if (!s.scanning && !s.searching && i >= 8) break;
        if (s.count > 0 && !s.scanning && i >= 15) break;
    }
    auto snap = BlePageTurnerGetSnapshot();
    std::vector<BtDevice> out;
    for (int i = 0; i < snap.count; ++i) {
        BtDevice d;
        d.addr = snap.devices[i].address;
        d.name = BlePageTurnerModelName(snap.devices[i].model);
        if (d.name.empty()) d.name = d.addr;
        d.rssi = snap.devices[i].rssi;
        d.paired = (snap.devices[i].saved_index >= 0);
        d.connected = (snap.state == BlePageTurnerState::kConnected && d.addr == snap.target_address);
        d.is_audio = false;
        out.push_back(std::move(d));
    }
    return out;
}

bool EspHal::connect_ble_device(const std::string& addr) {
    if (addr.empty()) return false;
    if (!(BlePageTurnerConnect(addr.c_str()) || BlePageTurnerConnectSaved(addr.c_str()))) {
        return false;
    }
    for (int i = 0; i < 60; ++i) {
        vTaskDelay(pdMS_TO_TICKS(100));
        auto s = BlePageTurnerGetSnapshot();
        if (s.state == BlePageTurnerState::kConnected) {
            return true;
        }
        if (s.state == BlePageTurnerState::kError) {
            return false;
        }
    }
    return BlePageTurnerGetSnapshot().state == BlePageTurnerState::kConnected;
}

bool EspHal::forget_ble_device(const std::string& addr) {
    if (addr.empty()) return false;
    return BlePageTurnerForget(addr.c_str());
}


}  // namespace avocado

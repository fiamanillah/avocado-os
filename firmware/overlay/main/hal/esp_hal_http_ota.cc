#include "hal/esp_hal_internal.h"

namespace avocado {

using namespace esp_hal_internal;

// ============================================================================
// Portable HTTPS Client & Real-Time Streaming Download (Google Drive / KoSync)
// ============================================================================

namespace {

void apply_http_headers(esp_http_client_handle_t client, const std::vector<std::string>& headers) {
    for (const auto& h : headers) {
        auto col = h.find(':');
        if (col == std::string::npos) continue;
        std::string k = h.substr(0, col);
        size_t vs = col + 1;
        while (vs < h.size() && h[vs] == ' ') ++vs;
        esp_http_client_set_header(client, k.c_str(), h.substr(vs).c_str());
    }
}

void strip_sensitive_redirect_headers(esp_http_client_handle_t client) {
    esp_http_client_delete_header(client, "Authorization");
    esp_http_client_delete_header(client, "x-auth-key");
    esp_http_client_delete_header(client, "x-auth-user");
    esp_http_client_delete_header(client, "Cookie");
}

esp_http_client_handle_t init_http_client(const std::string& url,
                                          int timeout_ms,
                                          int rx_buf_bytes,
                                          const std::vector<std::string>& headers) {
    esp_http_client_config_t cfg{};
    cfg.url = url.c_str();
    cfg.timeout_ms = timeout_ms;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.buffer_size = rx_buf_bytes;
    cfg.buffer_size_tx = 2048;
    cfg.disable_auto_redirect = true;
    cfg.max_redirection_count = 0;
    cfg.keep_alive_enable = true;

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client) apply_http_headers(client, headers);
    return client;
}

bool open_and_fetch_headers(esp_http_client_handle_t client,
                            const std::string* write_body,
                            int64_t& content_len,
                            int& status,
                            std::string* err_out) {
    const int wlen = write_body ? static_cast<int>(write_body->size()) : 0;
    esp_err_t err = esp_http_client_open(client, wlen);
    if (err != ESP_OK) {
        if (err_out) *err_out = esp_err_to_name(err);
        return false;
    }
    if (write_body && !write_body->empty()) {
        if (esp_http_client_write(client, write_body->data(), static_cast<int>(write_body->size())) < 0) {
            if (err_out) *err_out = "http write failed";
            esp_http_client_close(client);
            return false;
        }
    }
    content_len = esp_http_client_fetch_headers(client);
    status = esp_http_client_get_status_code(client);
    return true;
}

bool open_with_safe_redirects(esp_http_client_handle_t client,
                              const std::string& orig_url,
                              const std::string& orig_host,
                              const std::string* write_body,
                              int64_t& content_len,
                              int& status,
                              std::string* err_out,
                              const std::atomic<bool>* cancel_flag = nullptr) {
    if (cancel_flag && cancel_flag->load(std::memory_order_relaxed)) {
        if (err_out) *err_out = "Cancelled";
        return false;
    }
    if (!open_and_fetch_headers(client, write_body, content_len, status, err_out)) {
        return false;
    }

    int redirs = 0;
    while ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) && redirs < 5) {
        if (cancel_flag && cancel_flag->load(std::memory_order_relaxed)) {
            if (err_out) *err_out = "Cancelled";
            esp_http_client_close(client);
            return false;
        }
        ++redirs;
        esp_err_t rerr = esp_http_client_set_redirection(client);
        if (rerr != ESP_OK) {
            if (err_out) *err_out = esp_err_to_name(rerr);
            esp_http_client_close(client);
            return false;
        }
        char url_buf[2048]{};
        if (esp_http_client_get_url(client, url_buf, sizeof(url_buf)) != ESP_OK ||
            !is_http_or_https_url(url_buf)) {
            if (err_out) *err_out = "Invalid redirect URL";
            esp_http_client_close(client);
            return false;
        }
        if (should_block_https_downgrade(orig_url, url_buf)) {
            if (err_out) *err_out = "Blocked HTTPS-to-HTTP redirect downgrade";
            esp_http_client_close(client);
            return false;
        }
        if (should_strip_headers_on_redirect(orig_host, url_buf)) {
            strip_sensitive_redirect_headers(client);
        }
        esp_http_client_close(client);
        // Switch 301/302/303 to GET without re-sending previous body; keep body only on same-origin 307/308
        const bool preserve_body = write_body && !write_body->empty() &&
                                   (status == 307 || status == 308) &&
                                   !should_strip_headers_on_redirect(orig_host, url_buf);
        if (!preserve_body && write_body) {
            esp_http_client_set_method(client, HTTP_METHOD_GET);
        }
        const std::string* hop_body = preserve_body ? write_body : nullptr;
        if (!open_and_fetch_headers(client, hop_body, content_len, status, err_out)) {
            return false;
        }
    }
    return true;
}

}  // namespace

HttpResponse EspHal::http_request(const std::string& method, const std::string& url,
                                  const std::vector<std::string>& headers,
                                  const std::string& body) {
    HttpResponse out;
    if (!is_http_or_https_url(url)) {
        out.error = "Unsupported URL scheme";
        return out;
    }
    PowerNeedHold net_hold(PowerNeed::OtaDownload);

    esp_http_client_handle_t client = init_http_client(url, 20000, 4096, headers);
    if (!client) {
        out.error = "http init failed";
        return out;
    }
    const esp_http_client_method_t m =
        (method == "POST")   ? HTTP_METHOD_POST :
        (method == "PUT")    ? HTTP_METHOD_PUT :
        (method == "DELETE") ? HTTP_METHOD_DELETE :
        (method == "PATCH")  ? HTTP_METHOD_PATCH :
        (method == "HEAD")   ? HTTP_METHOD_HEAD : HTTP_METHOD_GET;
    esp_http_client_set_method(client, m);

    const std::string orig_host = http_url_origin_host(url);
    int64_t content_len = 0;
    int status = 0;
    if (!open_with_safe_redirects(client, url, orig_host, &body, content_len, status, &out.error)) {
        esp_http_client_cleanup(client);
        return out;
    }
    out.status_code = status;

    std::vector<char> buf(4096);
    constexpr size_t kMaxRespBytes = 512 * 1024;
    if (content_len > static_cast<int64_t>(kMaxRespBytes)) {
        out.error = "Response exceeded 512 KB limit";
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return out;
    }
    if (content_len > 0) {
        out.body.reserve(static_cast<size_t>(content_len));
    }
    while (out.body.size() < kMaxRespBytes) {
        int n = esp_http_client_read(client, buf.data(), static_cast<int>(buf.size()));
        if (n < 0) {
            out.error = "http read failed";
            break;
        }
        if (n == 0) break;
        out.body.append(buf.data(), static_cast<size_t>(n));
    }
    if (out.error.empty() && out.body.size() >= kMaxRespBytes &&
        !esp_http_client_is_complete_data_received(client)) {
        out.error = "Response truncated at 512 KB limit";
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return out;
}

bool EspHal::http_download_file(const std::string& url,
                                const std::vector<std::string>& headers,
                                const std::string& dest_path,
                                std::string* err_out,
                                TransferProgressCb progress_cb,
                                const std::atomic<bool>* cancel_flag) {
    if (!is_http_or_https_url(url)) {
        if (err_out) *err_out = "Unsupported URL scheme";
        return false;
    }
    PowerNeedHold net_hold(PowerNeed::OtaDownload);
    PowerCpuWorkHold cpu_work(PowerCpuState::Active);
    FILE* fp = std::fopen(dest_path.c_str(), "wb");
    if (!fp) {
        if (err_out) *err_out = "Cannot open SD destination";
        return false;
    }
    // 16 KB buf matches SDMMC DMA bounce & FatFS cluster directly; skip extra stdio buffer copy.
    (void)std::setvbuf(fp, nullptr, _IONBF, 0);

    esp_http_client_handle_t client = init_http_client(url, 30000, kHttpDownloadChunkBytes, headers);
    if (!client) {
        std::fclose(fp);
        if (err_out) *err_out = "HTTP client init failed";
        return false;
    }
    const std::string orig_host = http_url_origin_host(url);
    int64_t content_len = 0;
    int status = 0;
    if (!open_with_safe_redirects(client, url, orig_host, nullptr, content_len, status, err_out, cancel_flag)) {
        esp_http_client_cleanup(client);
        std::fclose(fp);
        std::remove(dest_path.c_str());
        return false;
    }

    if (status < 200 || status >= 300) {
        if (err_out) *err_out = "HTTP " + std::to_string(status);
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        std::fclose(fp);
        std::remove(dest_path.c_str());
        return false;
    }

    std::vector<uint8_t> buf(kHttpDownloadChunkBytes);
    uint64_t total_u = content_len > 0 ? static_cast<uint64_t>(content_len) : 0;
    uint64_t dl = 0;
    uint64_t last_cb_dl = 0;
    bool ok = true;

    while (true) {
        if (cancel_flag && cancel_flag->load(std::memory_order_relaxed)) {
            if (err_out) *err_out = "Cancelled";
            ok = false;
            break;
        }
        int n = esp_http_client_read(client, reinterpret_cast<char*>(buf.data()), static_cast<int>(buf.size()));
        if (n < 0) {
            if (err_out) *err_out = "Network read error";
            ok = false;
            break;
        }
        if (n == 0) {
            if (!esp_http_client_is_complete_data_received(client) ||
                (total_u > 0 && dl < total_u)) {
                if (err_out) *err_out = "Incomplete download";
                ok = false;
            }
            break;
        }
        if (std::fwrite(buf.data(), 1, static_cast<size_t>(n), fp) != static_cast<size_t>(n)) {
            if (err_out) *err_out = "SD card write error";
            ok = false;
            break;
        }
        dl += static_cast<uint64_t>(n);
        if (progress_cb && (dl >= last_cb_dl + 8192 || (total_u > 0 && dl >= total_u))) {
            last_cb_dl = dl;
            progress_cb(dl, total_u);
        }
    }

    if (ok && progress_cb && dl > 0) {
        progress_cb(dl, total_u > 0 ? total_u : dl);
    }
    if (std::fflush(fp) != 0 && ok) {
        ok = false;
        if (err_out) *err_out = "SD card flush error";
    }
    if (std::fclose(fp) != 0 && ok) {
        ok = false;
        if (err_out) *err_out = "SD card close error";
    }
    if (!ok) {
        std::remove(dest_path.c_str());
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return ok;
}

// ============================================================================
// SC7A20H Accelerometer (Strictly Tilt Page-Turn / Shake Refresh; Pedometer OFF)
// ============================================================================

void EspHal::set_accel_mode(AccelMode mode) {
    if (accel_mode_ == mode) return;
    accel_mode_ = mode;
    accel_armed_ = false;
    last_accel_gesture_us_ = esp_timer_get_time();
    sync_accel_tracking();
}

AccelMode EspHal::accel_mode() const { return accel_mode_; }

AccelGesture EspHal::poll_accel_gesture() {
    if (accel_mode_ != AccelMode::TiltPageTurn || !Accelerometer_Ok()) return AccelGesture::None;
    const int64_t now_us = esp_timer_get_time();

    int x = 0, y = 0, z = 0;
    if (!Accelerometer_GetReadingGravity(&x, &y, &z)) return AccelGesture::None;

    // Euclidean squared magnitude for shake-to-refresh (~2.4g)
    const int64_t mag_sq = static_cast<int64_t>(x) * x +
                           static_cast<int64_t>(y) * y +
                           static_cast<int64_t>(z) * z;
    if (mag_sq > 2400LL * 2400LL && now_us - last_accel_gesture_us_ >= 1200000LL) {
        last_accel_gesture_us_ = now_us;
        accel_armed_ = false;
        return AccelGesture::ShakeRefresh;
    }

    // Map lateral tilt to the active display orientation (portrait Y, landscape +/-X).
    const int lat = (display_orient_ == 1) ? x : (display_orient_ == 2 ? -x : y);
    if (!accel_armed_) {
        if (std::abs(lat) < 280) {
            accel_armed_ = true;
        }
        return AccelGesture::None;
    }

    if (now_us - last_accel_gesture_us_ < 900000LL) return AccelGesture::None;

    if (lat < -620) {
        accel_armed_ = false;
        last_accel_gesture_us_ = now_us;
        return AccelGesture::TiltNext;
    }
    if (lat > 620) {
        accel_armed_ = false;
        last_accel_gesture_us_ = now_us;
        return AccelGesture::TiltPrev;
    }
    return AccelGesture::None;
}

// ============================================================================
// Dual 5 MB OTA Firmware Update (esp_ota_ops + Rollback Safety)
// ============================================================================

OtaInfo EspHal::get_ota_info() const {
    OtaInfo info;
    if (const esp_app_desc_t* desc = esp_app_get_description()) {
        if (desc->version[0] != '\0') info.running_version = desc->version;
    }
    if (const esp_partition_t* part = esp_ota_get_running_partition()) {
        info.running_partition = part->label;
        info.max_ota_bytes = part->size;
    }
    info.ota_supported = (esp_ota_get_next_update_partition(nullptr) != nullptr);
    return info;
}

bool EspHal::ota_apply_file(const std::string& bin_path, std::string* err_out) {
    PowerNeedHold hold(PowerNeed::OtaDownload);
    PowerCpuWorkHold cpu_work(PowerCpuState::Active);
    FILE* fp = std::fopen(bin_path.c_str(), "rb");
    if (!fp) {
        if (err_out) *err_out = "OTA image file not found";
        return false;
    }
    (void)std::setvbuf(fp, nullptr, _IOFBF, kHttpDownloadChunkBytes);
    std::fseek(fp, 0, SEEK_END);
    long sz = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);

    const esp_partition_t* update = esp_ota_get_next_update_partition(nullptr);
    if (!update) {
        std::fclose(fp);
        if (err_out) *err_out = "No target OTA partition";
        return false;
    }
    if (sz < 4096 || static_cast<uint32_t>(sz) > update->size) {
        std::fclose(fp);
        if (err_out) *err_out = "Invalid OTA image size";
        return false;
    }

    uint8_t magic = 0;
    if (std::fread(&magic, 1, 1, fp) != 1 || magic != 0xE9) {
        std::fclose(fp);
        if (err_out) *err_out = "Invalid ESP32-S31 image header (missing 0xE9)";
        return false;
    }
    // Validate esp_app_desc_t BEFORE esp_ota_begin() erases target partition flash
    esp_app_desc_t running_desc{};
    esp_app_desc_t new_desc{};
    const bool have_running = (esp_ota_get_partition_description(esp_ota_get_running_partition(), &running_desc) == ESP_OK);
    constexpr size_t kDescOffset = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t);
    std::fseek(fp, 0, SEEK_SET);
    std::vector<uint8_t> buf(kHttpDownloadChunkBytes);
    if (static_cast<size_t>(sz) < kDescOffset + sizeof(esp_app_desc_t) ||
        std::fread(buf.data(), 1, kDescOffset + sizeof(esp_app_desc_t), fp) != kDescOffset + sizeof(esp_app_desc_t)) {
        std::fclose(fp);
        if (err_out) *err_out = "Invalid OTA image (truncated app descriptor)";
        return false;
    }
    std::memcpy(&new_desc, buf.data() + kDescOffset, sizeof(esp_app_desc_t));
    if (new_desc.magic_word != ESP_APP_DESC_MAGIC_WORD ||
        (have_running && std::strncmp(new_desc.project_name, running_desc.project_name,
                                      sizeof(running_desc.project_name)) != 0)) {
        std::fclose(fp);
        if (err_out) *err_out = "OTA image project mismatch or invalid app descriptor";
        return false;
    }
    if (have_running) {
        if (new_desc.secure_version < running_desc.secure_version) {
            std::fclose(fp);
            if (err_out) *err_out = "Blocked firmware security rollback";
            return false;
        }
        auto parse_semver = [](const char* s, uint32_t& maj, uint32_t& min, uint32_t& pat) -> bool {
            if (!s) return false;
            char ver_buf[33]{};
            std::memcpy(ver_buf, s, 32);
            const char* vp = ver_buf;
            while (*vp == 'v' || *vp == 'V') ++vp;
            unsigned int m = 0, n = 0, p = 0;
            if (std::sscanf(vp, "%u.%u.%u", &m, &n, &p) != 3) return false;
            maj = m;
            min = n;
            pat = p;
            return true;
        };
        uint32_t nm = 0, nn = 0, np = 0, rm = 0, rn = 0, rp = 0;
        if (parse_semver(new_desc.version, nm, nn, np) &&
            parse_semver(running_desc.version, rm, rn, rp)) {
            const bool downgrade = (nm < rm) || (nm == rm && nn < rn) || (nm == rm && nn == rn && np < rp);
            if (downgrade) {
                std::fclose(fp);
                if (err_out) *err_out = "Blocked firmware version downgrade";
                return false;
            }
        }
    }
    std::fseek(fp, 0, SEEK_SET);
    Display::WaitPanelIdle(1500);

    esp_ota_handle_t ota_handle = 0;
    esp_err_t err = esp_ota_begin(update, static_cast<size_t>(sz), &ota_handle);
    if (err != ESP_OK) {
        std::fclose(fp);
        if (err_out) *err_out = std::string("esp_ota_begin: ") + esp_err_to_name(err);
        return false;
    }

    size_t read_total = 0;
    while (true) {
        size_t n = std::fread(buf.data(), 1, buf.size(), fp);
        if (n == 0) break;
        read_total += n;
        err = esp_ota_write(ota_handle, buf.data(), n);
        if (err != ESP_OK) {
            esp_ota_abort(ota_handle);
            std::fclose(fp);
            if (err_out) *err_out = std::string("esp_ota_write: ") + esp_err_to_name(err);
            return false;
        }
    }
    if (std::ferror(fp) || read_total != static_cast<size_t>(sz)) {
        esp_ota_abort(ota_handle);
        std::fclose(fp);
        if (err_out) *err_out = "OTA image read error";
        return false;
    }
    std::fclose(fp);

    err = esp_ota_end(ota_handle);
    if (err != ESP_OK) {
        if (err_out) *err_out = std::string("esp_ota_end: ") + esp_err_to_name(err);
        return false;
    }
    err = esp_ota_set_boot_partition(update);
    if (err != ESP_OK) {
        if (err_out) *err_out = std::string("esp_ota_set_boot_partition: ") + esp_err_to_name(err);
        return false;
    }

    std::remove(bin_path.c_str());
    ESP_LOGI(kTag, "OTA staged into %s (%ld bytes). Caller will reboot after HTTP response.", update->label, sz);
    return true;
}

void EspHal::reboot() {
    ESP_LOGI(kTag, "Rebooting into new Avocado OS firmware...");
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
}

void EspHal::log(const char* tag, const std::string& msg) {
    ESP_LOGI(kTag, "[%s] %s", tag ? tag : "app", msg.c_str());
}


}  // namespace avocado

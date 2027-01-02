#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#ifdef AVOCADO_TARGET_ESP32S31
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#else
#include <thread>
#endif

namespace avocado {

// Lightweight local HTTP companion server for Avocado OS (AP Hotspot & Same-Wi-Fi LAN).
// Provides multi-file drag-and-drop upload with file suitability validation, instant
// transfer-time pre-caching, Google Drive link parsing, full device settings, and crash log export.
class WebDropServer {
public:
    using ConfigCallback = std::function<void(const std::string& key, const std::string& val)>;
    using UploadCallback = std::function<void(const std::string& dest, const std::string& full_path)>;
    using StatusCallback = std::function<std::string()>;
    using PrecacheCallback = std::function<void()>;
    using OtaCallback = std::function<bool(const std::string& bin_path, std::string& out_msg)>;
    using FsChangedCallback = std::function<void()>;
    using ApiCallback = std::function<bool(const std::string& method, const std::string& target,
                                           const std::string& body, int& out_code,
                                           std::string& out_ctype, std::string& out_body)>;

    WebDropServer() = default;
    ~WebDropServer();

    WebDropServer(const WebDropServer&) = delete;
    WebDropServer& operator=(const WebDropServer&) = delete;

    bool start(const std::string& sd_root, uint16_t port = 8080,
               ConfigCallback on_cfg = nullptr, UploadCallback on_upload = nullptr,
               StatusCallback on_status = nullptr, PrecacheCallback on_precache = nullptr,
               OtaCallback on_ota = nullptr, FsChangedCallback on_fs_changed = nullptr,
               ApiCallback on_api = nullptr, bool require_auth = true);
    void request_stop();
    void stop();
    bool is_running() const { return running_.load(std::memory_order_acquire); }
    bool stop_requested() const { return stop_requested_.load(std::memory_order_acquire); }

    uint16_t port() const { return port_; }
    std::string url() const;
    std::string base_url() const;
    std::string auth_token() const { return auth_token_; }
    bool auth_required() const { return require_auth_; }
    bool has_session_pin(const std::string& tok) const;
    void set_trusted_tokens(const std::vector<std::string>& tokens);
    static std::string mint_device_token();
    int upload_count() const { return uploads_.load(); }
    uint32_t request_count() const { return requests_.load(std::memory_order_relaxed); }
    std::string last_uploaded() const {
        std::lock_guard<std::mutex> lk(last_mu_);
        return last_file_;
    }

    // Pure file suitability validator (checks extension + magic bytes for EPUB/TXT/MP3/TTF/IMG/Dict)
    static bool validate_file_suitability(const std::string& dest, const std::string& filename,
                                          const std::string& path_on_disk, std::string& out_note);
    static std::string auto_dest_for_filename(const std::string& filename);
    static std::string sanitize_rel_subpath(const std::string& raw);
    static std::string query_param(const std::string& target, const std::string& key);
    std::string sanitize_filename(const std::string& raw) const;

private:
    bool is_authorized(const std::string& headers, const std::string& target, bool allow_query_token) const;
    bool check_auth_or_limit(int fd, const std::string& headers, const std::string& target, bool html_login);
    void serve_loop();
    void handle_client(int client_fd, std::string& io_buf);
#ifdef AVOCADO_TARGET_ESP32S31
    struct EspDoneState {
        SemaphoreHandle_t sem = nullptr;
        std::atomic<int> refs{2};
        void release() {
            if (refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                if (sem) vSemaphoreDelete(sem);
                delete this;
            }
        }
    };
    static void serve_task_entry(void* arg);
#endif

    struct ClientAuthState {
        uint32_t ip = 0;
        int fails = 0;
        int64_t lockout_until_ms = 0;
        int64_t last_seen_ms = 0;
        bool used = false;
    };
    static constexpr size_t kMaxAuthClients = 16;
    std::string sd_root_;
    std::string auth_token_;
    bool require_auth_ = true;
    mutable std::mutex auth_mu_;
    mutable ClientAuthState auth_clients_[kMaxAuthClients]{};
    uint16_t port_ = 8080;
    mutable std::mutex listen_fd_mu_;
    int listen_fd_ = -1;
    std::atomic<int> active_client_fd_{-1};
    std::mutex client_fd_mu_;
    std::mutex stop_mu_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stop_requested_{false};
    std::atomic<int> uploads_{0};
    std::atomic<uint32_t> requests_{0};
    mutable std::mutex last_mu_;
    std::string last_file_;
    mutable std::mutex trusted_mu_;
    std::vector<std::string> trusted_tokens_;
    mutable std::mutex folders_mu_;
    mutable std::unordered_map<std::string, std::vector<std::string>> folder_cache_;
    ConfigCallback on_cfg_;
    UploadCallback on_upload_;
    StatusCallback on_status_;
    PrecacheCallback on_precache_;
    OtaCallback on_ota_;
    FsChangedCallback on_fs_changed_;
    ApiCallback on_api_;
#ifdef AVOCADO_TARGET_ESP32S31
    TaskHandle_t esp_task_ = nullptr;
    std::atomic<EspDoneState*> esp_done_{nullptr};
#else
    std::thread thread_;
#endif
};

}  // namespace avocado

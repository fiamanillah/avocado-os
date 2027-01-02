#include "avocado/engine/transfer/web_drop_server.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/engine/transfer/web_drop_assets.h"
#include "avocado/core/avocado_util.h"

#include "avocado/engine/transfer/gdrive_client.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

#ifdef AVOCADO_TARGET_ESP32S31
#include <esp_random.h>
#include "infra/tasks/task_create.h"
#else
#include <sys/random.h>
#endif

namespace fs = std::filesystem;

namespace avocado {

namespace {


#ifdef AVOCADO_TARGET_ESP32S31
extern const uint8_t web_drop_html_gz_start[] asm("_binary_web_drop_html_gz_start");
extern const uint8_t web_drop_html_gz_end[] asm("_binary_web_drop_html_gz_end");
#else
using web_drop::kDropHtml;
#endif
using web_drop::kLoginHtml;

uint32_t next_random_u32() {
    uint32_t v = 0;
#ifdef AVOCADO_TARGET_ESP32S31
    esp_fill_random(&v, sizeof(v));
#else
    if (::getentropy(&v, sizeof(v)) != 0) {
        v = static_cast<uint32_t>(
            std::chrono::steady_clock::now().time_since_epoch().count() ^
            (static_cast<uint64_t>(::getpid()) << 16));
    }
#endif
    return v;
}

std::string generate_pairing_token() {
    const uint32_t v = next_random_u32();
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%06u", static_cast<unsigned>(v % 1000000u));
    return buf;
}

bool ct_equal(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

std::string header_value(const std::string& headers, const char* lower_name) {
    const std::string needle = std::string(lower_name) + ":";
    size_t pos = 0;
    while (pos < headers.size()) {
        size_t eol = headers.find("\r\n", pos);
        std::string_view line = (eol == std::string::npos)
                                    ? std::string_view(headers).substr(pos)
                                    : std::string_view(headers).substr(pos, eol - pos);
        if (line.size() >= needle.size()) {
            bool match = true;
            for (size_t i = 0; i < needle.size(); ++i) {
                if (std::tolower(static_cast<unsigned char>(line[i])) !=
                    static_cast<unsigned char>(needle[i])) {
                    match = false;
                    break;
                }
            }
            if (match) {
                size_t v = needle.size();
                while (v < line.size() && (line[v] == ' ' || line[v] == '\t')) ++v;
                size_t ve = line.size();
                while (ve > v && (line[ve - 1] == ' ' || line[ve - 1] == '\t')) --ve;
                return std::string(line.substr(v, ve - v));
            }
        }
        if (eol == std::string::npos) break;
        pos = eol + 2;
    }
    return "";
}

bool parse_content_length(const std::string& headers, uint64_t& out_len, bool allow_empty) {
    const std::string cl_s = header_value(headers, "content-length");
    if (cl_s.empty()) {
        out_len = 0;
        return allow_empty;
    }
    if (cl_s[0] < '0' || cl_s[0] > '9') return false;
    char* end = nullptr;
    errno = 0;
    const uint64_t v = std::strtoull(cl_s.c_str(), &end, 10);
    if (end == cl_s.c_str() || *end != '\0' || errno == ERANGE) return false;
    out_len = v;
    return true;
}

std::string cookie_value(const std::string& cookie_hdr, const char* key) {
    std::string needle = std::string(key) + "=";
    size_t pos = 0;
    while (pos < cookie_hdr.size()) {
        while (pos < cookie_hdr.size() && (cookie_hdr[pos] == ' ' || cookie_hdr[pos] == ';')) ++pos;
        size_t semi = cookie_hdr.find(';', pos);
        std::string_view part = (semi == std::string::npos)
                                    ? std::string_view(cookie_hdr).substr(pos)
                                    : std::string_view(cookie_hdr).substr(pos, semi - pos);
        if (part.size() >= needle.size() && part.substr(0, needle.size()) == needle) {
            return std::string(part.substr(needle.size()));
        }
        if (semi == std::string::npos) break;
        pos = semi + 1;
    }
    return "";
}

bool same_origin_for_cookie_mutation(const std::string& headers) {
    auto extract_authority = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        auto scheme_end = s.find("://");
        if (scheme_end != std::string::npos) s = s.substr(scheme_end + 3);
        auto slash = s.find('/');
        if (slash != std::string::npos) s.resize(slash);
        return s;
    };
    std::string host = header_value(headers, "host");
    if (host.empty()) return true;
    for (char& c : host) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::string origin = header_value(headers, "origin");
    if (!origin.empty()) return extract_authority(origin) == host;
    const std::string referer = header_value(headers, "referer");
    if (!referer.empty()) return extract_authority(referer) == host;
    return false;
}

std::string query_param(const std::string& target, const std::string& key) {
    auto q = target.find('?');
    if (q == std::string::npos) return "";
    std::string qs = target.substr(q + 1);
    std::string needle = key + "=";
    size_t pos = 0;
    while (pos < qs.size()) {
        auto amp = qs.find('&', pos);
        std::string part = (amp == std::string::npos) ? qs.substr(pos) : qs.substr(pos, amp - pos);
        if (part.rfind(needle, 0) == 0) return url_decode(part.substr(needle.size()));
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return "";
}

const char* http_status_phrase(int code) {
    switch (code) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 409: return "Conflict";
        case 413: return "Payload Too Large";
        case 422: return "Unprocessable Entity";
        case 500: return "Internal Server Error";
        case 501: return "Not Implemented";
        default: return "Error";
    }
}

bool send_all(int fd, const char* data, size_t len, const std::atomic<bool>* running = nullptr) {
    size_t sent = 0;
    while (sent < len) {
        if (running && !running->load(std::memory_order_acquire)) return false;
        ssize_t n = ::send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

void send_response(int fd, int code, const char* status, const char* ctype,
                   const std::string& body, const char* extra_hdr = nullptr,
                   const std::atomic<bool>* running = nullptr) {
    StrBuf ss;
    ss.fmt("HTTP/1.1 %d %s\r\nContent-Type: %s\r\nX-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\n",
           code, status, ctype);
    if (extra_hdr && extra_hdr[0] != '\0') ss.add(extra_hdr);
    ss.fmt("Content-Length: %zu\r\nConnection: close\r\n\r\n", body.size());
    const std::string& hdr = ss.str();
    if (!send_all(fd, hdr.data(), hdr.size(), running)) return;
    if (!body.empty()) {
        send_all(fd, body.data(), body.size(), running);
    }
}

bool read_body_with_deadline(int fd, std::string& io_buf, size_t content_len,
                             std::chrono::steady_clock::time_point deadline,
                             const std::string& body_head,
                             std::function<bool(const char*, size_t)> sink,
                             const std::atomic<bool>* running = nullptr) {
    size_t got = std::min(body_head.size(), content_len);
    if (got > 0 && !sink(body_head.data(), got)) return false;
    while (got < content_len) {
        if (running && !running->load(std::memory_order_acquire)) return false;
        if (std::chrono::steady_clock::now() >= deadline) return false;
        ssize_t n = ::recv(fd, io_buf.data(), std::min(io_buf.size(), content_len - got), 0);
        if (n <= 0) return false;
        if (!sink(io_buf.data(), static_cast<size_t>(n))) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

}  // namespace

WebDropServer::~WebDropServer() { stop(); }

std::string WebDropServer::query_param(const std::string& target, const std::string& key) {
    return avocado::query_param(target, key);
}

std::string WebDropServer::base_url() const {
    return "http://127.0.0.1:" + std::to_string(port_) + "/";
}

std::string WebDropServer::url() const {
    std::string base = base_url();
    if (require_auth_ && !auth_token_.empty()) {
        return base + "?token=" + auth_token_;
    }
    return base;
}

bool WebDropServer::has_session_pin(const std::string& tok) const {
    if (!require_auth_ || auth_token_.empty()) return true;
    return !tok.empty() && ct_equal(tok, auth_token_);
}

std::string WebDropServer::mint_device_token() {
    char buf[33];
    for (int i = 0; i < 4; ++i) {
        const uint32_t v = next_random_u32();
        std::snprintf(buf + i * 8, 9, "%08x", static_cast<unsigned>(v));
    }
    buf[32] = '\0';
    return buf;
}

void WebDropServer::set_trusted_tokens(const std::vector<std::string>& tokens) {
    std::lock_guard<std::mutex> lk(trusted_mu_);
    trusted_tokens_ = tokens;
}

bool WebDropServer::is_authorized(const std::string& headers, const std::string& target, bool allow_query_token) const {
    if (!require_auth_ || auth_token_.empty()) return true;
    auto check = [&](const std::string& cand) -> bool {
        if (cand.empty()) return false;
        if (ct_equal(cand, auth_token_)) return true;
        std::lock_guard<std::mutex> lk(trusted_mu_);
        for (const auto& t : trusted_tokens_) {
            if (!t.empty() && ct_equal(cand, t)) return true;
        }
        return false;
    };
    if (check(header_value(headers, "x-avocado-token"))) return true;
    if (check(cookie_value(header_value(headers, "cookie"), "avocado_token"))) return true;
    if (allow_query_token && check(query_param(target, "token"))) return true;
    return false;
}


bool WebDropServer::start(const std::string& sd_root, uint16_t port,
                          ConfigCallback on_cfg, UploadCallback on_upload,
                          StatusCallback on_status, PrecacheCallback on_precache,
                          OtaCallback on_ota, FsChangedCallback on_fs_changed,
                          ApiCallback on_api, bool require_auth) {
    stop();
    sd_root_ = sd_root;
    require_auth_ = require_auth;
    auth_token_ = require_auth ? generate_pairing_token() : "";
    {
        std::lock_guard<std::mutex> alk(auth_mu_);
        for (auto& c : auth_clients_) c = ClientAuthState{};
    }
    on_cfg_ = std::move(on_cfg);
    on_upload_ = std::move(on_upload);
    on_status_ = std::move(on_status);
    on_precache_ = std::move(on_precache);
    on_ota_ = std::move(on_ota);
    on_fs_changed_ = std::move(on_fs_changed);
    on_api_ = std::move(on_api);
    {
        std::lock_guard<std::mutex> flk(folders_mu_);
        folder_cache_.clear();
    }

    listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ < 0) return false;

    int opt = 1;
    ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
#ifdef AVOCADO_TARGET_ESP32S31
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
#else
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#endif
    addr.sin_port = htons(port);

    if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        addr.sin_port = 0;
        if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            ::close(listen_fd_);
            listen_fd_ = -1;
            return false;
        }
    }
    socklen_t len = sizeof(addr);
    ::getsockname(listen_fd_, reinterpret_cast<sockaddr*>(&addr), &len);
    port_ = ntohs(addr.sin_port);

    if (::listen(listen_fd_, 8) != 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    stop_requested_.store(false, std::memory_order_release);
    running_.store(true);
#ifdef AVOCADO_TARGET_ESP32S31
    SemaphoreHandle_t sem = xSemaphoreCreateBinary();
    if (!sem) {
        running_.store(false);
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }
    auto* done = new EspDoneState();
    done->sem = sem;
    esp_done_.store(done, std::memory_order_release);
    if (FirmwareCreateTask(&WebDropServer::serve_task_entry, "web_drop", 16384, this, 4, &esp_task_, 0, 0) !=
        pdPASS) {
        running_.store(false);
        esp_task_ = nullptr;
        esp_done_.store(nullptr, std::memory_order_release);
        done->release();
        done->release();
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }
#else
    thread_ = std::thread(&WebDropServer::serve_loop, this);
#endif
    return true;
}

void WebDropServer::request_stop() {
    stop_requested_.store(true, std::memory_order_release);
    running_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> llk(listen_fd_mu_);
        if (listen_fd_ >= 0) {
            ::shutdown(listen_fd_, SHUT_RDWR);
        }
    }
    std::lock_guard<std::mutex> clk(client_fd_mu_);
    const int cfd = active_client_fd_.load(std::memory_order_acquire);
    if (cfd >= 0) {
        ::shutdown(cfd, SHUT_RDWR);
    }
}

void WebDropServer::stop() {
    std::lock_guard<std::mutex> slk(stop_mu_);
    stop_requested_.store(true, std::memory_order_release);
    const bool was_running = running_.exchange(false);
    int cur_lfd = -1;
    {
        std::lock_guard<std::mutex> llk(listen_fd_mu_);
        cur_lfd = listen_fd_;
    }
    if (!was_running && cur_lfd < 0
#ifdef AVOCADO_TARGET_ESP32S31
        && esp_done_.load(std::memory_order_acquire) == nullptr
#else
        && !thread_.joinable()
#endif
    ) {
        return;
    }
    {
        std::lock_guard<std::mutex> llk(listen_fd_mu_);
        if (listen_fd_ >= 0) {
            ::shutdown(listen_fd_, SHUT_RDWR);
        }
    }
    {
        std::lock_guard<std::mutex> clk(client_fd_mu_);
        const int cfd = active_client_fd_.load(std::memory_order_acquire);
        if (cfd >= 0) {
            ::shutdown(cfd, SHUT_RDWR);
        }
    }
#ifdef AVOCADO_TARGET_ESP32S31
    EspDoneState* done = esp_done_.exchange(nullptr, std::memory_order_acq_rel);
    if (done) {
        if (done->sem) {
            (void)xSemaphoreTake(done->sem, portMAX_DELAY);
        }
        done->release();
    }
    esp_task_ = nullptr;
#else
    if (thread_.joinable()) thread_.join();
#endif
    {
        std::lock_guard<std::mutex> llk(listen_fd_mu_);
        if (listen_fd_ >= 0) {
            ::close(listen_fd_);
            listen_fd_ = -1;
        }
    }
}

#ifdef AVOCADO_TARGET_ESP32S31
void WebDropServer::serve_task_entry(void* arg) {
    auto* self = static_cast<WebDropServer*>(arg);
    EspDoneState* done = self->esp_done_.load(std::memory_order_acquire);
    self->serve_loop();
    if (done) {
        if (done->sem) xSemaphoreGive(done->sem);
        done->release();
    }
    vTaskDelete(nullptr);
}
#endif

void WebDropServer::serve_loop() {
    int lfd = -1;
    {
        std::lock_guard<std::mutex> llk(listen_fd_mu_);
        lfd = listen_fd_;
    }
    // Pooled I/O buffer reused across all HTTP requests to eliminate per-connection heap churn.
    std::string io_buf(16384, '\0');
    while (running_.load() && lfd >= 0) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(lfd, &rfds);
        timeval tv{2, 0};
        int r = ::select(lfd + 1, &rfds, nullptr, nullptr, &tv);
        if (r <= 0 || !running_.load()) continue;
        int cfd = ::accept(lfd, nullptr, nullptr);
        if (cfd >= 0) {
            bool stop_now = false;
            {
                std::lock_guard<std::mutex> clk(client_fd_mu_);
                if (!running_.load(std::memory_order_acquire)) {
                    stop_now = true;
                } else {
                    active_client_fd_.store(cfd, std::memory_order_release);
                }
            }
            if (stop_now) {
                ::close(cfd);
                break;
            }
            handle_client(cfd, io_buf);
            {
                std::lock_guard<std::mutex> clk(client_fd_mu_);
                active_client_fd_.store(-1, std::memory_order_release);
                ::close(cfd);
            }
        }
    }
}

bool WebDropServer::check_auth_or_limit(int fd, const std::string& headers, const std::string& target, bool html_login) {
    sockaddr_in peer{};
    socklen_t plen = sizeof(peer);
    const uint32_t peer_ip = (::getpeername(fd, reinterpret_cast<sockaddr*>(&peer), &plen) == 0 &&
                              peer.sin_family == AF_INET)
                                 ? ntohl(peer.sin_addr.s_addr)
                                 : 0x7f000001u;
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    {
        std::lock_guard<std::mutex> alk(auth_mu_);
        for (const auto& c : auth_clients_) {
            if (c.used && c.ip == peer_ip && now_ms < c.lockout_until_ms) {
                send_response(fd, 429, "Too Many Requests", "text/plain", "Too many failed pairing attempts");
                return false;
            }
        }
    }
    if (is_authorized(headers, target, html_login)) {
        std::lock_guard<std::mutex> alk(auth_mu_);
        for (auto& c : auth_clients_) {
            if (c.used && c.ip == peer_ip) c = ClientAuthState{};
        }
        return true;
    }
    {
        std::lock_guard<std::mutex> alk(auth_mu_);
        ClientAuthState* slot = nullptr;
        ClientAuthState* oldest = &auth_clients_[0];
        for (auto& c : auth_clients_) {
            if (c.used && c.ip == peer_ip) {
                slot = &c;
                break;
            }
            if (!c.used || (now_ms - c.last_seen_ms > 120000)) {
                c.used = false;
                if (!slot) slot = &c;
            }
            if (c.last_seen_ms < oldest->last_seen_ms) oldest = &c;
        }
        if (!slot) {
            slot = oldest;
            *slot = ClientAuthState{};
        }
        slot->ip = peer_ip;
        slot->used = true;
        slot->last_seen_ms = now_ms;
        slot->fails += 1;
        if (slot->fails >= 5) {
            const int shift = std::min(slot->fails - 5, 6);  // 1s -> 2s -> 4s ... -> 64s per client IP
            slot->lockout_until_ms = now_ms + (1000LL << shift);
        }
    }
    if (html_login) {
        send_response(fd, 401, "Unauthorized", "text/html; charset=utf-8", kLoginHtml);
    } else {
        send_response(fd, 401, "Unauthorized", "text/plain", "Pairing token required");
    }
    return false;
}

void WebDropServer::handle_client(int fd, std::string& buf) {
    int nodelay = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
    timeval tv{0, 600000};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    timeval stv{10, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &stv, sizeof(stv));

    constexpr size_t kMaxHeaderBytes = 16384;
    const auto hdr_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    std::string req;
    size_t hdr_end = std::string::npos;
    while (req.size() < kMaxHeaderBytes) {
        if (!running_.load(std::memory_order_acquire)) return;
        if (std::chrono::steady_clock::now() >= hdr_deadline) return;
        size_t want = std::min(buf.size(), kMaxHeaderBytes - req.size());
        ssize_t n = ::recv(fd, buf.data(), want, 0);
        if (n <= 0) break;
        req.append(buf.data(), static_cast<size_t>(n));
        hdr_end = req.find("\r\n\r\n");
        if (hdr_end != std::string::npos) break;
    }
    if (hdr_end == std::string::npos) return;
    // Restore standard read timeout for large body/file uploads
    timeval body_tv{2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &body_tv, sizeof(body_tv));
    requests_.fetch_add(1, std::memory_order_relaxed);

    std::string headers = req.substr(0, hdr_end);
    std::string body_head = req.substr(hdr_end + 4);

    const size_t line_end = headers.find("\r\n");
    const size_t bound = (line_end == std::string::npos) ? headers.size() : line_end;
    auto sp1 = headers.find(' ');
    auto sp2 = (sp1 == std::string::npos || sp1 >= bound) ? std::string::npos : headers.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos || sp2 > bound) return;
    std::string method = headers.substr(0, sp1);
    std::string target = headers.substr(sp1 + 1, sp2 - sp1 - 1);

    if (method == "GET" && (target == "/favicon.ico" || target == "/generate_204" ||
                            target == "/hotspot-detect.html" || target == "/connecttest.txt")) {
        send_response(fd, 404, "Not Found", "text/plain", "");
        return;
    }

    if (method == "GET" && (target == "/" || target.rfind("/?", 0) == 0)) {
        if (!check_auth_or_limit(fd, headers, target, true)) return;
        std::string cookie_hdr;
        if (require_auth_ && !auth_token_.empty()) {
            cookie_hdr = "Set-Cookie: avocado_token=" + auth_token_ + "; HttpOnly; SameSite=Strict; Path=/\r\n";
        }
#ifdef AVOCADO_TARGET_ESP32S31
        cookie_hdr += "Content-Encoding: gzip\r\n";
        const std::string body(reinterpret_cast<const char*>(web_drop_html_gz_start),
                               static_cast<size_t>(web_drop_html_gz_end - web_drop_html_gz_start));
        send_response(fd, 200, "OK", "text/html; charset=utf-8", body, cookie_hdr.c_str());
#else
        send_response(fd, 200, "OK", "text/html; charset=utf-8", kDropHtml,
                      cookie_hdr.empty() ? nullptr : cookie_hdr.c_str());
#endif
        return;
    }

    if (!check_auth_or_limit(fd, headers, target, false)) return;

    if (require_auth_ && !auth_token_.empty() &&
        (method == "POST" || method == "PUT" || method == "DELETE") &&
        header_value(headers, "x-avocado-token").empty() &&
        !same_origin_for_cookie_mutation(headers)) {
        send_response(fd, 403, "Forbidden", "text/plain", "Cross-origin mutation blocked");
        return;
    }

    const std::string te_hdr = lower_ascii(header_value(headers, "transfer-encoding"));
    if (te_hdr.find("chunked") != std::string::npos) {
        send_response(fd, 501, "Not Implemented", "text/plain", "Chunked encoding not supported");
        return;
    }

    if (on_api_ &&
        (target.rfind("/api/library", 0) == 0 || target.rfind("/api/book/", 0) == 0 ||
         target.rfind("/api/categories", 0) == 0 || target.rfind("/api/clippings", 0) == 0 ||
         target.rfind("/api/sync/", 0) == 0 || target.rfind("/api/stats", 0) == 0 ||
         target.rfind("/api/settings", 0) == 0 || target.rfind("/api/plugins", 0) == 0 ||
         target.rfind("/api/pair", 0) == 0 ||
         ((target.rfind("/api/fs/move", 0) == 0 || target.rfind("/api/fs/delete", 0) == 0) &&
          query_param(target, "root") == "books"))) {
        std::string req_body = body_head;
        if (method == "POST" || method == "PUT") {
            uint64_t cl_u64 = 0;
            const bool cl_ok = parse_content_length(headers, cl_u64, /*allow_empty=*/true);
            if (!cl_ok || cl_u64 > 512ULL * 1024ULL) {
                send_response(fd, 413, "Payload Too Large", "text/plain", "API body too large");
                return;
            }
            const size_t content_len = static_cast<size_t>(cl_u64);
            if (req_body.size() > content_len) req_body.resize(content_len);
            if (content_len > req_body.size()) {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
                std::string tail;
                tail.reserve(content_len - req_body.size());
                if (!read_body_with_deadline(fd, buf, content_len - req_body.size(), deadline, "",
                                             [&](const char* p, size_t n) { tail.append(p, n); return true; },
                                             &running_)) {
                    send_response(fd, 400, "Bad Request", "text/plain", "Incomplete API body", nullptr, &running_);
                    return;
                }
                req_body.append(tail);
            }
        }
        if (method == "POST" && target.rfind("/api/plugins/install", 0) == 0) {
            std::string expect_sha = lower_ascii(header_value(headers, "x-avocado-sha256"));
            if (expect_sha.empty()) expect_sha = lower_ascii(query_param(target, "sha256"));
            bool valid_hex = expect_sha.size() == 64;
            if (valid_hex) {
                for (char ch : expect_sha) {
                    if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
                        valid_hex = false;
                        break;
                    }
                }
            }
            if (!valid_hex) {
                send_response(fd, 422, "Unprocessable Entity", "application/json",
                              "{\"ok\":false,\"error\":\"Plugin SHA-256 checksum required\"}");
                return;
            }
            const std::string got_sha = sha256_bytes(req_body.data(), req_body.size());
            if (!ct_equal(got_sha, expect_sha)) {
                send_response(fd, 422, "Unprocessable Entity", "application/json",
                              "{\"ok\":false,\"error\":\"Plugin SHA-256 verification failed\"}");
                return;
            }
            if (query_param(target, "sha256").empty()) {
                target += (target.find('?') == std::string::npos ? "?sha256=" : "&sha256=") + got_sha;
            }
        }
        if (method == "POST" && target.rfind("/api/pair", 0) == 0 &&
            target.rfind("/api/pair/forget", 0) != 0 && require_auth_) {
            const std::string pin = header_value(headers, "x-avocado-token");
            if (!has_session_pin(pin)) {
                send_response(fd, 401, "Unauthorized", "application/json",
                              "{\"ok\":false,\"error\":\"Active screen pairing PIN required to pair\"}");
                return;
            }
        }
        int out_code = 200;
        std::string out_ctype = "application/json";
        std::string out_body;
        if (on_api_(method, target, req_body, out_code, out_ctype, out_body)) {
            if (out_code >= 200 && out_code < 300 &&
                (target.rfind("/api/fs/move", 0) == 0 || target.rfind("/api/fs/delete", 0) == 0)) {
                const std::string rt = query_param(target, "root");
                if (!rt.empty()) {
                    std::lock_guard<std::mutex> flk(folders_mu_);
                    folder_cache_.erase(rt);
                }
            }
            send_response(fd, out_code, http_status_phrase(out_code), out_ctype.c_str(), out_body, nullptr, &running_);
            return;
        }
    }

    if (method == "GET" && target.rfind("/api/status", 0) == 0) {
        std::string js = on_status_ ? on_status_() : "{\"mode\":\"Full Mode\",\"battery\":84,\"books\":0,\"today_min\":0,\"streak\":0,\"cache_queue\":0}";
        send_response(fd, 200, "OK", "application/json", js);
        return;
    }

    if (method == "GET" && target.rfind("/api/books", 0) == 0) {
        StrBuf ss;
        ss.ch('[');
        std::error_code ec;
        bool first = true;
        fs::path bdir = fs::path(sd_root_) / "books";
        if (fs::exists(bdir, ec) && fs::is_directory(bdir, ec)) {
            std::error_code it_ec;
            auto it = fs::recursive_directory_iterator(bdir, fs::directory_options::skip_permission_denied, it_ec);
            for (; !it_ec && it != fs::recursive_directory_iterator(); it.increment(it_ec)) {
                std::error_code eec;
                if (!it->is_regular_file(eec) || eec) continue;
                std::string ext = lower_ext(it->path().filename().string());
                if (ext != ".epub" && ext != ".txt") continue;
                if (!first) ss.ch(',');
                first = false;
                uint64_t fsz = it->file_size(eec);
                uint64_t kb = eec ? 0ull : ((fsz + 1023ull) / 1024ull);
                ss.add("{\"name\":\"").add(json_escape(it->path().filename().string()))
                  .fmt("\",\"kb\":%llu}", static_cast<unsigned long long>(kb));
            }
        }
        ss.ch(']');
        send_response(fd, 200, "OK", "application/json", ss.str());
        return;
    }

    if (method == "GET" && target.rfind("/api/logs", 0) == 0) {
        StrBuf out;
        auto dump_file = [&](const char* title, const fs::path& p) {
            out.fmt("=== %s ===\n", title);
            std::FILE* fp = std::fopen(p.c_str(), "rb");
            if (fp) {
                std::fseek(fp, 0, SEEK_END);
                const long fsz = std::ftell(fp);
                constexpr long kTail = 8192;
                const long start = (fsz > kTail) ? (fsz - kTail) : 0;
                const size_t want = (fsz > start) ? static_cast<size_t>(fsz - start) : 0u;
                std::fseek(fp, start, SEEK_SET);
                std::string content(want, '\0');
                const size_t got = (want > 0) ? std::fread(content.data(), 1, want, fp) : 0u;
                content.resize(got);
                std::fclose(fp);
                out.add(content.empty() ? "(empty)\n" : content).ch('\n');
            } else {
                out.add("(none)\n");
            }
        };
        fs::path sdir = fs::path(sd_root_) / "metalio/e-ink/settings";
        dump_file("crash_report.txt", sdir / "crash_report.txt");
        dump_file("avocado.log", sdir / "avocado.log");
        send_response(fd, 200, "OK", "text/plain; charset=utf-8", out.str());
        return;
    }

    auto allowed_fs_root = [](const std::string& r, bool allow_write) -> bool {
        if (r == "books" || r == "audiobooks" || r == "fonts" || r == "dict" ||
            r == "wallpapers" || r == "screenshots") {
            return true;
        }
        if (!allow_write && r == "clippings") return true;
        return false;
    };
    auto resolve_root_dir = [&](const std::string& r) -> fs::path {
        if (r == "clippings") return fs::path(sd_root_);
        return fs::path(sd_root_) / r;
    };

    if (method == "GET" && target.rfind("/api/fs/list", 0) == 0) {
        std::string root = query_param(target, "root");
        std::string rel = sanitize_rel_subpath(query_param(target, "dir"));
        if (!allowed_fs_root(root, false)) {
            send_response(fd, 400, "Bad Request", "text/plain", "Invalid root");
            return;
        }
        std::error_code ec;
        StrBuf ss;
        ss.add("{\"root\":\"").add(json_escape(root)).add("\",\"dir\":\"").add(json_escape(rel)).add("\",\"items\":[");
        bool first = true;
        if (root == "clippings") {
            fs::path cp = fs::path(sd_root_) / "My Clippings.txt";
            if (fs::exists(cp, ec)) {
                uint64_t kb = (fs::file_size(cp, ec) + 1023ull) / 1024ull;
                ss.fmt("{\"name\":\"My Clippings.txt\",\"is_dir\":false,\"kb\":%llu}",
                       static_cast<unsigned long long>(kb));
            }
            ss.add("],\"all_folders\":[]}");
            send_response(fd, 200, "OK", "application/json", ss.str());
            return;
        }
        fs::path base = resolve_root_dir(root);
        fs::path cur = rel.empty() ? base : (base / rel);
        std::vector<std::string> all_folders;
        const bool want_folders = rel.empty() || query_param(target, "folders") == "1";
        if (want_folders) {
            bool cache_hit = false;
            {
                std::lock_guard<std::mutex> flk(folders_mu_);
                auto it = folder_cache_.find(root);
                if (it != folder_cache_.end()) {
                    all_folders = it->second;
                    cache_hit = true;
                }
            }
            if (!cache_hit && fs::exists(base, ec) && fs::is_directory(base, ec)) {
                std::error_code rit_ec;
                auto rit = fs::recursive_directory_iterator(base, fs::directory_options::skip_permission_denied, rit_ec);
                for (; !rit_ec && rit != fs::recursive_directory_iterator() && all_folders.size() < 64; rit.increment(rit_ec)) {
                    std::error_code eec;
                    if (!rit->is_directory(eec) || eec || rit->is_symlink(eec)) continue;
                    std::string fn = rit->path().filename().string();
                    if (fn.empty() || fn[0] == '.') { rit.disable_recursion_pending(); continue; }
                    fs::path rrel = rit->path().lexically_relative(base);
                    if (!rrel.empty() && rrel != ".") all_folders.push_back(rrel.generic_string());
                }
                std::sort(all_folders.begin(), all_folders.end());
                std::lock_guard<std::mutex> flk(folders_mu_);
                folder_cache_[root] = all_folders;
            }
        }
        if (fs::exists(cur, ec) && fs::is_directory(cur, ec)) {
            std::error_code dit_ec;
            auto it = fs::directory_iterator(cur, fs::directory_options::skip_permission_denied, dit_ec);
            for (; !dit_ec && it != fs::directory_iterator(); it.increment(dit_ec)) {
                std::error_code eec;
                if (it->is_symlink(eec) || eec) continue;
                std::string nm = it->path().filename().string();
                if (nm.empty() || nm[0] == '.') continue;
                bool is_dir = it->is_directory(eec);
                if (eec) continue;
                uint64_t fsz = is_dir ? 0ull : it->file_size(eec);
                uint64_t kb = (is_dir || eec) ? 0ull : ((fsz + 1023ull) / 1024ull);
                if (!first) ss.ch(',');
                first = false;
                ss.add("{\"name\":\"").add(json_escape(nm))
                  .fmt("\",\"is_dir\":%s,\"kb\":%llu}",
                       is_dir ? "true" : "false", static_cast<unsigned long long>(kb));
            }
        }
        ss.add("],\"all_folders\":[");
        for (size_t i = 0; i < all_folders.size(); ++i) {
            if (i > 0) ss.ch(',');
            ss.ch('"').add(json_escape(all_folders[i])).ch('"');
        }
        ss.add("]}");
        send_response(fd, 200, "OK", "application/json", ss.str());
        return;
    }

    if (method == "POST" && target.rfind("/api/fs/mkdir", 0) == 0) {
        std::string root = query_param(target, "root");
        std::string rel = sanitize_rel_subpath(query_param(target, "dir"));
        if (!allowed_fs_root(root, true) || rel.empty()) {
            send_response(fd, 400, "Bad Request", "text/plain", "Invalid root or folder path");
            return;
        }
        std::error_code ec;
        fs::create_directories(resolve_root_dir(root) / rel, ec);
        if (ec) {
            send_response(fd, 500, "Internal Server Error", "text/plain", "Failed to create folder");
            return;
        }
        {
            std::lock_guard<std::mutex> flk(folders_mu_);
            folder_cache_.erase(root);
        }
        if (on_fs_changed_) on_fs_changed_();
        send_response(fd, 200, "OK", "text/plain", "Created /" + root + "/" + rel);
        return;
    }

    if (method == "POST" && target.rfind("/api/fs/move", 0) == 0) {
        std::string root = query_param(target, "root");
        std::string src_rel = sanitize_rel_subpath(query_param(target, "src"));
        std::string dst_rel = sanitize_rel_subpath(query_param(target, "dst"));
        if (!allowed_fs_root(root, true) || src_rel.empty() || dst_rel.empty()) {
            send_response(fd, 400, "Bad Request", "text/plain", "Invalid move path");
            return;
        }
        fs::path base = resolve_root_dir(root);
        fs::path src = base / src_rel;
        fs::path dst = base / dst_rel;
        std::error_code ec;
        if (!fs::exists(src, ec) || fs::is_symlink(src, ec)) {
            send_response(fd, 404, "Not Found", "text/plain", "Source not found");
            return;
        }
        if (fs::exists(dst, ec)) {
            send_response(fd, 409, "Conflict", "text/plain", "Destination already exists");
            return;
        }
        if (dst.has_parent_path()) fs::create_directories(dst.parent_path(), ec);
        fs::rename(src, dst, ec);
        if (ec) {
            send_response(fd, 500, "Internal Server Error", "text/plain", "Move/rename failed");
            return;
        }
        {
            std::lock_guard<std::mutex> flk(folders_mu_);
            folder_cache_.erase(root);
        }
        if (on_fs_changed_) on_fs_changed_();
        send_response(fd, 200, "OK", "text/plain", "Moved to /" + root + "/" + dst_rel);
        return;
    }

    if (method == "POST" && target.rfind("/api/fs/delete", 0) == 0) {
        std::string root = query_param(target, "root");
        std::string rel = sanitize_rel_subpath(query_param(target, "path"));
        if (!allowed_fs_root(root, true) || rel.empty()) {
            send_response(fd, 400, "Bad Request", "text/plain", "Invalid delete path");
            return;
        }
        fs::path tgt = resolve_root_dir(root) / rel;
        std::error_code ec;
        if (!fs::exists(tgt, ec) || fs::is_symlink(tgt, ec)) {
            send_response(fd, 404, "Not Found", "text/plain", "Not found");
            return;
        }
        fs::remove(tgt, ec);
        if (ec) {
            send_response(fd, 409, "Conflict", "text/plain", "Delete failed (folder not empty?)");
            return;
        }
        {
            std::lock_guard<std::mutex> flk(folders_mu_);
            folder_cache_.erase(root);
        }
        if (on_fs_changed_) on_fs_changed_();
        send_response(fd, 200, "OK", "text/plain", "Deleted /" + root + "/" + rel);
        return;
    }

    if (method == "GET" && target.rfind("/api/fs/download", 0) == 0) {
        std::string root = query_param(target, "root");
        std::string rel = sanitize_rel_subpath(query_param(target, "path"));
        if (!allowed_fs_root(root, false) || rel.empty()) {
            send_response(fd, 400, "Bad Request", "text/plain", "Invalid download path");
            return;
        }
        fs::path fp = (root == "clippings") ? (fs::path(sd_root_) / "My Clippings.txt")
                                            : (resolve_root_dir(root) / rel);
        std::error_code ec;
        if (!fs::exists(fp, ec) || !fs::is_regular_file(fp, ec) || fs::is_symlink(fp, ec)) {
            send_response(fd, 404, "Not Found", "text/plain", "File not found");
            return;
        }
        uint64_t fsz = fs::file_size(fp, ec);
        if (ec) {
            send_response(fd, 500, "Internal Server Error", "text/plain", "Cannot stat file");
            return;
        }
        std::FILE* fp_dl = std::fopen(fp.c_str(), "rb");
        if (!fp_dl) {
            send_response(fd, 500, "Internal Server Error", "text/plain", "Cannot read file");
            return;
        }
        (void)std::setvbuf(fp_dl, nullptr, _IOFBF, 16384);
        std::string dl_name = sanitize_filename(fp.filename().string());
        std::string ext = lower_ext(dl_name);
        const char* ctype = "application/octet-stream";
        if (ext == ".bmp") ctype = "image/bmp";
        else if (ext == ".jpg" || ext == ".jpeg") ctype = "image/jpeg";
        else if (ext == ".png") ctype = "image/png";
        else if (ext == ".txt" || ext == ".log" || ext == ".tsv") ctype = "text/plain; charset=utf-8";
        StrBuf hdr;
        hdr.fmt("HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Disposition: attachment; filename=\"", ctype)
           .add(dl_name)
           .fmt("\"\r\nContent-Length: %llu\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
                static_cast<unsigned long long>(fsz));
        send_all(fd, hdr.str().data(), hdr.str().size(), &running_);
        std::vector<char> chunk(16384);
        while (running_.load(std::memory_order_acquire)) {
            const size_t n = std::fread(chunk.data(), 1, chunk.size(), fp_dl);
            if (n > 0 && !send_all(fd, chunk.data(), n, &running_)) break;
            if (n < chunk.size()) break;
        }
        std::fclose(fp_dl);
        return;
    }

    if (method == "POST" && target.rfind("/api/precache", 0) == 0) {
        if (on_precache_) on_precache_();
        send_response(fd, 200, "OK", "text/plain", "Queued all missing E-Ink covers for background pre-caching.");
        return;
    }

    if (method == "POST" && target.rfind("/config", 0) == 0) {
        std::string k = query_param(target, "k");
        std::string v = query_param(target, "v");
        std::string resp_txt = "ok";
        if (k == "gdrive_folder_id") {
            v = GDriveClient::extract_folder_id(v);
            resp_txt = "Saved folder ID: " + v;
        } else if (k == "gdrive_add_folder") {
            auto bar = v.find('|');
            std::string nm = (bar == std::string::npos) ? "" : v.substr(0, bar);
            std::string raw_id = (bar == std::string::npos) ? v : v.substr(bar + 1);
            std::string fid = GDriveClient::extract_folder_id(raw_id);
            if (fid.empty()) {
                send_response(fd, 400, "Bad Request", "text/plain", "Invalid Google Drive folder link or ID");
                return;
            }
            v = nm + "|" + fid;
            resp_txt = "Added Drive folder '" + (nm.empty() ? fid : nm) + "' (" + fid + ")";
        }
        if (!k.empty() && on_cfg_) on_cfg_(k, v);
        send_response(fd, 200, "OK", "text/plain", resp_txt);
        return;
    }

    if (method == "POST" && target.rfind("/upload", 0) == 0) {
        std::string dest = query_param(target, "dest");
        std::string subdir = sanitize_rel_subpath(query_param(target, "subdir"));
        std::string name = sanitize_filename(query_param(target, "name"));
        if (dest == "auto" || dest.empty()) {
            dest = auto_dest_for_filename(name);
        }
        if (name.empty() ||
            (dest != "books" && dest != "audiobooks" && dest != "fonts" &&
             dest != "dict" && dest != "wallpapers")) {
            send_response(fd, 400, "Bad Request", "text/plain", "Unsupported file type or destination");
            return;
        }

        uint64_t cl_u64 = 0;
        const bool cl_ok = parse_content_length(headers, cl_u64, /*allow_empty=*/false);
        if (!cl_ok || cl_u64 == 0 || cl_u64 > 64ULL * 1024ULL * 1024ULL) {
            send_response(fd, 413, "Payload Too Large", "text/plain", "Invalid size");
            return;
        }
        const size_t content_len = static_cast<size_t>(cl_u64);

        std::error_code ec;
        std::string dir = sd_root_ + "/" + dest + (subdir.empty() ? "" : ("/" + subdir));
        fs::create_directories(dir, ec);
        std::string dst_path = dir + "/" + name;
        std::string part_path = dst_path + ".part";

        {
            timeval upload_tv{10, 0};
            ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &upload_tv, sizeof(upload_tv));
            std::FILE* out = std::fopen(part_path.c_str(), "wb");
            if (!out) {
                send_response(fd, 500, "Internal Server Error", "text/plain", "Cannot write file");
                return;
            }
            (void)std::setvbuf(out, nullptr, _IOFBF, 16384);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
            const bool ok_body = read_body_with_deadline(
                fd, buf, content_len, deadline, body_head,
                [&](const char* p, size_t n) {
                    return n == 0 || std::fwrite(p, 1, n, out) == n;
                },
                &running_);
            const bool flush_ok = ok_body && (std::fflush(out) == 0);
            const bool close_ok = (std::fclose(out) == 0);
            if (!flush_ok || !close_ok) {
                fs::remove(part_path, ec);
                send_response(fd, 400, "Bad Request", "text/plain", "Incomplete upload");
                return;
            }
        }

        // Verify file suitability for Avocado OS before committing!
        std::string note;
        if (!validate_file_suitability(dest, name, part_path, note)) {
            fs::remove(part_path, ec);
            send_response(fd, 422, "Unprocessable Entity", "text/plain", note);
            return;
        }

        if (!atomic_replace_file(part_path, dst_path)) {
            fs::remove(part_path, ec);
            send_response(fd, 500, "Internal Server Error", "text/plain", "Failed to save file");
            return;
        }
        uploads_.fetch_add(1);
        {
            std::lock_guard<std::mutex> lk(last_mu_);
            last_file_ = dst_path;
        }
        {
            std::lock_guard<std::mutex> flk(folders_mu_);
            folder_cache_.erase(dest);
        }
        if (on_upload_) on_upload_(dest, dst_path);
        if (on_fs_changed_) on_fs_changed_();
        send_response(fd, 200, "OK", "text/plain", note);
        return;
    }

    if (method == "POST" && target.rfind("/api/ota", 0) == 0) {
        constexpr uint64_t kMaxOtaBytes = 5ULL * 1024ULL * 1024ULL;  // Matches 16m.csv ota_0 / ota_1
        uint64_t cl_u64 = 0;
        const bool cl_ok = parse_content_length(headers, cl_u64, /*allow_empty=*/false);
        if (!cl_ok || cl_u64 < 64ULL || cl_u64 > kMaxOtaBytes) {
            send_response(fd, 413, "Payload Too Large", "text/plain",
                          "Firmware image must be between 64 B and 5 MB");
            return;
        }
        const size_t content_len = static_cast<size_t>(cl_u64);
        std::error_code ec;
        std::string ota_dir = sd_root_ + "/metalio/e-ink/temp";
        fs::create_directories(ota_dir, ec);
        std::string part_path = ota_dir + "/ota_update.bin.part";
        std::string dst_path = ota_dir + "/ota_update.bin";
        uint8_t first_byte = 0;
        bool got_first = false;
        {
            timeval upload_tv{30, 0};
            ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &upload_tv, sizeof(upload_tv));
            std::FILE* out = std::fopen(part_path.c_str(), "wb");
            if (!out) {
                send_response(fd, 500, "Internal Server Error", "text/plain", "Cannot write OTA staging file");
                return;
            }
            (void)std::setvbuf(out, nullptr, _IOFBF, 16384);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
            const bool ok_body = read_body_with_deadline(
                fd, buf, content_len, deadline, body_head,
                [&](const char* p, size_t n) {
                    if (!got_first && n > 0) {
                        first_byte = static_cast<uint8_t>(p[0]);
                        got_first = true;
                    }
                    return n == 0 || std::fwrite(p, 1, n, out) == n;
                },
                &running_);
            const bool flush_ok = ok_body && (std::fflush(out) == 0);
            const bool close_ok = (std::fclose(out) == 0);
            if (!flush_ok || !close_ok) {
                fs::remove(part_path, ec);
                send_response(fd, 400, "Bad Request", "text/plain", "Incomplete firmware upload");
                return;
            }
        }
        // ESP32 firmware image header magic byte MUST be 0xE9
        if (!got_first || first_byte != 0xE9) {
            fs::remove(part_path, ec);
            send_response(fd, 422, "Unprocessable Entity", "text/plain",
                          "Invalid ESP32 firmware image (missing 0xE9 header magic)");
            return;
        }
        {
            std::string expect_sha = lower_ascii(header_value(headers, "x-avocado-sha256"));
            if (expect_sha.empty()) expect_sha = lower_ascii(query_param(target, "sha256"));
            if (!expect_sha.empty()) {
                const std::string got_sha = is_valid_sha256_hex(expect_sha) ? sha256_file(part_path) : std::string();
                if (got_sha.empty() || !ct_equal_hex(got_sha, expect_sha)) {
                    fs::remove(part_path, ec);
                    send_response(fd, 422, "Unprocessable Entity", "text/plain",
                                  "Firmware SHA-256 verification failed");
                    return;
                }
            }
        }
        if (!atomic_replace_file(part_path, dst_path)) {
            fs::remove(part_path, ec);
            send_response(fd, 500, "Internal Server Error", "text/plain", "Failed to stage firmware image");
            return;
        }
        std::string ota_msg = "Firmware verified (" + std::to_string(content_len / 1024u) +
                              " KB) and staged for OTA install.";
        if (on_ota_) {
            std::string cb_msg;
            if (!on_ota_(dst_path, cb_msg)) {
                fs::remove(dst_path, ec);
                send_response(fd, 422, "Unprocessable Entity", "text/plain",
                              cb_msg.empty() ? "OTA verification failed" : cb_msg);
                return;
            }
            if (!cb_msg.empty()) ota_msg = cb_msg;
        }
        send_response(fd, 200, "OK", "text/plain", ota_msg);
        return;
    }

    send_response(fd, 404, "Not Found", "text/plain", "not found");
}

}  // namespace avocado

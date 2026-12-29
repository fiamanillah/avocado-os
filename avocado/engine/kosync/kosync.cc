#include "avocado/engine/kosync/kosync.h"
#include "avocado/core/avocado_util.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace avocado {

namespace {

// Self-contained RFC 1321 MD5 (zero OpenSSL dependency; works identically on ESP32-S31 & Linux)
struct Md5Ctx {
    uint32_t s[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
    uint64_t total_len = 0;
    uint8_t buf[64]{};
    size_t buf_len = 0;

    static inline uint32_t rotl(uint32_t x, uint32_t n) { return (x << n) | (x >> (32 - n)); }

    void process_block(const uint8_t block[64]) {
        static const uint32_t k[64] = {
            0xd76aa478u,0xe8c7b756u,0x242070dbu,0xc1bdceeeu,0xf57c0fafu,0x4787c62au,0xa8304613u,0xfd469501u,
            0x698098d8u,0x8b44f7afu,0xffff5bb1u,0x895cd7beu,0x6b901122u,0xfd987193u,0xa679438eu,0x49b40821u,
            0xf61e2562u,0xc040b340u,0x265e5a51u,0xe9b6c7aau,0xd62f105du,0x02441453u,0xd8a1e681u,0xe7d3fbc8u,
            0x21e1cde6u,0xc33707d6u,0xf4d50d87u,0x455a14edu,0xa9e3e905u,0xfcefa3f8u,0x676f02d9u,0x8d2a4c8au,
            0xfffa3942u,0x8771f681u,0x6d9d6122u,0xfde5380cu,0xa4beea44u,0x4bdecfa9u,0xf6bb4b60u,0xbebfbc70u,
            0x289b7ec6u,0xeaa127fau,0xd4ef3085u,0x04881d05u,0xd9d4d039u,0xe6db99e5u,0x1fa27cf8u,0xc4ac5665u,
            0xf4292244u,0x432aff97u,0xab9423a7u,0xfc93a039u,0x655b59c3u,0x8f0ccc92u,0xffeff47du,0x85845dd1u,
            0x6fa87e4fu,0xfe2ce6e0u,0xa3014314u,0x4e0811a1u,0xf7537e82u,0xbd3af235u,0x2ad7d2bbu,0xeb86d391u
        };
        static const uint32_t r[64] = {
            7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
            5, 9,14,20,5, 9,14,20,5, 9,14,20,5, 9,14,20,
            4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
            6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21
        };

        uint32_t m[16];
        for (int i = 0; i < 16; ++i) {
            m[i] = static_cast<uint32_t>(block[i * 4]) |
                   (static_cast<uint32_t>(block[i * 4 + 1]) << 8) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 16) |
                   (static_cast<uint32_t>(block[i * 4 + 3]) << 24);
        }
        uint32_t a = s[0], b = s[1], c = s[2], d = s[3];
        for (uint32_t i = 0; i < 64; ++i) {
            uint32_t f = 0, g = 0;
            if (i < 16) { f = (b & c) | ((~b) & d); g = i; }
            else if (i < 32) { f = (d & b) | ((~d) & c); g = (5 * i + 1) % 16; }
            else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) % 16; }
            else { f = c ^ (b | (~d)); g = (7 * i) % 16; }
            uint32_t tmp = d;
            d = c;
            c = b;
            b = b + rotl(a + f + k[i] + m[g], r[i]);
            a = tmp;
        }
        s[0] += a; s[1] += b; s[2] += c; s[3] += d;
    }

    void update(const uint8_t* data, size_t len) {
        total_len += len;
        size_t i = 0;
        if (buf_len > 0) {
            while (i < len && buf_len < 64) buf[buf_len++] = data[i++];
            if (buf_len == 64) { process_block(buf); buf_len = 0; }
        }
        while (i + 64 <= len) { process_block(data + i); i += 64; }
        while (i < len) buf[buf_len++] = data[i++];
    }

    std::string final_hex() {
        uint64_t bit_len = total_len * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t zero = 0;
        while (buf_len != 56) update(&zero, 1);
        uint8_t len_b[8];
        for (int i = 0; i < 8; ++i) len_b[i] = static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFF);
        update(len_b, 8);

        char hex[33];
        for (int i = 0; i < 4; ++i) {
            std::snprintf(hex + i * 8, 9, "%02x%02x%02x%02x",
                          static_cast<unsigned>(s[i] & 0xFFu),
                          static_cast<unsigned>((s[i] >> 8) & 0xFFu),
                          static_cast<unsigned>((s[i] >> 16) & 0xFFu),
                          static_cast<unsigned>((s[i] >> 24) & 0xFFu));
        }
        return std::string(hex, 32);
    }
};

std::string strip_trailing_slash(std::string url) {
    while (!url.empty() && url.back() == '/') url.pop_back();
    return url;
}

bool is_valid_http_url(const std::string& url) {
    return url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0;
}

std::string strip_crlf(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c != '\r' && c != '\n') out.push_back(c);
    }
    return out;
}

}  // namespace

bool KoSyncClient::verify_auth(Hal& hal, const std::string& server_url,
                               const std::string& user, const std::string& pass,
                               std::string* err_out) {
    if (!is_valid_http_url(server_url)) {
        if (err_out) *err_out = "Server URL must start with http:// or https://";
        return false;
    }
    if (user.empty() || pass.empty()) {
        if (err_out) *err_out = "Username and password required";
        return false;
    }
    const std::string clean_user = strip_crlf(user);
    if (clean_user.empty()) {
        if (err_out) *err_out = "Username and password required";
        return false;
    }
    std::string url = strip_trailing_slash(server_url) + "/users/auth";
    std::vector<std::string> headers = {
        "Accept: application/vnd.koreader.v1+json",
        "x-auth-user: " + clean_user,
        "x-auth-key: " + md5_string(pass),
    };
    auto res = hal.http_request("GET", url, headers, "");
    if (res.status_code >= 200 && res.status_code < 300) return true;
    if (err_out) {
        if (!res.error.empty()) *err_out = res.error;
        else if (res.status_code == 401 || res.status_code == 403) *err_out = "Invalid username or password";
        else *err_out = "HTTP " + std::to_string(res.status_code);
    }
    return false;
}

std::string KoSyncClient::md5_hex(const uint8_t* data, size_t len) {
    Md5Ctx ctx;
    if (data && len > 0) ctx.update(data, len);
    return ctx.final_hex();
}

std::string KoSyncClient::md5_string(const std::string& s) {
    return md5_hex(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

std::string KoSyncClient::document_filename_md5(const std::string& file_path) {
    return md5_string(fs::path(file_path).filename().string());
}

std::string KoSyncClient::document_partial_md5(const std::string& file_path) {
    FILE* fp = std::fopen(file_path.c_str(), "rb");
    if (!fp) return "";
    Md5Ctx ctx;
    uint8_t chunk[1024];
    constexpr size_t kStep = 1024;
    for (int i = -1; i <= 10; ++i) {
        size_t off = (i < 0) ? 0u : (kStep << (2 * i));
        if (std::fseek(fp, static_cast<long>(off), SEEK_SET) != 0) break;
        size_t got = std::fread(chunk, 1, kStep, fp);
        if (got == 0) break;
        ctx.update(chunk, got);
    }
    std::fclose(fp);
    return ctx.final_hex();
}

bool KoSyncClient::push_progress(Hal& hal, const std::string& server_url,
                                 const std::string& user, const std::string& pass,
                                 const KoSyncProgress& prog, std::string* err_out) {
    if (!is_valid_http_url(server_url)) {
        if (err_out) *err_out = "Server URL must start with http:// or https://";
        return false;
    }
    std::string clean_user = strip_crlf(user);
    if (clean_user.empty() || pass.empty() || prog.document_hash.empty()) {
        if (err_out) *err_out = "KoSync credentials or document hash missing";
        return false;
    }
    std::string url = strip_trailing_slash(server_url) + "/syncs/progress";
    std::vector<std::string> headers = {
        "Content-Type: application/json",
        "Accept: application/vnd.koreader.v1+json",
        "x-auth-user: " + clean_user,
        "x-auth-key: " + md5_string(pass),
    };
    const float safe_pct = std::isfinite(prog.percentage) ? prog.percentage : 0.0f;
    char pct_buf[32];
    std::snprintf(pct_buf, sizeof(pct_buf), "%.4f", safe_pct);
    std::string payload = "{\"document\":\"" + json_escape(prog.document_hash) +
                          "\",\"progress\":\"" + json_escape(prog.progress_xpath) +
                          "\",\"percentage\":" + pct_buf +
                          ",\"device\":\"" + json_escape(prog.device) +
                          "\",\"device_id\":\"avocado-s31\"}";

    auto res = hal.http_request("PUT", url, headers, payload);
    if (res.status_code >= 200 && res.status_code < 300) return true;
    if (err_out) {
        *err_out = !res.error.empty() ? res.error
                                      : ("HTTP " + std::to_string(res.status_code));
    }
    return false;
}

bool KoSyncClient::pull_progress(Hal& hal, const std::string& server_url,
                                 const std::string& user, const std::string& pass,
                                 const std::string& doc_hash, KoSyncProgress& out,
                                 std::string* err_out) {
    if (!is_valid_http_url(server_url)) {
        if (err_out) *err_out = "Server URL must start with http:// or https://";
        return false;
    }
    std::string clean_user = strip_crlf(user);
    if (clean_user.empty() || pass.empty() || doc_hash.empty()) {
        if (err_out) *err_out = "KoSync credentials or document hash missing";
        return false;
    }
    std::string url = strip_trailing_slash(server_url) + "/syncs/progress/" + url_encode(doc_hash);
    std::vector<std::string> headers = {
        "Accept: application/vnd.koreader.v1+json",
        "x-auth-user: " + clean_user,
        "x-auth-key: " + md5_string(pass),
    };
    auto res = hal.http_request("GET", url, headers, "");
    if (res.status_code < 200 || res.status_code >= 300) {
        if (err_out) {
            *err_out = !res.error.empty() ? res.error
                                          : ("HTTP " + std::to_string(res.status_code));
        }
        return false;
    }

    out = KoSyncProgress{};
    out.device.clear();
    out.document_hash = doc_hash;
    const bool has_pct = json_extract_float(res.body, "percentage", out.percentage);
    if (!std::isfinite(out.percentage)) out.percentage = 0.0f;
    const bool has_prog = json_extract_str(res.body, "progress", out.progress_xpath);
    if (!has_pct && !has_prog) {
        if (err_out) *err_out = "Invalid KoSync response";
        return false;
    }
    json_extract_str(res.body, "device", out.device);
    uint64_t ts = 0;
    if (json_extract_u64(res.body, "timestamp", ts)) {
        out.timestamp = static_cast<int64_t>(ts);
    }
    return true;
}

}  // namespace avocado

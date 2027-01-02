#pragma once

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

namespace avocado {

class StrBuf {
public:
    StrBuf& add(std::string_view v) { s_.append(v.data(), v.size()); return *this; }
    StrBuf& ch(char c) { s_.push_back(c); return *this; }
    StrBuf& fmt(const char* f, ...) __attribute__((format(printf, 2, 3)));
    const std::string& str() const { return s_; }
    std::string take() { return std::move(s_); }
private:
    std::string s_;
};

bool read_file_str(const std::string& path, std::string& out, size_t max_bytes = 64u * 1024u * 1024u);
bool write_file_str(const std::string& path, std::string_view data, bool append = false);

template <typename Fn>
inline void for_each_line(std::string_view text, Fn&& fn) {
    std::string line;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        const size_t len = (nl == std::string_view::npos) ? (text.size() - pos) : (nl - pos);
        line.assign(text.data() + pos, len);
        pos = (nl == std::string_view::npos) ? text.size() : (nl + 1u);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        fn(line);
    }
}

inline uint64_t fnv1a_64(std::string_view s, uint64_t seed = 14695981039346656037ULL) {
    uint64_t h = seed;
    for (unsigned char c : s) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

inline std::string fnv1a_64_hex(std::string_view s) {
    char buf[20];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(fnv1a_64(s)));
    return buf;
}

std::string lower_ext(const std::string& path);
std::string lower_ascii(std::string_view s);
std::string json_escape(std::string_view s);
void append_utf8_cp(std::string& out, uint32_t cp);

// Parse a JSON string starting at json[q_start] == '"', advancing pos past closing '"'.
bool json_read_string_at(const std::string& json, size_t q_start, std::string& out, size_t* end_pos = nullptr);

// Skip a JSON double-quoted string starting at `open_quote` without heap allocations.
bool json_skip_string_at(std::string_view json, size_t open_quote, size_t* end_pos = nullptr);
bool json_key_equals(std::string_view json, size_t open_quote, size_t close_quote_after, const char* key);

// Find a top-level key inside a JSON object string (skips string values and nested {} / []).
// Returns index of the ':' value start (first non-whitespace char after ':'), or npos.
size_t json_find_key_value(const std::string& json, const char* key, size_t start = 0);

// Single-pass O(N) top-level key/value iterator for JSON objects (`fn(key_sv, val_sv)`).
template <typename Fn>
inline void json_for_each_kv(std::string_view json, Fn&& fn) {
    size_t i = 0;
    while (i < json.size() && json[i] != '{') ++i;
    if (i >= json.size()) return;
    ++i;
    auto skip_ws = [&]() {
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
    };
    while (i < json.size()) {
        skip_ws();
        if (i >= json.size() || json[i] == '}') break;
        if (json[i] == ',') { ++i; continue; }
        if (json[i] != '"') break;
        size_t key_end = i;
        if (!json_skip_string_at(json, i, &key_end)) break;
        std::string_view key_sv = json.substr(i + 1, key_end - i - 2);
        std::string key_unesc;
        if (key_sv.find('\\') != std::string_view::npos) {
            if (!json_read_string_at(std::string(json.substr(i, key_end - i)), 0, key_unesc)) break;
            key_sv = key_unesc;
        }
        i = key_end;
        skip_ws();
        if (i >= json.size() || json[i] != ':') break;
        ++i;
        skip_ws();
        if (i >= json.size()) break;
        const size_t val_start = i;
        if (json[i] == '"') {
            size_t ve = i;
            if (!json_skip_string_at(json, i, &ve)) break;
            i = ve;
        } else if (json[i] == '{' || json[i] == '[') {
            int depth = 0;
            while (i < json.size()) {
                if (json[i] == '"') {
                    size_t se = i;
                    if (!json_skip_string_at(json, i, &se)) return;
                    i = se;
                    continue;
                }
                if (json[i] == '{' || json[i] == '[') ++depth;
                else if (json[i] == '}' || json[i] == ']') {
                    --depth;
                    if (depth == 0) { ++i; break; }
                }
                ++i;
            }
        } else {
            while (i < json.size() && json[i] != ',' && json[i] != '}' &&
                   json[i] != ' ' && json[i] != '\t' && json[i] != '\r' && json[i] != '\n') {
                ++i;
            }
        }
        fn(key_sv, json.substr(val_start, i - val_start));
    }
}

bool json_decode_sv_str(std::string_view val, std::string& out);
bool json_decode_sv_int(std::string_view val, int& out);
bool json_decode_sv_u64(std::string_view val, uint64_t& out);
bool json_extract_str(const std::string& json, const char* key, std::string& out);
bool json_extract_int(const std::string& json, const char* key, int& out);
bool json_extract_u64(const std::string& json, const char* key, uint64_t& out);
bool json_extract_float(const std::string& json, const char* key, float& out);

std::string url_decode(std::string_view s, bool plus_as_space = true);
std::string url_encode(std::string_view s);

// Extract a mount-independent relative key for books/audiobooks so identical filenames
// in different subfolders never collide while root-level files keep their legacy hash.
std::string media_rel_key(std::string_view full_path);

inline std::string strip_trailing_cr(std::string s) {
    if (!s.empty() && s.back() == '\r') s.pop_back();
    return s;
}

struct Sha256Hasher {
    uint32_t st[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                      0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    uint8_t blk[64] = {};
    size_t blk_fill = 0;
    uint64_t total_len = 0;

    static void transform(uint32_t s[8], const uint8_t b[64]);
    void update(const uint8_t* p, size_t len);
    std::string hex_digest();
};

std::string sha256_bytes(const void* data, size_t len);
std::string sha256_file(const std::string& path);

inline bool is_https_url(std::string_view url) {
    if (url.size() < 9) return false;
    const std::string_view p = url.substr(0, 8);
    return (p[0] == 'h' || p[0] == 'H') && (p[1] == 't' || p[1] == 'T') &&
           (p[2] == 't' || p[2] == 'T') && (p[3] == 'p' || p[3] == 'P') &&
           (p[4] == 's' || p[4] == 'S') && p[5] == ':' && p[6] == '/' && p[7] == '/';
}

inline bool is_http_or_https_url(std::string_view url) {
    return is_https_url(url) || url.rfind("http://", 0) == 0 || url.rfind("HTTP://", 0) == 0;
}

inline bool should_block_https_downgrade(std::string_view orig_url, std::string_view next_url) {
    return is_https_url(orig_url) && !is_https_url(next_url);
}

inline bool is_valid_sha256_hex(std::string_view s) {
    if (s.size() != 64) return false;
    for (unsigned char c : s) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!ok) return false;
    }
    return true;
}

inline bool ct_equal_hex(std::string_view a, std::string_view b) {
    if (a.size() != b.size() || a.empty()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        unsigned char ca = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(a[i])));
        unsigned char cb = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(b[i])));
        diff |= static_cast<unsigned char>(ca ^ cb);
    }
    return diff == 0;
}

// Iterate top-level JSON objects starting at `start_pos` (typically right after '['), respecting strings & nesting.
template <typename Fn>
inline void json_for_each_object(const std::string& json, size_t start_pos, Fn&& fn) {
    size_t pos = start_pos;
    while (pos < json.size()) {
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' ||
                                     json[pos] == '\n' || json[pos] == ',')) {
            ++pos;
        }
        if (pos >= json.size() || json[pos] == ']') break;
        if (json[pos] != '{') {
            if (json[pos] == '"') {
                size_t after = pos;
                if (!json_skip_string_at(json, pos, &after)) break;
                pos = after;
            } else {
                ++pos;
            }
            continue;
        }
        const size_t ob = pos;
        int depth = 0;
        size_t cb = std::string::npos;
        for (size_t i = ob; i < json.size(); ++i) {
            if (json[i] == '"') {
                size_t after = i;
                if (!json_skip_string_at(json, i, &after)) break;
                i = after - 1;
            } else if (json[i] == '{') {
                ++depth;
            } else if (json[i] == '}') {
                --depth;
                if (depth == 0) {
                    cb = i;
                    break;
                }
            }
        }
        if (cb == std::string::npos) break;
        fn(std::string_view(json).substr(ob, cb - ob + 1));
        pos = cb + 1;
    }
}

std::string http_url_origin_host(std::string_view url);

inline bool should_strip_headers_on_redirect(std::string_view orig_host, std::string_view next_url) {
    if (orig_host.empty()) return true;
    return http_url_origin_host(next_url) != orig_host;
}

bool is_sensitive_http_header(std::string_view hdr_name);

enum class BtUartEventKind : uint8_t {
    None = 0,
    DeviceFound,
    ModeError,
    Mode2Ready,
    ModeNonTx,
    InqStart,
    InqComplete,
    Disconnected,
    ConnectFailed,
    Connected,
};

struct BtUartEvent {
    BtUartEventKind kind = BtUartEventKind::None;
    std::string addr;
    std::string name;
};

BtUartEvent parse_bt_uart_line(std::string_view line);

bool extract_github_ota_release(const std::string& json,
                                std::string& out_tag,
                                std::string& out_dl_url);

}  // namespace avocado

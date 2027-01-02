#include "avocado/core/avocado_util.h"

#if defined(ESP_PLATFORM)
#include <sha/sha_core.h>
#endif

namespace avocado {

StrBuf& StrBuf::fmt(const char* f, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, f);
    const int n = std::vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    if (n <= 0) return *this;
    if (static_cast<size_t>(n) < sizeof(buf)) {
        s_.append(buf, static_cast<size_t>(n));
    } else {
        std::string tmp(static_cast<size_t>(n) + 1u, '\0');
        va_start(ap, f);
        std::vsnprintf(tmp.data(), tmp.size(), f, ap);
        va_end(ap);
        s_.append(tmp.data(), static_cast<size_t>(n));
    }
    return *this;
}

bool read_file_str(const std::string& path, std::string& out, size_t max_bytes) {
    out.clear();
    std::FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;
    char io[4096];
    for (;;) {
        const size_t n = std::fread(io, 1, sizeof(io), fp);
        if (n > 0) {
            if (out.size() + n > max_bytes) {
                std::fclose(fp);
                out.clear();
                return false;
            }
            out.append(io, n);
        }
        if (n < sizeof(io)) {
            const bool ok = !std::ferror(fp);
            std::fclose(fp);
            return ok;
        }
    }
}

bool write_file_str(const std::string& path, std::string_view data, bool append) {
    std::FILE* fp = std::fopen(path.c_str(), append ? "ab" : "wb");
    if (!fp) return false;
    const size_t wr = data.empty() ? 0u : std::fwrite(data.data(), 1, data.size(), fp);
    const bool ok = (wr == data.size()) && (std::fflush(fp) == 0);
    return (std::fclose(fp) == 0) && ok;
}

std::string lower_ext(const std::string& path) {
    auto dot = path.find_last_of('.');
    if (dot == std::string::npos) return "";
    std::string ext = path.substr(dot);
    for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return ext;
}

std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return out;
}

std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c == '\t') {
            out += "\\t";
        } else if (c == '\b') {
            out += "\\b";
        } else if (c == '\f') {
            out += "\\f";
        } else if (c < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
            out += buf;
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

void append_utf8_cp(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool json_read_string_at(const std::string& json, size_t q_start, std::string& out, size_t* end_pos) {
    if (q_start >= json.size() || json[q_start] != '"') return false;
    std::string val;
    for (size_t i = q_start + 1; i < json.size(); ++i) {
        char c = json[i];
        if (c == '\\' && i + 1 < json.size()) {
            char n = json[++i];
            switch (n) {
                case 'n': val.push_back('\n'); break;
                case 'r': val.push_back('\r'); break;
                case 't': val.push_back('\t'); break;
                case 'b': val.push_back('\b'); break;
                case 'f': val.push_back('\f'); break;
                case '"': val.push_back('"'); break;
                case '\\': val.push_back('\\'); break;
                case '/': val.push_back('/'); break;
                case 'u': {
                    if (i + 4 < json.size()) {
                        uint32_t cp = 0;
                        bool ok = true;
                        for (int k = 1; k <= 4; ++k) {
                            char h = json[i + k];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= static_cast<uint32_t>(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(h - 'A' + 10);
                            else { ok = false; break; }
                        }
                        if (ok) {
                            i += 4;
                            if (cp != 0) append_utf8_cp(val, cp);
                            break;
                        }
                    }
                    val.push_back('u');
                    break;
                }
                default: val.push_back(n); break;
            }
        } else if (c == '"') {
            out = std::move(val);
            if (end_pos) *end_pos = i + 1;
            return true;
        } else {
            val.push_back(c);
        }
    }
    return false;
}

bool json_skip_string_at(std::string_view json, size_t open_quote, size_t* end_pos) {
    if (open_quote >= json.size() || json[open_quote] != '"') return false;
    for (size_t i = open_quote + 1; i < json.size(); ++i) {
        const char c = json[i];
        if (c == '\\') {
            if (i + 1 >= json.size()) return false;
            ++i;
            continue;
        }
        if (c == '"') {
            if (end_pos) *end_pos = i + 1;
            return true;
        }
    }
    return false;
}

bool json_key_equals(std::string_view json, size_t open_quote, size_t close_quote_after, const char* key) {
    if (close_quote_after < open_quote + 2) return false;
    const std::string_view inner = json.substr(open_quote + 1, close_quote_after - open_quote - 2);
    if (inner.find('\\') == std::string_view::npos) return inner == key;
    std::string decoded;
    return json_read_string_at(std::string(json.substr(open_quote, close_quote_after - open_quote)), 0, decoded) &&
           decoded == key;
}

size_t json_find_key_value(const std::string& json, const char* key, size_t start) {
    if (!key || !*key) return std::string::npos;
    int depth = 0;
    size_t i = start;
    while (i < json.size() && json[i] != '{') ++i;
    if (i >= json.size()) return std::string::npos;
    for (; i < json.size(); ++i) {
        char c = json[i];
        if (c == '"') {
            size_t after = i;
            if (!json_skip_string_at(json, i, &after)) return std::string::npos;
            if (depth == 1) {
                size_t j = after;
                while (j < json.size() && (json[j] == ' ' || json[j] == '\t' || json[j] == '\r' || json[j] == '\n')) ++j;
                if (j < json.size() && json[j] == ':') {
                    if (json_key_equals(json, i, after, key)) {
                        size_t v = j + 1;
                        while (v < json.size() && (json[v] == ' ' || json[v] == '\t' || json[v] == '\r' || json[v] == '\n')) ++v;
                        return v;
                    }
                }
            }
            i = after - 1;
        } else if (c == '{' || c == '[') {
            ++depth;
        } else if (c == '}' || c == ']') {
            --depth;
            if (depth <= 0) break;
        }
    }
    return std::string::npos;
}

bool json_decode_sv_str(std::string_view val, std::string& out) {
    if (val.size() < 2 || val.front() != '"' || val.back() != '"') return false;
    if (val.find('\\') == std::string_view::npos) {
        out.assign(val.data() + 1, val.size() - 2);
        return true;
    }
    return json_read_string_at(std::string(val), 0, out);
}

bool json_decode_sv_int(std::string_view val, int& out) {
    if (val == "true") { out = 1; return true; }
    if (val == "false") { out = 0; return true; }
    if (val.empty() || val.size() > 24) return false;
    char buf[32];
    std::memcpy(buf, val.data(), val.size());
    buf[val.size()] = '\0';
    char* end = nullptr;
    errno = 0;
    long long n = std::strtoll(buf, &end, 10);
    if (end == buf || errno == ERANGE || n < INT_MIN || n > INT_MAX) return false;
    out = static_cast<int>(n);
    return true;
}

bool json_decode_sv_u64(std::string_view val, uint64_t& out) {
    if (val.empty() || val.size() > 24 || val.front() == '-') return false;
    char buf[32];
    std::memcpy(buf, val.data(), val.size());
    buf[val.size()] = '\0';
    char* end = nullptr;
    errno = 0;
    unsigned long long n = std::strtoull(buf, &end, 10);
    if (end == buf || errno == ERANGE) return false;
    out = static_cast<uint64_t>(n);
    return true;
}

bool json_extract_str(const std::string& json, const char* key, std::string& out) {
    size_t v = json_find_key_value(json, key);
    if (v == std::string::npos || v >= json.size() || json[v] != '"') return false;
    return json_read_string_at(json, v, out);
}

bool json_extract_int(const std::string& json, const char* key, int& out) {
    size_t v = json_find_key_value(json, key);
    if (v == std::string::npos || v >= json.size()) return false;
    if (json.compare(v, 4, "true") == 0) { out = 1; return true; }
    if (json.compare(v, 5, "false") == 0) { out = 0; return true; }
    char* end = nullptr;
    errno = 0;
    long long n = std::strtoll(json.c_str() + v, &end, 10);
    if (end == json.c_str() + v || errno == ERANGE || n < INT_MIN || n > INT_MAX) return false;
    out = static_cast<int>(n);
    return true;
}

bool json_extract_u64(const std::string& json, const char* key, uint64_t& out) {
    size_t v = json_find_key_value(json, key);
    if (v == std::string::npos || v >= json.size() || json[v] == '-') return false;
    char* end = nullptr;
    errno = 0;
    unsigned long long n = std::strtoull(json.c_str() + v, &end, 10);
    if (end == json.c_str() + v || errno == ERANGE) return false;
    out = static_cast<uint64_t>(n);
    return true;
}

bool json_extract_float(const std::string& json, const char* key, float& out) {
    size_t v = json_find_key_value(json, key);
    if (v == std::string::npos || v >= json.size()) return false;
    char* end = nullptr;
    errno = 0;
    float n = std::strtof(json.c_str() + v, &end);
    if (end == json.c_str() + v || errno == ERANGE || !std::isfinite(n)) return false;
    out = n;
    return true;
}

std::string url_decode(std::string_view s, bool plus_as_space) {
    if (s.find('%') == std::string_view::npos && (!plus_as_space || s.find('+') == std::string_view::npos)) {
        return std::string(s);
    }
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (plus_as_space && s[i] == '+') {
            out.push_back(' ');
        } else if (s[i] == '%' && i + 2 < s.size() &&
                   std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
                   std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            auto hex_val = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                return c - 'A' + 10;
            };
            int val = (hex_val(s[i + 1]) << 4) | hex_val(s[i + 2]);
            if (val != 0) out.push_back(static_cast<char>(val));
            i += 2;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::string url_encode(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                                (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                                c == '.' || c == '~';
        if (unreserved) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0xF]);
            out.push_back(kHex[c & 0xF]);
        }
    }
    return out;
}

std::string media_rel_key(std::string_view full_path) {
    std::string p(full_path);
    for (char& c : p) {
        if (c == '\\') c = '/';
    }
    static constexpr std::string_view kRootMarkers[] = {
        "/metalio/e-ink/books/", "/books/", "/audiobooks/", "/music/"
    };
    for (auto m : kRootMarkers) {
        size_t pos = p.find(m);
        if (pos != std::string::npos) {
            std::string rel = p.substr(pos + m.size());
            while (!rel.empty() && rel.front() == '/') rel.erase(rel.begin());
            while (rel.size() > 1 && rel.back() == '/') rel.pop_back();
            if (!rel.empty()) return rel;
        }
    }
    size_t sd = p.rfind("/sdcard/");
    if (sd != std::string::npos) {
        std::string rel = p.substr(sd + 8);
        while (!rel.empty() && rel.front() == '/') rel.erase(rel.begin());
        while (rel.size() > 1 && rel.back() == '/') rel.pop_back();
        if (!rel.empty()) return rel;
    }
    auto slash = p.rfind('/');
    return (slash == std::string::npos) ? p : p.substr(slash + 1);
}

void Sha256Hasher::transform(uint32_t s[8], const uint8_t b[64]) {
    static constexpr uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };
    auto rotr = [](uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); };
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(b[i * 4]) << 24) |
               (static_cast<uint32_t>(b[i * 4 + 1]) << 16) |
               (static_cast<uint32_t>(b[i * 4 + 2]) << 8) |
               static_cast<uint32_t>(b[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = s[0], b0 = s[1], c = s[2], d = s[3], e = s[4], f = s[5], g = s[6], h = s[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const uint32_t ch = (e & f) ^ ((~e) & g);
        const uint32_t t1 = h + S1 + ch + K[i] + w[i];
        const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const uint32_t maj = (a & b0) ^ (a & c) ^ (b0 & c);
        const uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b0; b0 = a; a = t1 + t2;
    }
    s[0] += a; s[1] += b0; s[2] += c; s[3] += d;
    s[4] += e; s[5] += f; s[6] += g; s[7] += h;
}

void Sha256Hasher::update(const uint8_t* p, size_t len) {
    total_len += len;
    size_t off = 0;
    if (blk_fill > 0) {
        size_t take = std::min<size_t>(64u - blk_fill, len);
        std::copy_n(p, take, blk + blk_fill);
        blk_fill += take;
        off += take;
        if (blk_fill == 64u) {
            transform(st, blk);
            blk_fill = 0;
        }
    }
    while (off + 64u <= len) {
        transform(st, p + off);
        off += 64u;
    }
    if (off < len) {
        blk_fill = len - off;
        std::copy_n(p + off, blk_fill, blk);
    }
}

std::string Sha256Hasher::hex_digest() {
    uint8_t tail[128] = {};
    if (blk_fill > 0) std::copy_n(blk, blk_fill, tail);
    tail[blk_fill] = 0x80u;
    const size_t pad_blocks = (blk_fill < 56u) ? 1u : 2u;
    const uint64_t bit_len = total_len * 8ull;
    for (int k = 0; k < 8; ++k) {
        tail[pad_blocks * 64u - 8u + k] = static_cast<uint8_t>((bit_len >> (56 - k * 8)) & 0xFFu);
    }
    transform(st, tail);
    if (pad_blocks == 2u) transform(st, tail + 64);
    char hex[65];
    for (int k = 0; k < 8; ++k) {
        std::snprintf(hex + k * 8, 9, "%08x", static_cast<unsigned>(st[k]));
    }
    return std::string(hex, 64);
}

std::string sha256_bytes(const void* data, size_t len) {
#if defined(ESP_PLATFORM)
    if (len > 0 && data) {
        uint8_t digest[32]{};
        esp_sha(SHA2_256, static_cast<const unsigned char*>(data), len, digest);
        char hex[65];
        for (int k = 0; k < 32; ++k) {
            std::snprintf(hex + k * 2, 3, "%02x", static_cast<unsigned>(digest[k]));
        }
        return std::string(hex, 64);
    }
#endif
    Sha256Hasher h;
    if (len > 0 && data) h.update(static_cast<const uint8_t*>(data), len);
    return h.hex_digest();
}

std::string sha256_file(const std::string& path) {
    std::FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return "";
    // Stream 4 KB chunks so large 3+ MB firmware OTAs verify without full-file heap buffering.
    Sha256Hasher h;
    char io[4096];
    bool read_err = false;
    for (;;) {
        const size_t n = std::fread(io, 1, sizeof(io), fp);
        if (n > 0) h.update(reinterpret_cast<const uint8_t*>(io), n);
        if (n < sizeof(io)) {
            read_err = (std::ferror(fp) != 0);
            break;
        }
    }
    std::fclose(fp);
    return read_err ? std::string() : h.hex_digest();
}

std::string http_url_origin_host(std::string_view url) {
    auto scheme = url.find("://");
    size_t start = (scheme == std::string_view::npos) ? 0 : scheme + 3;
    size_t end = url.find_first_of(":/?#", start);
    std::string_view sv = (end == std::string_view::npos) ? url.substr(start) : url.substr(start, end - start);
    return lower_ascii(sv);
}

bool is_sensitive_http_header(std::string_view hdr_name) {
    std::string low = lower_ascii(hdr_name);
    return low == "authorization" || low == "x-auth-key" || low == "x-auth-user" || low == "cookie";
}

BtUartEvent parse_bt_uart_line(std::string_view line) {
    BtUartEvent ev{};
    const size_t bt_pos = line.find("AT+BT:");
    if (bt_pos != std::string_view::npos && line.size() >= bt_pos + 18) {
        std::string addr(line.substr(bt_pos + 6, 12));
        bool valid_hex = true;
        for (char& ch : addr) {
            if (!std::isxdigit(static_cast<unsigned char>(ch))) {
                valid_hex = false;
                break;
            }
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        }
        if (valid_hex) {
            std::string name(line.substr(bt_pos + 18));
            while (!name.empty() && (name.front() == ' ' || name.front() == ',' || name.front() == ':')) {
                name.erase(name.begin());
            }
            if (name.empty()) name = addr;
            ev.kind = BtUartEventKind::DeviceFound;
            ev.addr = std::move(addr);
            ev.name = std::move(name);
            return ev;
        }
    }
    if (line.find("SET MODE ERR") != std::string_view::npos || line == "ERROR" || line == "FAIL") {
        ev.kind = BtUartEventKind::ModeError;
    } else if (line.find("SET MODE 2") != std::string_view::npos) {
        ev.kind = BtUartEventKind::Mode2Ready;
    } else if (line.find("SET MODE 1") != std::string_view::npos || line.find("SET MODE 3") != std::string_view::npos) {
        ev.kind = BtUartEventKind::ModeNonTx;
    } else if (line.find("INQUIRING START") != std::string_view::npos) {
        ev.kind = BtUartEventKind::InqStart;
    } else if (line.find("INQ COMPLETE") != std::string_view::npos || line.find("INQ END") != std::string_view::npos) {
        ev.kind = BtUartEventKind::InqComplete;
    } else if (line.find("DISCONNECT") != std::string_view::npos) {
        ev.kind = BtUartEventKind::Disconnected;
    } else if (line.find("CONNECT TIMEOUT") != std::string_view::npos ||
               line.find("CONNECT FAIL") != std::string_view::npos) {
        ev.kind = BtUartEventKind::ConnectFailed;
    } else if (line.find("CONNECT SUCCESS") != std::string_view::npos ||
               line.find("A2DP CONNECT") != std::string_view::npos ||
               (line.find("CONNECTED") != std::string_view::npos &&
                line.find("UNCONNECTED") == std::string_view::npos &&
                line.find("NOT CONNECTED") == std::string_view::npos)) {
        ev.kind = BtUartEventKind::Connected;
    }
    return ev;
}

bool extract_github_ota_release(const std::string& json,
                                std::string& out_tag,
                                std::string& out_dl_url) {
    out_tag.clear();
    out_dl_url.clear();
    json_extract_str(json, "tag_name", out_tag);
    const size_t ab = json_find_key_value(json, "assets");
    if (ab != std::string::npos && ab < json.size() && json[ab] == '[') {
        json_for_each_object(json, ab + 1, [&](std::string_view sv) {
            if (!out_dl_url.empty()) return;
            std::string aname, aurl;
            json_for_each_kv(sv, [&](std::string_view k, std::string_view v) {
                if (k == "name") json_decode_sv_str(v, aname);
                else if (k == "browser_download_url") json_decode_sv_str(v, aurl);
            });
            if (aname.rfind("avocado-app-", 0) == 0 && aname.size() > 4 &&
                aname.compare(aname.size() - 4, 4, ".bin") == 0 && is_https_url(aurl)) {
                out_dl_url = std::move(aurl);
            }
        });
    }
    return !out_tag.empty() && !out_dl_url.empty();
}

}  // namespace avocado

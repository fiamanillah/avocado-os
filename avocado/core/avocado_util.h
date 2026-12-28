#pragma once

#include <cctype>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace avocado {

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

inline std::string lower_ext(const std::string& path) {
    auto dot = path.find_last_of('.');
    if (dot == std::string::npos) return "";
    std::string ext = path.substr(dot);
    for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return ext;
}

inline std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

inline std::string json_escape(std::string_view s) {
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

inline void append_utf8_cp(std::string& out, uint32_t cp) {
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

// Parse a JSON string starting at json[q_start] == '"', advancing pos past closing '"'.
inline bool json_read_string_at(const std::string& json, size_t q_start, std::string& out, size_t* end_pos = nullptr) {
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

// Find a top-level key inside a JSON object string (skips string values and nested {} / []).
// Returns index of the ':' value start (first non-whitespace char after ':'), or npos.
inline size_t json_find_key_value(const std::string& json, const char* key, size_t start = 0) {
    if (!key || !*key) return std::string::npos;
    int depth = 0;
    size_t i = start;
    while (i < json.size() && json[i] != '{') ++i;
    if (i >= json.size()) return std::string::npos;
    for (; i < json.size(); ++i) {
        char c = json[i];
        if (c == '"') {
            std::string tok;
            size_t after = i;
            if (!json_read_string_at(json, i, tok, &after)) return std::string::npos;
            if (depth == 1) {
                size_t j = after;
                while (j < json.size() && (json[j] == ' ' || json[j] == '\t' || json[j] == '\r' || json[j] == '\n')) ++j;
                if (j < json.size() && json[j] == ':') {
                    if (tok == key) {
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

inline bool json_extract_str(const std::string& json, const char* key, std::string& out) {
    size_t v = json_find_key_value(json, key);
    if (v == std::string::npos || v >= json.size() || json[v] != '"') return false;
    return json_read_string_at(json, v, out);
}

inline bool json_extract_int(const std::string& json, const char* key, int& out) {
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

inline bool json_extract_u64(const std::string& json, const char* key, uint64_t& out) {
    size_t v = json_find_key_value(json, key);
    if (v == std::string::npos || v >= json.size() || json[v] == '-') return false;
    char* end = nullptr;
    errno = 0;
    unsigned long long n = std::strtoull(json.c_str() + v, &end, 10);
    if (end == json.c_str() + v || errno == ERANGE) return false;
    out = static_cast<uint64_t>(n);
    return true;
}

inline bool json_extract_float(const std::string& json, const char* key, float& out) {
    size_t v = json_find_key_value(json, key);
    if (v == std::string::npos || v >= json.size()) return false;
    char* end = nullptr;
    errno = 0;
    float n = std::strtof(json.c_str() + v, &end);
    if (end == json.c_str() + v || errno == ERANGE || !std::isfinite(n)) return false;
    out = n;
    return true;
}

inline std::string url_decode(std::string_view s) {
    if (s.find('%') == std::string_view::npos && s.find('+') == std::string_view::npos) {
        return std::string(s);
    }
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') {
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

inline std::string url_encode(std::string_view s) {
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

// Extract a mount-independent relative key for books/audiobooks so identical filenames
// in different subfolders never collide while root-level files keep their legacy hash.
inline std::string media_rel_key(std::string_view full_path) {
    std::string p(full_path);
    for (char& c : p) {
        if (c == '\\') c = '/';
    }
    static constexpr std::string_view kMarkers[] = {
        "/metalio/e-ink/books/", "/books/", "/audiobooks/", "/music/", "/sdcard/"
    };
    for (auto m : kMarkers) {
        size_t pos = p.rfind(m);
        if (pos != std::string::npos) {
            std::string rel = p.substr(pos + m.size());
            while (!rel.empty() && rel.front() == '/') rel.erase(rel.begin());
            while (rel.size() > 1 && rel.back() == '/') rel.pop_back();
            if (!rel.empty()) return rel;
        }
    }
    auto slash = p.rfind('/');
    return (slash == std::string::npos) ? p : p.substr(slash + 1);
}

inline std::string strip_trailing_cr(std::string s) {
    if (!s.empty() && s.back() == '\r') s.pop_back();
    return s;
}

}  // namespace avocado

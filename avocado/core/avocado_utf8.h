#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace avocado::utf8 {

inline uint32_t decode_next(std::string_view s, size_t& pos) {
    if (pos >= s.size()) return 0;
    const uint8_t c0 = static_cast<uint8_t>(s[pos]);
    if (c0 < 0x80u) {
        pos += 1;
        return c0;
    }
    uint32_t cp = 0;
    int extra = 0;
    if ((c0 & 0xE0u) == 0xC0u) {
        cp = c0 & 0x1Fu;
        extra = 1;
    } else if ((c0 & 0xF0u) == 0xE0u) {
        cp = c0 & 0x0Fu;
        extra = 2;
    } else if ((c0 & 0xF8u) == 0xF0u) {
        cp = c0 & 0x07u;
        extra = 3;
    } else {
        pos += 1;
        return 0xFFFDu;
    }
    if (pos + static_cast<size_t>(extra) >= s.size()) {
        pos += 1;
        return 0xFFFDu;
    }
    pos += 1;
    for (int k = 0; k < extra; ++k) {
        const uint8_t cx = static_cast<uint8_t>(s[pos]);
        if ((cx & 0xC0u) != 0x80u) return 0xFFFDu;
        cp = (cp << 6) | (cx & 0x3Fu);
        pos += 1;
    }
    return cp;
}

inline bool is_arabic_cp(uint32_t cp) {
    return (cp >= 0x0600u && cp <= 0x06FFu) ||
           (cp >= 0x0750u && cp <= 0x077Fu) ||
           (cp >= 0x08A0u && cp <= 0x08FFu) ||
           (cp >= 0xFB50u && cp <= 0xFDFFu) ||
           (cp >= 0xFE70u && cp <= 0xFEFFu);
}

inline bool is_bengali_cp(uint32_t cp) {
    return cp >= 0x0980u && cp <= 0x09FFu;
}

inline bool is_complex_indic_cp(uint32_t cp) {
    return is_bengali_cp(cp) || is_arabic_cp(cp) ||
           (cp >= 0x0900u && cp <= 0x0D7Fu);
}

inline bool is_preshaped_script_cp(uint32_t cp) {
    return cp >= 0x1200u && cp <= 0x167Fu;
}

}  // namespace avocado::utf8

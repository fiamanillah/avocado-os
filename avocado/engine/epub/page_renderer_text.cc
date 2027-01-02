#include "avocado/core/avocado_utf8.h"
#include "avocado/engine/epub/page_renderer_internal.h"
#include "avocado/engine/epub/cover_cache.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace avocado::pr_internal {

bool is_pure_ascii_word(std::string_view s) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (c < 0x20 || c > 0x7E) return false;
    }
    return true;
}

uint16_t read_be16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t read_be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

// Header-only PNG (IHDR) & JPEG (SOF0..SOF15) dimension probe: zero pixel decoding during paginate()!
bool probe_image_dimensions(const std::vector<uint8_t>& bytes, int& out_w, int& out_h) {
    out_w = 0;
    out_h = 0;
    // PNG: 8-byte signature + 4-byte length + "IHDR" + 4-byte width + 4-byte height
    if (bytes.size() >= 24 &&
        bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G' &&
        bytes[4] == 0x0D && bytes[5] == 0x0A && bytes[6] == 0x1A && bytes[7] == 0x0A &&
        bytes[12] == 'I' && bytes[13] == 'H' && bytes[14] == 'D' && bytes[15] == 'R') {
        uint32_t w = read_be32(bytes.data() + 16);
        uint32_t h = read_be32(bytes.data() + 20);
        if (w > 0 && h > 0 && w <= 8192 && h <= 8192) {
            out_w = static_cast<int>(w);
            out_h = static_cast<int>(h);
            return true;
        }
        return false;
    }
    // JPEG: SOI (FF D8) followed by marker segments until SOF*
    if (bytes.size() >= 4 && bytes[0] == 0xFF && bytes[1] == 0xD8) {
        size_t pos = 2;
        while (pos + 1 < bytes.size()) {
            while (pos < bytes.size() && bytes[pos] != 0xFF) ++pos;
            while (pos < bytes.size() && bytes[pos] == 0xFF) ++pos;
            if (pos >= bytes.size()) break;
            uint8_t marker = bytes[pos++];
            if (marker == 0xD9 || marker == 0xDA) break;  // EOI or SOS
            if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;  // standalone
            if (pos + 2 > bytes.size()) break;
            uint16_t seg_len = read_be16(bytes.data() + pos);
            if (seg_len < 2 || pos + seg_len > bytes.size()) break;
            bool is_sof = (marker >= 0xC0 && marker <= 0xC3) ||
                          (marker >= 0xC5 && marker <= 0xC7) ||
                          (marker >= 0xC9 && marker <= 0xCB) ||
                          (marker >= 0xCD && marker <= 0xCF);
            if (is_sof && seg_len >= 7) {
                uint16_t h = read_be16(bytes.data() + pos + 3);
                uint16_t w = read_be16(bytes.data() + pos + 5);
                if (w > 0 && h > 0 && w <= 8192 && h <= 8192) {
                    out_w = static_cast<int>(w);
                    out_h = static_cast<int>(h);
                    return true;
                }
                return false;
            }
            pos += seg_len;
        }
    }
    return false;
}

uint32_t first_meaningful_cp(std::string_view word) {
    size_t i = 0;
    uint32_t first = 0;
    while (i < word.size()) {
        uint32_t cp = avocado::utf8::decode_next(word, i);
        if (first == 0) first = cp;
        if (cp > 0x7F && cp != 0x200C && cp != 0x200D) return cp;
    }
    return first;
}

// Splits a word token into contiguous same-script runs (Latin / Bengali / Arabic)
// so mixed tokens like "'কি", "বললো,-", "1971-এর", or "Allah(الله)" never jump baselines
// or drop glyphs across script boundaries.
void split_script_runs(std::string_view word, std::vector<ScriptRun>& runs) {
    runs.clear();
    if (word.empty()) return;

    // Fast path for non-mixed ASCII/Latin tokens (avoids multi-pass decode).
    bool pure_ascii_latin = true;
    for (unsigned char c : word) {
        if (c >= 0x80u) {
            pure_ascii_latin = false;
            break;
        }
    }
    if (pure_ascii_latin) {
        runs.push_back({word, ScriptKind::Latin});
        return;
    }

    // Determine dominant non-Latin script in the word for ZWJ/ZWNJ attachment
    ScriptKind dominant = ScriptKind::Latin;
    {
        size_t p = 0;
        while (p < word.size()) {
            uint32_t cp = avocado::utf8::decode_next(word, p);
            if (avocado::utf8::is_bengali_cp(cp)) { dominant = ScriptKind::Bengali; break; }
            if (avocado::utf8::is_arabic_cp(cp)) { dominant = ScriptKind::Arabic; break; }
            if (avocado::utf8::is_preshaped_script_cp(cp)) { dominant = ScriptKind::PreShaped; break; }
        }
    }

    size_t i = 0;
    size_t run_start = 0;
    ScriptKind cur_sc = ScriptKind::Latin;
    bool has_cur = false;

    while (i < word.size()) {
        size_t cp_pos = i;
        uint32_t cp = avocado::utf8::decode_next(word, i);
        ScriptKind sc = ScriptKind::Latin;
        if (avocado::utf8::is_bengali_cp(cp)) {
            sc = ScriptKind::Bengali;
        } else if (avocado::utf8::is_arabic_cp(cp)) {
            sc = ScriptKind::Arabic;
        } else if (avocado::utf8::is_preshaped_script_cp(cp)) {
            sc = ScriptKind::PreShaped;
        } else if (cp == 0x200C || cp == 0x200D) {
            // Keep ZWJ/ZWNJ inside the active Bengali/Arabic run
            sc = has_cur ? cur_sc : dominant;
        } else if (cp == 0x0964 || cp == 0x0965) {
            // Devanagari/Bengali danda (। ॥) stays with Bengali when present
            sc = (dominant == ScriptKind::Bengali) ? ScriptKind::Bengali : ScriptKind::Latin;
        } else {
            sc = ScriptKind::Latin;
        }

        if (!has_cur) {
            cur_sc = sc;
            run_start = cp_pos;
            has_cur = true;
        } else if (sc != cur_sc) {
            runs.push_back({word.substr(run_start, cp_pos - run_start), cur_sc});
            cur_sc = sc;
            run_start = cp_pos;
        }
    }
    if (has_cur && run_start < word.size()) {
        runs.push_back({word.substr(run_start), cur_sc});
    }
}

void split_words_into(std::string_view text, std::vector<std::string>& words) {
    words.clear();
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n')) ++i;
        if (i >= text.size()) break;
        size_t j = i;
        while (j < text.size() && text[j] != ' ' && text[j] != '\t' && text[j] != '\r' && text[j] != '\n') ++j;
        words.emplace_back(text.data() + i, j - i);
        i = j;
    }
}

std::vector<std::string> split_words(std::string_view text) {
    std::vector<std::string> words;
    split_words_into(text, words);
    return words;
}

void draw_hline(std::vector<uint8_t>& px, int w, int h, int x0, int x1, int y,
                uint8_t col, bool dither) {
    if (y < 0 || y >= h) return;
    x0 = std::clamp(x0, 0, w - 1);
    x1 = std::clamp(x1, 0, w - 1);
    uint8_t* row = &px[static_cast<size_t>(y) * static_cast<size_t>(w)];
    for (int x = x0; x <= x1; ++x) {
        if (!dither || ((x & 3) < 2)) row[x] = col;
    }
}

void draw_hline_dashed(std::vector<uint8_t>& px, int w, int h, int x0, int x1, int y,
                       uint8_t col, int period, int dash) {
    if (y < 0 || y >= h) return;
    x0 = std::clamp(x0, 0, w - 1);
    x1 = std::clamp(x1, 0, w - 1);
    uint8_t* row = &px[static_cast<size_t>(y) * static_cast<size_t>(w)];
    for (int x = x0; x <= x1; ++x) {
        if ((x % period) < dash) row[x] = col;
    }
}

void draw_rect_outline(std::vector<uint8_t>& px, int w, int h, int x0, int y0, int x1, int y1,
                       uint8_t col, int thickness) {
    for (int t = 0; t < thickness; ++t) {
        int ax0 = x0 + t, ay0 = y0 + t, ax1 = x1 - t, ay1 = y1 - t;
        if (ax0 >= ax1 || ay0 >= ay1) return;
        draw_hline(px, w, h, ax0, ax1, ay0, col, false);
        draw_hline(px, w, h, ax0, ax1, ay1, col, false);
        for (int y = std::max(0, ay0); y <= std::min(h - 1, ay1); ++y) {
            if (ax0 >= 0 && ax0 < w) px[static_cast<size_t>(y) * w + ax0] = col;
            if (ax1 >= 0 && ax1 < w) px[static_cast<size_t>(y) * w + ax1] = col;
        }
    }
}

bool decode_image_to_gray(const std::vector<uint8_t>& bytes, DecodedGrayImage& out,
                          int max_w, int max_h) {
    return CoverCache::decode_to_gray(bytes, out.gray, out.w, out.h, max_w, max_h, &out.full_res);
}


}  // namespace avocado::pr_internal

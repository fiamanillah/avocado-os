#include "avocado/ui/shaping_label.h"

#include "avocado/core/avocado_utf8.h"

#include <ft2build.h>
#include <freetype/freetype.h>
#include <hb-ft.h>
#include <hb.h>

#include <algorithm>
#include <cstring>
#include <list>
#include <unordered_map>

namespace avocado {

namespace {

bool decode_utf8(std::string_view s, size_t& pos, uint32_t& cp) {
    if (pos >= s.size()) return false;
    cp = avocado::utf8::decode_next(s, pos);
    return true;
}

enum class ScriptKind : uint8_t {
    Common = 0,
    Latin,
    Bengali,
    Arabic,
};

inline bool is_bengali_cp(uint32_t cp) { return avocado::utf8::is_bengali_cp(cp); }
inline bool is_arabic_cp(uint32_t cp) { return avocado::utf8::is_arabic_cp(cp); }
inline bool is_complex_cp(uint32_t cp) { return avocado::utf8::is_complex_indic_cp(cp); }

ScriptKind classify_cp(uint32_t cp) {
    if (is_bengali_cp(cp)) return ScriptKind::Bengali;
    if (is_arabic_cp(cp)) return ScriptKind::Arabic;
    // Only whitespace and zero-width joiners inherit the neighboring complex script.
    // ASCII/Latin digits & punctuation ('(', ')', '.', '-', '·', etc.) must stay Latin
    // so NotoSansBengali / NotoNaskhArabic never emit .notdef tofu boxes.
    if (cp == ' ' || cp == 0x200C || cp == 0x200D) return ScriptKind::Common;
    return ScriptKind::Latin;
}

struct FontSlot {
    std::string path;
    FontSlot* alias = nullptr;
    FT_Face face = nullptr;
    hb_font_t* hb = nullptr;
    int cur_px = 0;

    FontSlot* owner() { return alias ? alias : this; }

    void close() {
        if (!alias) {
            if (hb) {
                hb_font_destroy(hb);
                hb = nullptr;
            }
            if (face) {
                FT_Done_Face(face);
                face = nullptr;
            }
        } else {
            hb = nullptr;
            face = nullptr;
            alias = nullptr;
        }
        path.clear();
        cur_px = 0;
    }

    bool open(FT_Library lib, const std::string& p) {
        close();
        if (p.empty()) return false;
        if (FT_New_Face(lib, p.c_str(), 0, &face) != 0) {
            face = nullptr;
            return false;
        }
        path = p;
        return true;
    }

    void bind_alias(FontSlot* other, const std::string& p) {
        close();
        alias = other->owner();
        path = p;
    }

    bool set_px(int px) {
        FontSlot* o = owner();
        if (!o->face) return false;
        px = std::max(8, px);
        if (o->cur_px == px && o->hb) return true;
        FT_Set_Pixel_Sizes(o->face, 0, static_cast<FT_UInt>(px));
        if (!o->hb) {
            o->hb = hb_ft_font_create(o->face, nullptr);
            if (!o->hb) return false;
            hb_ft_font_set_load_flags(o->hb, FT_LOAD_NO_HINTING);
        } else {
            hb_ft_font_changed(o->hb);
        }
        o->cur_px = px;
        return true;
    }
};

struct ShapedGlyph {
    FontSlot* font = nullptr;
    uint32_t gid = 0;
    int32_t x_adv_266 = 0;
    int32_t x_off_266 = 0;
    int32_t y_off_266 = 0;
    uint32_t byte_end = 0;
    bool is_rtl = false;
};

struct ShapedRun {
    ScriptKind kind = ScriptKind::Latin;
    std::string text;
    size_t byte_offset = 0;
};

std::vector<ShapedRun> split_script_runs(const std::string& utf8) {
    struct CpSpan {
        size_t start;
        size_t len;
        ScriptKind kind;
    };
    std::vector<CpSpan> cps;
    size_t pos = 0;
    while (pos < utf8.size()) {
        size_t st = pos;
        uint32_t cp = 0;
        decode_utf8(utf8, pos, cp);
        cps.push_back({st, pos - st, classify_cp(cp)});
    }
    if (cps.empty()) return {};

    // Resolve Common (spaces, punctuation, ZWJ/ZWNJ, digits) to neighboring strong script
    ScriptKind last_strong = ScriptKind::Latin;
    for (const auto& c : cps) {
        if (c.kind != ScriptKind::Common) {
            last_strong = c.kind;
            break;
        }
    }
    for (size_t i = 0; i < cps.size(); ++i) {
        if (cps[i].kind != ScriptKind::Common) {
            last_strong = cps[i].kind;
        } else {
            // Keep spaces between two complex-script words inside that script;
            // keep spaces adjacent to Latin/punctuation in Latin so visual order stays natural.
            ScriptKind prev_k = last_strong;
            ScriptKind next_k = (i + 1 < cps.size()) ? cps[i + 1].kind : prev_k;
            if (prev_k == next_k) cps[i].kind = prev_k;
            else cps[i].kind = ScriptKind::Latin;
        }
    }

    std::vector<ShapedRun> runs;
    size_t byte_off = 0;
    for (const auto& c : cps) {
        if (!runs.empty() && runs.back().kind == c.kind) {
            runs.back().text.append(utf8, c.start, c.len);
        } else {
            runs.push_back({c.kind, utf8.substr(c.start, c.len), byte_off});
        }
        byte_off += c.len;
    }
    return runs;
}

struct OwnedImageBuf {
    lv_image_dsc_t dsc{};
    std::vector<uint8_t> pixels;
};

}  // namespace

bool needs_complex_shaping(std::string_view utf8) {
    size_t pos = 0;
    while (pos < utf8.size()) {
        if (static_cast<uint8_t>(utf8[pos]) < 0x80u) {
            ++pos;
            continue;
        }
        uint32_t cp = 0;
        decode_utf8(utf8, pos, cp);
        if (is_complex_cp(cp)) return true;
    }
    return false;
}

struct UiShaper::Impl {
    FT_Library ft = nullptr;
    hb_buffer_t* hb_buf = nullptr;
    FontSlot latin;
    FontSlot latin_bold;
    FontSlot bengali;
    FontSlot arabic;
    FontSlot fallback;

    struct CacheItem {
        std::string key;
        ShapedAlphaBitmap bmp;
    };
    static constexpr size_t kMaxCache = 128;
    std::list<CacheItem> cache_lru;
    std::unordered_map<std::string, std::list<CacheItem>::iterator> cache_map;

    struct CachedGlyphBmp {
        uint64_t key = 0;
        int16_t left = 0;
        int16_t top = 0;
        uint16_t w = 0;
        uint16_t h = 0;
        std::vector<uint8_t> alpha;
    };
    static constexpr size_t kMaxGlyphCache = 256;
    std::list<CachedGlyphBmp> glyph_lru;
    std::unordered_map<uint64_t, std::list<CachedGlyphBmp>::iterator> glyph_map;
    bool monochrome = false;

    ~Impl() { close_all(); }

    void clear_cache() {
        cache_map.clear();
        cache_lru.clear();
        glyph_map.clear();
        glyph_lru.clear();
    }

    const CachedGlyphBmp* get_glyph_bmp(FontSlot* fs, uint32_t gid, int px_size) {
        if (!fs || !fs->owner()->face) return nullptr;
        FontSlot* owner = fs->owner();
        const uintptr_t ptr_bits = reinterpret_cast<uintptr_t>(owner->face);
        const uint64_t gkey = ((static_cast<uint64_t>(ptr_bits) * 0x9e3779b97f4a7c15ull) ^
                               (static_cast<uint64_t>(px_size & 0xFF) << 32) ^ static_cast<uint64_t>(gid));
        auto git = glyph_map.find(gkey);
        if (git != glyph_map.end() && git->second->key == gkey) {
            glyph_lru.splice(glyph_lru.begin(), glyph_lru, git->second);
            return &(*git->second);
        }
        owner->set_px(px_size);
        if (FT_Load_Glyph(owner->face, gid, FT_LOAD_NO_HINTING | FT_LOAD_RENDER) != 0) {
            return nullptr;
        }
        FT_GlyphSlot slot = owner->face->glyph;
        const FT_Bitmap& bm = slot->bitmap;
        CachedGlyphBmp cb;
        cb.key = gkey;
        cb.left = static_cast<int16_t>(slot->bitmap_left);
        cb.top = static_cast<int16_t>(slot->bitmap_top);
        cb.w = static_cast<uint16_t>(bm.width);
        cb.h = static_cast<uint16_t>(bm.rows);
        if (cb.w > 0 && cb.h > 0 && bm.buffer) {
            cb.alpha.resize(static_cast<size_t>(cb.w) * cb.h);
            for (unsigned int row = 0; row < bm.rows; ++row) {
                const uint8_t* src = (bm.pitch >= 0)
                                         ? (bm.buffer + row * static_cast<unsigned int>(bm.pitch))
                                         : (bm.buffer + (bm.rows - 1 - row) * static_cast<unsigned int>(-bm.pitch));
                std::memcpy(cb.alpha.data() + static_cast<size_t>(row) * cb.w, src, cb.w);
            }
        }
        if (glyph_lru.size() >= kMaxGlyphCache) {
            glyph_map.erase(glyph_lru.back().key);
            glyph_lru.pop_back();
        }
        glyph_lru.push_front(std::move(cb));
        glyph_map[gkey] = glyph_lru.begin();
        return &glyph_lru.front();
    }

    void close_all() {
        clear_cache();
        latin.close();
        latin_bold.close();
        bengali.close();
        arabic.close();
        fallback.close();
        if (hb_buf) {
            hb_buffer_destroy(hb_buf);
            hb_buf = nullptr;
        }
        if (ft) {
            FT_Done_FreeType(ft);
            ft = nullptr;
        }
    }

    FontSlot* pick_font(ScriptKind k, bool bold) {
        if (k == ScriptKind::Bengali) {
            if (bengali.owner()->face) return bengali.owner();
            if (fallback.owner()->face) return fallback.owner();
        } else if (k == ScriptKind::Arabic) {
            if (arabic.owner()->face) return arabic.owner();
            if (fallback.owner()->face) return fallback.owner();
        }
        if (bold && latin_bold.owner()->face) return latin_bold.owner();
        if (latin.owner()->face) return latin.owner();
        if (fallback.owner()->face) return fallback.owner();
        return nullptr;
    }

    void shape_line(const std::string& line, int px_size, bool bold,
                    std::vector<ShapedGlyph>& out_glyphs, int& out_width_px) {
        out_glyphs.clear();
        out_width_px = 0;
        if (line.empty()) return;

        auto runs = split_script_runs(line);
        // Reverse run order when the base direction (first strong script) is RTL Arabic
        bool rtl_base = false;
        for (const auto& r : runs) {
            if (r.kind != ScriptKind::Common) {
                rtl_base = (r.kind == ScriptKind::Arabic);
                break;
            }
        }
        if (rtl_base && runs.size() > 1) {
            std::reverse(runs.begin(), runs.end());
        }

        if (!hb_buf) hb_buf = hb_buffer_create();
        hb_buffer_t* buf = hb_buf;
        int64_t pen_266 = 0;

        for (const auto& r : runs) {
            FontSlot* fs = pick_font(r.kind, bold);
            if (!fs || !fs->set_px(px_size)) continue;

            hb_buffer_clear_contents(buf);
            hb_buffer_add_utf8(buf, r.text.c_str(), static_cast<int>(r.text.size()), 0,
                               static_cast<int>(r.text.size()));
            if (r.kind == ScriptKind::Bengali) {
                hb_buffer_set_direction(buf, HB_DIRECTION_LTR);
                hb_buffer_set_script(buf, HB_SCRIPT_BENGALI);
                hb_buffer_set_language(buf, hb_language_from_string("bn", 2));
            } else if (r.kind == ScriptKind::Arabic) {
                hb_buffer_set_direction(buf, HB_DIRECTION_RTL);
                hb_buffer_set_script(buf, HB_SCRIPT_ARABIC);
                hb_buffer_set_language(buf, hb_language_from_string("ar", 2));
            } else {
                hb_buffer_set_direction(buf, HB_DIRECTION_LTR);
                hb_buffer_set_script(buf, HB_SCRIPT_LATIN);
                hb_buffer_set_language(buf, hb_language_from_string("en", 2));
            }
            hb_shape(fs->hb, buf, nullptr, 0);

            unsigned int count = 0;
            hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(buf, &count);
            hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(buf, &count);
            for (unsigned int i = 0; i < count; ++i) {
                ShapedGlyph g;
                g.font = fs;
                g.gid = infos[i].codepoint;
                g.x_adv_266 = pos[i].x_advance;
                g.x_off_266 = pos[i].x_offset;
                g.y_off_266 = pos[i].y_offset;
                uint32_t c_end = static_cast<uint32_t>(r.text.size());
                const uint32_t cur_c = infos[i].cluster;
                if (r.kind != ScriptKind::Arabic) {
                    for (unsigned int j = i + 1; j < count; ++j) {
                        if (infos[j].cluster > cur_c) {
                            c_end = static_cast<uint32_t>(infos[j].cluster);
                            break;
                        }
                    }
                } else {
                    for (unsigned int j = i; j-- > 0;) {
                        if (infos[j].cluster > cur_c) {
                            c_end = static_cast<uint32_t>(infos[j].cluster);
                            break;
                        }
                    }
                }
                g.byte_end = static_cast<uint32_t>(r.byte_offset) + c_end;
                g.is_rtl = (r.kind == ScriptKind::Arabic);
                pen_266 += g.x_adv_266;
                out_glyphs.push_back(g);
            }
        }
        out_width_px = static_cast<int>((pen_266 + 63) >> 6);
    }

    // Ellipsize a single line cleanly at UTF-8 character boundaries until shaped width <= max_w
    std::string ellipsize_line(const std::string& line, int px_size, bool bold, int max_w,
                               std::vector<ShapedGlyph>& out_glyphs, int& out_w) {
        shape_line(line, px_size, bold, out_glyphs, out_w);
        if (max_w <= 0 || out_w <= max_w) return line;

        std::vector<size_t> char_ends;
        char_ends.reserve(line.size());
        size_t p = 0;
        while (p < line.size()) {
            uint32_t cp = 0;
            decode_utf8(line, p, cp);
            char_ends.push_back(p);
        }

        std::vector<ShapedGlyph> ell_g;
        int ell_w = 0;
        shape_line("...", px_size, bold, ell_g, ell_w);
        int64_t ell_adv_266 = 0;
        for (const auto& eg : ell_g) ell_adv_266 += eg.x_adv_266;
        const int64_t budget_266 = (static_cast<int64_t>(max_w) << 6) - ell_adv_266;

        bool has_rtl = false;
        for (const auto& g : out_glyphs) {
            if (g.is_rtl) {
                has_rtl = true;
                break;
            }
        }

        if (!has_rtl && !out_glyphs.empty()) {
            // Single-pass LTR estimate from existing glyph advances + at most 1-2 confirmation shapes.
            size_t cut_bytes = 0;
            if (budget_266 > 0) {
                int64_t acc_266 = 0;
                for (const auto& g : out_glyphs) {
                    if (acc_266 + g.x_adv_266 > budget_266) break;
                    acc_266 += g.x_adv_266;
                    cut_bytes = g.byte_end;
                }
            }
            auto it = std::lower_bound(char_ends.begin(), char_ends.end(), cut_bytes);
            size_t idx = static_cast<size_t>(it - char_ends.begin());
            while (idx > 0 && char_ends[idx - 1] > cut_bytes) --idx;

            while (idx > 0) {
                std::string cand = line.substr(0, char_ends[idx - 1]) + "...";
                shape_line(cand, px_size, bold, out_glyphs, out_w);
                if (out_w <= max_w) return cand;
                --idx;
            }
            out_glyphs = std::move(ell_g);
            out_w = ell_w;
            return "...";
        }

        // Arabic/mixed RTL fallback: binary search with ellipsis fast-fail
        size_t lo = 0, hi = char_ends.size();
        std::string best = "...";
        while (lo < hi) {
            size_t mid = (lo + hi + 1) / 2;
            std::string cand = line.substr(0, char_ends[mid - 1]) + "...";
            std::vector<ShapedGlyph> tg;
            int tw = 0;
            shape_line(cand, px_size, bold, tg, tw);
            if (tw <= max_w) {
                best = std::move(cand);
                lo = mid;
            } else {
                hi = mid - 1;
            }
        }
        shape_line(best, px_size, bold, out_glyphs, out_w);
        return best;
    }
};

UiShaper::UiShaper() : impl_(new Impl()) {}
UiShaper::~UiShaper() { delete impl_; }

void UiShaper::release() {
    if (impl_) impl_->close_all();
}

void UiShaper::set_monochrome(bool on) {
    if (impl_) impl_->monochrome = on;
}

bool UiShaper::monochrome() const {
    return impl_ ? impl_->monochrome : false;
}

void UiShaper::configure(const std::string& latin_path,
                         const std::string& latin_bold_path,
                         const std::string& bengali_path,
                         const std::string& arabic_path,
                         const std::string& fallback_path) {
    if (!impl_) impl_ = new Impl();
    if (!impl_->ft) {
        if (FT_Init_FreeType(&impl_->ft) != 0) {
            impl_->ft = nullptr;
            return;
        }
    }
    FontSlot* slots[5] = {&impl_->latin, &impl_->latin_bold, &impl_->bengali, &impl_->arabic, &impl_->fallback};
    const std::string* paths[5] = {&latin_path, &latin_bold_path, &bengali_path, &arabic_path, &fallback_path};
    for (int i = 0; i < 5; ++i) {
        slots[i]->close();
    }
    for (int i = 0; i < 5; ++i) {
        if (paths[i]->empty()) continue;
        FontSlot* reuse = nullptr;
        for (int j = 0; j < i; ++j) {
            if (!slots[j]->alias && slots[j]->face && slots[j]->path == *paths[i]) {
                reuse = slots[j];
                break;
            }
        }
        if (reuse) slots[i]->bind_alias(reuse, *paths[i]);
        else slots[i]->open(impl_->ft, *paths[i]);
    }
    impl_->clear_cache();
}

bool UiShaper::render_alpha(const std::string& utf8, int px_size, bool bold,
                            int max_w, int max_lines, lv_text_align_t align,
                            ShapedAlphaBitmap& out) {
    out = ShapedAlphaBitmap{};
    if (!impl_ || !impl_->ft || utf8.empty()) return false;
    px_size = std::clamp(px_size, 10, 64);
    max_lines = std::clamp(max_lines, 1, 4);

    std::string cache_key;
    if (utf8.size() <= 160) {
        char hdr[56];
        std::snprintf(hdr, sizeof(hdr), "%d|%d|%d|%d|%d|%d|",
                      px_size, bold ? 1 : 0, max_w, max_lines, static_cast<int>(align),
                      impl_->monochrome ? 1 : 0);
        cache_key.reserve(std::strlen(hdr) + utf8.size());
        cache_key.append(hdr);
        cache_key.append(utf8);
        auto cit = impl_->cache_map.find(cache_key);
        if (cit != impl_->cache_map.end()) {
            impl_->cache_lru.splice(impl_->cache_lru.begin(), impl_->cache_lru, cit->second);
            out = cit->second->bmp;
            return true;
        }
    }

    // Split into wrapped lines (respecting \n and space word-boundaries when max_lines > 1)
    struct LineData {
        std::vector<ShapedGlyph> glyphs;
        int width_px = 0;
    };
    std::vector<LineData> shaped;

    std::vector<std::string> lines;
    if (max_lines == 1 || max_w <= 0) {
        std::string flat = utf8;
        for (char& c : flat) if (c == '\n' || c == '\r') c = ' ';
        lines.push_back(std::move(flat));
        shaped.resize(1);
    } else {
        std::vector<std::string> words;
        size_t i = 0;
        while (i < utf8.size()) {
            while (i < utf8.size() && (utf8[i] == ' ' || utf8[i] == '\r' || utf8[i] == '\n')) ++i;
            size_t st = i;
            while (i < utf8.size() && utf8[i] != ' ' && utf8[i] != '\r' && utf8[i] != '\n') ++i;
            if (i > st) words.push_back(utf8.substr(st, i - st));
        }
        std::string cur;
        std::vector<ShapedGlyph> tmp_g;
        std::vector<ShapedGlyph> cur_single_g;
        int cur_words = 0;
        int space_w = 0;
        impl_->shape_line(" ", px_size, bold, tmp_g, space_w);
        if (space_w <= 0) space_w = std::max(3, px_size / 4);
        int cur_w = 0;
        for (size_t wi = 0; wi < words.size(); ++wi) {
            int ww = 0;
            tmp_g.clear();
            impl_->shape_line(words[wi], px_size, bold, tmp_g, ww);
            const int next_w = cur.empty() ? ww : (cur_w + space_w + ww);
            if (!cur.empty() && next_w > max_w && static_cast<int>(lines.size()) + 1 < max_lines) {
                lines.push_back(std::move(cur));
                LineData ld;
                if (cur_words == 1) {
                    ld.glyphs = std::move(cur_single_g);
                    ld.width_px = cur_w;
                }
                shaped.push_back(std::move(ld));
                cur = words[wi];
                cur_w = ww;
                cur_words = 1;
                cur_single_g = std::move(tmp_g);
            } else {
                if (!cur.empty()) {
                    cur.push_back(' ');
                    cur_single_g.clear();
                } else {
                    cur_single_g = std::move(tmp_g);
                }
                cur += words[wi];
                cur_w = next_w;
                ++cur_words;
            }
        }
        if (!cur.empty()) {
            lines.push_back(std::move(cur));
            LineData ld;
            if (cur_words == 1 && (max_w <= 0 || cur_w <= max_w)) {
                ld.glyphs = std::move(cur_single_g);
                ld.width_px = cur_w;
            }
            shaped.push_back(std::move(ld));
        }
        if (lines.empty()) return false;
    }

    // Shape remaining multi-word lines (ellipsize final line if wider than max_w)
    int widest = 0;
    for (size_t li = 0; li < lines.size(); ++li) {
        if (shaped[li].glyphs.empty()) {
            if (li + 1 == lines.size() && max_w > 0) {
                impl_->ellipsize_line(lines[li], px_size, bold, max_w, shaped[li].glyphs, shaped[li].width_px);
            } else {
                impl_->shape_line(lines[li], px_size, bold, shaped[li].glyphs, shaped[li].width_px);
            }
        }
        widest = std::max(widest, shaped[li].width_px);
    }

    const int line_h = std::max(px_size + 10, static_cast<int>(px_size * 1.42f));
    const int ascender = static_cast<int>(px_size * 1.04f);
    const int bmp_w = std::max(4, (align != LV_TEXT_ALIGN_LEFT && max_w > 0) ? max_w : std::min(widest + 4, max_w > 0 ? max_w : widest + 4));
    const int bmp_h = std::max(line_h, static_cast<int>(shaped.size()) * line_h);
    constexpr size_t kMaxShapedBitmapBytes = 1024u * 1024u;  // Guard against PSRAM OOM on huge labels
    const size_t bmp_bytes = static_cast<size_t>(bmp_w) * static_cast<size_t>(bmp_h);
    if (bmp_w <= 0 || bmp_h <= 0 || bmp_bytes > kMaxShapedBitmapBytes) {
        return false;
    }

    out.width = bmp_w;
    out.height = bmp_h;
    out.alpha.assign(bmp_bytes, 0);

    for (size_t li = 0; li < shaped.size(); ++li) {
        const auto& ld = shaped[li];
        int x_start = 0;
        if (align == LV_TEXT_ALIGN_CENTER && bmp_w > ld.width_px) {
            x_start = (bmp_w - ld.width_px) / 2;
        } else if (align == LV_TEXT_ALIGN_RIGHT && bmp_w > ld.width_px) {
            x_start = bmp_w - ld.width_px;
        }
        int64_t pen_x_266 = static_cast<int64_t>(x_start) << 6;
        const int base_y = static_cast<int>(li) * line_h + ascender;

        for (const auto& g : ld.glyphs) {
            const auto* cb = impl_->get_glyph_bmp(g.font, g.gid, px_size);
            if (cb && cb->w > 0 && cb->h > 0 && !cb->alpha.empty()) {
                const int gx = static_cast<int>((pen_x_266 + g.x_off_266 + 32) >> 6) + cb->left;
                const int gy = base_y - ((g.y_off_266 + 32) >> 6) - cb->top;

                for (uint16_t row = 0; row < cb->h; ++row) {
                    int dy = gy + static_cast<int>(row);
                    if (dy < 0 || dy >= bmp_h) continue;
                    const uint8_t* src = cb->alpha.data() + static_cast<size_t>(row) * cb->w;
                    uint8_t* dst = out.alpha.data() + static_cast<size_t>(dy) * static_cast<size_t>(bmp_w);
                    for (uint16_t col = 0; col < cb->w; ++col) {
                        int dx = gx + static_cast<int>(col);
                        if (dx < 0 || dx >= bmp_w) continue;
                        uint8_t v = src[col];
                        if (v > dst[dx]) dst[dx] = v;
                    }
                }
            }
            pen_x_266 += g.x_adv_266;
        }
    }
    if (impl_->monochrome) {
        for (uint8_t& a : out.alpha) {
            a = (a >= 104) ? 255 : 0;
        }
    }
    if (!cache_key.empty()) {
        if (impl_->cache_lru.size() >= Impl::kMaxCache) {
            impl_->cache_map.erase(impl_->cache_lru.back().key);
            impl_->cache_lru.pop_back();
        }
        impl_->cache_lru.push_front({cache_key, out});
        impl_->cache_map[cache_key] = impl_->cache_lru.begin();
    }
    return true;
}

lv_obj_t* UiShaper::create_widget(lv_obj_t* parent, const std::string& utf8,
                                  int px_size, bool bold, int max_w, int max_lines,
                                  lv_color_t color, lv_text_align_t align) {
    ShapedAlphaBitmap bmp;
    if (!render_alpha(utf8, px_size, bold, max_w, max_lines, align, bmp)) return nullptr;

    auto* owned = new OwnedImageBuf();
    owned->pixels = std::move(bmp.alpha);
    owned->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    owned->dsc.header.cf = LV_COLOR_FORMAT_A8;
    owned->dsc.header.flags = 0;
    owned->dsc.header.w = static_cast<uint32_t>(bmp.width);
    owned->dsc.header.h = static_cast<uint32_t>(bmp.height);
    owned->dsc.header.stride = static_cast<uint32_t>(bmp.width);
    owned->dsc.data_size = static_cast<uint32_t>(owned->pixels.size());
    owned->dsc.data = owned->pixels.data();

    lv_obj_t* img = lv_image_create(parent);
    lv_image_set_src(img, &owned->dsc);
    lv_obj_set_size(img, bmp.width, bmp.height);
    lv_obj_set_style_image_recolor(img, color, 0);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(img, [](lv_event_t* e) {
        delete static_cast<OwnedImageBuf*>(lv_event_get_user_data(e));
    }, LV_EVENT_DELETE, owned);
    return img;
}

}  // namespace avocado

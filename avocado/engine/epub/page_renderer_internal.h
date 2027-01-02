#pragma once

#include "avocado/core/avocado_utf8.h"
#include "avocado/engine/epub/page_renderer.h"
#include "avocado/engine/epub/cover_cache.h"

#include <ft2build.h>
#include <freetype/freetype.h>
#include <freetype/ftoutln.h>
#include <hb-ft.h>
#include <hb-ot.h>
#include <hb.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace avocado {

enum class ScriptKind : uint8_t {
    Latin = 0,
    Bengali,
    Arabic,
    PreShaped,
};

struct ScriptRun {
    std::string_view text;
    ScriptKind script = ScriptKind::Latin;
};

struct DecodedGrayImage {
    int w = 0;
    int h = 0;
    bool full_res = false;
    std::vector<uint8_t> gray;
};

struct CachedGlyph {
    uint16_t w = 0;
    uint16_t h = 0;
    int16_t left = 0;
    int16_t top = 0;
    std::vector<uint8_t> pixels;
    std::list<uint64_t>::iterator lru_it;
};

struct ShapedGlyph {
    FT_UInt gid = 0;
    FT_Pos x_offset = 0;
    FT_Pos y_offset = 0;
    FT_Pos x_advance = 0;
    FT_Pos y_advance = 0;
};

struct ShapedRun {
    uint8_t slot_idx = 0;
    int16_t extra_sp = 0;
    std::vector<ShapedGlyph> glyphs;
};

struct CachedShapedWord {
    int advance_px = 0;
    std::vector<ShapedRun> runs;
    std::list<std::string>::iterator lru_it;
};

namespace pr_internal {

bool is_pure_ascii_word(std::string_view s);
bool probe_image_dimensions(const std::vector<uint8_t>& bytes, int& out_w, int& out_h);
uint32_t first_meaningful_cp(std::string_view word);
void split_script_runs(std::string_view word, std::vector<ScriptRun>& out);
void split_words_into(std::string_view text, std::vector<std::string>& out);
std::vector<std::string> split_words(std::string_view text);
void draw_hline(std::vector<uint8_t>& px, int w, int h, int x0, int x1, int y,
                uint8_t col, bool dither);
void draw_hline_dashed(std::vector<uint8_t>& px, int w, int h, int x0, int x1, int y,
                       uint8_t col, int period = 8, int dash = 5);
void draw_rect_outline(std::vector<uint8_t>& px, int w, int h, int x0, int y0, int x1, int y1,
                       uint8_t col, int thickness = 1);
bool decode_image_to_gray(const std::vector<uint8_t>& bytes, DecodedGrayImage& out,
                          int max_w = 684, int max_h = 1216);

}  // namespace pr_internal
struct AsciiMetricsSlot {
    int px_size = 0;
    FT_Int32 load_flags = 0;
    FT_UInt ascii_gid[128] = {};
    int32_t ascii_adv_26_6[128] = {};
    struct KernSlot {
        uint16_t pair = 0;  // 0 = empty; otherwise ((prev_c - 0x20) * 96 + (cur_c - 0x20) + 1)
        int16_t kern = 0;
    };
    static constexpr size_t kKernCap = 512;  // 2 KB vs 18 KB dense 96x96 table
    std::vector<KernSlot> ascii_kern_cache;
};

struct FontSlot {
    FT_Face ft = nullptr;
    hb_font_t* hb = nullptr;
    int px_size = 0;
    bool has_latin = false;
    bool has_bengali = false;
    bool has_bengali_ot = false;
    bool has_arabic = false;
    bool has_arabic_ot = false;
    bool has_preshaped = false;
    bool has_kerning = false;
    FT_Int32 load_flags = FT_LOAD_DEFAULT;
    // Two warm size-indexed ASCII metrics slots (body + heading) so heading transitions never thrash.
    AsciiMetricsSlot ascii_slots[2];
    uint8_t ascii_active = 0;
    const AsciiMetricsSlot& active_ascii() const { return ascii_slots[ascii_active]; }
    AsciiMetricsSlot& active_ascii() { return ascii_slots[ascii_active]; }
};

using namespace pr_internal;

struct PageRenderer::Impl {
    static constexpr size_t kMaxCachedImages = 6;
    static constexpr size_t kMaxCachedImageBytes = 4u * 1024u * 1024u;
    static constexpr size_t kMaxCachedGlyphs = 1536;
    static constexpr size_t kMaxCachedWords = 2048;

    FT_Library ft_lib = nullptr;
    std::vector<FontSlot> slots;
    hb_buffer_t* hb_buf = nullptr;

    // O(1) script -> slot indices computed once in add_font()
    int ot_bn_slot = -1;
    int dedicated_bn_slot = -1;
    int any_bn_slot = -1;
    int ot_ar_slot = -1;
    int dedicated_ar_slot = -1;
    int any_ar_slot = -1;
    int preshaped_slot = -1;

    // Bounded glyph bitmap cache keyed by (slot_idx, px_size, weight_level, no_hint, glyph_id)
    std::unordered_map<uint64_t, CachedGlyph> glyph_cache;
    std::list<uint64_t> glyph_order;

    // Cached E-Ink contrast alpha LUT keyed by (weight_level, contrast, anti_aliasing)
    int lut_wl = -1;
    int lut_cl = -1;
    bool lut_aa = true;
    uint8_t alpha_lut[256]{};

    // Cached E-Ink embedded image LUT keyed by (image_contrast, invert_rule)
    int img_lut_contrast = -1;
    bool img_lut_invert = false;
    uint8_t img_lut[256]{};

    // Bounded shaped-glyph-run cache split across 2 size banks (body + heading) to prevent thrashing.
    struct WordCacheBank {
        int px = 0;
        int lsp = 0;
        size_t cap = 1024;
        std::unordered_map<std::string_view, CachedShapedWord> map;
        std::list<std::string> order;
        ~WordCacheBank() { clear(); }
        void clear() {
            map.clear();
            order.clear();
            px = 0;
            lsp = 0;
        }
    };
    WordCacheBank word_banks[2] = {{0, 0, 1536, {}, {}}, {0, 0, 512, {}, {}}};
    uint8_t word_bank_mru = 0;

    // Incremental pagination state
    struct PaginateState {
        const std::vector<Paragraph>* paragraphs = nullptr;
        size_t next_para_idx = 0;
        bool active = false;
        bool complete = true;
        int eff_mx = 0;
        int eff_my = 0;
        int max_w = 0;
        int max_y = 0;
        int base_line_h = 0;
        int head_size = 0;
        int head_line_h = 0;
        int space_w = 0;
        int para_gap = 0;
        int indent_w = 0;
        int y = 0;
        RenderedPage cur_page;
    } pag, preloaded_pag;
    std::vector<std::string> scratch_words;
    std::vector<ScriptRun> scratch_runs;
    std::vector<size_t> scratch_cuts;
    std::vector<size_t> scratch_cps;
    bool preloaded_pag_valid = false;

    ImageLoader image_loader;
    ImagePrefixLoader image_prefix_loader;
    struct CachedImageSlot {
        std::string href;
        DecodedGrayImage img;
        uint32_t stamp = 0;
    };
    struct CachedImageDim {
        std::string href;
        int w = 0;
        int h = 0;
    };
    std::vector<CachedImageSlot> img_cache;
    std::vector<CachedImageDim> img_dim_cache;
    uint32_t img_lru_tick = 0;
    size_t img_cache_bytes = 0;

    void clear_fonts() {
        glyph_cache.clear();
        glyph_order.clear();
        for (auto& wb : word_banks) wb.clear();
        ot_bn_slot = -1;
        dedicated_bn_slot = -1;
        any_bn_slot = -1;
        ot_ar_slot = -1;
        dedicated_ar_slot = -1;
        any_ar_slot = -1;
        preshaped_slot = -1;
        for (auto& s : slots) {
            if (s.hb) hb_font_destroy(s.hb);
            if (s.ft) FT_Done_Face(s.ft);
        }
        slots.clear();
    }

    void clear_images() {
        img_cache.clear();
        img_dim_cache.clear();
        img_lru_tick = 0;
        img_cache_bytes = 0;
    }

    void clear_glyphs() {
        glyph_cache.clear();
        glyph_order.clear();
        for (auto& wb : word_banks) wb.clear();
    }

    uint8_t slot_index(const FontSlot* slot) const {
        if (!slot || slots.empty()) return 0;
        const ptrdiff_t d = slot - slots.data();
        return (d >= 0 && static_cast<size_t>(d) < slots.size()) ? static_cast<uint8_t>(d) : 0;
    }

    void ensure_ascii_metrics(FontSlot& s, int px_size) {
        // Never mutate s.load_flags here — flipping flags destroys HarfBuzz's cache on unified fonts!
        const FT_Int32 want_flags = s.load_flags;
        for (uint8_t i = 0; i < 2; ++i) {
            if (s.ascii_slots[i].px_size == px_size && s.ascii_slots[i].load_flags == want_flags) {
                s.ascii_active = i;
                return;
            }
        }
        if (s.px_size != px_size) {
            FT_Set_Pixel_Sizes(s.ft, 0, static_cast<FT_UInt>(px_size));
            s.px_size = px_size;
            hb_ft_font_changed(s.hb);
        }
        const uint8_t target = (s.ascii_slots[0].px_size == 0) ? 0u : static_cast<uint8_t>(1u - s.ascii_active);
        AsciiMetricsSlot& slot_m = s.ascii_slots[target];
        s.ascii_active = target;
        for (int c = 0; c < 128; ++c) {
            slot_m.ascii_gid[c] = 0;
            slot_m.ascii_adv_26_6[c] = 0;
        }
        for (int c = 0x20; c <= 0x7E; ++c) {
            FT_UInt gid = FT_Get_Char_Index(s.ft, static_cast<FT_ULong>(c));
            slot_m.ascii_gid[c] = gid;
            if (gid != 0 && FT_Load_Glyph(s.ft, gid, want_flags) == 0) {
                slot_m.ascii_adv_26_6[c] = static_cast<int32_t>(s.ft->glyph->advance.x);
            }
        }
        slot_m.px_size = px_size;
        slot_m.load_flags = want_flags;
        if (s.has_kerning) {
            slot_m.ascii_kern_cache.assign(AsciiMetricsSlot::kKernCap, AsciiMetricsSlot::KernSlot{});
        } else {
            slot_m.ascii_kern_cache.clear();
        }
    }

    int32_t get_ascii_kern_26_6(FontSlot& s, unsigned char prev_c, unsigned char cur_c,
                                FT_UInt prev_gid, FT_UInt gid) {
        if (!s.has_kerning || prev_gid == 0) return 0;
        AsciiMetricsSlot& slot_m = s.active_ascii();
        if (prev_c >= 0x20 && prev_c < 0x80 && cur_c >= 0x20 && cur_c < 0x80 &&
            slot_m.ascii_kern_cache.size() == AsciiMetricsSlot::kKernCap) {
            const uint16_t key = static_cast<uint16_t>(
                static_cast<uint32_t>(prev_c - 0x20) * 96u + static_cast<uint32_t>(cur_c - 0x20) + 1u);
            const size_t h = (static_cast<size_t>(prev_c) * 37u ^ static_cast<size_t>(cur_c)) &
                             (AsciiMetricsSlot::kKernCap - 1u);
            const size_t h2 = (h + 1u) & (AsciiMetricsSlot::kKernCap - 1u);
            if (slot_m.ascii_kern_cache[h].pair == key) return static_cast<int32_t>(slot_m.ascii_kern_cache[h].kern);
            if (slot_m.ascii_kern_cache[h2].pair == key) return static_cast<int32_t>(slot_m.ascii_kern_cache[h2].kern);
            FT_Vector kv{};
            const int32_t kx = (FT_Get_Kerning(s.ft, prev_gid, gid, FT_KERNING_DEFAULT, &kv) == 0)
                                   ? static_cast<int32_t>(kv.x)
                                   : 0;
            const size_t dst = (slot_m.ascii_kern_cache[h].pair == 0) ? h :
                               ((slot_m.ascii_kern_cache[h2].pair == 0) ? h2 : h);
            slot_m.ascii_kern_cache[dst].pair = key;
            slot_m.ascii_kern_cache[dst].kern = static_cast<int16_t>(
                std::clamp<int32_t>(kx, INT16_MIN, INT16_MAX));
            return kx;
        }
        FT_Vector kv{};
        return (FT_Get_Kerning(s.ft, prev_gid, gid, FT_KERNING_DEFAULT, &kv) == 0)
                   ? static_cast<int32_t>(kv.x)
                   : 0;
    }

    const CachedGlyph* get_cached_glyph(FontSlot* slot, FT_UInt gid, int px_size,
                                        int weight_level, FT_Pos embolden_str) {
        if (!slot) return nullptr;
        const bool no_hint = (slot->load_flags == FT_LOAD_NO_HINTING);
        const uint64_t key = (static_cast<uint64_t>(slot_index(slot)) << 56) |
                             (static_cast<uint64_t>(px_size & 0xFF) << 48) |
                             (static_cast<uint64_t>(weight_level & 0xF) << 44) |
                             (static_cast<uint64_t>(no_hint ? 1 : 0) << 43) |
                             static_cast<uint64_t>(gid);
        auto it = glyph_cache.find(key);
        if (it != glyph_cache.end()) {
            glyph_order.splice(glyph_order.begin(), glyph_order, it->second.lru_it);
            return &it->second;
        }

        if (slot->px_size != px_size) {
            FT_Set_Pixel_Sizes(slot->ft, 0, static_cast<FT_UInt>(px_size));
            slot->px_size = px_size;
            hb_ft_font_changed(slot->hb);
        }
        if (FT_Load_Glyph(slot->ft, gid, slot->load_flags) != 0) return nullptr;
        FT_GlyphSlot gs = slot->ft->glyph;
        if (embolden_str > 0 && gs->format == FT_GLYPH_FORMAT_OUTLINE) {
            FT_Outline_Embolden(&gs->outline, embolden_str);
        }
        if (gs->format != FT_GLYPH_FORMAT_BITMAP) {
            if (FT_Render_Glyph(gs, FT_RENDER_MODE_NORMAL) != 0) return nullptr;
        }
        const FT_Bitmap& bm = gs->bitmap;
        CachedGlyph cg;
        cg.w = static_cast<uint16_t>(bm.width);
        cg.h = static_cast<uint16_t>(bm.rows);
        cg.left = static_cast<int16_t>(gs->bitmap_left);
        cg.top = static_cast<int16_t>(gs->bitmap_top);
        if (cg.w > 0 && cg.h > 0 && bm.buffer && bm.pixel_mode == FT_PIXEL_MODE_GRAY) {
            cg.pixels.resize(static_cast<size_t>(cg.w) * static_cast<size_t>(cg.h));
            const int pitch = bm.pitch;
            const int abs_pitch = (pitch >= 0) ? pitch : -pitch;
            const size_t copy_w = std::min<size_t>(cg.w, static_cast<size_t>(abs_pitch));
            for (unsigned int r = 0; r < bm.rows; ++r) {
                const uint8_t* src = (pitch >= 0)
                                         ? (bm.buffer + r * static_cast<unsigned int>(abs_pitch))
                                         : (bm.buffer + (bm.rows - 1 - r) * static_cast<unsigned int>(abs_pitch));
                std::memcpy(&cg.pixels[static_cast<size_t>(r) * cg.w], src, copy_w);
            }
        }
        while (glyph_cache.size() >= kMaxCachedGlyphs && !glyph_order.empty()) {
            glyph_cache.erase(glyph_order.back());
            glyph_order.pop_back();
        }
        glyph_order.push_front(key);
        cg.lru_it = glyph_order.begin();
        auto res = glyph_cache.emplace(key, std::move(cg));
        return &res.first->second;
    }

    int find_dim_cache(std::string_view href) const {
        for (size_t i = 0; i < img_dim_cache.size(); ++i) {
            if (img_dim_cache[i].href == href) return static_cast<int>(i);
        }
        return -1;
    }

    void cache_dim(const std::string& href, int w, int h) {
        if (find_dim_cache(href) >= 0) return;
        if (img_dim_cache.size() >= 64) img_dim_cache.erase(img_dim_cache.begin());
        img_dim_cache.push_back({href, w, h});
    }

    bool get_image_dimensions(const std::string& href, int& out_w, int& out_h) {
        out_w = 0;
        out_h = 0;
        if (href.empty() || !image_loader) return false;
        const int di = find_dim_cache(href);
        if (di >= 0) {
            out_w = img_dim_cache[static_cast<size_t>(di)].w;
            out_h = img_dim_cache[static_cast<size_t>(di)].h;
            return out_w > 0 && out_h > 0;
        }
        for (const auto& entry : img_cache) {
            if (entry.href == href) {
                out_w = entry.img.w;
                out_h = entry.img.h;
                cache_dim(href, out_w, out_h);
                return out_w > 0 && out_h > 0;
            }
        }
        std::vector<uint8_t> raw;
        if (image_prefix_loader && image_prefix_loader(href, raw, 4096u) && !raw.empty() &&
            probe_image_dimensions(raw, out_w, out_h)) {
            cache_dim(href, out_w, out_h);
            return true;
        }
        raw.clear();
        if (!image_loader(href, raw) || raw.empty()) return false;
        if (probe_image_dimensions(raw, out_w, out_h)) {
            cache_dim(href, out_w, out_h);
            return true;
        }
        // Fallback only for exotic headers that didn't match PNG/JPEG SOF
        const DecodedGrayImage* img = get_image(href);
        if (img && img->w > 0 && img->h > 0) {
            out_w = img->w;
            out_h = img->h;
            cache_dim(href, out_w, out_h);
            return true;
        }
        return false;
    }

    const DecodedGrayImage* get_image(const std::string& href, int hint_w = 684, int hint_h = 1216) {
        if (href.empty() || !image_loader) return nullptr;
        for (size_t i = 0; i < img_cache.size(); ++i) {
            if (img_cache[i].href == href) {
                if (img_cache[i].img.full_res ||
                    (img_cache[i].img.w >= hint_w && img_cache[i].img.h >= hint_h)) {
                    img_cache[i].stamp = ++img_lru_tick;
                    return &img_cache[i].img;
                }
                // Cached copy was downscaled smaller than the requested display box; evict & re-decode
                img_cache_bytes -= std::min(img_cache_bytes, img_cache[i].img.gray.size());
                img_cache.erase(img_cache.begin() + static_cast<ptrdiff_t>(i));
                break;
            }
        }
        std::vector<uint8_t> raw;
        if (!image_loader(href, raw) || raw.empty()) return nullptr;
        DecodedGrayImage decoded;
        if (!decode_image_to_gray(raw, decoded, hint_w, hint_h)) return nullptr;

        const size_t entry_bytes = decoded.gray.size();
        while (!img_cache.empty() &&
               (img_cache.size() >= kMaxCachedImages ||
                img_cache_bytes + entry_bytes > kMaxCachedImageBytes)) {
            size_t vic = 0;
            for (size_t i = 1; i < img_cache.size(); ++i) {
                if (img_cache[i].stamp < img_cache[vic].stamp) vic = i;
            }
            img_cache_bytes -= std::min(img_cache_bytes, img_cache[vic].img.gray.size());
            img_cache.erase(img_cache.begin() + static_cast<ptrdiff_t>(vic));
        }
        img_cache_bytes += entry_bytes;
        img_cache.push_back({href, std::move(decoded), ++img_lru_tick});
        return &img_cache.back().img;
    }

    bool add_font(const std::string& path, int px_size) {
        if (path.empty()) return false;
        FT_Face face = nullptr;
        if (FT_New_Face(ft_lib, path.c_str(), 0, &face) != 0) return false;
        FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(px_size));
        hb_font_t* hbf = hb_ft_font_create_referenced(face);
        FontSlot s;
        s.ft = face;
        s.hb = hbf;
        s.px_size = px_size;
        s.has_latin = (FT_Get_Char_Index(face, 'A') != 0);
        s.has_bengali = (FT_Get_Char_Index(face, 0x0995) != 0);  // ক
        s.has_arabic = (FT_Get_Char_Index(face, 0x0628) != 0);   // ب
        s.has_preshaped = (FT_Get_Char_Index(face, 0x1401) != 0);
        if (hb_face_t* hface = hb_font_get_face(hbf)) {
            unsigned int si = 0;
            if (s.has_bengali) {
                s.has_bengali_ot =
                    hb_ot_layout_table_find_script(hface, HB_OT_TAG_GSUB, HB_TAG('b', 'n', 'g', '2'), &si) ||
                    hb_ot_layout_table_find_script(hface, HB_OT_TAG_GSUB, HB_TAG('b', 'e', 'n', 'g'), &si);
            }
            if (s.has_arabic) {
                s.has_arabic_ot =
                    hb_ot_layout_table_find_script(hface, HB_OT_TAG_GSUB, HB_TAG('a', 'r', 'a', 'b'), &si);
            }
        }
        s.has_kerning = FT_HAS_KERNING(face) != 0;
        // Fix load_flags ONCE at add_font(): any font serving Bengali or Arabic uses FT_LOAD_NO_HINTING
        // permanently (keeps matra bars dead-level AND eliminates per-word hb_ft_font_changed() cache wipes!).
        s.load_flags = ((s.has_bengali || s.has_arabic || s.has_preshaped)
                            ? FT_LOAD_NO_HINTING
                            : FT_LOAD_TARGET_LIGHT) | FT_LOAD_NO_BITMAP;
        hb_ft_font_set_load_flags(hbf, s.load_flags);
        const int idx = static_cast<int>(slots.size());
        if (s.has_bengali_ot && ot_bn_slot < 0) ot_bn_slot = idx;
        if (s.has_bengali) {
            if (any_bn_slot < 0) any_bn_slot = idx;
            if (!s.has_latin && dedicated_bn_slot < 0) dedicated_bn_slot = idx;
        }
        if (s.has_arabic_ot && ot_ar_slot < 0) ot_ar_slot = idx;
        if (s.has_arabic) {
            if (any_ar_slot < 0) any_ar_slot = idx;
            if (!s.has_latin && dedicated_ar_slot < 0) dedicated_ar_slot = idx;
        }
        if (s.has_preshaped && preshaped_slot < 0) preshaped_slot = idx;
        slots.push_back(s);
        return true;
    }

    // O(1) script-aware font selection without flipping load_flags or thrashing HarfBuzz cache.
    FontSlot* pick_font_for_run(const ScriptRun& run, int px_size) {
        if (slots.empty()) return nullptr;
        FontSlot* chosen = nullptr;

        if (run.script == ScriptKind::Bengali) {
            // Strictly prefer real OpenType GSUB (bng2/beng) fonts over cmap-only fonts!
            if (ot_bn_slot >= 0) {
                chosen = &slots[static_cast<size_t>(ot_bn_slot)];
            } else if (dedicated_bn_slot >= 0) {
                chosen = &slots[static_cast<size_t>(dedicated_bn_slot)];
            } else if (any_bn_slot >= 0) {
                chosen = &slots[static_cast<size_t>(any_bn_slot)];
            }
        } else if (run.script == ScriptKind::PreShaped) {
            if (preshaped_slot >= 0) {
                chosen = &slots[static_cast<size_t>(preshaped_slot)];
            }
        } else if (run.script == ScriptKind::Arabic) {
            if (ot_ar_slot >= 0) {
                chosen = &slots[static_cast<size_t>(ot_ar_slot)];
            } else if (dedicated_ar_slot >= 0) {
                chosen = &slots[static_cast<size_t>(dedicated_ar_slot)];
            } else if (any_ar_slot >= 0) {
                chosen = &slots[static_cast<size_t>(any_ar_slot)];
            }
            // Verify sample codepoint exists; only fall back to scanning if missing (rare Quranic mark)
            if (chosen) {
                uint32_t sample_cp = first_meaningful_cp(run.text);
                if (sample_cp != 0 && FT_Get_Char_Index(chosen->ft, sample_cp) == 0) {
                    chosen = nullptr;
                }
            }
            if (!chosen) {
                auto covers_run = [&](const FontSlot& s) {
                    size_t p = 0;
                    while (p < run.text.size()) {
                        uint32_t cp = avocado::utf8::decode_next(run.text, p);
                        if (cp > 0x20 && FT_Get_Char_Index(s.ft, cp) == 0) return false;
                    }
                    return true;
                };
                for (auto& s : slots) {
                    if (s.has_arabic && covers_run(s)) {
                        chosen = &s;
                        break;
                    }
                }
                if (!chosen) {
                    uint32_t sample_cp = first_meaningful_cp(run.text);
                    for (auto& s : slots) {
                        if (s.has_arabic && (sample_cp == 0 || FT_Get_Char_Index(s.ft, sample_cp) != 0)) {
                            chosen = &s;
                            break;
                        }
                    }
                }
            }
        }

        if (!chosen) {
            uint32_t sample_cp = first_meaningful_cp(run.text);
            chosen = &slots[0];
            if (sample_cp != 0 && FT_Get_Char_Index(chosen->ft, sample_cp) == 0) {
                for (size_t i = 1; i < slots.size(); ++i) {
                    if (FT_Get_Char_Index(slots[i].ft, sample_cp) != 0) {
                        chosen = &slots[i];
                        break;
                    }
                }
            }
        }

        // Only update pixel size when size actually changes (never flip load_flags!).
        if (chosen->px_size != px_size) {
            FT_Set_Pixel_Sizes(chosen->ft, 0, static_cast<FT_UInt>(px_size));
            chosen->px_size = px_size;
            hb_ft_font_changed(chosen->hb);
        }
        return chosen;
    }

    int shape_run(const ScriptRun& run, int px_size, int letter_spacing_px,
                  FontSlot*& out_slot, unsigned int& out_count,
                  hb_glyph_info_t*& out_infos, hb_glyph_position_t*& out_pos,
                  int& out_extra_sp) {
        out_slot = pick_font_for_run(run, px_size);
        out_extra_sp = 0;
        if (!out_slot) {
            out_count = 0;
            return 0;
        }
        hb_buffer_clear_contents(hb_buf);
        hb_buffer_add_utf8(hb_buf, run.text.data(), static_cast<int>(run.text.size()), 0,
                           static_cast<int>(run.text.size()));

        if (run.script == ScriptKind::Arabic) {
            hb_buffer_set_direction(hb_buf, HB_DIRECTION_RTL);
            hb_buffer_set_script(hb_buf, HB_SCRIPT_ARABIC);
            hb_buffer_set_language(hb_buf, hb_language_from_string("ar", 2));
        } else if (run.script == ScriptKind::Bengali) {
            hb_buffer_set_direction(hb_buf, HB_DIRECTION_LTR);
            hb_buffer_set_script(hb_buf, HB_SCRIPT_BENGALI);
            hb_buffer_set_language(hb_buf, hb_language_from_string("bn", 2));
        } else if (run.script == ScriptKind::PreShaped) {
            hb_buffer_set_direction(hb_buf, HB_DIRECTION_LTR);
            hb_buffer_set_script(hb_buf, HB_SCRIPT_LATIN);
            out_extra_sp = 0;  // Never break pre-shaped Bangla matra bars
        } else {
            hb_buffer_set_direction(hb_buf, HB_DIRECTION_LTR);
            hb_buffer_set_script(hb_buf, HB_SCRIPT_LATIN);
            uint32_t cp = first_meaningful_cp(run.text);
            if (!avocado::utf8::is_preshaped_script_cp(cp)) out_extra_sp = letter_spacing_px;
        }
        hb_shape(out_slot->hb, hb_buf, nullptr, 0);

        out_infos = hb_buffer_get_glyph_infos(hb_buf, &out_count);
        out_pos = hb_buffer_get_glyph_positions(hb_buf, &out_count);
        int adv_26_6 = 0;
        for (unsigned int i = 0; i < out_count; ++i) adv_26_6 += out_pos[i].x_advance;
        int w = (adv_26_6 + 32) >> 6;
        if (out_extra_sp > 0 && out_count > 1) {
            w += static_cast<int>(out_count - 1) * out_extra_sp;
        }
        return w;
    }

    const CachedShapedWord& get_shaped_word(std::string_view word, int px_size, int letter_spacing_px) {
        uint8_t idx = 255;
        for (uint8_t i = 0; i < 2; ++i) {
            if (word_banks[i].px == px_size && word_banks[i].lsp == letter_spacing_px) {
                idx = i;
                break;
            }
        }
        if (idx == 255) {
            idx = (word_banks[0].px == 0) ? 0u : static_cast<uint8_t>(1u - word_bank_mru);
            word_banks[idx].clear();
            word_banks[idx].px = px_size;
            word_banks[idx].lsp = letter_spacing_px;
        }
        word_bank_mru = idx;
        WordCacheBank& bank = word_banks[idx];
        auto wit = bank.map.find(word);
        if (wit != bank.map.end()) {
            bank.order.splice(bank.order.begin(), bank.order, wit->second.lru_it);
            return wit->second;
        }

        CachedShapedWord entry;
        split_script_runs(word, scratch_runs);
        entry.runs.reserve(scratch_runs.size());
        int total_w = 0;
        for (const auto& r : scratch_runs) {
            FontSlot* slot = nullptr;
            unsigned int cnt = 0;
            hb_glyph_info_t* infos = nullptr;
            hb_glyph_position_t* pos = nullptr;
            int esp = 0;
            total_w += shape_run(r, px_size, letter_spacing_px, slot, cnt, infos, pos, esp);
            if (!slot || cnt == 0) continue;
            ShapedRun sr;
            sr.slot_idx = slot_index(slot);
            sr.extra_sp = static_cast<int16_t>(esp);
            sr.glyphs.resize(cnt);
            for (unsigned int g = 0; g < cnt; ++g) {
                sr.glyphs[g] = {infos[g].codepoint, pos[g].x_offset, pos[g].y_offset,
                                pos[g].x_advance, pos[g].y_advance};
            }
            entry.runs.push_back(std::move(sr));
        }
        entry.advance_px = total_w;

        while (bank.map.size() >= bank.cap && !bank.order.empty()) {
            bank.map.erase(std::string_view(bank.order.back()));
            bank.order.pop_back();
        }
        bank.order.emplace_front(word);
        entry.lru_it = bank.order.begin();
        auto res = bank.map.emplace(std::string_view(bank.order.front()), std::move(entry));
        return res.first->second;
    }

    int measure_word(std::string_view word, int px_size, int letter_spacing_px) {
        if (slots.empty() || word.empty()) return 0;
        // Fast ASCII Latin path: direct cached advance lookup (zero heap allocs, zero HarfBuzz)
        if (slots[0].has_latin && is_pure_ascii_word(word)) {
            FontSlot& s0 = slots[0];
            ensure_ascii_metrics(s0, px_size);
            const AsciiMetricsSlot& am = s0.active_ascii();
            int32_t adv_26_6 = 0;
            FT_UInt prev_gid = 0;
            unsigned char prev_c = 0;
            bool ok = true;
            for (unsigned char c : word) {
                FT_UInt gid = am.ascii_gid[c];
                if (gid == 0) {
                    ok = false;
                    break;
                }
                if (prev_gid && s0.has_kerning) {
                    adv_26_6 += get_ascii_kern_26_6(s0, prev_c, c, prev_gid, gid);
                }
                adv_26_6 += am.ascii_adv_26_6[c];
                prev_gid = gid;
                prev_c = c;
            }
            if (ok) {
                int w = (adv_26_6 + 32) >> 6;
                if (letter_spacing_px > 0 && word.size() > 1) {
                    w += static_cast<int>(word.size() - 1) * letter_spacing_px;
                }
                return w;
            }
        }
        return get_shaped_word(word, px_size, letter_spacing_px).advance_px;
    }
};


}  // namespace avocado

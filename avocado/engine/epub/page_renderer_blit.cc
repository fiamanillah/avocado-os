#include "avocado/engine/epub/page_renderer_internal.h"
#include "avocado/engine/epub/cover_cache.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace avocado {

using namespace pr_internal;

const lv_image_dsc_t* PageRenderer::render_page(const RenderedPage& page,
                                                std::vector<WordBox>& out_words,
                                                const std::unordered_set<int>* highlighted_lines,
                                                int sel_start_word, int sel_end_word,
                                                const std::vector<std::pair<int, int>>* highlighted_word_ranges) {
    out_words.clear();
    const uint8_t bg_val = style_.dark_mode ? (style_.anti_aliasing ? 0x11 : 0x00) : 0xFF;
    const size_t want_sz = static_cast<size_t>(std::max(1, style_.width)) *
                           static_cast<size_t>(std::max(1, style_.height));
    if (pixels_.size() != want_sz || img_dsc_.data != pixels_.data()) {
        pixels_.assign(want_sz, bg_val);
        img_dsc_.header.magic = LV_IMAGE_HEADER_MAGIC;
        img_dsc_.header.cf = LV_COLOR_FORMAT_L8;
        img_dsc_.header.flags = 0;
        img_dsc_.header.w = static_cast<uint32_t>(style_.width);
        img_dsc_.header.h = static_cast<uint32_t>(style_.height);
        img_dsc_.header.stride = static_cast<uint32_t>(style_.width);
        img_dsc_.header.reserved_2 = 0;
        img_dsc_.data_size = static_cast<uint32_t>(pixels_.size());
        img_dsc_.data = pixels_.data();
        img_dsc_.reserved = nullptr;
        img_dsc_.reserved_2 = nullptr;
    } else {
        std::memset(pixels_.data(), bg_val, pixels_.size());
    }
    if (impl_->slots.empty()) return &img_dsc_;

    const int eff_mx = effective_margin_x();

    // Nonlinear E-Ink Contrast gamma curve + Light-weight attenuation
    // Weight levels 2..5 use genuine FreeType vector FT_Outline_Embolden!
    static const float kEmboldenFactor[6] = {0.0f, 0.0f, 1.40f, 2.85f, 4.35f, 5.95f};
    static const float kContrastGamma[4] = {1.32f, 1.00f, 0.68f, 0.42f};
    static const float kContrastMaxInk[4] = {0.78f, 1.00f, 1.00f, 1.00f};

    const int wl = std::clamp(style_.weight_level, 0, 5);
    const int cl = std::clamp(static_cast<int>(style_.contrast), 0, 3);
    if (impl_->lut_wl != wl || impl_->lut_cl != cl || impl_->lut_aa != style_.anti_aliasing) {
        const float gamma = kContrastGamma[cl];
        const float max_ink = kContrastMaxInk[cl] * (wl == 0 ? 0.78f : 1.0f);
        for (int i = 0; i < 256; ++i) {
            float norm = static_cast<float>(i) / 255.0f;
            float shaped = (i == 0) ? 0.0f : std::pow(norm, gamma) * max_ink;
            int a = std::clamp(static_cast<int>(shaped * 255.0f + 0.5f), 0, 255);
            if (!style_.anti_aliasing) {
                a = (a >= 104) ? 255 : 0;
            }
            impl_->alpha_lut[i] = static_cast<uint8_t>(a);
        }
        impl_->lut_wl = wl;
        impl_->lut_cl = cl;
        impl_->lut_aa = style_.anti_aliasing;
    }
    const uint8_t* alpha_lut = impl_->alpha_lut;

    // Crisp Page Frame (Thin / Double) — guaranteed OUTSIDE eff_mx / eff_my so it NEVER overlaps content!
    const uint8_t frame_col = style_.dark_mode ? 0x66 : 0x88;
    if (style_.page_frame == 1) {
        draw_rect_outline(pixels_, style_.width, style_.height, 10, 10,
                          style_.width - 11, style_.height - 11, frame_col, 2);
    } else if (style_.page_frame == 2) {
        draw_rect_outline(pixels_, style_.width, style_.height, 8, 8,
                          style_.width - 9, style_.height - 9, frame_col, 2);
        draw_rect_outline(pixels_, style_.width, style_.height, 15, 15,
                          style_.width - 16, style_.height - 16, frame_col, 1);
    }

    const int head_size = style_.font_size + 6;
    static constexpr int kWordSpNumR[3] = {4, 5, 7};
    const int space_w = std::max(5, (style_.font_size * kWordSpNumR[std::min<uint8_t>(style_.word_spacing, 2)]) / 15);
    const int head_space_w = std::max(6, (head_size * kWordSpNumR[std::min<uint8_t>(style_.word_spacing, 2)]) / 15);
    const uint8_t hl_bg = style_.dark_mode ? 0x3E : 0xCC;
    const uint8_t hl_accent = style_.dark_mode ? 0xDD : 0x22;
    const uint8_t sel_bg = style_.dark_mode ? 0xEE : 0x11;
    const uint8_t sel_bar = style_.dark_mode ? 0xFF : 0x00;
    const uint8_t rule_col = style_.dark_mode ? 0x55 : 0x99;

    const bool has_sel = (sel_start_word >= 0 && sel_end_word >= 0);
    const int sel_lo = has_sel ? std::min(sel_start_word, sel_end_word) : -1;
    const int sel_hi = has_sel ? std::max(sel_start_word, sel_end_word) : -1;

    std::vector<std::pair<int, int>> merged_hls;
    if (highlighted_word_ranges && !highlighted_word_ranges->empty()) {
        merged_hls.reserve(highlighted_word_ranges->size());
        for (const auto& hr : *highlighted_word_ranges) {
            merged_hls.emplace_back(std::min(hr.first, hr.second), std::max(hr.first, hr.second));
        }
        std::sort(merged_hls.begin(), merged_hls.end(),
                  [](const auto& a, const auto& b) {
                      return a.first != b.first ? a.first < b.first : a.second < b.second;
                  });
        size_t w = 0;
        for (size_t i = 0; i < merged_hls.size(); ++i) {
            if (w == 0 || merged_hls[i].first > merged_hls[w - 1].second + 1) {
                merged_hls[w++] = merged_hls[i];
            } else if (merged_hls[i].second > merged_hls[w - 1].second) {
                merged_hls[w - 1].second = merged_hls[i].second;
            }
        }
        merged_hls.resize(w);
    }
    size_t hl_cursor = 0;

    int global_word_idx = 0;

    struct LineWordPos {
        int x;
        int w;
        int word_idx;
        const std::string* word;
        int16_t link_idx;
    };
    std::vector<LineWordPos> lpos;
    lpos.reserve(32);

    for (int li = 0; li < static_cast<int>(page.lines.size()); ++li) {
        const auto& line = page.lines[static_cast<size_t>(li)];

        // --- Embedded Image Blit (16.16 fixed-point bilinear grayscale + LUT 16-level E-Ink quantization) ---
        if (line.is_image) {
            const DecodedGrayImage* img = impl_->get_image(line.image_href, line.image_w, line.image_h);
            if (img && img->w > 0 && img->h > 0 && line.image_w > 0 && line.image_h > 0) {
                const bool invert_rule = (style_.dark_mode && line.image_h <= 12);
                const int ic = static_cast<int>(style_.image_contrast);
                if (impl_->img_lut_contrast != ic || impl_->img_lut_invert != invert_rule) {
                    const float ig = (ic != 5)
                                         ? (0.65f + (static_cast<float>(std::min(ic, 10)) / 5.0f) * 0.35f)
                                         : 1.0f;
                    for (int v = 0; v < 256; ++v) {
                        float vf = static_cast<float>(v);
                        if (ic != 5) vf = 128.0f + (vf - 128.0f) * ig;
                        int val = std::clamp(static_cast<int>(vf + 0.5f), 0, 255);
                        if (invert_rule) val = 255 - val;
                        impl_->img_lut[v] = static_cast<uint8_t>(((val + 8) / 17) * 17);
                    }
                    impl_->img_lut_contrast = ic;
                    impl_->img_lut_invert = invert_rule;
                }
                const uint8_t* img_lut = impl_->img_lut;

                const int dw = line.image_w;
                const int dh = line.image_h;
                if (img->w == dw && img->h == dh) {
                    for (int dy = 0; dy < dh; ++dy) {
                        int py = line.y + dy;
                        if (py < 0 || py >= style_.height) continue;
                        uint8_t* dst_row = &pixels_[static_cast<size_t>(py) * style_.width];
                        const uint8_t* src_row = &img->gray[static_cast<size_t>(dy) * img->w];
                        int x0 = std::max(0, -line.x_start);
                        int x1 = std::min(dw, style_.width - line.x_start);
                        for (int dx = x0; dx < x1; ++dx) {
                            dst_row[line.x_start + dx] = img_lut[src_row[dx]];
                        }
                    }
                } else {
                    const uint32_t step_x = static_cast<uint32_t>((static_cast<uint64_t>(img->w) << 16) / static_cast<uint32_t>(dw));
                    const uint32_t step_y = static_cast<uint32_t>((static_cast<uint64_t>(img->h) << 16) / static_cast<uint32_t>(dh));
                    const int max_sx = img->w - 1;
                    const int max_sy = img->h - 1;
                    const int x0 = std::max(0, -line.x_start);
                    const int x1 = std::min(dw, style_.width - line.x_start);
                    for (int dy = 0; dy < dh; ++dy) {
                        int py = line.y + dy;
                        if (py < 0 || py >= style_.height) continue;
                        int64_t sy_fp = static_cast<int64_t>(dy) * step_y + (step_y >> 1) - 32768;
                        if (sy_fp < 0) sy_fp = 0;
                        int sy0 = static_cast<int>(sy_fp >> 16);
                        if (sy0 > max_sy) { sy0 = max_sy; sy_fp = static_cast<int64_t>(max_sy) << 16; }
                        int sy1 = (sy0 < max_sy) ? (sy0 + 1) : max_sy;
                        uint32_t wy1 = static_cast<uint32_t>((sy_fp & 0xFFFF) >> 8);
                        uint32_t wy0 = 256u - wy1;
                        uint8_t* dst_row = &pixels_[static_cast<size_t>(py) * style_.width];
                        const uint8_t* src0 = &img->gray[static_cast<size_t>(sy0) * img->w];
                        const uint8_t* src1 = &img->gray[static_cast<size_t>(sy1) * img->w];

                        int64_t sx_fp = static_cast<int64_t>(x0) * step_x + (step_x >> 1) - 32768;
                        const int64_t max_sx_fp = static_cast<int64_t>(max_sx) << 16;
                        const uint8_t edge_l = img_lut[std::min<uint32_t>(255u, (src0[0] * wy0 + src1[0] * wy1 + 128u) >> 8)];
                        const uint8_t edge_r = img_lut[std::min<uint32_t>(255u, (src0[max_sx] * wy0 + src1[max_sx] * wy1 + 128u) >> 8)];
                        int dx = x0;
                        while (dx < x1 && sx_fp < 0) {
                            dst_row[line.x_start + dx] = edge_l;
                            ++dx;
                            sx_fp += step_x;
                        }
                        while (dx < x1 && sx_fp < max_sx_fp) {
                            const int sx0 = static_cast<int>(sx_fp >> 16);
                            const uint32_t wx1 = static_cast<uint32_t>((sx_fp & 0xFFFF) >> 8);
                            const uint32_t wx0 = 256u - wx1;
                            const uint32_t top = (src0[sx0] * wx0 + src0[sx0 + 1] * wx1) >> 8;
                            const uint32_t bot = (src1[sx0] * wx0 + src1[sx0 + 1] * wx1) >> 8;
                            const uint32_t val = (top * wy0 + bot * wy1 + 128u) >> 8;
                            dst_row[line.x_start + dx] = img_lut[val < 255u ? val : 255u];
                            ++dx;
                            sx_fp += step_x;
                        }
                        while (dx < x1) {
                            dst_row[line.x_start + dx] = edge_r;
                            ++dx;
                        }
                    }
                }
                if (style_.dark_mode && line.image_h > 20) {
                    draw_rect_outline(pixels_, style_.width, style_.height,
                                      line.x_start, line.y,
                                      line.x_start + line.image_w - 1, line.y + line.image_h - 1,
                                      0x55, 1);
                }
            }
            continue;
        }

        const int px = line.is_heading ? head_size : style_.font_size;
        const int baseline_y = line.y + static_cast<int>(px * 0.85f);

        // Saved highlight band behind line
        if (highlighted_lines && highlighted_lines->count(li) > 0) {
            int y0 = std::max(0, line.y);
            int y1 = std::min(style_.height - 1, line.y + px + 4);
            int x0 = std::clamp(line.x_start - 4, 0, style_.width - 1);
            int x1 = std::clamp(line.x_start + (line.justify ? line.avail_width : line.total_width) + 4,
                                0, style_.width - 1);
            if (x0 <= x1) {
                for (int y = y0; y <= y1; ++y) {
                    uint8_t* row = pixels_.data() + static_cast<size_t>(y) * style_.width;
                    std::fill(row + x0, row + x1 + 1, hl_bg);
                }
                draw_hline(pixels_, style_.width, style_.height, x0, x1, y1, hl_accent, false);
                draw_hline(pixels_, style_.width, style_.height, x0, x1, std::max(0, y1 - 1), hl_accent, false);
            }
        }

        // Optional Ruled Lines (clipped cleanly inside eff_mx)
        if (style_.ruled_lines > 0) {
            draw_hline(pixels_, style_.width, style_.height, eff_mx,
                       style_.width - eff_mx, baseline_y + 5,
                       rule_col, style_.ruled_lines == 2);
        }

        const int line_space_w = line.is_heading ? head_space_w : space_w;
        const size_t n = line.words.size();
        float gap_f = static_cast<float>(line_space_w);
        if (line.justify && n >= 2 && line.avail_width > line.total_width) {
            int extra = line.avail_width - line.total_width;
            float cand = static_cast<float>(line_space_w) +
                         static_cast<float>(extra) / static_cast<float>(n - 1);
            gap_f = std::min(cand, static_cast<float>(line_space_w) * 3.2f);
        }

        // Pre-compute word X boxes for this line so multi-word selection spans seamlessly across gaps!
        lpos.clear();
        lpos.reserve(n);
        float pen_x_f = static_cast<float>(line.x_start);
        for (size_t idx = 0; idx < n; ++idx) {
            const size_t src_idx = line.is_rtl_line ? (n - 1 - idx) : idx;
            const std::string& w = line.words[src_idx];
            int ww = (src_idx < line.word_widths.size())
                         ? line.word_widths[src_idx]
                         : impl_->measure_word(w, px, style_.letter_spacing_px);
            int16_t li_link = (src_idx < line.word_link_idx.size()) ? line.word_link_idx[src_idx] : -1;
            int wx = static_cast<int>(pen_x_f + 0.5f);
            lpos.push_back({wx, ww, global_word_idx, &w, li_link});
            out_words.push_back({wx, line.y, ww, px + 4, li, w, li_link,
                                 line.para_idx, line.word_para_idx(src_idx)});
            ++global_word_idx;
            pen_x_f += static_cast<float>(ww) + gap_f;
        }

        // Paint inline link underlines & subtle footnote badges BEHIND glyphs
        if (!line.word_link_idx.empty() && !page.links.empty()) {
            const uint8_t fn_bg = style_.dark_mode ? 0x34 : 0xDC;
            const uint8_t fn_line = style_.dark_mode ? 0xEE : 0x11;
            const uint8_t lnk_line = style_.dark_mode ? 0xEE : 0x11;
            const int ul_y = std::min(style_.height - 2, baseline_y + 4);
            for (size_t i = 0; i < lpos.size(); ) {
                int16_t lk = lpos[i].link_idx;
                if (lk < 0 || static_cast<size_t>(lk) >= page.links.size()) {
                    ++i;
                    continue;
                }
                size_t j = i;
                while (j + 1 < lpos.size() && lpos[j + 1].link_idx == lk) ++j;
                bool any_selected = false;
                if (has_sel) {
                    for (size_t k = i; k <= j; ++k) {
                        if (lpos[k].word_idx >= sel_lo && lpos[k].word_idx <= sel_hi) {
                            any_selected = true;
                            break;
                        }
                    }
                }
                if (!any_selected) {
                    const bool is_fn = page.links[static_cast<size_t>(lk)].is_footnote;
                    const int x0 = std::clamp(lpos[i].x - (is_fn ? 3 : 0), 0, style_.width - 1);
                    const int x1 = std::clamp(lpos[j].x + lpos[j].w + (is_fn ? 3 : 0), 0, style_.width - 1);
                    if (is_fn && x0 <= x1) {
                        int y0 = std::max(0, line.y);
                        int y1 = std::min(style_.height - 1, line.y + px + 3);
                        for (int y = y0; y <= y1; ++y) {
                            uint8_t* row = pixels_.data() + static_cast<size_t>(y) * style_.width;
                            std::fill(row + x0, row + x1 + 1, fn_bg);
                        }
                        draw_hline(pixels_, style_.width, style_.height, x0, x1, ul_y, fn_line, false);
                        draw_hline(pixels_, style_.width, style_.height, x0, x1, ul_y + 1, fn_line, false);
                    } else if (x0 <= x1) {
                        draw_hline_dashed(pixels_, style_.width, style_.height, x0, x1, ul_y, lnk_line, 8, 5);
                        draw_hline_dashed(pixels_, style_.width, style_.height, x0, x1, ul_y + 1, lnk_line, 8, 5);
                    }
                }
                i = j + 1;
            }
        }

        // Paint word-exact saved highlights BEHIND glyphs on this line (O(1) per overlapping highlight)
        if (!merged_hls.empty() && !lpos.empty()) {
            const int line_w_lo = lpos.front().word_idx;
            const int line_w_hi = lpos.back().word_idx;
            while (hl_cursor < merged_hls.size() && merged_hls[hl_cursor].second < line_w_lo) {
                ++hl_cursor;
            }
            if (hl_cursor < merged_hls.size() && merged_hls[hl_cursor].first <= line_w_hi) {
                const int y0 = std::max(0, line.y);
                const int y1 = std::min(style_.height - 1, line.y + px + 4);
                for (size_t hi = hl_cursor; hi < merged_hls.size() && merged_hls[hi].first <= line_w_hi; ++hi) {
                    const int idx0 = std::max(0, merged_hls[hi].first - line_w_lo);
                    const int idx1 = std::min<int>(static_cast<int>(lpos.size()) - 1, merged_hls[hi].second - line_w_lo);
                    if (idx0 > idx1) continue;
                    const int x0 = std::clamp(lpos[static_cast<size_t>(idx0)].x - 3, 0, style_.width - 1);
                    const int x1 = std::clamp(lpos[static_cast<size_t>(idx1)].x + lpos[static_cast<size_t>(idx1)].w + 3, 0, style_.width - 1);
                    if (x0 <= x1) {
                        for (int y = y0; y <= y1; ++y) {
                            uint8_t* row = pixels_.data() + static_cast<size_t>(y) * style_.width;
                            std::fill(row + x0, row + x1 + 1, hl_bg);
                        }
                    }
                    draw_hline(pixels_, style_.width, style_.height, x0, x1, y1, hl_accent, false);
                    draw_hline(pixels_, style_.width, style_.height, x0, x1, std::max(0, y1 - 1), hl_accent, false);
                }
            }
        }

        // Paint active multi-word selection band BEHIND glyphs (high-contrast inverted E-Ink selection)
        if (has_sel) {
            int span_x0 = -1, span_x1 = -1;
            bool is_start_line = false, is_end_line = false;
            for (const auto& lw : lpos) {
                if (lw.word_idx >= sel_lo && lw.word_idx <= sel_hi) {
                    if (span_x0 < 0) span_x0 = lw.x - 4;
                    span_x1 = lw.x + lw.w + 4;
                    if (lw.word_idx == sel_lo) is_start_line = true;
                    if (lw.word_idx == sel_hi) is_end_line = true;
                }
            }
            if (span_x0 >= 0 && span_x1 > span_x0) {
                int y0 = std::max(0, line.y - 2);
                int y1 = std::min(style_.height - 1, line.y + px + 4);
                int x0 = std::clamp(span_x0, 0, style_.width - 1);
                int x1 = std::clamp(span_x1, 0, style_.width - 1);
                if (x0 <= x1) {
                    for (int y = y0; y <= y1; ++y) {
                        uint8_t* row = pixels_.data() + static_cast<size_t>(y) * style_.width;
                        std::fill(row + x0, row + x1 + 1, sel_bg);
                    }
                }
                const int tick_y0 = std::max(0, y0 - 3);
                const int tick_y1 = std::min(style_.height - 1, y1 + 3);
                if (is_start_line) {
                    for (int y = tick_y0; y <= tick_y1; ++y) {
                        for (int t = 0; t < 3 && x0 + t < style_.width; ++t) {
                            pixels_[static_cast<size_t>(y) * style_.width + x0 + t] = sel_bar;
                        }
                    }
                }
                if (is_end_line) {
                    for (int y = tick_y0; y <= tick_y1; ++y) {
                        for (int t = 0; t < 3 && x1 - t >= 0; ++t) {
                            pixels_[static_cast<size_t>(y) * style_.width + x1 - t] = sel_bar;
                        }
                    }
                }
            }
        }

        // Rasterize each word using cached glyph bitmaps (fast ASCII path + HarfBuzz for non-ASCII)
        const int eff_wl = line.is_heading ? std::min(5, wl + 1) : wl;
        const FT_Pos embolden_str = (eff_wl >= 2) ? static_cast<FT_Pos>(px * kEmboldenFactor[eff_wl]) : 0;
        const bool dark = style_.dark_mode;
        const bool fast_mono = !style_.anti_aliasing;

        auto blit_glyph = [&](const CachedGlyph* cg, int draw_x, int draw_y, bool inv_sel) {
            if (!cg || cg->w == 0 || cg->h == 0) return;
            const int r0 = std::max(0, -draw_y);
            const int r1 = std::min(static_cast<int>(cg->h), style_.height - draw_y);
            const int c0 = std::max(0, -draw_x);
            const int c1 = std::min(static_cast<int>(cg->w), style_.width - draw_x);
            if (r0 >= r1 || c0 >= c1) return;
            const bool light_glyph = (dark != inv_sel);
            const uint8_t target_ink = inv_sel ? (light_glyph ? 255 : 0) : (light_glyph ? 245 : 0);
            for (int row = r0; row < r1; ++row) {
                const uint8_t* src_row = &cg->pixels[static_cast<size_t>(row) * cg->w];
                uint8_t* dst_row = &pixels_[static_cast<size_t>(draw_y + row) * style_.width + draw_x];
                if (fast_mono) {
                    for (int col = c0; col < c1; ++col) {
                        if (alpha_lut[src_row[col]]) dst_row[col] = target_ink;
                    }
                } else if (light_glyph) {
                    for (int col = c0; col < c1; ++col) {
                        uint8_t a = alpha_lut[src_row[col]];
                        if (a == 0) continue;
                        uint8_t cur = dst_row[col];
                        uint8_t blended = static_cast<uint8_t>(cur + (((target_ink - cur) * a + 128) >> 8));
                        if (blended > cur) dst_row[col] = blended;
                    }
                } else {
                    for (int col = c0; col < c1; ++col) {
                        uint8_t a = alpha_lut[src_row[col]];
                        if (a == 0) continue;
                        if (a == 255) {
                            dst_row[col] = 0;
                        } else {
                            uint8_t cur = dst_row[col];
                            uint8_t blended = static_cast<uint8_t>((cur * (255 - a) + 128) >> 8);
                            if (blended < cur) dst_row[col] = blended;
                        }
                    }
                }
            }
        };

        for (const auto& lw : lpos) {
            const bool inv_sel = has_sel && lw.word_idx >= sel_lo && lw.word_idx <= sel_hi;
            int pen_x_26_6 = lw.x << 6;

            // Fast ASCII Latin render path: zero split_script_runs, zero HarfBuzz, 100% cached glyphs!
            if (impl_->slots[0].has_latin && is_pure_ascii_word(*lw.word)) {
                FontSlot& s0 = impl_->slots[0];
                impl_->ensure_ascii_metrics(s0, px);
                const AsciiMetricsSlot& am = s0.active_ascii();
                bool all_mapped = true;
                for (unsigned char c : *lw.word) {
                    if (am.ascii_gid[c] == 0) { all_mapped = false; break; }
                }
                if (all_mapped) {
                    FT_UInt prev_gid = 0;
                    unsigned char prev_c = 0;
                    const int extra_26_6 = style_.letter_spacing_px << 6;
                    for (unsigned char c : *lw.word) {
                        FT_UInt gid = am.ascii_gid[c];
                        if (prev_gid && s0.has_kerning) {
                            pen_x_26_6 += impl_->get_ascii_kern_26_6(s0, prev_c, c, prev_gid, gid);
                        }
                        const CachedGlyph* cg = impl_->get_cached_glyph(&s0, gid, px, eff_wl, embolden_str);
                        if (cg) {
                            int draw_x = ((pen_x_26_6 + 32) >> 6) + cg->left;
                            int draw_y = baseline_y - cg->top;
                            blit_glyph(cg, draw_x, draw_y, inv_sel);
                        }
                        pen_x_26_6 += am.ascii_adv_26_6[c] + extra_26_6;
                        prev_gid = gid;
                        prev_c = c;
                    }
                    continue;
                }
            }

            // Reuse cached HarfBuzz shaped glyph runs (0 HarfBuzz calls per page turn!)
            const CachedShapedWord& sw = impl_->get_shaped_word(*lw.word, px, style_.letter_spacing_px);
            for (const auto& sr : sw.runs) {
                if (sr.slot_idx >= impl_->slots.size()) continue;
                FontSlot* slot = &impl_->slots[sr.slot_idx];
                int pen_y_26_6 = 0;
                for (const auto& sg : sr.glyphs) {
                    const CachedGlyph* cg =
                        impl_->get_cached_glyph(slot, sg.gid, px, eff_wl, embolden_str);
                    if (cg) {
                        int draw_x = ((pen_x_26_6 + sg.x_offset + 32) >> 6) + cg->left;
                        int draw_y = baseline_y - ((pen_y_26_6 + sg.y_offset + 32) >> 6) - cg->top;
                        blit_glyph(cg, draw_x, draw_y, inv_sel);
                    }
                    pen_x_26_6 += sg.x_advance + (static_cast<int>(sr.extra_sp) << 6);
                    pen_y_26_6 += sg.y_advance;
                }
            }
        }
    }

    return &img_dsc_;
}

bool PageRenderer::render_page_to_buffer(
    const RenderedPage& page, std::vector<uint8_t>& dst_pixels, std::vector<WordBox>& out_words,
    const std::unordered_set<int>* highlighted_lines,
    const std::vector<std::pair<int, int>>* highlighted_word_ranges) {
    if (impl_->slots.empty() || style_.width <= 0 || style_.height <= 0) return false;
    std::swap(pixels_, dst_pixels);
    render_page(page, out_words, highlighted_lines, -1, -1, highlighted_word_ranges);
    std::swap(pixels_, dst_pixels);
    img_dsc_.header.magic = LV_IMAGE_HEADER_MAGIC;
    img_dsc_.header.cf = LV_COLOR_FORMAT_L8;
    img_dsc_.header.flags = 0;
    img_dsc_.header.w = static_cast<uint32_t>(style_.width);
    img_dsc_.header.h = static_cast<uint32_t>(style_.height);
    img_dsc_.header.stride = static_cast<uint32_t>(style_.width);
    img_dsc_.header.reserved_2 = 0;
    img_dsc_.data_size = static_cast<uint32_t>(pixels_.size());
    img_dsc_.data = pixels_.data();
    img_dsc_.reserved = nullptr;
    img_dsc_.reserved_2 = nullptr;
    return dst_pixels.size() == static_cast<size_t>(style_.width) * static_cast<size_t>(style_.height);
}

const lv_image_dsc_t* PageRenderer::swap_prerendered_buffer(std::vector<uint8_t>& src_pixels) {
    const size_t want_sz = static_cast<size_t>(std::max(1, style_.width)) *
                           static_cast<size_t>(std::max(1, style_.height));
    if (src_pixels.size() != want_sz) return nullptr;
    pixels_.swap(src_pixels);
    img_dsc_.header.magic = LV_IMAGE_HEADER_MAGIC;
    img_dsc_.header.cf = LV_COLOR_FORMAT_L8;
    img_dsc_.header.flags = 0;
    img_dsc_.header.w = static_cast<uint32_t>(style_.width);
    img_dsc_.header.h = static_cast<uint32_t>(style_.height);
    img_dsc_.header.stride = static_cast<uint32_t>(style_.width);
    img_dsc_.header.reserved_2 = 0;
    img_dsc_.data_size = static_cast<uint32_t>(pixels_.size());
    img_dsc_.data = pixels_.data();
    img_dsc_.reserved = nullptr;
    img_dsc_.reserved_2 = nullptr;
    return &img_dsc_;
}

}  // namespace avocado

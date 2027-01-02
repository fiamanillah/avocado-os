#include "avocado/engine/epub/page_renderer_internal.h"
#include "avocado/engine/epub/cover_cache.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace avocado {

using namespace pr_internal;

PageRenderer::PageRenderer() : impl_(new Impl()) {
    FT_Init_FreeType(&impl_->ft_lib);
    impl_->hb_buf = hb_buffer_create();
}

PageRenderer::~PageRenderer() {
    if (impl_) {
        impl_->clear_images();
        impl_->clear_fonts();
        if (impl_->hb_buf) hb_buffer_destroy(impl_->hb_buf);
        if (impl_->ft_lib) FT_Done_FreeType(impl_->ft_lib);
        delete impl_;
        impl_ = nullptr;
    }
}

int PageRenderer::frame_inset_px(uint8_t page_frame) {
    if (page_frame == 1) return 14;  // Outer thin frame at 10..12px
    if (page_frame == 2) return 20;  // Double frame at 8..16px
    return 0;
}

int PageRenderer::effective_margin_x() const {
    int fi = frame_inset_px(style_.page_frame);
    return (fi > 0) ? std::max(style_.margin_x, fi + 16) : style_.margin_x;
}

int PageRenderer::effective_margin_y() const {
    int fi = frame_inset_px(style_.page_frame);
    return (fi > 0) ? std::max(style_.margin_y, fi + 16) : style_.margin_y;
}

void PageRenderer::set_image_loader(ImageLoader loader) {
    impl_->clear_images();
    impl_->image_loader = std::move(loader);
}

void PageRenderer::set_image_prefix_loader(ImagePrefixLoader loader) {
    impl_->image_prefix_loader = std::move(loader);
}

void PageRenderer::clear_image_cache() {
    impl_->clear_images();
}

void PageRenderer::release_buffer() {
    impl_->clear_images();
    impl_->clear_glyphs();
    pixels_.clear();
    pixels_.shrink_to_fit();
    img_dsc_ = {};
}

void PageRenderer::release_fonts() {
    impl_->pag.active = false;
    impl_->pag.complete = true;
    impl_->pag.paragraphs = nullptr;
    impl_->clear_fonts();
    loaded_font_paths_.clear();
}

bool PageRenderer::has_fonts() const {
    return impl_ && !impl_->slots.empty();
}

size_t PageRenderer::image_cache_count() const {
    return impl_->img_cache.size();
}

bool PageRenderer::configure(const RenderStyle& style) {
    style_ = style;

    // Build deduplicated desired font list and ONLY reload FT_Face when paths actually changed!
    std::vector<std::string> desired;
    if (!style_.primary_font_path.empty()) desired.push_back(style_.primary_font_path);
    for (const auto& fb : style_.fallback_font_paths) {
        if (!fb.empty() && std::find(desired.begin(), desired.end(), fb) == desired.end()) {
            desired.push_back(fb);
        }
    }
    if (desired != loaded_font_paths_ || impl_->slots.empty()) {
        impl_->clear_fonts();
        for (const auto& p : desired) impl_->add_font(p, style_.font_size);
        loaded_font_paths_ = std::move(desired);
        ++face_reloads_;
    }
    impl_->preloaded_pag = Impl::PaginateState{};
    impl_->preloaded_pag_valid = false;

    size_t want_sz = static_cast<size_t>(std::max(1, style_.width)) *
                     static_cast<size_t>(std::max(1, style_.height));
    if (pixels_.size() != want_sz) {
        pixels_.assign(want_sz, style_.dark_mode ? 0x11 : 0xFF);
    }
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

    return !impl_->slots.empty();
}

void PageRenderer::paginate_begin(const std::vector<Paragraph>& paragraphs,
                                  std::vector<RenderedPage>& out_pages,
                                  int target_page) {
    out_pages.clear();
    auto& st = impl_->pag;
    st = Impl::PaginateState{};
    if (impl_->slots.empty()) {
        out_pages.emplace_back();
        st.complete = true;
        return;
    }

    st.paragraphs = &paragraphs;
    st.next_para_idx = 0;
    st.active = true;
    st.complete = false;
    st.eff_mx = effective_margin_x();
    st.eff_my = effective_margin_y();
    st.max_w = std::max(120, style_.width - st.eff_mx * 2);
    st.max_y = style_.height - st.eff_my;
    st.base_line_h = std::max(style_.font_size + 4,
                              (style_.font_size * style_.line_spacing_pct) / 100);
    st.head_size = style_.font_size + 6;
    st.head_line_h = std::max(st.head_size + 6, (st.head_size * style_.line_spacing_pct) / 100);
    static constexpr int kWordSpNum[3] = {4, 5, 7};
    st.space_w = std::max(5, (style_.font_size * kWordSpNum[std::min<uint8_t>(style_.word_spacing, 2)]) / 15);
    st.para_gap = style_.paragraph_spacing ? std::clamp(style_.para_spacing_px, 0, 48) : 0;
    st.indent_w = style_.first_line_indent ? (style_.font_size * 3 / 2) : 0;
    st.y = st.eff_my;
    st.cur_page = RenderedPage{};

    const int want_pages = std::max(1, target_page + 1);
    paginate_step(out_pages, want_pages);
}

bool PageRenderer::paginate_step(std::vector<RenderedPage>& out_pages, int max_pages,
                                 bool (*should_yield)(void*), void* yield_ctx) {
    auto& st = impl_->pag;
    if (!st.active || st.complete || !st.paragraphs) return false;
    if (max_pages <= 0) max_pages = 1;

    const size_t start_pages = out_pages.size();
    const auto& paragraphs = *st.paragraphs;

    auto commit_page = [&]() {
        if (!st.cur_page.lines.empty()) {
            out_pages.push_back(std::move(st.cur_page));
            st.cur_page = RenderedPage{};
        }
        st.y = st.eff_my;
    };

    while (st.next_para_idx < paragraphs.size()) {
        if (static_cast<int>(out_pages.size() - start_pages) >= max_pages) {
            return true;
        }
        if (should_yield && !out_pages.empty() && should_yield(yield_ctx)) {
            return true;
        }
        const int cur_para_idx = static_cast<int>(st.next_para_idx);
        const auto& para = paragraphs[st.next_para_idx++];

        // --- Embedded EPUB Image Block (header-only dimension probe; 0 pixel decodes during paginate!) ---
        if (!para.image_href.empty()) {
            int img_w = 0, img_h = 0;
            if (!impl_->get_image_dimensions(para.image_href, img_w, img_h) ||
                (img_w <= 2 && img_h <= 2)) {
                if (paragraphs.size() == 1 && st.cur_page.lines.empty() && out_pages.empty()) {
                    PageLayoutLine fb;
                    fb.para_idx = cur_para_idx;
                    fb.align_center = true;
                    fb.y = st.eff_my;
                    fb.words.push_back("[Cover / Image Section]");
                    fb.word_widths.push_back(impl_->measure_word(fb.words[0], style_.font_size, style_.letter_spacing_px));
                    fb.total_width = fb.word_widths[0];
                    fb.avail_width = st.max_w;
                    fb.x_start = st.eff_mx + std::max(0, (st.max_w - fb.total_width) / 2);
                    st.cur_page.first_excerpt = "[Cover / Image Section]";
                    st.cur_page.lines.push_back(std::move(fb));
                    st.y += st.base_line_h;
                }
                continue;
            }

            const int avail_h_page = std::max(120, st.max_y - st.eff_my - 8);
            float scale_w = static_cast<float>(st.max_w) / static_cast<float>(img_w);
            float scale_h = static_cast<float>(avail_h_page) / static_cast<float>(img_h);
            float scale = std::min({scale_w, scale_h, 2.0f});
            int draw_w = std::max(2, static_cast<int>(img_w * scale + 0.5f));
            int draw_h = std::max(2, static_cast<int>(img_h * scale + 0.5f));

            if (st.y + draw_h > st.max_y && !st.cur_page.lines.empty()) {
                commit_page();
            }
            if (st.y + draw_h > st.max_y) {
                float clamp_s = static_cast<float>(std::max(40, st.max_y - st.y)) / static_cast<float>(draw_h);
                draw_w = std::max(2, static_cast<int>(draw_w * clamp_s));
                draw_h = std::max(2, static_cast<int>(draw_h * clamp_s));
            }

            PageLayoutLine img_line;
            img_line.is_image = true;
            img_line.image_href = para.image_href;
            img_line.image_w = draw_w;
            img_line.image_h = draw_h;
            img_line.para_idx = cur_para_idx;
            img_line.x_start = st.eff_mx + std::max(0, (st.max_w - draw_w) / 2);
            if (st.cur_page.lines.empty() && draw_h > avail_h_page * 65 / 100) {
                img_line.y = st.eff_my + std::max(0, (avail_h_page - draw_h) / 2);
                st.cur_page.lines.push_back(std::move(img_line));
                if (st.cur_page.first_excerpt.empty()) st.cur_page.first_excerpt = "[Illustration]";
                commit_page();
            } else {
                img_line.y = st.y;
                st.cur_page.lines.push_back(std::move(img_line));
                if (st.cur_page.first_excerpt.empty()) st.cur_page.first_excerpt = "[Illustration]";
                st.y += draw_h + std::max(10, st.para_gap);
            }
            continue;
        }

        auto& words = impl_->scratch_words;
        split_words_into(para.text, words);
        if (words.empty()) continue;

        // Optional per-word mapping to para.links index (empty on normal prose!)
        std::vector<int16_t> para_word_link;
        if (!para.links.empty()) {
            para_word_link.assign(words.size(), -1);
            for (int li = 0; li < static_cast<int>(para.links.size()); ++li) {
                const auto& il = para.links[static_cast<size_t>(li)];
                size_t sw = std::min<size_t>(il.start_word, words.size());
                size_t ew = std::min<size_t>(il.end_word, words.size() - 1);
                for (size_t wi = sw; wi <= ew; ++wi) {
                    para_word_link[wi] = static_cast<int16_t>(li);
                }
            }
        }
        // Maps InlineLink index -> PageLink index on the CURRENT page (cleared when page commits)
        std::vector<int16_t> cur_page_link_map(para.links.size(), -1);
        size_t mapped_for_page_count = out_pages.size();

        const int px = para.is_heading ? st.head_size : style_.font_size;
        const int lh = para.is_heading ? st.head_line_h : st.base_line_h;
        static constexpr int kWordSpNumP[3] = {4, 5, 7};
        const int head_space_w = std::max(6, (st.head_size * kWordSpNumP[std::min<uint8_t>(style_.word_spacing, 2)]) / 15);
        const int line_space_w = para.is_heading ? head_space_w : st.space_w;
        if (para.is_heading && st.y > st.eff_my) st.y += std::max(6, style_.font_size / 3);

        bool unicode_rtl_para = false;
        if (para.is_rtl && !words.empty() && avocado::utf8::is_arabic_cp(first_meaningful_cp(words[0]))) {
            unicode_rtl_para = true;
        }

        PageLayoutLine line;
        line.is_heading = para.is_heading;
        line.align_center = para.align_center;
        line.align_right = para.align_right;
        line.is_rtl_line = unicode_rtl_para;
        line.para_idx = cur_para_idx;
        line.para_word_offset = 0;
        std::vector<int16_t> line_inline_links;
        bool first_line_of_para = true;
        int line_w = 0;
        int line_start_wi = 0;

        auto cur_line_indent = [&]() -> int {
            bool allow = first_line_of_para && !para.is_heading && !para.align_center &&
                         !para.align_right && !unicode_rtl_para &&
                         (style_.text_align == 0 || style_.text_align == 1);
            return allow ? st.indent_w : 0;
        };

        auto flush_line = [&](bool is_last_line_of_para) {
            if (line.words.empty()) return;
            line.para_word_offset = line_start_wi;
            if (st.y + lh > st.max_y && !st.cur_page.lines.empty()) commit_page();
            // Reset per-page map if commit_page() just moved us to a fresh page
            if (out_pages.size() != mapped_for_page_count) {
                std::fill(cur_page_link_map.begin(), cur_page_link_map.end(), -1);
                mapped_for_page_count = out_pages.size();
            }
            // Register PageLink entries on the FINAL owning st.cur_page
            if (!line_inline_links.empty()) {
                line.word_link_idx.assign(line.words.size(), -1);
                for (size_t k = 0; k < line_inline_links.size(); ++k) {
                    int16_t il_idx = line_inline_links[k];
                    if (il_idx < 0 || static_cast<size_t>(il_idx) >= para.links.size()) continue;
                    int16_t& pg_idx = cur_page_link_map[static_cast<size_t>(il_idx)];
                    if (pg_idx < 0) {
                        const auto& il = para.links[static_cast<size_t>(il_idx)];
                        PageLink pl;
                        pl.target_href = il.target_href;
                        pl.fragment = il.fragment;
                        pl.is_footnote = il.is_footnote;
                        pl.label = line.words[k];
                        if (pl.label.size() > 28) pl.label.resize(28);
                        pg_idx = static_cast<int16_t>(std::min<size_t>(st.cur_page.links.size(), 32766));
                        st.cur_page.links.push_back(std::move(pl));
                    }
                    line.word_link_idx[k] = pg_idx;
                }
            }

            int ind = cur_line_indent();
            int avail = std::max(60, st.max_w - ind);
            line.y = st.y;
            line.total_width = line_w;
            line.avail_width = avail;

            if (line.align_center ||
                (line.is_heading && !line.align_right && !line.is_rtl_line && !para.align_left_explicit)) {
                line.x_start = st.eff_mx + std::max(0, (st.max_w - line_w) / 2);
                line.justify = false;
            } else if (line.align_right || line.is_rtl_line) {
                line.x_start = style_.width - st.eff_mx - line_w;
                line.justify = false;
            } else if (para.align_left_explicit) {
                line.x_start = st.eff_mx + ind;
                line.justify = false;
            } else if (style_.text_align == 2) {
                line.x_start = st.eff_mx + std::max(0, (st.max_w - line_w) / 2);
                line.justify = false;
            } else if (style_.text_align == 3) {
                line.x_start = style_.width - st.eff_mx - line_w;
                line.justify = false;
            } else {
                line.x_start = st.eff_mx + ind;
                line.justify = (style_.text_align == 1 && !is_last_line_of_para && !line.is_heading &&
                                line.words.size() >= 2);
            }

            if (st.cur_page.first_excerpt.empty()) {
                for (size_t k = 0; k < line.words.size() && st.cur_page.first_excerpt.size() < 48; ++k) {
                    if (k) st.cur_page.first_excerpt.push_back(' ');
                    st.cur_page.first_excerpt += line.words[k];
                }
            }
            st.cur_page.lines.push_back(std::move(line));
            st.y += lh;
            first_line_of_para = false;
            line = PageLayoutLine{};
            line.is_heading = para.is_heading;
            line.align_center = para.align_center;
            line.align_right = para.align_right;
            line.is_rtl_line = unicode_rtl_para;
            line.para_idx = cur_para_idx;
            line_inline_links.clear();
            line_w = 0;
        };

        auto is_cjk_cp = [](uint32_t cp) {
            return (cp >= 0x3040 && cp <= 0x30FF) || (cp >= 0x3400 && cp <= 0x9FFF) ||
                   (cp >= 0xAC00 && cp <= 0xD7AF) || (cp >= 0xF900 && cp <= 0xFAFF);
        };
        auto has_natural_breaks = [&](const std::string& w) {
            if (w.find("\xe2\x80\x94") != std::string::npos ||
                w.find("\xe2\x80\x93") != std::string::npos ||
                w.find("\xc2\xa0") != std::string::npos) {
                return true;
            }
            for (size_t i = 0; i < w.size();) {
                uint32_t cp = avocado::utf8::decode_next(w, i);
                if (is_cjk_cp(cp)) return true;
                if ((cp == '-' || cp == '/') && i < w.size()) return true;
            }
            return false;
        };
        auto push_piece = [&](std::string piece, int pw, int src_wi, bool is_split_piece) {
            int avail = std::max(60, st.max_w - cur_line_indent());
            int add_w = line.words.empty() ? pw : (line_space_w + pw);
            if (!line.words.empty() && line_w + add_w > avail) {
                flush_line(false);
                avail = std::max(60, st.max_w - cur_line_indent());
                add_w = pw;
            }
            if (line.words.empty()) line_start_wi = src_wi;
            if (is_split_piece && line.word_para_indices.empty()) {
                line.word_para_indices.reserve(line.words.size() + 4);
                for (size_t k = 0; k < line.words.size(); ++k) {
                    line.word_para_indices.push_back(line_start_wi + static_cast<int>(k));
                }
            }
            if (!line.word_para_indices.empty()) {
                line.word_para_indices.push_back(src_wi);
            }
            line.words.push_back(std::move(piece));
            line.word_widths.push_back(pw);
            if (!para_word_link.empty()) {
                int16_t pl_idx = para_word_link[static_cast<size_t>(src_wi)];
                if (pl_idx >= 0) {
                    if (line_inline_links.empty()) line_inline_links.assign(line.words.size() - 1, -1);
                    line_inline_links.push_back(pl_idx);
                } else if (!line_inline_links.empty()) {
                    line_inline_links.push_back(-1);
                }
            }
            line_w += add_w;
        };
        auto emit_wrapped_token = [&](std::string tok, int tok_w, int src_wi) {
            int fresh_avail = std::max(60, st.max_w - cur_line_indent());
            bool need_split = (tok_w > fresh_avail) ||
                              (!line.words.empty() && line_w + line_space_w + tok_w > fresh_avail && has_natural_breaks(tok));
            if (!need_split) {
                push_piece(std::move(tok), tok_w, src_wi, false);
                return;
            }
            // Collect UTF-8 byte offsets where breaks are allowed cleanly (after hyphens/dashes/slashes or before CJK).
            auto& cuts = impl_->scratch_cuts;
            cuts.clear();
            size_t pos = 0;
            while (pos < tok.size()) {
                size_t cur_pos = pos;
                uint32_t cp = avocado::utf8::decode_next(tok, pos);
                if (is_cjk_cp(cp)) {
                    if (cur_pos > 0 && (cuts.empty() || cuts.back() != cur_pos)) cuts.push_back(cur_pos);
                    if (pos < tok.size()) cuts.push_back(pos);
                } else if ((cp == '-' || cp == '/' || cp == 0x2013 || cp == 0x2014 || cp == 0x00A0) &&
                           pos < tok.size() && cur_pos > 0) {
                    cuts.push_back(pos);
                }
            }
            size_t seg_start = 0;
            size_t ci = 0;
            while (seg_start < tok.size()) {
                int avail_here = std::max(60, st.max_w - cur_line_indent());
                int rem_on_line = line.words.empty() ? avail_here : std::max(0, avail_here - line_w - line_space_w);
                size_t best_end = seg_start;
                int best_w = 0;
                // Greedily consume natural segments that fit on the current line (or on a fresh line).
                auto try_fit = [&](int limit_w) {
                    best_end = seg_start;
                    best_w = 0;
                    const std::string_view tv(tok);
                    for (size_t k = ci; k < cuts.size(); ++k) {
                        int cw = impl_->measure_word(tv.substr(seg_start, cuts[k] - seg_start),
                                                     px, style_.letter_spacing_px);
                        if (cw <= limit_w) {
                            best_end = cuts[k];
                            best_w = cw;
                            ci = k + 1;
                        } else {
                            break;
                        }
                    }
                    if (ci == cuts.size()) {
                        int cw = impl_->measure_word(tv.substr(seg_start), px, style_.letter_spacing_px);
                        if (cw <= limit_w) {
                            best_end = tok.size();
                            best_w = cw;
                        }
                    }
                };
                if (rem_on_line > 0) try_fit(rem_on_line);
                if (best_end == seg_start) {
                    if (!line.words.empty()) {
                        flush_line(false);
                        avail_here = std::max(60, st.max_w - cur_line_indent());
                    }
                    try_fit(avail_here);
                }
                if (best_end == seg_start) {
                    // Single unbroken token still wider than avail_here: binary-search UTF-8 codepoint boundaries.
                    const std::string_view tv(tok);
                    auto& cps = impl_->scratch_cps;
                    cps.clear();
                    cps.reserve(std::min<size_t>(tok.size() - seg_start, 64u));
                    for (size_t p = seg_start; p < tok.size();) {
                        (void)avocado::utf8::decode_next(tok, p);
                        cps.push_back(p);
                    }
                    if (!cps.empty()) {
                        size_t lo = 0, hi = cps.size() - 1;
                        size_t fit_idx = 0;
                        int fit_w = 0;
                        bool any_fit = false;
                        while (lo <= hi) {
                            const size_t mid = lo + (hi - lo) / 2;
                            const int cw = impl_->measure_word(tv.substr(seg_start, cps[mid] - seg_start),
                                                               px, style_.letter_spacing_px);
                            if (cw <= avail_here) {
                                any_fit = true;
                                fit_idx = mid;
                                fit_w = cw;
                                lo = mid + 1;
                            } else {
                                if (mid == 0) break;
                                hi = mid - 1;
                            }
                        }
                        best_end = cps[fit_idx];
                        best_w = any_fit ? fit_w
                                         : impl_->measure_word(tv.substr(seg_start, best_end - seg_start),
                                                               px, style_.letter_spacing_px);
                    } else {
                        best_end = tok.size();
                        best_w = 0;
                    }
                    while (ci < cuts.size() && cuts[ci] <= best_end) ++ci;
                }
                push_piece(tok.substr(seg_start, best_end - seg_start), best_w, src_wi, true);
                seg_start = best_end;
            }
        };

        for (size_t wi = 0; wi < words.size(); ++wi) {
            int ww = impl_->measure_word(words[wi], px, style_.letter_spacing_px);
            emit_wrapped_token(std::move(words[wi]), ww, static_cast<int>(wi));
        }
        flush_line(true);
        if (para.is_heading) st.y += std::max(8, style_.font_size / 3);
        st.y += st.para_gap;
    }

    commit_page();
    if (out_pages.empty()) {
        RenderedPage fb_pg;
        if (!paragraphs.empty()) {
            bool any_img = false;
            for (const auto& p : paragraphs) {
                if (!p.image_href.empty()) { any_img = true; break; }
            }
            PageLayoutLine fb;
            fb.para_idx = 0;
            fb.align_center = true;
            fb.y = st.eff_my;
            fb.words.push_back(any_img ? "[Cover / Image Section]" : "[Blank Section]");
            fb.word_widths.push_back(impl_->measure_word(fb.words[0], style_.font_size, style_.letter_spacing_px));
            fb.total_width = fb.word_widths[0];
            fb.avail_width = st.max_w;
            fb.x_start = st.eff_mx + std::max(0, (st.max_w - fb.total_width) / 2);
            fb_pg.first_excerpt = fb.words[0];
            fb_pg.lines.push_back(std::move(fb));
        }
        out_pages.push_back(std::move(fb_pg));
    }
    st.complete = true;
    st.active = false;
    return out_pages.size() != start_pages;
}

void PageRenderer::paginate_to_end(std::vector<RenderedPage>& out_pages) {
    while (impl_->pag.active && !impl_->pag.complete) {
        paginate_step(out_pages, 1024);
    }
}

bool PageRenderer::pagination_complete() const {
    return impl_->pag.complete;
}

bool PageRenderer::preload_chapter_first_page(const std::vector<Paragraph>& paragraphs,
                                              std::vector<RenderedPage>& out_pages) {
    out_pages.clear();
    if (impl_->slots.empty()) return false;
    Impl::PaginateState saved = std::move(impl_->pag);
    paginate_begin(paragraphs, out_pages, 0);
    impl_->preloaded_pag = std::move(impl_->pag);
    impl_->preloaded_pag_valid = !out_pages.empty();
    impl_->pag = std::move(saved);
    return !out_pages.empty();
}

bool PageRenderer::adopt_preloaded_chapter(const std::vector<Paragraph>& new_paragraphs,
                                           std::vector<RenderedPage>& out_pages,
                                           std::vector<RenderedPage>&& preloaded_pages) {
    if (!impl_->preloaded_pag_valid || preloaded_pages.empty()) return false;
    out_pages = std::move(preloaded_pages);
    impl_->pag = std::move(impl_->preloaded_pag);
    impl_->pag.paragraphs = &new_paragraphs;
    impl_->preloaded_pag = Impl::PaginateState{};
    impl_->preloaded_pag_valid = false;
    return true;
}

void PageRenderer::clear_preloaded_chapter() {
    impl_->preloaded_pag = Impl::PaginateState{};
    impl_->preloaded_pag_valid = false;
}

void PageRenderer::mark_pagination_complete() {
    impl_->pag = Impl::PaginateState{};
    impl_->pag.complete = true;
    impl_->pag.active = false;
}

int PageRenderer::find_page_for_para(const std::vector<RenderedPage>& pages, int para_idx) {
    if (pages.empty() || para_idx < 0) return 0;
    int lo = 0;
    int hi = static_cast<int>(pages.size()) - 1;
    int ans = 0;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        int m = mid;
        while (m <= hi && pages[static_cast<size_t>(m)].lines.empty()) ++m;
        if (m > hi) {
            hi = mid - 1;
            continue;
        }
        const auto& lines = pages[static_cast<size_t>(m)].lines;
        if (lines.back().para_idx < para_idx) {
            lo = m + 1;
        } else {
            if (lines.front().para_idx <= para_idx) ans = m;
            hi = mid - 1;
        }
    }
    return ans;
}

void PageRenderer::paginate(const std::vector<Paragraph>& paragraphs,
                            std::vector<RenderedPage>& out_pages) {
    paginate_begin(paragraphs, out_pages, 0);
    paginate_to_end(out_pages);
}


}  // namespace avocado

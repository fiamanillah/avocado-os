#include "avocado/ui/avocado_app.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/book_cache.h"
#include "avocado/ui/avocado_ui_helpers.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "avocado/ui/theme/avocado_icons.h"

namespace fs = std::filesystem;

namespace avocado {

void AvocadoApp::clear_page_cache(bool free_mem) {
    for (auto& slot : page_cache_) {
        slot.chapter = -1;
        slot.page = -1;
        slot.words.clear();
        if (free_mem) {
            std::vector<WordBox>().swap(slot.words);
            std::vector<uint8_t>().swap(slot.pixels);
        } else {
            slot.pixels.clear();
        }
    }
    page_peek_slot_idx_ = -1;
    preloaded_chapter_page0_ready_ = false;
    preloaded_chapter_pages_.clear();
    renderer_.clear_preloaded_chapter();
    prev_chapter_idx_ = -1;
    prev_chapter_pages_.clear();
    prev_chapter_complete_ = false;
    if (free_mem) {
        std::vector<RenderedPage>().swap(preloaded_chapter_pages_);
        std::vector<Paragraph>().swap(preloaded_chapter_paras_);
        std::vector<RenderedPage>().swap(prev_chapter_pages_);
        std::vector<Paragraph>().swap(prev_chapter_paras_);
    }
}

void AvocadoApp::evict_page_cache_except(int keep_ch_a, int keep_ch_b) {
    for (auto& slot : page_cache_) {
        if (slot.chapter != keep_ch_a && slot.chapter != keep_ch_b) {
            slot.chapter = -1;
            slot.page = -1;
            slot.words.clear();
            slot.pixels.clear();
        }
    }
}

int AvocadoApp::find_page_cache_victim(int target_ch, bool protect_next_ch_p0) const {
    int victim = -1;
    int best_dist = -1;
    for (int i = 0; i < kPageCacheSlots; ++i) {
        if (protect_next_ch_p0 && page_cache_[i].chapter == cur_chapter_ + 1 &&
            page_cache_[i].page == 0 && !page_cache_[i].pixels.empty()) {
            continue;
        }
        if (page_cache_[i].chapter != target_ch || page_cache_[i].page < 0) {
            return i;
        }
        const int d = std::abs(page_cache_[i].page - cur_page_);
        if (d > best_dist) {
            best_dist = d;
            victim = i;
        }
    }
    return victim;
}

bool AvocadoApp::chapter_page_has_highlight(int ch, int pg) const {
    const RenderedPage* pg_ptr = (ch == cur_chapter_ && pg >= 0 && pg < static_cast<int>(cur_pages_.size()))
                                     ? &cur_pages_[static_cast<size_t>(pg)]
                                     : nullptr;
    const std::vector<Paragraph>* p_ptr = (ch == cur_chapter_) ? &cur_paragraphs_
                                          : (ch == preloaded_chapter_idx_ ? &preloaded_chapter_paras_ : nullptr);
    return page_has_highlights(ch, pg, pg_ptr, p_ptr);
}

void AvocadoApp::invalidate_page_cache_chapter(int ch) {
    for (auto& slot : page_cache_) {
        if (slot.chapter == ch) {
            slot.chapter = -1;
            slot.page = -1;
            slot.pixels.clear();
            slot.words.clear();
        }
    }
}

bool AvocadoApp::resolve_highlight_para_span(const Highlight& h, const std::vector<Paragraph>& paras,
                                             int& out_sp, int& out_spw, int& out_ep, int& out_epw) const {
    out_sp = out_spw = out_ep = out_epw = -1;
    if (h.start_para >= 0 && h.end_para >= 0 &&
        h.start_para < static_cast<int>(paras.size()) &&
        h.end_para < static_cast<int>(paras.size())) {
        out_sp = h.start_para;
        out_spw = std::max(0, h.start_para_word);
        out_ep = h.end_para;
        out_epw = std::max(0, h.end_para_word);
        return true;
    }
    if (h.text.empty() || paras.empty()) return false;

    std::string q = h.text;
    if (q.size() > 3 && q.compare(q.size() - 3, 3, "...") == 0) {
        q.resize(q.size() - 3);
    }
    std::vector<std::string> hw;
    {
        size_t i = 0;
        while (i < q.size()) {
            while (i < q.size() && (q[i] == ' ' || q[i] == '\t' || q[i] == '\r' || q[i] == '\n')) ++i;
            if (i >= q.size()) break;
            size_t j = i;
            while (j < q.size() && q[j] != ' ' && q[j] != '\t' && q[j] != '\r' && q[j] != '\n') ++j;
            hw.emplace_back(q.data() + i, j - i);
            i = j;
        }
    }
    if (hw.empty()) return false;

    // Flatten chapter words lazily only across paragraphs that might match `hw[0]`, allowing multi-paragraph clips.
    struct WordRef { int p; int w; };
    for (int pi = 0; pi < static_cast<int>(paras.size()); ++pi) {
        if (paras[static_cast<size_t>(pi)].text.find(hw[0]) == std::string::npos) continue;
        std::vector<std::string> flat_w;
        std::vector<WordRef> flat_ref;
        for (int pj = pi; pj < static_cast<int>(paras.size()); ++pj) {
            const std::string& pt = paras[static_cast<size_t>(pj)].text;
            size_t pos = 0;
            int pw = 0;
            while (pos < pt.size()) {
                while (pos < pt.size() && (pt[pos] == ' ' || pt[pos] == '\t' || pt[pos] == '\r' || pt[pos] == '\n')) ++pos;
                if (pos >= pt.size()) break;
                size_t end = pos;
                while (end < pt.size() && pt[end] != ' ' && pt[end] != '\t' && pt[end] != '\r' && pt[end] != '\n') ++end;
                flat_w.emplace_back(pt.data() + pos, end - pos);
                flat_ref.push_back({pj, pw++});
                pos = end;
            }
            if (pj == pi && flat_w.size() >= hw.size()) break;
            if (flat_w.size() >= hw.size() + 32) break;
        }
        if (flat_w.size() < hw.size()) continue;
        for (size_t s = 0; s + hw.size() <= flat_w.size(); ++s) {
            if (flat_ref[s].p != pi) break;
            bool match = true;
            for (size_t k = 0; k < hw.size(); ++k) {
                if (flat_w[s + k] != hw[k]) { match = false; break; }
            }
            if (match) {
                out_sp = flat_ref[s].p;
                out_spw = flat_ref[s].w;
                out_ep = flat_ref[s + hw.size() - 1].p;
                out_epw = flat_ref[s + hw.size() - 1].w;
                return true;
            }
        }
    }
    return false;
}

void AvocadoApp::collect_page_highlights(int ch, int pg, const RenderedPage* page,
                                         const std::vector<Paragraph>* ch_paras,
                                         std::vector<std::pair<int, int>>& word_ranges,
                                         std::unordered_set<int>& line_indices) const {
    word_ranges.clear();
    line_indices.clear();
    for (const auto& h : book_prog_.highlights) {
        if (h.chapter_idx != ch) continue;
        int sp = h.start_para, spw = h.start_para_word, ep = h.end_para, epw = h.end_para_word;
        const bool resolved = (sp >= 0 && ep >= 0) ||
                              (ch_paras && resolve_highlight_para_span(h, *ch_paras, sp, spw, ep, epw));
        if (resolved && sp >= 0 && ep >= 0) {
            if (!page) continue;
            int gword = 0;
            int run_lo = -1;
            int run_hi = -1;
            for (const auto& line : page->lines) {
                if (line.is_image) continue;
                const int lp = line.para_idx;
                for (size_t wi = 0; wi < line.words.size(); ++wi) {
                    const int pw = line.word_para_idx(wi);
                    const bool in_range =
                        (lp > sp || (lp == sp && pw >= spw)) &&
                        (lp < ep || (lp == ep && pw <= epw));
                    if (in_range) {
                        if (run_lo < 0) run_lo = gword;
                        run_hi = gword;
                    } else if (run_lo >= 0) {
                        word_ranges.emplace_back(run_lo, run_hi);
                        run_lo = run_hi = -1;
                    }
                    ++gword;
                }
            }
            if (run_lo >= 0) word_ranges.emplace_back(run_lo, run_hi);
            continue;
        }
        // Only fall back to static page/line indices if no chapter paragraph text is available
        if (!ch_paras && h.page_idx == pg) {
            if (h.start_word >= 0 && h.end_word >= 0) {
                word_ranges.emplace_back(h.start_word, h.end_word);
            } else {
                line_indices.insert(h.line_idx);
            }
        }
    }
}

bool AvocadoApp::page_has_highlights(int ch, int pg, const RenderedPage* page,
                                     const std::vector<Paragraph>* ch_paras) const {
    std::vector<std::pair<int, int>> ranges;
    std::unordered_set<int> lines;
    collect_page_highlights(ch, pg, page, ch_paras, ranges, lines);
    return !ranges.empty() || !lines.empty();
}

int AvocadoApp::find_page_cache_slot(int chapter, int page) const {
    for (int i = 0; i < kPageCacheSlots; ++i) {
        if (page_cache_[i].chapter == chapter && page_cache_[i].page == page &&
            !page_cache_[i].pixels.empty()) {
            return i;
        }
    }
    return -1;
}

bool AvocadoApp::reader_has_pending_cache_work() const {
    if (screen_ != ScreenId::Reader || !book_.is_open() ||
        reader_modal_ != ReaderModal::None || reader_selection_active() || reader_highlight_mode_) {
        return false;
    }
    if (!renderer_.pagination_complete()) return true;
    const int n_pages = static_cast<int>(cur_pages_.size());
    static constexpr int kOffsets[4] = {+1, -1, +2, -2};
    for (int off : kOffsets) {
        const int tp = cur_page_ + off;
        if (tp < 0 || tp >= n_pages) continue;
        if (!chapter_page_has_highlight(cur_chapter_, tp) &&
            find_page_cache_slot(cur_chapter_, tp) < 0) return true;
    }
    if ((cur_page_ + 3 >= n_pages || n_pages <= 4) && cur_chapter_ + 1 < book_.chapter_count()) {
        if (preloaded_chapter_idx_ != cur_chapter_ + 1) return true;
        if (!preloaded_chapter_page0_ready_) return true;
        if (!preloaded_chapter_pages_.empty()) {
            if (!chapter_page_has_highlight(cur_chapter_ + 1, 0) &&
                find_page_cache_slot(cur_chapter_ + 1, 0) < 0) return true;
        }
    }
    return false;
}

bool AvocadoApp::load_chapter_or_retry(int ch, std::vector<Paragraph>& out) {
    bool ch_ok = book_.load_chapter(ch, out);
    if (!ch_ok || out.empty()) {
        const std::string bpath = book_.meta().path;
        if (!bpath.empty() && book_.open(bpath, "")) {
            const int clamped = std::clamp(ch, 0, std::max(0, book_.chapter_count() - 1));
            ch_ok = book_.load_chapter(clamped, out);
        }
    }
    if (!ch_ok || out.empty()) {
        out.clear();
        Paragraph fb;
        fb.text = "(Unable to load chapter content)";
        out.push_back(std::move(fb));
        return false;
    }
    return true;
}

bool AvocadoApp::open_book_path(const std::string& path, bool precache_next) {
    if (path.empty() || !book_.open(path, paths_.cache_dir())) return false;
    sync_active_book_snapshot();
    reader_repaginate_pending_ = false;
    reader_refresh_only_pending_ = false;
    reader_repaginate_at_ms_ = 0;
    reader_last_page_had_image_ = false;
    page_peek_active_ = false;
    page_peek_swapped_prev_ = false;

    const bool meta_changed = (cfg_.current_book_path != book_.meta().path ||
                               cfg_.current_book_title != book_.meta().title ||
                               cfg_.current_book_author != book_.meta().author);
    const uint8_t prev_prog = cfg_.current_book_progress;
    cfg_.current_book_path = book_.meta().path;
    cfg_.current_book_title = book_.meta().title;
    cfg_.current_book_author = book_.meta().author;

    {
        std::lock_guard<std::mutex> clk(companion_mu_);
        progress_store_.load(path, book_prog_);
        if (book_prog_.highlights.empty() && BookProgressStore::import_koreader_sdr(path, book_prog_)) {
            progress_store_.save(path, book_prog_);
        }
    }
    reader_scope_per_book_ = book_prog_.fmt.enabled;
    cfg_.current_book_progress = book_prog_.progress_pct;
    if (meta_changed || prev_prog != book_prog_.progress_pct) {
        mark_config_dirty();
    }
    cur_chapter_ = std::clamp(book_prog_.chapter_idx, 0, std::max(0, book_.chapter_count() - 1));
    cur_page_ = std::max(0, book_prog_.page_idx);
    sel_start_idx_ = sel_end_idx_ = -1;
    reader_highlight_mode_ = false;
    reader_link_back_stack_.clear();
    reader_back_pill_ = nullptr;
    clipping_peek_active_ = false;
    clipping_resume_ch_ = cur_chapter_;
    clipping_resume_pg_ = cur_page_;
    clipping_resume_pct_ = book_prog_.progress_pct;
    reader_resume_pill_ = nullptr;
    footnote_title_.clear();
    footnote_body_.clear();
    footnote_target_chapter_ = -1;
    footnote_target_para_ = -1;

    renderer_.set_image_loader([this](const std::string& href, std::vector<uint8_t>& out) {
        return book_.read_resource(href, out);
    });
    renderer_.set_image_prefix_loader([this](const std::string& href, std::vector<uint8_t>& out, size_t max_bytes) {
        return book_.read_resource_prefix(href, out, max_bytes);
    });
    clear_page_cache(false);
    last_rendered_chapter_ = -1;
    last_rendered_page_ = -1;
    chapter_page_counts_.clear();
    pidx_dirty_ = false;
    preloaded_chapter_idx_ = -1;
    preloaded_chapter_paras_.clear();
    preloaded_chapter_page0_ready_ = false;
    prev_chapter_idx_ = -1;
    prev_chapter_paras_.clear();
    prev_chapter_pages_.clear();
    prev_chapter_complete_ = false;
    const int target_ori = cfg_.landscape_mode ? 1 : 0;
    if (reader_orient_ != target_ori) {
        reader_orient_ = target_ori;
        hal_.set_display_orient(target_ori);
    }
    configure_page_renderer();
    // Restore pre-indexed pagination map (.pidx) if file size, mtime & layout signature match!
    {
        uint64_t fsz = 0;
        int64_t mtime = 0;
        PaginationIndexData pidx;
        if (file_sig_stat(path, fsz, mtime) && fsz > 0 &&
            load_pagination_index(paths_.cache_dir(), path, fsz, mtime, current_layout_sig(), pidx)) {
            for (size_t i = 0; i < pidx.chapter_pages.size(); ++i) {
                if (pidx.chapter_pages[i] > 0) {
                    chapter_page_counts_[static_cast<int>(i)] = pidx.chapter_pages[i];
                }
            }
        }
    }
    bool ch_loaded = load_chapter_or_retry(cur_chapter_, cur_paragraphs_);
    auto paginate_at_frac = [&](float frac) {
        auto known_it = chapter_page_counts_.find(cur_chapter_);
        if (frac <= 0.0f) {
            cur_page_ = 0;
            renderer_.paginate_begin(cur_paragraphs_, cur_pages_, 0);
        } else if (known_it != chapter_page_counts_.end() && known_it->second > 1) {
            const int est_pg = std::clamp(
                static_cast<int>(std::lround(frac * (known_it->second - 1))),
                0, known_it->second - 1);
            renderer_.paginate_begin(cur_paragraphs_, cur_pages_, est_pg);
            cur_page_ = std::clamp(est_pg, 0, std::max(0, static_cast<int>(cur_pages_.size()) - 1));
        } else {
            renderer_.paginate(cur_paragraphs_, cur_pages_);
            const int max_pg = std::max(0, static_cast<int>(cur_pages_.size()) - 1);
            cur_page_ = std::clamp(static_cast<int>(std::lround(frac * max_pg)), 0, max_pg);
        }
    };
    if (book_prog_.chapter_frac >= 0.0f) {
        paginate_at_frac(book_prog_.chapter_frac);
        book_prog_.chapter_frac = -1.0f;
        book_prog_.page_idx = cur_page_;
    } else if (book_prog_.chapter_idx == 0 && book_prog_.page_idx == 0 && book_prog_.progress_pct > 0 &&
               !book_.chapter_byte_sizes().empty()) {
        float cf = 0.0f;
        int mch = 0;
        map_percentage_to_chapter_page(book_.chapter_byte_sizes(),
                                       static_cast<float>(book_prog_.progress_pct) / 100.0f, mch, cf);
        if (mch != cur_chapter_) {
            cur_chapter_ = std::clamp(mch, 0, std::max(0, book_.chapter_count() - 1));
            ch_loaded = load_chapter_or_retry(cur_chapter_, cur_paragraphs_);
        }
        paginate_at_frac(cf);
    } else {
        renderer_.paginate_begin(cur_paragraphs_, cur_pages_, cur_page_);
        cur_page_ = std::clamp(cur_page_, 0, std::max(0, static_cast<int>(cur_pages_.size()) - 1));
    }
    // Never leave a book stranded on an empty opening cover spine page (white screen / placeholder)
    auto is_placeholder_only = [](const std::vector<Paragraph>& ps) {
        return ps.empty() ||
               (ps.size() == 1 && (ps[0].text == "(Cover / Image Section)" ||
                                   ps[0].text == "(Unable to load chapter content)"));
    };
    if (cur_chapter_ == 0 && cur_page_ == 0 && book_.chapter_count() > 1 &&
        (!ch_loaded || cur_pages_.empty() || cur_pages_[0].lines.empty() ||
         is_placeholder_only(cur_paragraphs_))) {
        const int lim = std::min(book_.chapter_count(), 16);
        for (int c = 1; c < lim; ++c) {
            std::vector<Paragraph> cand_p;
            if (!book_.load_chapter(c, cand_p) || is_placeholder_only(cand_p)) continue;
            std::vector<RenderedPage> cand_pg;
            renderer_.paginate_begin(cand_p, cand_pg, 0);
            if (!cand_pg.empty() && !cand_pg[0].lines.empty()) {
                cur_chapter_ = c;
                cur_paragraphs_ = std::move(cand_p);
                cur_pages_ = std::move(cand_pg);
                cur_page_ = 0;
                break;
            }
        }
    }
    if (renderer_.pagination_complete()) {
        chapter_page_counts_[cur_chapter_] = static_cast<int>(cur_pages_.size());
    }
    update_current_progress_in_memory();

    // Pre-render the next page into slot 0 so the very first page turn is instantaneous!
    if (precache_next && cur_page_ + 1 < static_cast<int>(cur_pages_.size())) {
        const auto& np = cur_pages_[static_cast<size_t>(cur_page_ + 1)];
        if (!page_has_highlights(cur_chapter_, cur_page_ + 1, &np, &cur_paragraphs_) &&
            renderer_.render_page_to_buffer(np, page_cache_[0].pixels, page_cache_[0].words)) {
            page_cache_[0].chapter = cur_chapter_;
            page_cache_[0].page = cur_page_ + 1;
        }
    }
    if (cfg_.sleep_style == 0) queue_active_lockscreen_precache();

    show_screen(ScreenId::Reader);
    start_kosync_pull_async(book_.meta().path);
    return true;
}

void AvocadoApp::jump_to_chapter(int chapter_idx, int page_idx, bool apply_chapter_frac) {
    if (!book_.is_open()) return;
    reader_end_page_peek();
    reader_repaginate_pending_ = false;
    reader_repaginate_at_ms_ = 0;
    sel_start_idx_ = sel_end_idx_ = -1;
    const int target_ch = std::clamp(chapter_idx, 0, std::max(0, book_.chapter_count() - 1));
    const int want_pg = std::max(0, page_idx);
    if (target_ch != cur_chapter_) {
        const int old_ch = cur_chapter_;
        const bool old_complete = renderer_.pagination_complete();
        // Keep slots for target_ch and old_ch warm; evict unrelated chapters.
        evict_page_cache_except(target_ch, old_ch);
        cur_chapter_ = target_ch;
        if (preloaded_chapter_idx_ == cur_chapter_ && !preloaded_chapter_paras_.empty()) {
            if (old_complete && !cur_pages_.empty()) {
                prev_chapter_idx_ = old_ch;
                prev_chapter_paras_ = std::move(cur_paragraphs_);
                prev_chapter_pages_ = std::move(cur_pages_);
                prev_chapter_complete_ = true;
            }
            cur_paragraphs_ = std::move(preloaded_chapter_paras_);
            preloaded_chapter_idx_ = -1;
            preloaded_chapter_paras_.clear();
            if (want_pg == 0 && preloaded_chapter_page0_ready_ &&
                renderer_.adopt_preloaded_chapter(cur_paragraphs_, cur_pages_, std::move(preloaded_chapter_pages_))) {
                preloaded_chapter_page0_ready_ = false;
            } else {
                preloaded_chapter_page0_ready_ = false;
                preloaded_chapter_pages_.clear();
                renderer_.clear_preloaded_chapter();
                renderer_.paginate_begin(cur_paragraphs_, cur_pages_, want_pg);
            }
        } else if (prev_chapter_idx_ == cur_chapter_ && prev_chapter_complete_ && !prev_chapter_pages_.empty()) {
            std::swap(cur_paragraphs_, prev_chapter_paras_);
            std::swap(cur_pages_, prev_chapter_pages_);
            prev_chapter_idx_ = old_ch;
            prev_chapter_complete_ = old_complete;
            renderer_.mark_pagination_complete();
        } else {
            if (old_complete && !cur_pages_.empty()) {
                prev_chapter_idx_ = old_ch;
                prev_chapter_paras_ = std::move(cur_paragraphs_);
                prev_chapter_pages_ = std::move(cur_pages_);
                prev_chapter_complete_ = true;
            }
            (void)load_chapter_or_retry(cur_chapter_, cur_paragraphs_);
            renderer_.paginate_begin(cur_paragraphs_, cur_pages_, want_pg);
        }
    }
    if (apply_chapter_frac && book_prog_.chapter_frac >= 0.0f) {
        if (!renderer_.pagination_complete()) {
            renderer_.paginate(cur_paragraphs_, cur_pages_);
        }
        const int max_pg = std::max(0, static_cast<int>(cur_pages_.size()) - 1);
        cur_page_ = std::clamp(static_cast<int>(std::lround(book_prog_.chapter_frac * max_pg)), 0, max_pg);
        book_prog_.chapter_frac = -1.0f;
    } else {
        book_prog_.chapter_frac = -1.0f;
        if (want_pg >= static_cast<int>(cur_pages_.size()) && !renderer_.pagination_complete()) {
            renderer_.paginate_step(cur_pages_, want_pg - static_cast<int>(cur_pages_.size()) + 1);
        }
        cur_page_ = std::clamp(want_pg, 0, std::max(0, static_cast<int>(cur_pages_.size()) - 1));
    }
    if (renderer_.pagination_complete()) {
        chapter_page_counts_[cur_chapter_] = static_cast<int>(cur_pages_.size());
    }
    update_current_progress_in_memory();
    if (!clipping_peek_active_) {
        progress_dirty_ = true;
        progress_dirty_ms_ = last_tick_ms_;
    }
    if (screen_ == ScreenId::Reader) {
        const bool keep_controls = (reader_modal_ == ReaderModal::Controls);
        if (!keep_controls) close_reader_modal();
        const bool need_resume_rebuild = (clipping_peek_active_ && !reader_resume_pill_) ||
                                         (!clipping_peek_active_ && reader_resume_pill_) ||
                                         (reader_link_back_stack_.empty() && reader_back_pill_ && reader_resume_pill_) ||
                                         (!reader_link_back_stack_.empty() && !reader_back_pill_);
        if (need_resume_rebuild || !update_reader_in_place(/*allow_modal=*/keep_controls)) {
            lv_obj_clean(root_);
            render_reader();
        }
        if (keep_controls) {
            update_reader_hub_chapter_in_place();
        }
    }
}

bool AvocadoApp::open_book_at_clipping(const std::string& path, int clip_ch, int clip_pg,
                                       const std::string& clip_text, int sp, int spw) {
    if (path.empty()) return false;
    const bool same_open = book_.is_open() && book_.meta().path == path;
    if (!same_open) {
        if (!open_book_path(path)) return false;
    } else {
        (void)book_.resume_from_sleep();
        if (screen_ != ScreenId::Reader) show_screen(ScreenId::Reader);
    }
    if (!clipping_peek_active_) {
        clipping_resume_ch_ = book_prog_.chapter_idx;
        clipping_resume_pg_ = book_prog_.page_idx;
        clipping_resume_pct_ = book_prog_.progress_pct;
    }
    jump_to_clipping_in_reader(clip_ch, clip_pg, clip_text, sp, spw);
    return true;
}

void AvocadoApp::jump_to_clipping_in_reader(int clip_ch, int clip_pg,
                                            const std::string& clip_text, int sp, int spw) {
    if (!book_.is_open()) return;
    if (!clipping_peek_active_) {
        clipping_resume_ch_ = cur_chapter_;
        clipping_resume_pg_ = cur_page_;
        clipping_resume_pct_ = book_prog_.progress_pct;
    }
    const int target_ch = std::clamp(clip_ch, 0, std::max(0, book_.chapter_count() - 1));
    int target_pg = std::max(0, clip_pg);
    int target_para = sp;
    int target_pw = spw;

    std::vector<Paragraph> probe_paras;
    const std::vector<Paragraph>* ch_paras = nullptr;
    if (target_ch == cur_chapter_ && !cur_paragraphs_.empty()) {
        ch_paras = &cur_paragraphs_;
    } else if (book_.load_chapter(target_ch, probe_paras)) {
        ch_paras = &probe_paras;
    }
    if (ch_paras && target_para < 0 && !clip_text.empty()) {
        Highlight tmp_hl;
        tmp_hl.chapter_idx = target_ch;
        tmp_hl.text = clip_text;
        int ep = -1, epw = -1;
        (void)resolve_highlight_para_span(tmp_hl, *ch_paras, target_para, target_pw, ep, epw);
    }

    if (target_para >= 0) {
        if (target_ch != cur_chapter_) {
            if (!probe_paras.empty()) {
                preloaded_chapter_idx_ = target_ch;
                preloaded_chapter_paras_ = std::move(probe_paras);
                preloaded_chapter_page0_ready_ = false;
                preloaded_chapter_pages_.clear();
                renderer_.clear_preloaded_chapter();
            }
            cur_chapter_ = target_ch;
            if (preloaded_chapter_idx_ == cur_chapter_ && !preloaded_chapter_paras_.empty()) {
                cur_paragraphs_ = std::move(preloaded_chapter_paras_);
                preloaded_chapter_idx_ = -1;
            } else {
                (void)load_chapter_or_retry(cur_chapter_, cur_paragraphs_);
            }
            renderer_.paginate_begin(cur_paragraphs_, cur_pages_, 0);
        }
        while (!renderer_.pagination_complete()) {
            bool passed = false;
            if (!cur_pages_.empty() && !cur_pages_.back().lines.empty()) {
                for (const auto& ln : cur_pages_.back().lines) {
                    if (ln.para_idx > target_para ||
                        (ln.para_idx == target_para && target_pw >= 0 &&
                         ln.word_para_idx(ln.words.empty() ? 0 : ln.words.size() - 1) >= target_pw)) {
                        passed = true;
                        break;
                    }
                    if (ln.para_idx >= target_para && target_pw < 0) {
                        passed = true;
                        break;
                    }
                }
            }
            if (passed) break;
            if (!renderer_.paginate_step(cur_pages_, 16)) break;
        }
        target_pg = PageRenderer::find_page_for_para(cur_pages_, target_para);
        if (target_pw >= 0) {
            for (int p = target_pg; p < static_cast<int>(cur_pages_.size()); ++p) {
                for (const auto& ln : cur_pages_[static_cast<size_t>(p)].lines) {
                    if (ln.para_idx != target_para || ln.words.empty()) continue;
                    int lo_w = ln.word_para_idx(0);
                    int hi_w = ln.word_para_idx(ln.words.size() - 1);
                    if (target_pw >= lo_w && target_pw <= hi_w) {
                        target_pg = p;
                        goto found_clip_page;
                    }
                }
            }
        }
    }
found_clip_page:
    clipping_peek_active_ = (target_ch != clipping_resume_ch_ || target_pg != clipping_resume_pg_);
    jump_to_chapter(target_ch, target_pg);
}

void AvocadoApp::resume_reading_from_clipping() {
    if (!clipping_peek_active_ || !book_.is_open()) return;
    const int r_ch = clipping_resume_ch_;
    const int r_pg = clipping_resume_pg_;
    clipping_peek_active_ = false;
    jump_to_chapter(r_ch, r_pg);
}

void AvocadoApp::jump_to_anchor(int chapter_idx, int para_idx, bool push_back) {
    if (!book_.is_open()) return;
    if (push_back) {
        update_current_progress_in_memory();
        const auto ret = std::make_pair(cur_chapter_, cur_page_);
        if (reader_link_back_stack_.empty() || reader_link_back_stack_.back() != ret) {
            if (reader_link_back_stack_.size() >= 8) {
                reader_link_back_stack_.erase(reader_link_back_stack_.begin());
            }
            reader_link_back_stack_.push_back(ret);
        }
    }
    reader_repaginate_pending_ = false;
    reader_repaginate_at_ms_ = 0;
    sel_start_idx_ = sel_end_idx_ = -1;
    clear_page_cache(false);
    int target_ch = std::clamp(chapter_idx, 0, std::max(0, book_.chapter_count() - 1));
    if (target_ch != cur_chapter_) {
        cur_chapter_ = target_ch;
        if (preloaded_chapter_idx_ == cur_chapter_ && !preloaded_chapter_paras_.empty()) {
            std::swap(cur_paragraphs_, preloaded_chapter_paras_);
            preloaded_chapter_idx_ = -1;
            preloaded_chapter_paras_.clear();
        } else {
            (void)load_chapter_or_retry(cur_chapter_, cur_paragraphs_);
        }
        renderer_.paginate_begin(cur_paragraphs_, cur_pages_, 0);
    }
    if (para_idx >= 0) {
        while (!renderer_.pagination_complete()) {
            bool passed = false;
            if (!cur_pages_.empty() && !cur_pages_.back().lines.empty()) {
                for (const auto& ln : cur_pages_.back().lines) {
                    if (ln.para_idx >= para_idx) { passed = true; break; }
                }
            }
            if (passed) break;
            if (!renderer_.paginate_step(cur_pages_, 16)) break;
        }
        cur_page_ = PageRenderer::find_page_for_para(cur_pages_, para_idx);
    } else {
        cur_page_ = 0;
    }
    cur_page_ = std::clamp(cur_page_, 0, std::max(0, static_cast<int>(cur_pages_.size()) - 1));
    if (renderer_.pagination_complete()) {
        chapter_page_counts_[cur_chapter_] = static_cast<int>(cur_pages_.size());
    }
    update_current_progress_in_memory();
    if (!clipping_peek_active_ && reader_link_back_stack_.empty()) {
        progress_dirty_ = true;
        progress_dirty_ms_ = last_tick_ms_;
    }
    if (screen_ == ScreenId::Reader) {
        close_reader_modal();
        lv_obj_clean(root_);
        render_reader();
    }
}

void AvocadoApp::reader_link_go_back() {
    if (reader_link_back_stack_.empty() || !book_.is_open()) return;
    auto prev = reader_link_back_stack_.back();
    reader_link_back_stack_.pop_back();
    jump_to_chapter(prev.first, prev.second);
}

bool AvocadoApp::open_footnote_sheet(const std::string& title, const std::string& body,
                                     int target_ch, int target_para) {
    if (body.empty()) return false;
    footnote_title_ = title.empty() ? "Footnote" : title;
    footnote_body_ = body;
    footnote_target_chapter_ = target_ch;
    footnote_target_para_ = target_para;
    if (screen_ == ScreenId::Reader) {
        open_reader_modal(ReaderModal::Footnote);
    }
    return true;
}

bool AvocadoApp::handle_reader_link_tap(int rx, int ry) {
    if (!book_.is_open() || cur_page_ < 0 || cur_page_ >= static_cast<int>(cur_pages_.size())) {
        return false;
    }
    const auto& page = cur_pages_[static_cast<size_t>(cur_page_)];
    if (page.links.empty() || cur_word_boxes_.empty()) return false;

    int best_link = -1;
    int best_dist = 1000000;
    for (const auto& wb : cur_word_boxes_) {
        if (wb.link_idx < 0 || static_cast<size_t>(wb.link_idx) >= page.links.size()) continue;
        if (rx >= wb.x - 14 && rx <= wb.x + wb.w + 14 &&
            ry >= wb.y - 12 && ry <= wb.y + wb.h + 12) {
            int cx = wb.x + wb.w / 2;
            int cy = wb.y + wb.h / 2;
            int d = std::abs(rx - cx) + std::abs(ry - cy);
            if (d < best_dist) {
                best_dist = d;
                best_link = wb.link_idx;
            }
        }
    }
    if (best_link < 0) return false;

    const PageLink& pl = page.links[static_cast<size_t>(best_link)];
    if (pl.is_footnote && !pl.fragment.empty()) {
        std::string title, body;
        int tch = -1, tpara = -1;
        if (book_.resolve_footnote(cur_chapter_, pl.target_href, pl.fragment,
                                   title, body, tch, tpara, &cur_paragraphs_)) {
            return open_footnote_sheet(title, body, tch, tpara);
        }
    }

    int target_ch = pl.target_href.empty() ? cur_chapter_ : book_.find_chapter_by_href(pl.target_href);
    if (target_ch < 0) return false;

    int target_para = -1;
    std::vector<Paragraph> loaded;
    if (!pl.fragment.empty()) {
        const std::vector<Paragraph>* pvec = &cur_paragraphs_;
        if (target_ch != cur_chapter_) {
            if (!book_.load_chapter(target_ch, loaded)) return false;
            pvec = &loaded;
        }
        for (int i = 0; i < static_cast<int>(pvec->size()); ++i) {
            const auto& aids = (*pvec)[static_cast<size_t>(i)].anchor_ids;
            if (std::find(aids.begin(), aids.end(), pl.fragment) != aids.end()) {
                target_para = i;
                break;
            }
        }
    }
    if (target_ch != cur_chapter_ && !loaded.empty()) {
        preloaded_chapter_idx_ = target_ch;
        preloaded_chapter_paras_ = std::move(loaded);
        preloaded_chapter_page0_ready_ = false;
        preloaded_chapter_pages_.clear();
        renderer_.clear_preloaded_chapter();
    }
    jump_to_anchor(target_ch, target_para, true);
    return true;
}

void AvocadoApp::paginate_current_chapter(bool goto_last_page) {
    configure_page_renderer();
    if (goto_last_page) {
        renderer_.paginate(cur_paragraphs_, cur_pages_);
        cur_page_ = std::max(0, static_cast<int>(cur_pages_.size()) - 1);
    } else {
        renderer_.paginate_begin(cur_paragraphs_, cur_pages_, cur_page_);
        cur_page_ = std::clamp(cur_page_, 0, std::max(0, static_cast<int>(cur_pages_.size()) - 1));
    }
}

void AvocadoApp::update_current_progress_in_memory() {
    if (!book_.is_open()) return;
    const BookPageEstimate est = estimate_book_page_progress(
        book_.chapter_byte_sizes(), chapter_page_counts_,
        cur_chapter_, cur_page_, static_cast<int>(cur_pages_.size()));

    // While peeking at a clipping or reading a footnote/back-link jump, preserve real reading progress!
    if (clipping_peek_active_ || !reader_link_back_stack_.empty()) {
        cfg_.current_book_progress = clipping_peek_active_ ? clipping_resume_pct_ : book_prog_.progress_pct;
        return;
    }

    uint8_t pct = est.percent;
    book_prog_.chapter_idx = cur_chapter_;
    book_prog_.book_path = book_.meta().path;
    book_prog_.book_title = book_.meta().title;
    book_prog_.page_idx = cur_page_;
    book_prog_.chapter_frac = -1.0f;
    book_prog_.progress_pct = pct;
    book_prog_.updated_ts = rtc_epoch_sec();
    cfg_.current_book_progress = pct;
    progress_store_.cache_summary(book_.meta().path, pct, book_prog_.updated_ts);
}

void AvocadoApp::save_current_progress() {
    if (!book_.is_open() || is_usb_msc_active()) return;
    progress_dirty_ = false;
    update_current_progress_in_memory();
    {
        std::lock_guard<std::mutex> clk(companion_mu_);
        progress_store_.save(book_.meta().path, book_prog_);
    }
    sync_rev_.fetch_add(1, std::memory_order_relaxed);
    if (pidx_dirty_) persist_pagination_cache();
    if (!clipping_peek_active_ && reader_link_back_stack_.empty() &&
        (book_prog_.finished || book_prog_.progress_pct >= 98)) {
        if (stats_store_.record_book_finished(hal_.get_time(),
                                              BookProgressStore::hash_book_filename(book_.meta().path))) {
            stats_store_.save();
        }
    }
}

bool AvocadoApp::is_current_page_bookmarked() const {
    for (const auto& bm : book_prog_.bookmarks) {
        if (bm.chapter_idx == cur_chapter_ && bm.page_idx == cur_page_) return true;
    }
    return false;
}

void AvocadoApp::toggle_current_bookmark() {
    auto& list = book_prog_.bookmarks;
    for (auto it = list.begin(); it != list.end(); ++it) {
        if (it->chapter_idx == cur_chapter_ && it->page_idx == cur_page_) {
            list.erase(it);
            save_current_progress();
            return;
        }
    }
    Bookmark bm;
    bm.chapter_idx = cur_chapter_;
    bm.page_idx = cur_page_;
    bm.excerpt = (cur_page_ < static_cast<int>(cur_pages_.size())) ? cur_pages_[cur_page_].first_excerpt : "";
    if (bm.excerpt.empty()) bm.excerpt = "Chapter " + std::to_string(cur_chapter_ + 1);
    list.push_back(std::move(bm));
    save_current_progress();
}

void AvocadoApp::reader_turn_page(int delta) {
    if (!book_.is_open()) return;
    reader_end_page_peek();
    sel_start_idx_ = sel_end_idx_ = -1;
    int next = cur_page_ + delta;
    if (next < 0) {
        if (cur_chapter_ <= 0) return;
        const int old_ch = cur_chapter_;
        const int prev_ch = cur_chapter_ - 1;
        evict_page_cache_except(prev_ch, old_ch);
        cur_chapter_ = prev_ch;
        if (prev_chapter_idx_ == cur_chapter_ && prev_chapter_complete_ && !prev_chapter_pages_.empty()) {
            // Instant O(1) swap back into the chapter we just left!
            const bool old_ok = !cur_pages_.empty();
            std::vector<Paragraph> leaving_paras = std::move(cur_paragraphs_);
            cur_paragraphs_ = std::move(prev_chapter_paras_);
            cur_pages_ = std::move(prev_chapter_pages_);
            prev_chapter_idx_ = -1;
            prev_chapter_complete_ = false;
            renderer_.mark_pagination_complete();
            if (old_ok) {
                preloaded_chapter_idx_ = old_ch;
                preloaded_chapter_paras_ = std::move(leaving_paras);
                preloaded_chapter_pages_.clear();
                preloaded_chapter_page0_ready_ = false;
                renderer_.clear_preloaded_chapter();
            }
            cur_page_ = std::max(0, static_cast<int>(cur_pages_.size()) - 1);
        } else {
            (void)load_chapter_or_retry(cur_chapter_, cur_paragraphs_);
            paginate_current_chapter(true);
        }
        chapter_page_counts_[cur_chapter_] = static_cast<int>(cur_pages_.size());
    } else if (next >= static_cast<int>(cur_pages_.size())) {
        if (!renderer_.pagination_complete()) {
            renderer_.paginate_step(cur_pages_, 3);
        }
        if (next >= static_cast<int>(cur_pages_.size())) {
            if (cur_chapter_ + 1 >= book_.chapter_count()) {
                if (!clipping_peek_active_ && !book_prog_.finished && !book_prog_.finish_prompted) {
                    book_prog_.finish_prompted = true;
                    save_current_progress();
                    open_reader_modal(ReaderModal::FinishPrompt);
                }
                return;
            }
            const int old_ch = cur_chapter_;
            const int next_ch = cur_chapter_ + 1;
            // Save completed outgoing chapter in O(1) for instant backward chapter-crossing!
            prev_chapter_idx_ = old_ch;
            prev_chapter_paras_ = std::move(cur_paragraphs_);
            prev_chapter_pages_ = std::move(cur_pages_);
            prev_chapter_complete_ = renderer_.pagination_complete();
            // Keep pre-rendered (next_ch, 0) AND just-left (old_ch, last_page) warm in page_cache_!
            evict_page_cache_except(next_ch, old_ch);
            cur_chapter_ = next_ch;
            if (preloaded_chapter_idx_ == cur_chapter_ && !preloaded_chapter_paras_.empty()) {
                cur_paragraphs_ = std::move(preloaded_chapter_paras_);
                preloaded_chapter_idx_ = -1;
                preloaded_chapter_paras_.clear();
                if (preloaded_chapter_page0_ready_ &&
                    renderer_.adopt_preloaded_chapter(cur_paragraphs_, cur_pages_, std::move(preloaded_chapter_pages_))) {
                    preloaded_chapter_page0_ready_ = false;
                } else {
                    preloaded_chapter_page0_ready_ = false;
                    preloaded_chapter_pages_.clear();
                    renderer_.clear_preloaded_chapter();
                    renderer_.paginate_begin(cur_paragraphs_, cur_pages_, 0);
                }
            } else {
                preloaded_chapter_idx_ = -1;
                preloaded_chapter_paras_.clear();
                preloaded_chapter_page0_ready_ = false;
                renderer_.clear_preloaded_chapter();
                (void)load_chapter_or_retry(cur_chapter_, cur_paragraphs_);
                renderer_.paginate_begin(cur_paragraphs_, cur_pages_, 0);
            }
            cur_page_ = 0;
        } else {
            cur_page_ = next;
        }
    } else {
        cur_page_ = next;
    }

    reader_last_turn_ms_ = last_tick_ms_;
    if (!stats_store_.is_dirty()) stats_dirty_ms_ = last_tick_ms_;
    stats_store_.record_pages(hal_.get_time(), 1);
    update_current_progress_in_memory();
    // Debounce SD write (1.5s idle, flushed immediately on exit/sleep/poweroff/USB) so page turns stay zero-IO!
    if (!clipping_peek_active_ && reader_link_back_stack_.empty()) {
        progress_dirty_ = true;
        progress_dirty_ms_ = last_tick_ms_;
    }
    const bool do_full_flash = (cfg_.full_refresh_interval > 0 &&
                                ++turns_since_full_refresh_ >= cfg_.full_refresh_interval);
    if (do_full_flash) {
        turns_since_full_refresh_ = 0;
        hal_.request_page_turn(0, false);
        hal_.request_full_refresh();
    } else {
        hal_.request_page_turn(delta, cfg_.reader_wave_anim);
    }
    if (!update_reader_in_place()) {
        lv_obj_clean(root_);
        render_reader();
    }
    if (!clipping_peek_active_ && delta > 0 && book_prog_.progress_pct >= 95 && !book_prog_.finished &&
        !book_prog_.finish_prompted && reader_modal_ == ReaderModal::None) {
        book_prog_.finish_prompted = true;
        save_current_progress();
        open_reader_modal(ReaderModal::FinishPrompt);
    }
}

// Reader UI rendering and all Reader modals live in avocado/ui/avocado_reader_ui.cc.

bool AvocadoApp::show_dictionary_lookup(const std::string& raw_word) {
    bool found = perform_dict_lookup(raw_word);
    open_reader_modal(ReaderModal::Dictionary);
    return found;
}

uint64_t AvocadoApp::current_layout_sig() const {
    const bool use_pb = use_per_book_fmt();
    std::string s = (use_pb && !book_prog_.fmt.reading_font.empty() ? book_prog_.fmt.reading_font : cfg_.reading_font)
                    + "|" + std::to_string(active_reading_font_size())
                    + "|" + std::to_string(use_pb ? book_prog_.fmt.line_spacing_pct : cfg_.line_spacing_pct)
                    + "|" + std::to_string(use_pb ? book_prog_.fmt.margin_px : cfg_.margin_px)
                    + "|" + std::to_string(use_pb ? book_prog_.fmt.margin_y_px : cfg_.margin_y_px)
                    + "|" + std::to_string(use_pb ? book_prog_.fmt.text_align : cfg_.text_align)
                    + "|" + std::to_string(use_pb ? book_prog_.fmt.weight_boost : cfg_.weight_boost)
                    + "|" + std::to_string(active_letter_spacing_px())
                    + "|" + std::to_string(active_word_spacing())
                    + "|" + std::to_string(active_first_line_indent() ? 1 : 0)
                    + "|" + std::to_string(active_paragraph_spacing() ? active_para_spacing_px() : 0)
                    + "|" + std::to_string(reader_top_bar_h())
                    + "|" + std::to_string(reader_footer_bar_h())
                    + "|" + std::to_string(reader_view_w())
                    + "|" + std::to_string(reader_view_h());
    return fnv1a_64(s);
}

void AvocadoApp::persist_pagination_cache() {
    if (!book_.is_open() || chapter_page_counts_.empty()) return;
    const std::string& path = book_.meta().path;
    uint64_t fsz = 0;
    int64_t mtime = 0;
    if (!file_sig_stat(path, fsz, mtime) || fsz == 0) return;

    PaginationIndexData pd;
    pd.file_size = fsz;
    pd.mtime = mtime;
    pd.layout_sig = current_layout_sig();
    pd.chapter_count = static_cast<uint32_t>(std::max(1, book_.chapter_count()));
    pd.chapter_pages.assign(pd.chapter_count, 0);
    uint32_t total = 0;
    uint32_t indexed = 0;
    for (const auto& kv : chapter_page_counts_) {
        if (kv.first >= 0 && kv.first < static_cast<int>(pd.chapter_count) && kv.second > 0) {
            pd.chapter_pages[static_cast<size_t>(kv.first)] = static_cast<uint16_t>(std::min(kv.second, 65535));
            total += static_cast<uint32_t>(kv.second);
            ++indexed;
        }
    }
    if (indexed == pd.chapter_count) {
        pd.total_pages = total;
    } else {
        auto est = estimate_book_page_progress(book_.chapter_byte_sizes(), chapter_page_counts_,
                                             cur_chapter_, cur_page_, static_cast<int>(cur_pages_.size()));
        pd.total_pages = static_cast<uint32_t>(std::max(1, est.total_pages));
    }
    save_pagination_index(paths_.cache_dir(), path, pd);
    library_index_.update_page_info(path, pd.total_pages, pd.chapter_count);
    pidx_dirty_ = false;
}


}  // namespace avocado

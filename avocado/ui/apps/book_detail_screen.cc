#include "avocado/ui/apps/apps_internal.h"

namespace avocado {

bool AvocadoApp::open_book_detail(const std::string& path) {
    std::error_code ec;
    if (path.empty() || !fs::exists(path, ec) || !fs::is_regular_file(path, ec)) return false;

    detail_book_path_ = path;
    detail_confirm_delete_ = false;
    detail_status_.clear();
    detail_book_chapters_ = 0;
    detail_book_total_pages_ = 0;
    detail_pages_exact_ = false;

    // Zero-ZIP-open metadata lookup: reuse open book_, .pidx/.eidx cache, or LibraryIndex
    uint64_t fsz = 0;
    int64_t mtime = 0;
    (void)file_sig_stat(path, fsz, mtime);
    if (book_.is_open() && book_.meta().path == path) {
        detail_book_chapters_ = book_.chapter_count();
    } else {
        auto it = library_index_.entries().find(path);
        if (it != library_index_.entries().end()) {
            detail_book_chapters_ = static_cast<int>(it->second.chapter_count);
            detail_book_total_pages_ = static_cast<int>(it->second.total_pages);
        }
    }
    uint32_t cached_tp = 0;
    bool exact_tp = false;
    if (fsz > 0 && peek_pagination_total_pages(paths_.cache_dir(), path, fsz, mtime, cached_tp, exact_tp)) {
        detail_book_total_pages_ = static_cast<int>(cached_tp);
        detail_pages_exact_ = exact_tp;
    } else if (detail_book_total_pages_ == 0 && fsz > 0) {
        // Rough uncompressed-text page estimate until first indexed open
        const bool is_epub = (lower_ext(path) == ".epub");
        const uint64_t est_chars = is_epub ? (fsz * 2u) : fsz;
        detail_book_total_pages_ = std::max(1, static_cast<int>(est_chars / 1800u));
    }

    show_screen(ScreenId::BookDetail);
    return true;
}

void AvocadoApp::book_detail_open_rename() {
    if (detail_book_path_.empty()) return;
    fs::path old_p(detail_book_path_);
    const std::string ext = old_p.extension().string();
    const std::string stem = old_p.stem().string();

    KeyboardConfig kc;
    kc.title = "Rename Book File";
    kc.placeholder = "Enter new file name...";
    kc.initial_text = stem;
    kc.submit_label = "Rename";
    kc.max_length = 80;
    kc.on_submit = [this, ext](const std::string& raw) {
        std::string clean = raw;
        while (!clean.empty() && std::isspace(static_cast<unsigned char>(clean.front()))) clean.erase(clean.begin());
        while (!clean.empty() && std::isspace(static_cast<unsigned char>(clean.back()))) clean.pop_back();
        if (clean.empty() || clean.find('/') != std::string::npos ||
            clean.find('\\') != std::string::npos || clean.find("..") != std::string::npos) {
            detail_status_ = "Invalid file name (avoid slashes or empty text).";
            show_screen(ScreenId::BookDetail, -1, false);
            return;
        }
        fs::path old_path(detail_book_path_);
        fs::path new_path = old_path.parent_path() / (clean + ext);
        if (new_path == old_path) {
            detail_status_ = "File name unchanged.";
            show_screen(ScreenId::BookDetail, -1, false);
            return;
        }
        std::error_code ec;
        if (fs::exists(new_path, ec)) {
            detail_status_ = "A file with that name already exists in this folder.";
            show_screen(ScreenId::BookDetail, -1, false);
            return;
        }
        const bool was_open = (book_.is_open() && book_.meta().path == detail_book_path_);
        if (was_open) { book_.close(); sync_active_book_snapshot(); }

        fs::rename(old_path, new_path, ec);
        if (ec) {
            detail_status_ = "Could not rename file: " + ec.message();
            if (was_open) { book_.open(detail_book_path_); sync_active_book_snapshot(); }
            show_screen(ScreenId::BookDetail, -1, false);
            return;
        }

        const std::string old_str = old_path.string();
        const std::string new_str = new_path.string();
        BookMeta nm;
        {
            std::lock_guard<std::mutex> clk(companion_mu_);
            progress_store_.rename_record(old_str, new_str);
            library_index_.remove_entry(old_str);
            nm = library_index_.refresh_file(new_str);
        }
        library_cache_valid_ = false;
        if (cfg_.current_book_path == old_str) {
            cfg_.current_book_path = new_str;
            if (!nm.title.empty()) cfg_.current_book_title = nm.title;
            if (!nm.author.empty()) cfg_.current_book_author = nm.author;
            save_config();
        }
        if (was_open) { book_.open(new_str); sync_active_book_snapshot(); }
        detail_book_path_ = new_str;
        detail_confirm_delete_ = false;
        storage_stats_valid_ = false;
        detail_status_ = "Renamed to " + new_path.filename().string();
        log_event("library", "Renamed book -> " + new_path.filename().string());
        show_screen(ScreenId::BookDetail, -1, false);
    };
    open_keyboard(kc);
}

void AvocadoApp::close_book_if_matches(const std::string& path) {
    if (path.empty() || !book_.is_open()) return;
    const bool match = (book_.meta().path == path) ||
                       (BookProgressStore::hash_book_filename(book_.meta().path) ==
                        BookProgressStore::hash_book_filename(path));
    if (!match) return;
    book_.close();
    sync_active_book_snapshot();
    cur_paragraphs_.clear();
    cur_pages_.clear();
    cur_word_boxes_.clear();
    clear_page_cache(true);
    cur_chapter_ = 0;
    cur_page_ = 0;
    last_rendered_chapter_ = -1;
    last_rendered_page_ = -1;
    progress_dirty_ = false;
    clipping_peek_active_ = false;
    reader_resume_pill_ = nullptr;
    book_prog_ = BookProgress{};
}

void AvocadoApp::select_next_active_book(const std::string& exclude_path) {
    const std::string excl_hash = exclude_path.empty() ? "" : BookProgressStore::hash_book_filename(exclude_path);
    std::string best_path;
    std::string best_title;
    std::string best_author;
    uint8_t best_pct = 0;
    uint64_t best_ts = 0;
    bool best_inprog = false;

    for (const auto& kv : library_index_.entries()) {
        if (!exclude_path.empty() &&
            (kv.first == exclude_path || BookProgressStore::hash_book_filename(kv.first) == excl_hash)) {
            continue;
        }
        std::error_code ec;
        if (!fs::exists(kv.first, ec)) continue;
        uint8_t pct = 0;
        uint64_t ts = 0;
        if (!progress_store_.get_summary(kv.first, pct, ts)) {
            pct = 0;
            ts = 0;
        }
        const bool inprog = (pct > 0 && pct < 98);
        const bool better = best_path.empty() ||
                            (inprog != best_inprog ? inprog
                             : (ts != best_ts ? ts > best_ts : pct > best_pct));
        if (better) {
            best_path = kv.first;
            best_title = kv.second.title.empty() ? fs::path(kv.first).stem().string() : kv.second.title;
            best_author = kv.second.author.empty() ? "Unknown Author" : kv.second.author;
            best_pct = pct;
            best_ts = ts;
            best_inprog = inprog;
        }
    }

    // Only switch current_book_path away from an existing (non-deleted) book if another book is actively in-progress,
    // or if the excluded book no longer exists on disk.
    std::error_code ec;
    const bool excl_exists = !exclude_path.empty() && fs::exists(exclude_path, ec);
    if (!best_path.empty() && (best_inprog || !excl_exists)) {
        cfg_.current_book_path = best_path;
        cfg_.current_book_title = best_title;
        cfg_.current_book_author = best_author;
        cfg_.current_book_progress = best_pct;
    } else if (excl_exists) {
        cfg_.current_book_path = exclude_path;
        uint8_t pct = 0;
        uint64_t ts = 0;
        cfg_.current_book_progress = progress_store_.get_summary(exclude_path, pct, ts) ? pct : 0;
    } else {
        cfg_.current_book_path.clear();
        cfg_.current_book_title = "No book selected";
        cfg_.current_book_author.clear();
        cfg_.current_book_progress = 0;
    }
    home_recent_idx_ = 0;
    home_selected_book_path_ = cfg_.current_book_path;
    home_selected_title_ = cfg_.current_book_title;
    home_selected_author_ = cfg_.current_book_author;
}

void AvocadoApp::book_detail_toggle_finished() {
    if (detail_book_path_.empty()) return;
    BookProgress bp;
    progress_store_.load(detail_book_path_, bp);
    bp.book_path = detail_book_path_;
    auto it = library_index_.entries().find(detail_book_path_);
    if (it != library_index_.entries().end() && !it->second.title.empty()) {
        bp.book_title = it->second.title;
    } else if (bp.book_title.empty()) {
        bp.book_title = fs::path(detail_book_path_).stem().string();
    }

    const bool marking_unread = (bp.finished || bp.progress_pct >= 100);
    if (marking_unread) {
        bp.finished = false;
        bp.finish_prompted = false;
        bp.progress_pct = 0;
        bp.chapter_idx = 0;
        bp.page_idx = 0;
        bp.reading_seconds = 0;
        bp.updated_ts = 0;
        detail_status_ = "Marked as Unread (0%).";
    } else {
        bp.finished = true;
        bp.finish_prompted = true;
        bp.progress_pct = 100;
        if (detail_book_chapters_ > 0) bp.chapter_idx = detail_book_chapters_ - 1;
        bp.page_idx = 0;
        bp.updated_ts = rtc_epoch_sec();
        stats_store_.record_book_finished(hal_.get_time(), BookProgressStore::hash_book_filename(detail_book_path_));
        stats_store_.save();
        detail_status_ = "Marked as Finished (100%).";
    }
    {
        std::lock_guard<std::mutex> clk(companion_mu_);
        progress_store_.save(detail_book_path_, bp);
        BookProgressStore::export_koreader_sdr(detail_book_path_, bp);
    }
    close_book_if_matches(detail_book_path_);
    library_cache_valid_ = false;
    sync_rev_.fetch_add(1, std::memory_order_relaxed);
    const bool is_cur = (cfg_.current_book_path == detail_book_path_) ||
                        (!cfg_.current_book_path.empty() &&
                         BookProgressStore::hash_book_filename(cfg_.current_book_path) ==
                             BookProgressStore::hash_book_filename(detail_book_path_));
    if (is_cur) {
        if (marking_unread) {
            select_next_active_book(detail_book_path_);
        } else {
            cfg_.current_book_progress = bp.progress_pct;
        }
        save_config();
    }
    detail_confirm_delete_ = false;
    show_screen(ScreenId::BookDetail, -1, false);
}

void AvocadoApp::book_detail_reset_progress() {
    if (detail_book_path_.empty()) return;
    BookProgress bp;
    {
        std::lock_guard<std::mutex> clk(companion_mu_);
        progress_store_.load(detail_book_path_, bp);
    }
    bp.book_path = detail_book_path_;
    bp.chapter_idx = 0;
    bp.page_idx = 0;
    bp.progress_pct = 0;
    bp.finished = false;
    bp.finish_prompted = false;
    bp.reading_seconds = 0;
    bp.updated_ts = 0;
    {
        std::lock_guard<std::mutex> clk(companion_mu_);
        progress_store_.save(detail_book_path_, bp);
        BookProgressStore::export_koreader_sdr(detail_book_path_, bp);
    }
    close_book_if_matches(detail_book_path_);
    library_cache_valid_ = false;
    sync_rev_.fetch_add(1, std::memory_order_relaxed);
    const bool is_cur = (cfg_.current_book_path == detail_book_path_) ||
                        (!cfg_.current_book_path.empty() &&
                         BookProgressStore::hash_book_filename(cfg_.current_book_path) ==
                             BookProgressStore::hash_book_filename(detail_book_path_));
    if (is_cur) {
        select_next_active_book(detail_book_path_);
        save_config();
    }
    detail_confirm_delete_ = false;
    detail_status_ = "Reading progress reset to 0% (marks preserved).";
    show_screen(ScreenId::BookDetail, -1, false);
}

void AvocadoApp::book_detail_delete() {
    if (detail_book_path_.empty()) return;
    if (!detail_confirm_delete_) {
        detail_confirm_delete_ = true;
        detail_status_ = "Tap 'Confirm Delete' again to permanently remove from SD.";
        show_screen(ScreenId::BookDetail, -1, false);
        return;
    }

    const std::string target = detail_book_path_;
    close_book_if_matches(target);
    std::error_code ec;
    fs::remove(target, ec);
    if (ec) {
        detail_confirm_delete_ = false;
        detail_status_ = "Delete failed: " + ec.message();
        show_screen(ScreenId::BookDetail, -1, false);
        return;
    }
    {
        std::lock_guard<std::mutex> clk(companion_mu_);
        progress_store_.remove_record_and_sdr(target);
        library_index_.remove_entry(target);
    }
    library_cache_valid_ = false;
    sync_rev_.fetch_add(1, std::memory_order_relaxed);
    if (cfg_.current_book_path == target ||
        (!cfg_.current_book_path.empty() &&
         BookProgressStore::hash_book_filename(cfg_.current_book_path) ==
             BookProgressStore::hash_book_filename(target))) {
        select_next_active_book(target);
        save_config();
    }
    storage_stats_valid_ = false;
    detail_book_path_.clear();
    detail_confirm_delete_ = false;
    detail_status_.clear();
    log_event("library", "Deleted book: " + fs::path(target).filename().string());
    go_back();
}

void AvocadoApp::render_book_detail() {
    std::error_code ec;
    if (detail_book_path_.empty() || !fs::exists(detail_book_path_, ec)) {
        go_back();
        return;
    }

    const fs::path p(detail_book_path_);
    const std::string filename = p.filename().string();
    std::string ext = p.extension().string();
    if (!ext.empty() && ext[0] == '.') ext.erase(0, 1);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (ext.empty()) ext = "FILE";

    uint64_t fsize = fs::file_size(p, ec);
    if (ec) fsize = 0;

    // Folder path relative to /books
    std::string folder_lbl = "/books";
    std::string books_root = paths_.books_dir();
    std::string parent_str = p.parent_path().string();
    if (parent_str.rfind(books_root, 0) == 0 && parent_str.size() > books_root.size()) {
        std::string rel = parent_str.substr(books_root.size());
        if (!rel.empty() && rel[0] != '/') rel = "/" + rel;
        folder_lbl = "/books" + rel;
    }

    std::string title = p.stem().string();
    std::string author = "Unknown Author";
    auto idx_it = library_index_.entries().find(detail_book_path_);
    if (idx_it != library_index_.entries().end()) {
        if (!idx_it->second.title.empty()) title = idx_it->second.title;
        if (!idx_it->second.author.empty()) author = idx_it->second.author;
    }

    BookProgress bp;
    const bool has_prog = progress_store_.load(detail_book_path_, bp);
    const uint8_t pct = has_prog ? bp.progress_pct : 0;
    const size_t bm_cnt = has_prog ? bp.bookmarks.size() : 0;
    const size_t hl_cnt = has_prog ? bp.highlights.size() : 0;
    const uint32_t read_min = has_prog ? (bp.reading_seconds / 60u) : 0;

    build_title_bar(root_, "Book Details", ext.c_str());

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 16);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 14, 0);

    // 1. Hero Book Card (286px): crisp 168x252 cover + Title, Author, Status & Progress bar
    lv_obj_t* hero = lv_obj_create(body);
    lv_obj_set_size(hero, kContentW, 286);
    lv_obj_add_style(hero, &st_card_, 0);
    lv_obj_clear_flag(hero, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(hero, 18, 0);

    lv_obj_t* cov = lv_obj_create(hero);
    lv_obj_set_size(cov, 168, 248);
    lv_obj_align(cov, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_style(cov, &st_btn_, 0);
    lv_obj_clear_flag(cov, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(cov, 0, 0);
    lv_obj_set_style_radius(cov, 8, 0);
    lv_obj_set_style_clip_corner(cov, true, 0);

    const lv_image_dsc_t* dsc = cover_cache_.get_cover(detail_book_path_, 164, 244);
    if (dsc) {
        lv_obj_t* img = lv_image_create(cov);
        lv_image_set_src(img, dsc);
        lv_obj_center(img);
    } else {
        lv_obj_t* sp = lv_obj_create(cov);
        lv_obj_set_size(sp, 12, 244);
        lv_obj_align(sp, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_set_style_bg_color(sp, ac_ink(), 0);
        lv_obj_set_style_bg_opa(sp, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(sp, 0, 0);
        lv_obj_set_style_radius(sp, 0, 0);
        lv_obj_t* ct = make_ui_text(cov, title.c_str(), f_sm(), ac_ink(), 130, 3, LV_TEXT_ALIGN_CENTER);
        lv_obj_align(ct, LV_ALIGN_CENTER, 6, 0);
    }

    lv_obj_t* rcol = lv_obj_create(hero);
    lv_obj_set_size(rcol, kContentW - 224, 248);
    lv_obj_align(rcol, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_style(rcol, &st_flat_, 0);
    lv_obj_set_style_bg_opa(rcol, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(rcol, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* tbox = lv_obj_create(rcol);
    lv_obj_set_size(tbox, kContentW - 224, 168);
    lv_obj_align(tbox, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_add_style(tbox, &st_flat_, 0);
    lv_obj_set_style_bg_opa(tbox, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(tbox, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(tbox, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(tbox, 8, 0);

    // Status pill
    lv_obj_t* sp = lv_obj_create(tbox);
    lv_obj_set_size(sp, LV_SIZE_CONTENT, 28);
    lv_obj_clear_flag(sp, LV_OBJ_FLAG_SCROLLABLE);
    const bool solid_pill = (pct > 0);
    lv_obj_set_style_bg_color(sp, solid_pill ? ac_ink() : ac_paper(), 0);
    lv_obj_set_style_bg_opa(sp, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(sp, ac_ink(), 0);
    lv_obj_set_style_border_width(sp, 2, 0);
    lv_obj_set_style_radius(sp, 14, 0);
    lv_obj_set_style_pad_hor(sp, 10, 0);
    lv_obj_set_style_pad_ver(sp, 0, 0);
    char sbuf[32];
    if (bp.finished || pct >= 100) std::snprintf(sbuf, sizeof(sbuf), "Finished · 100%%");
    else if (pct > 0) std::snprintf(sbuf, sizeof(sbuf), "Reading · %u%%", pct);
    else std::snprintf(sbuf, sizeof(sbuf), "Unread");
    lv_obj_center(a_label(sp, sbuf, f_xs(), solid_pill ? ac_paper() : ac_ink()));

    lv_obj_t* tl = make_ui_text(tbox, title.c_str(), f_title(), ac_ink(), kContentW - 228, 2, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_style_max_height(tl, 92, 0);

    make_ui_text(tbox, author.c_str(), f_sm(), ac_muted(), kContentW - 228, 1, LV_TEXT_ALIGN_LEFT);

    // Bottom progress info + bar (includes total page count inline cleanly!)
    char ch_prog[64];
    if (detail_book_total_pages_ > 0 && has_prog && pct > 0) {
        int cur_p = std::max(1, (detail_book_total_pages_ * static_cast<int>(pct)) / 100);
        std::snprintf(ch_prog, sizeof(ch_prog), "Page %d / %s%d  ·  %u%%",
                      cur_p, detail_pages_exact_ ? "" : "~", detail_book_total_pages_, pct);
    } else if (detail_book_total_pages_ > 0) {
        std::snprintf(ch_prog, sizeof(ch_prog), "%s%d pages  ·  Ready to read",
                      detail_pages_exact_ ? "" : "~", detail_book_total_pages_);
    } else if (detail_book_chapters_ > 0) {
        std::snprintf(ch_prog, sizeof(ch_prog), "%d chapters  ·  Ready to read", detail_book_chapters_);
    } else {
        std::snprintf(ch_prog, sizeof(ch_prog), "%u%% complete", pct);
    }
    lv_obj_align(a_label(rcol, ch_prog, f_xs(), ac_ink()), LV_ALIGN_BOTTOM_LEFT, 0, -22);

    lv_obj_t* pbar = lv_bar_create(rcol);
    lv_obj_set_size(pbar, kContentW - 228, 10);
    lv_bar_set_range(pbar, 0, 100);
    lv_bar_set_value(pbar, pct, LV_ANIM_OFF);
    lv_obj_align(pbar, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_bg_color(pbar, lv_color_hex(0xDCDCDC), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(pbar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(pbar, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(pbar, lv_color_hex(0x888888), LV_PART_MAIN);
    lv_obj_set_style_border_opa(pbar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(pbar, ac_ink(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(pbar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(pbar, 5, LV_PART_MAIN);
    lv_obj_set_style_radius(pbar, 5, LV_PART_INDICATOR);

    // 2. 4-Column Quick Overview Strip (Chapters | Marks | Highlights | Time Read)
    lv_obj_t* ostrip = lv_obj_create(body);
    lv_obj_set_size(ostrip, kContentW, 100);
    lv_obj_add_style(ostrip, &st_flat_, 0);
    lv_obj_clear_flag(ostrip, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(ostrip, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ostrip, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto add_ov_box = [&](const char* k, const std::string& v) {
        lv_obj_t* b = lv_obj_create(ostrip);
        lv_obj_set_size(b, (kContentW - 30) / 4, 98);
        lv_obj_add_style(b, &st_row_, 0);
        lv_obj_set_style_border_color(b, ac_ink(), 0);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_set_style_pad_hor(b, 6, 0);
        lv_obj_set_style_pad_ver(b, 10, 0);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(b, 6, 0);
        a_label(b, v.c_str(), f_title(), ac_ink());
        a_label(b, k, f_xs(), ac_muted());
    };
    char rtbuf[24];
    if (read_min >= 60u) std::snprintf(rtbuf, sizeof(rtbuf), "%uh %um",
                                       static_cast<unsigned>(read_min / 60u),
                                       static_cast<unsigned>(read_min % 60u));
    else std::snprintf(rtbuf, sizeof(rtbuf), "%um", static_cast<unsigned>(read_min));

    add_ov_box("CHAPTERS", detail_book_chapters_ > 0 ? std::to_string(detail_book_chapters_) : "—");
    add_ov_box("MARKS", std::to_string(bm_cnt));
    add_ov_box("HIGHLIGHTS", std::to_string(hl_cnt));
    add_ov_box("TIME READ", rtbuf);

    // 3. File Metadata Card (File Name, Folder, Pages, Format & Size)
    lv_obj_t* fcard = lv_obj_create(body);
    lv_obj_set_size(fcard, kContentW, 188);
    lv_obj_add_style(fcard, &st_row_, 0);
    lv_obj_set_style_border_color(fcard, ac_ink(), 0);
    lv_obj_set_style_radius(fcard, 14, 0);
    lv_obj_set_style_pad_hor(fcard, 18, 0);
    lv_obj_set_style_pad_ver(fcard, 12, 0);
    lv_obj_clear_flag(fcard, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(fcard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(fcard, 8, 0);

    auto add_meta_row = [&](const char* k, const std::string& v, bool divider) {
        lv_obj_t* mr = lv_obj_create(fcard);
        lv_obj_set_size(mr, kContentW - 40, 34);
        lv_obj_add_style(mr, &st_flat_, 0);
        lv_obj_set_style_bg_opa(mr, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(mr, LV_OBJ_FLAG_SCROLLABLE);
        if (divider) {
            lv_obj_set_style_border_side(mr, LV_BORDER_SIDE_BOTTOM, 0);
            lv_obj_set_style_border_width(mr, 1, 0);
            lv_obj_set_style_border_color(mr, ac_rule(), 0);
        }
        lv_obj_align(a_label(mr, k, f_xs(), ac_muted()), LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t* vl = make_ui_text(mr, v.c_str(), f_sm(), ac_ink(), kContentW - 190, 1, LV_TEXT_ALIGN_RIGHT);
        lv_obj_align(vl, LV_ALIGN_RIGHT_MID, 0, 0);
    };
    add_meta_row("FILE NAME", filename, true);
    add_meta_row("FOLDER", folder_lbl, true);
    if (detail_book_total_pages_ > 0) {
        std::string pg_txt = (detail_pages_exact_ ? "" : std::string("~")) +
                             std::to_string(detail_book_total_pages_) + " pages" +
                             (detail_pages_exact_ ? " (indexed)" : "");
        add_meta_row("PAGES", pg_txt, true);
    } else {
        add_meta_row("PAGES", "—", true);
    }
    add_meta_row("FORMAT & SIZE", ext + "  ·  " + fmt_size(fsize), false);

    if (!detail_status_.empty()) {
        lv_obj_t* sb = lv_obj_create(body);
        lv_obj_set_size(sb, kContentW, 42);
        lv_obj_add_style(sb, detail_confirm_delete_ ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_color(sb, ac_ink(), 0);
        lv_obj_set_style_radius(sb, 10, 0);
        lv_obj_set_style_pad_hor(sb, 14, 0);
        lv_obj_set_style_pad_ver(sb, 0, 0);
        lv_obj_clear_flag(sb, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(a_label(sb, detail_status_.c_str(), f_xs(),
                             detail_confirm_delete_ ? ac_paper() : ac_ink()),
                     LV_ALIGN_LEFT_MID, 0, 0);
    }

    // 4. Primary Action: Continue / Start Reading
    lv_obj_t* open_b = lv_button_create(body);
    lv_obj_set_size(open_b, kContentW, 62);
    lv_obj_add_style(open_b, &st_btn_solid_, 0);
    lv_obj_set_style_pad_ver(open_b, 0, 0);
    lv_obj_set_flex_flow(open_b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(open_b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(open_b, 12, 0);
    if (font_icon_md_) a_icon(open_b, icons::ICON_BOOK_OPEN, font_icon_md_, ac_paper());
    a_label(open_b, pct > 0 ? "Continue Reading" : "Start Reading", f_md(), ac_paper());
    lv_obj_add_event_cb(open_b, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->request_open_book(a->detail_book_path_);
    }, LV_EVENT_CLICKED, this);

    // 5. Quick Actions 2x2 Grid (Rename | Mark Finished | Reset Progress | Delete from SD)
    lv_obj_t* qgrid = lv_obj_create(body);
    lv_obj_set_size(qgrid, kContentW, 140);
    lv_obj_add_style(qgrid, &st_flat_, 0);
    lv_obj_clear_flag(qgrid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(qgrid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(qgrid, 12, 0);
    lv_obj_set_style_pad_row(qgrid, 12, 0);

    auto add_qact = [&](const char* ic, const char* txt, bool solid, lv_event_cb_t cb) {
        lv_obj_t* b = lv_button_create(qgrid);
        lv_obj_set_size(b, (kContentW - 12) / 2, 64);
        lv_obj_add_style(b, solid ? &st_btn_solid_ : &st_btn_, 0);
        lv_obj_set_style_pad_hor(b, 16, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 10, 0);
        lv_color_t fg = solid ? ac_paper() : ac_ink();
        if (font_icon_sm_) a_icon(b, ic, font_icon_sm_, fg);
        a_label(b, txt, f_sm(), fg);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
    };

    add_qact(icons::ICON_TYPE, "Rename File", false, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->book_detail_open_rename();
    });
    add_qact(icons::ICON_CIRCLE_CHECK, pct >= 98 ? "Mark Unread" : "Mark Finished", false, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->book_detail_toggle_finished();
    });
    add_qact(icons::ICON_REFRESH, "Reset Progress", false, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->book_detail_reset_progress();
    });
    add_qact(icons::ICON_TRASH, detail_confirm_delete_ ? "Confirm Delete" : "Delete from SD",
             detail_confirm_delete_, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->book_detail_delete();
    });
}


}  // namespace avocado

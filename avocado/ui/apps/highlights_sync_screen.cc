#include "avocado/ui/apps/apps_internal.h"

namespace avocado {

void AvocadoApp::render_highlights_app() {
    char hmeta[32];
    std::snprintf(hmeta, sizeof(hmeta), "%zu saved",
                  highlights_tab_ == 0 ? all_highlights_.size() : vocab_store_.entries().size());
    build_title_bar(root_, "Highlights", hmeta);

    // 2-Tab Switcher: Book Highlights | Vocabulary
    lv_obj_t* tabs = lv_obj_create(root_);
    lv_obj_set_size(tabs, kContentW, 50);
    lv_obj_align(tabs, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(tabs, &st_flat_, 0);
    lv_obj_clear_flag(tabs, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(tabs, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tabs, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto add_htab = [&](const char* ic, const char* lbl, int idx) {
        bool act = (highlights_tab_ == idx);
        lv_obj_t* b = lv_button_create(tabs);
        lv_obj_set_size(b, (kContentW - 12) / 2, 46);
        lv_obj_add_style(b, act ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, ac_ink(), 0);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 8, 0);
        lv_color_t fg = act ? ac_paper() : ac_ink();
        if (font_icon_xs_) a_icon(b, ic, font_icon_xs_, fg);
        a_label(b, lbl, f_sm(), fg);
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(idx)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            int tab = static_cast<int>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            a->open_highlights_app(tab);
        }, LV_EVENT_CLICKED, this);
    };
    add_htab(icons::ICON_HIGHLIGHTER, "Book Highlights", 0);
    add_htab(icons::ICON_BOOK_A, "Vocabulary", 1);

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 134);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop + 62);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 12, 0);

    constexpr int kPerPage = 5;
    if (highlights_tab_ == 0) {
        highlights_total_pages_ = std::max(1, static_cast<int>((all_highlights_.size() + kPerPage - 1) / kPerPage));
        highlights_page_ = std::clamp(highlights_page_, 0, highlights_total_pages_ - 1);

        if (all_highlights_.empty()) {
            lv_obj_t* em = lv_obj_create(body);
            lv_obj_set_size(em, kContentW, 180);
            lv_obj_add_style(em, &st_card_, 0);
            lv_obj_clear_flag(em, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_t* l = a_label(em, "No book highlights yet.\n\nDrag across words while reading any EPUB/TXT and tap Highlight.",
                                  f_sm(), ac_muted());
            lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
            lv_obj_set_width(l, kContentW - 48);
            lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_center(l);
        } else {
            const size_t start = static_cast<size_t>(highlights_page_ * kPerPage);
            const size_t end = std::min(all_highlights_.size(), start + kPerPage);
            for (size_t i = start; i < end; ++i) {
                const auto& gh = all_highlights_[i];
                lv_obj_t* card = lv_obj_create(body);
                lv_obj_set_size(card, kContentW, 146);
                lv_obj_add_style(card, &st_card_, 0);
                lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_set_style_pad_all(card, 16, 0);

                std::string quote = gh.text.empty() ? "(Highlighted passage)" : ("\"" + gh.text + "\"");
                lv_obj_t* ql = make_ui_text(card, quote.c_str(), f_sm(), gh.text.empty() ? ac_muted() : ac_ink(),
                                            kContentW - 154, gh.note.empty() ? 2 : 1, LV_TEXT_ALIGN_LEFT);
                lv_obj_align(ql, LV_ALIGN_TOP_LEFT, 0, 0);

                if (!gh.note.empty()) {
                    std::string ntxt = "Note: " + gh.note;
                    lv_obj_t* nl = make_ui_text(card, ntxt.c_str(), f_xs(), ac_ink(),
                                                kContentW - 154, 1, LV_TEXT_ALIGN_LEFT);
                    lv_obj_align(nl, LV_ALIGN_LEFT_MID, 0, 6);
                }

                char meta[128];
                std::snprintf(meta, sizeof(meta), "%s  ·  Ch %d, p.%d",
                              gh.book_title.c_str(), gh.chapter_idx + 1, gh.page_idx + 1);
                lv_obj_t* ml = make_ui_text(card, meta, f_xs(), ac_muted(),
                                            kContentW - 154, 1, LV_TEXT_ALIGN_LEFT);
                lv_obj_align(ml, LV_ALIGN_BOTTOM_LEFT, 0, 0);

                // Edit note button
                lv_obj_t* nbtn = lv_button_create(card);
                lv_obj_set_size(nbtn, 48, 48);
                lv_obj_align(nbtn, LV_ALIGN_RIGHT_MID, -60, 0);
                lv_obj_add_style(nbtn, &st_row_, 0);
                lv_obj_set_style_border_color(nbtn, ac_ink(), 0);
                lv_obj_set_style_radius(nbtn, 24, 0);
                lv_obj_set_style_pad_all(nbtn, 0, 0);
                lv_obj_set_ext_click_area(nbtn, 8);
                lv_obj_clear_flag(nbtn, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_clear_flag(nbtn, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_clear_flag(nbtn, LV_OBJ_FLAG_EVENT_BUBBLE);
                if (font_icon_xs_) lv_obj_center(a_icon(nbtn, icons::ICON_FILE_TEXT, font_icon_xs_, ac_ink()));
                else lv_obj_center(a_label(nbtn, "N", f_xs(), ac_ink()));
                lv_obj_move_foreground(nbtn);
                lv_obj_set_user_data(nbtn, reinterpret_cast<void*>(i));
                lv_obj_add_event_cb(nbtn, [](lv_event_t* e) {
                    lv_event_stop_bubbling(e);
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    size_t idx = reinterpret_cast<size_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_current_target(e))));
                    if (idx >= a->all_highlights_.size()) return;
                    const auto item = a->all_highlights_[idx];
                    KeyboardConfig kc;
                    kc.title = "Highlight Note";
                    kc.placeholder = "Add a note to this clipping...";
                    kc.initial_text = item.note;
                    kc.submit_label = "Save";
                    kc.max_length = 240;
                    kc.on_submit = [a, item](const std::string& note_val) {
                        if (!item.book_path.empty()) {
                            BookProgress bp;
                            bool saved = false;
                            {
                                std::lock_guard<std::mutex> clk(a->companion_mu_);
                                if (a->progress_store_.load(item.book_path, bp)) {
                                    for (size_t hi = 0; hi < bp.highlights.size(); ++hi) {
                                        if ((hi == item.highlight_idx || bp.highlights[hi].text == item.text) &&
                                            bp.highlights[hi].chapter_idx == item.chapter_idx) {
                                            bp.highlights[hi].note = note_val;
                                            bp.updated_ts = std::max(bp.updated_ts, a->rtc_epoch_sec());
                                            saved = a->progress_store_.save(item.book_path, bp);
                                            if (saved) {
                                                BookProgressStore::export_koreader_sdr(item.book_path, bp);
                                            }
                                            break;
                                        }
                                    }
                                }
                            }
                            if (saved) {
                                if (a->book_.is_open() &&
                                    BookProgressStore::hash_book_filename(a->book_.meta().path) ==
                                        BookProgressStore::hash_book_filename(item.book_path)) {
                                    a->book_prog_.highlights = std::move(bp.highlights);
                                }
                                a->clippings_dirty_ = true;
                                a->clippings_dirty_ms_ = a->last_tick_ms_;
                                a->sync_rev_.fetch_add(1, std::memory_order_relaxed);
                                a->refresh_highlights_cache();
                            }
                        }
                        a->show_screen(ScreenId::HighlightsApp, -1, false);
                    };
                    a->open_keyboard(kc);
                }, LV_EVENT_CLICKED, this);

                // Delete highlight icon button (large target + foregrounded so card click never steals it)
                lv_obj_t* del = lv_button_create(card);
                lv_obj_set_size(del, 52, 52);
                lv_obj_align(del, LV_ALIGN_RIGHT_MID, 0, 0);
                lv_obj_add_style(del, &st_row_, 0);
                lv_obj_set_style_border_color(del, ac_ink(), 0);
                lv_obj_set_style_radius(del, 26, 0);
                lv_obj_set_style_pad_all(del, 0, 0);
                lv_obj_set_ext_click_area(del, 12);
                lv_obj_clear_flag(del, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_clear_flag(del, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_clear_flag(del, LV_OBJ_FLAG_EVENT_BUBBLE);
                if (font_icon_xs_) lv_obj_center(a_icon(del, icons::ICON_TRASH, font_icon_xs_, ac_ink()));
                lv_obj_move_foreground(del);
                lv_obj_set_user_data(del, reinterpret_cast<void*>(i));
                lv_obj_add_event_cb(del, [](lv_event_t* e) {
                    lv_event_stop_bubbling(e);
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    size_t idx = reinterpret_cast<size_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_current_target(e))));
                    if (idx < a->all_highlights_.size()) {
                        const auto item = a->all_highlights_[idx];
                        bool removed = false;
                        {
                            std::lock_guard<std::mutex> clk(a->companion_mu_);
                            removed = a->progress_store_.remove_highlight_match(
                                item.book_path, item.highlight_idx, item.chapter_idx, item.text, item.pos_path);
                        }
                        if (removed) {
                            if (a->book_.is_open() && !item.book_path.empty() &&
                                BookProgressStore::hash_book_filename(a->book_.meta().path) ==
                                    BookProgressStore::hash_book_filename(item.book_path)) {
                                BookProgress latest;
                                bool loaded = false;
                                {
                                    std::lock_guard<std::mutex> clk(a->companion_mu_);
                                    loaded = a->progress_store_.load(a->book_.meta().path, latest);
                                }
                                if (loaded) {
                                    a->book_prog_.highlights = std::move(latest.highlights);
                                }
                                a->invalidate_page_cache_chapter(item.chapter_idx);
                            }
                            if (!item.book_path.empty()) {
                                std::lock_guard<std::mutex> clk(a->companion_mu_);
                                BookProgress bp;
                                if (a->progress_store_.load(item.book_path, bp)) {
                                    BookProgressStore::export_koreader_sdr(item.book_path, bp);
                                }
                                a->clippings_dirty_ = true;
                                a->clippings_dirty_ms_ = a->last_tick_ms_;
                            }
                            a->sync_rev_.fetch_add(1, std::memory_order_relaxed);
                            a->refresh_highlights_cache();
                        }
                        a->show_screen(ScreenId::HighlightsApp, -1, false);
                    }
                }, LV_EVENT_CLICKED, this);

                // Tap card to jump directly into that book, chapter & exact reflowed text location
                lv_obj_set_user_data(card, reinterpret_cast<void*>(i));
                lv_obj_add_event_cb(card, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    size_t idx = reinterpret_cast<size_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_current_target(e))));
                    if (idx >= a->all_highlights_.size()) return;
                    auto item = a->all_highlights_[idx];
                    if (!item.book_path.empty()) {
                        a->open_book_at_clipping(item.book_path, item.chapter_idx, item.page_idx,
                                                 item.text, item.start_para, item.start_para_word);
                    }
                }, LV_EVENT_CLICKED, this);
            }
        }
    } else {
        const auto& vs = vocab_store_.entries();
        highlights_total_pages_ = std::max(1, static_cast<int>((vs.size() + kPerPage - 1) / kPerPage));
        highlights_page_ = std::clamp(highlights_page_, 0, highlights_total_pages_ - 1);

        if (!vs.empty()) {
            const auto today_dt = hal_.get_time();
            const int64_t today_ser = ReadingStatsStore::date_to_serial(today_dt.year, today_dt.month, today_dt.day);
            const size_t due = vocab_store_.due_count(today_ser);

            lv_obj_t* bar = lv_obj_create(body);
            lv_obj_set_size(bar, kContentW, 46);
            lv_obj_add_style(bar, &st_flat_, 0);
            lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

            char vsum[48];
            if (due > 0) std::snprintf(vsum, sizeof(vsum), "%zu due for review", due);
            else std::snprintf(vsum, sizeof(vsum), "All %zu %s caught up", vs.size(),
                               vs.size() == 1 ? "card" : "cards");
            lv_obj_align(a_label(bar, vsum, f_xs(), ac_muted()), LV_ALIGN_LEFT_MID, 0, 0);

            lv_obj_t* fcb = lv_button_create(bar);
            lv_obj_set_size(fcb, 178, 42);
            lv_obj_align(fcb, LV_ALIGN_RIGHT_MID, 0, 0);
            lv_obj_add_style(fcb, &st_btn_solid_, 0);
            lv_obj_set_style_radius(fcb, 21, 0);
            lv_obj_set_style_pad_hor(fcb, 14, 0);
            lv_obj_set_style_pad_ver(fcb, 0, 0);
            lv_obj_set_ext_click_area(fcb, 8);
            lv_obj_set_flex_flow(fcb, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(fcb, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(fcb, 6, 0);
            if (font_icon_xs_) a_icon(fcb, icons::ICON_ZAP, font_icon_xs_, ac_paper());
            a_label(fcb, "Flashcards", f_xs(), ac_paper());
            lv_obj_add_event_cb(fcb, [](lv_event_t* e) {
                static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_flashcards_app(false);
            }, LV_EVENT_CLICKED, this);
        }

        if (vs.empty()) {
            lv_obj_t* em = lv_obj_create(body);
            lv_obj_set_size(em, kContentW, 160);
            lv_obj_add_style(em, &st_card_, 0);
            lv_obj_clear_flag(em, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_center(a_label(em, "No saved vocabulary words yet.\nTap + Vocab in the Dictionary to save words.",
                                  f_sm(), ac_muted()));
        } else {
            const size_t start = static_cast<size_t>(highlights_page_ * kPerPage);
            const size_t end = std::min(vs.size(), start + kPerPage);
            for (size_t i = start; i < end; ++i) {
                lv_obj_t* row = lv_button_create(body);
                lv_obj_set_size(row, kContentW, 118);
                lv_obj_add_style(row, &st_row_, 0);
                lv_obj_set_style_border_color(row, ac_ink(), 0);
                lv_obj_set_style_pad_hor(row, 18, 0);
                lv_obj_set_style_pad_ver(row, 14, 0);

                lv_obj_align(make_ui_text(row, vs[i].word.c_str(), f_md(), ac_ink(),
                                          kContentW - 96, 1, LV_TEXT_ALIGN_LEFT), LV_ALIGN_TOP_LEFT, 0, 0);
                lv_obj_t* dl = make_ui_text(row, vs[i].definition.empty() ? "Tap to view in Dictionary" : vs[i].definition.c_str(),
                                            f_xs(), ac_muted(), kContentW - 96, 2, LV_TEXT_ALIGN_LEFT);
                lv_obj_align(dl, LV_ALIGN_BOTTOM_LEFT, 0, 0);
                if (font_icon_sm_) lv_obj_align(a_icon(row, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, ac_muted()), LV_ALIGN_RIGHT_MID, 0, 0);

                lv_obj_set_user_data(row, reinterpret_cast<void*>(i));
                lv_obj_add_event_cb(row, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    size_t idx = reinterpret_cast<size_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                    const auto& entries = a->vocab_store_.entries();
                    if (idx < entries.size()) a->open_dictionary_app(entries[idx].word);
                }, LV_EVENT_CLICKED, this);
            }
        }
    }

    // Bottom Pagination Bar
    lv_obj_t* pbar = lv_obj_create(root_);
    lv_obj_set_size(pbar, kContentW, 56);
    lv_obj_align(pbar, LV_ALIGN_BOTTOM_MID, 0, -14);
    lv_obj_add_style(pbar, &st_flat_, 0);
    lv_obj_clear_flag(pbar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(pbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pbar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto mk_hp = [&](const char* txt, int delta, bool enabled) {
        ui::pager_button(pbar, txt, f_sm(), &st_btn_, &st_row_, 160, 46, -1, enabled, delta,
                         [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            int d = static_cast<int>(reinterpret_cast<intptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            if (a->turn_list_page(a->highlights_page_, a->highlights_total_pages_, d)) {
                a->show_screen(ScreenId::HighlightsApp, -1, false);
            }
        }, this);
    };
    mk_hp("< Prev", -1, highlights_page_ > 0);
    char pbuf[24];
    std::snprintf(pbuf, sizeof(pbuf), "%d / %d", highlights_page_ + 1, highlights_total_pages_);
    a_label(pbar, pbuf, f_sm(), ac_muted());
    mk_hp("Next >", +1, highlights_page_ + 1 < highlights_total_pages_);
}

// ============================================================================
// 4. READING SYNC APP (KOReader Sync — ON/OFF, URL, User, Pass, Sign In)
// ============================================================================
void AvocadoApp::render_reading_sync() {
    if (is_power_saver()) {
        build_title_bar(root_, "Reading Sync", "Light Mode");
        lv_obj_t* card = lv_obj_create(root_);
        lv_obj_set_size(card, kContentW, 290);
        lv_obj_align(card, LV_ALIGN_TOP_MID, 0, kBodyTop + 36);
        lv_obj_add_style(card, &st_card_, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(card, 28, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(card, 14, 0);
        if (font_icon_lg_) a_icon(card, icons::ICON_REFRESH, font_icon_lg_, ac_ink());
        a_label(card, "Sync Disabled in Light Mode", f_md(), ac_ink());
        lv_obj_t* d = a_label(card,
                              "KOReader Cloud Sync stays off in Light Mode to avoid waking Wi-Fi and draining the battery.",
                              f_sm(), ac_muted());
        lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(d, kContentW - 64);
        lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t* sw = lv_button_create(card);
        lv_obj_set_size(sw, kContentW - 64, 54);
        lv_obj_add_style(sw, &st_btn_solid_, 0);
        lv_obj_set_style_pad_ver(sw, 0, 0);
        lv_obj_center(a_label(sw, "Switch to Full Mode", f_sm(), ac_paper()));
        lv_obj_add_event_cb(sw, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->set_power_mode(CpuPowerMode::Normal);
            a->show_screen(ScreenId::ReadingSync, -1, false);
        }, LV_EVENT_CLICKED, this);
        return;
    }

    build_title_bar(root_, "Reading Sync", cfg_.kosync_enabled ? "ON" : "OFF");

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 20);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 14, 0);

    // Master Enable / Disable Sync Card
    lv_obj_t* mcard = lv_obj_create(body);
    lv_obj_set_size(mcard, kContentW, 88);
    lv_obj_add_style(mcard, &st_card_, 0);
    lv_obj_clear_flag(mcard, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(mcard, 20, 0);
    lv_obj_set_style_pad_ver(mcard, 0, 0);
    if (font_icon_md_) lv_obj_align(a_icon(mcard, icons::ICON_REFRESH, font_icon_md_, ac_ink()), LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(a_label(mcard, "KOReader Progress Sync", f_md(), ac_ink()), LV_ALIGN_TOP_LEFT, 42, 14);
    lv_obj_align(a_label(mcard, cfg_.kosync_enabled ? "Sync enabled · Syncs reading position"
                                                    : "Disabled · 100% offline reading",
                         f_xs(), ac_muted()),
                 LV_ALIGN_BOTTOM_LEFT, 42, -14);

    lv_obj_t* tog = lv_button_create(mcard);
    lv_obj_set_size(tog, 92, 42);
    lv_obj_align(tog, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_style(tog, cfg_.kosync_enabled ? &st_btn_solid_ : &st_row_, 0);
    lv_obj_set_style_border_width(tog, 2, 0);
    lv_obj_set_style_border_color(tog, ac_ink(), 0);
    lv_obj_set_style_radius(tog, 21, 0);
    lv_obj_set_style_pad_all(tog, 0, 0);
    lv_obj_center(a_label(tog, cfg_.kosync_enabled ? "ON" : "OFF", f_sm(),
                          cfg_.kosync_enabled ? ac_paper() : ac_ink()));
    lv_obj_add_event_cb(tog, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->cfg_.kosync_enabled = !a->cfg_.kosync_enabled;
        a->save_config();
        a->show_screen(ScreenId::ReadingSync);
    }, LV_EVENT_CLICKED, this);

    make_app_section_hdr(body, "ACCOUNT CREDENTIALS", f_xs(), kContentW);

    auto add_field = [&](const char* ic, const char* lbl, const std::string& display_val,
                         bool empty_flag, int fid) {
        lv_obj_t* r = lv_button_create(body);
        lv_obj_set_size(r, kContentW, 80);
        lv_obj_add_style(r, &st_row_, 0);
        lv_obj_set_style_border_color(r, ac_ink(), 0);
        lv_obj_set_style_pad_hor(r, 18, 0);
        lv_obj_set_style_pad_ver(r, 0, 0);
        if (font_icon_sm_) lv_obj_align(a_icon(r, ic, font_icon_sm_, ac_ink()), LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_align(a_label(r, lbl, f_sm(), ac_ink()), LV_ALIGN_TOP_LEFT, 38, 12);
        lv_obj_t* vl = a_label(r, display_val.c_str(), f_xs(), empty_flag ? ac_muted() : ac_ink());
        lv_label_set_long_mode(vl, LV_LABEL_LONG_DOT);
        lv_obj_set_size(vl, kContentW - 110, 24);
        lv_obj_align(vl, LV_ALIGN_BOTTOM_LEFT, 38, -10);
        if (font_icon_sm_) lv_obj_align(a_icon(r, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, ac_muted()), LV_ALIGN_RIGHT_MID, 0, 0);

        lv_obj_set_user_data(r, reinterpret_cast<void*>(static_cast<uintptr_t>(fid)));
        lv_obj_add_event_cb(r, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            int id = static_cast<int>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            KeyboardConfig kc;
            kc.submit_label = "Save";
            if (id == 0) {
                kc.title = "Sync Server URL";
                kc.placeholder = "https://sync.koreader.rocks";
                kc.initial_text = a->cfg_.kosync_url;
                kc.max_length = 96;
            } else if (id == 1) {
                kc.title = "Sync Username";
                kc.placeholder = "Enter username...";
                kc.initial_text = a->cfg_.kosync_user;
                kc.max_length = 64;
            } else {
                kc.title = "Sync Password";
                kc.placeholder = "Enter password...";
                kc.password_mode = true;
                kc.max_length = 64;
            }
            kc.on_submit = [a, id](const std::string& val) {
                if (id == 0) a->cfg_.kosync_url = val.empty() ? "https://sync.koreader.rocks" : val;
                else if (id == 1) a->cfg_.kosync_user = val;
                else a->cfg_.kosync_pass = val;
                a->kosync_verified_ = false;
                a->save_config();
                a->show_screen(ScreenId::ReadingSync);
            };
            a->open_keyboard(kc);
        }, LV_EVENT_CLICKED, this);
    };

    add_field(icons::ICON_CLOUD, "Server URL",
              cfg_.kosync_url.empty() ? "https://sync.koreader.rocks" : cfg_.kosync_url,
              cfg_.kosync_url.empty(), 0);
    add_field(icons::ICON_USER, "Username",
              cfg_.kosync_user.empty() ? "Tap to enter username" : cfg_.kosync_user,
              cfg_.kosync_user.empty(), 1);
    std::string masked_pw = cfg_.kosync_pass.empty() ? "Tap to enter password" : "••••••••••••";
    add_field(icons::ICON_LOCK, "Password", masked_pw, cfg_.kosync_pass.empty(), 2);

    // Sign In / Verify Account button
    lv_obj_t* signin = lv_button_create(body);
    lv_obj_set_size(signin, kContentW, 56);
    lv_obj_add_style(signin, &st_btn_solid_, 0);
    lv_obj_set_style_pad_all(signin, 0, 0);
    lv_obj_set_flex_flow(signin, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(signin, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(signin, 10, 0);
    if (font_icon_xs_) a_icon(signin, kosync_verified_ ? icons::ICON_CIRCLE_CHECK : icons::ICON_CHECK, font_icon_xs_, ac_paper());
    a_label(signin, kosync_verified_ ? "Signed In · Re-Verify Account" : "Sign In & Verify Account", f_sm(), ac_paper());
    lv_obj_add_event_cb(signin, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->show_loading_screen(icons::ICON_CLOUD, "Verifying Sync Account…",
                               "Connecting to KOReader Sync server", [a]() {
            bool was_wifi = false;
            if (!a->ensure_wifi_connected_brief(was_wifi)) {
                if (was_wifi) a->hal_.set_wifi_enabled(false);
                a->kosync_verified_ = false;
                a->kosync_status_ = "Sign-in failed: No Wi-Fi connection";
            } else {
                std::string err;
                bool ok = KoSyncClient::verify_auth(a->hal_, a->cfg_.kosync_url, a->cfg_.kosync_user,
                                                    a->cfg_.kosync_pass, &err);
                if (was_wifi) a->hal_.set_wifi_enabled(false);
                a->kosync_verified_ = ok;
                if (ok) {
                    a->cfg_.kosync_enabled = true;
                    a->save_config();
                    a->kosync_status_ = "Signed in as " + a->cfg_.kosync_user;
                } else {
                    a->kosync_status_ = "Sign-in failed: " + err;
                }
            }
            a->refresh_status_bar();
            a->show_screen(ScreenId::ReadingSync, -1, false);
        });
    }, LV_EVENT_CLICKED, this);

    make_app_section_hdr(body, "SYNC OPTIONS & ACTIONS", f_xs(), kContentW);

    // Document Match Mode Row
    lv_obj_t* mrow = lv_button_create(body);
    lv_obj_set_size(mrow, kContentW, 68);
    lv_obj_add_style(mrow, &st_row_, 0);
    lv_obj_set_style_border_color(mrow, ac_ink(), 0);
    lv_obj_set_style_pad_hor(mrow, 18, 0);
    lv_obj_align(a_label(mrow, "Document Match", f_sm(), ac_ink()), LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(a_label(mrow, cfg_.kosync_match_filename ? "Filename MD5" : "Partial Content MD5",
                         f_xs(), ac_muted()),
                 LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(mrow, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->cfg_.kosync_match_filename = !a->cfg_.kosync_match_filename;
        a->save_config();
        a->show_screen(ScreenId::ReadingSync);
    }, LV_EVENT_CLICKED, this);

    // Push & Pull Action Buttons
    lv_obj_t* arow = lv_obj_create(body);
    lv_obj_set_size(arow, kContentW, 54);
    lv_obj_add_style(arow, &st_flat_, 0);
    lv_obj_clear_flag(arow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(arow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(arow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto mk_sact = [&](const char* ic, const char* txt, lv_event_cb_t cb) {
        lv_obj_t* b = lv_button_create(arow);
        lv_obj_set_size(b, (kContentW - 14) / 2, 50);
        lv_obj_add_style(b, &st_btn_, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 8, 0);
        if (font_icon_xs_) a_icon(b, ic, font_icon_xs_, ac_ink());
        a_label(b, txt, f_sm(), ac_ink());
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
    };
    mk_sact(icons::ICON_UPLOAD, "Push Progress", [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (!a->cfg_.kosync_enabled) {
            a->kosync_status_ = "Enable Reading Sync first.";
            a->show_screen(ScreenId::ReadingSync, -1, false);
            return;
        }
        a->show_loading_screen(icons::ICON_UPLOAD, "Pushing Progress…",
                               "Uploading current reading position", [a]() {
            std::string hash = a->cfg_.kosync_match_filename
                                   ? KoSyncClient::document_filename_md5(a->cfg_.current_book_path)
                                   : KoSyncClient::document_partial_md5(a->cfg_.current_book_path);
            KoSyncProgress p;
            p.document_hash = hash;
            p.progress_xpath = "ch" + std::to_string(a->cur_chapter_) + "p" + std::to_string(a->cur_page_);
            p.percentage = a->cfg_.current_book_progress / 100.0f;
            bool was_wifi = false;
            if (!a->ensure_wifi_connected_brief(was_wifi)) {
                if (was_wifi) a->hal_.set_wifi_enabled(false);
                a->kosync_status_ = "Push failed: No Wi-Fi connection";
            } else {
                std::string err;
                bool ok = KoSyncClient::push_progress(a->hal_, a->cfg_.kosync_url, a->cfg_.kosync_user,
                                                      a->cfg_.kosync_pass, p, &err);
                if (was_wifi) a->hal_.set_wifi_enabled(false);
                a->kosync_status_ = ok ? ("Pushed (" + hash.substr(0, 8) + "...)") : ("Push failed: " + err);
            }
            a->refresh_status_bar();
            a->show_screen(ScreenId::ReadingSync, -1, false);
        });
    });
    mk_sact(icons::ICON_DOWNLOAD, "Pull Progress", [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (!a->cfg_.kosync_enabled) {
            a->kosync_status_ = "Enable Reading Sync first.";
            a->show_screen(ScreenId::ReadingSync, -1, false);
            return;
        }
        a->show_loading_screen(icons::ICON_DOWNLOAD, "Pulling Progress…",
                               "Fetching latest position from server", [a]() {
            std::string hash = a->cfg_.kosync_match_filename
                                   ? KoSyncClient::document_filename_md5(a->cfg_.current_book_path)
                                   : KoSyncClient::document_partial_md5(a->cfg_.current_book_path);
            bool was_wifi = false;
            if (!a->ensure_wifi_connected_brief(was_wifi)) {
                if (was_wifi) a->hal_.set_wifi_enabled(false);
                a->kosync_status_ = "Pull failed: No Wi-Fi connection";
            } else {
                KoSyncProgress pulled;
                std::string err;
                bool ok = KoSyncClient::pull_progress(a->hal_, a->cfg_.kosync_url, a->cfg_.kosync_user,
                                                      a->cfg_.kosync_pass, hash, pulled, &err);
                if (was_wifi) a->hal_.set_wifi_enabled(false);
                if (ok) {
                    const uint8_t pct = static_cast<uint8_t>(std::clamp<int>(
                        static_cast<int>(std::lround(pulled.percentage * 100.0f)), 0, 100));
                    a->cfg_.current_book_progress = pct;
                    if (!a->cfg_.current_book_path.empty()) {
                        if (a->book_.is_open() && a->book_.meta().path == a->cfg_.current_book_path) {
                            a->apply_kosync_remote_progress(pulled);
                        } else {
                            BookProgress bp;
                            std::lock_guard<std::mutex> clk(a->companion_mu_);
                            a->progress_store_.load(a->cfg_.current_book_path, bp);
                            bp.progress_pct = pct;
                            a->progress_store_.save(a->cfg_.current_book_path, bp);
                        }
                    }
                    a->save_config();
                    a->kosync_status_ = "Pulled: " + std::to_string(pct) + "%";
                } else {
                    a->kosync_status_ = "Pull failed: " + err;
                }
            }
            a->refresh_status_bar();
            a->show_screen(ScreenId::ReadingSync, -1, false);
        });
    });

    if (!kosync_status_.empty()) {
        lv_obj_t* st = a_label(body, ("Status: " + kosync_status_).c_str(), f_xs(), ac_muted());
        lv_label_set_long_mode(st, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(st, kContentW);
    }

    // Clippings Export (full-width row so it is never clipped inside 2-column arow)
    {
        lv_obj_t* cb = lv_button_create(body);
        lv_obj_set_size(cb, kContentW, 50);
        lv_obj_add_style(cb, &st_btn_, 0);
        lv_obj_set_style_pad_all(cb, 0, 0);
        lv_obj_set_flex_flow(cb, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(cb, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(cb, 8, 0);
        if (font_icon_xs_) a_icon(cb, icons::ICON_SHARE, font_icon_xs_, ac_ink());
        a_label(cb, "Export Clippings (.txt + .sdr)", f_sm(), ac_ink());
        lv_obj_add_event_cb(cb, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            std::string out_txt = a->hal_.sd_root() + "/My Clippings.txt";
            bool ok = false;
            {
                std::lock_guard<std::mutex> clk(a->companion_mu_);
                ok = a->progress_store_.export_my_clippings(out_txt);
            }
            if (a->book_.is_open()) {
                BookProgressStore::export_koreader_sdr(a->book_.meta().path, a->book_prog_);
            }
            a->kosync_status_ = ok ? "Exported My Clippings.txt + .sdr" : "Clippings export failed";
            a->show_screen(ScreenId::ReadingSync, -1, false);
        }, LV_EVENT_CLICKED, this);
    }

    // Scheduled Daily Sync via PCF8563 RTC Alarm
    {
        lv_obj_t* sr = lv_obj_create(body);
        lv_obj_set_size(sr, kContentW, 58);
        lv_obj_add_style(sr, &st_row_, 0);
        lv_obj_set_style_border_color(sr, ac_ink(), 0);
        lv_obj_set_style_radius(sr, 12, 0);
        lv_obj_set_style_pad_hor(sr, 16, 0);
        lv_obj_set_style_pad_ver(sr, 0, 0);
        lv_obj_clear_flag(sr, LV_OBJ_FLAG_SCROLLABLE);
        char sbuf[48];
        std::snprintf(sbuf, sizeof(sbuf), "Daily RTC Sync  ·  %02u:%02u",
                      static_cast<unsigned>(cfg_.scheduled_sync_hour),
                      static_cast<unsigned>(cfg_.scheduled_sync_min));
        lv_obj_align(a_label(sr, sbuf, f_sm(), ac_ink()), LV_ALIGN_LEFT_MID, 0, 0);
        ui::toggle_pill(sr, cfg_.scheduled_sync_enabled, f_xs(), &st_btn_, &st_btn_solid_, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.scheduled_sync_enabled = !a->cfg_.scheduled_sync_enabled;
            a->hal_.set_rtc_sync_alarm(a->cfg_.scheduled_sync_enabled,
                                       a->cfg_.scheduled_sync_hour, a->cfg_.scheduled_sync_min);
            a->save_config();
            a->show_screen(ScreenId::ReadingSync, -1, false);
        }, this, 84, 38);
        lv_obj_align(lv_obj_get_child(sr, 1), LV_ALIGN_RIGHT_MID, 0, 0);
    }
}


}  // namespace avocado

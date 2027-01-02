#include "avocado/ui/reader/reader_internal.h"

namespace avocado {

void AvocadoApp::build_reader_modal_sheets(ReaderModal modal, int vw, int vh) {
    // =========================================================================
    // 4. PAGINATED CONTENTS (TOC) WITH "Go to chapter..." SEARCH / JUMP (Photo 3)
    // =========================================================================
    if (modal == ReaderModal::Toc) {
        build_reader_sub_header("Contents");

        // Filter TOC entries if user typed a search filter (keep original book_.toc() index for fragment anchors)
        const auto& raw_toc = book_.toc();
        std::vector<TocItem> filtered;
        std::vector<size_t> filtered_raw_idx;
        std::string lf = reader_toc_filter_;
        std::transform(lf.begin(), lf.end(), lf.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        for (size_t ri = 0; ri < raw_toc.size(); ++ri) {
            const auto& t = raw_toc[ri];
            if (lf.empty()) {
                filtered.push_back(t);
                filtered_raw_idx.push_back(ri);
            } else {
                std::string lt = t.title;
                std::transform(lt.begin(), lt.end(), lt.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (lt.find(lf) != std::string::npos) {
                    filtered.push_back(t);
                    filtered_raw_idx.push_back(ri);
                }
            }
        }

        // Go to chapter... bar
        lv_obj_t* go_b = lv_button_create(reader_modal_backdrop_);
        lv_obj_set_size(go_b, kDisplayWidth - 48, 54);
        lv_obj_align(go_b, LV_ALIGN_TOP_MID, 0, 96);
        lv_obj_add_style(go_b, &st_row_, 0);
        lv_obj_set_style_border_color(go_b, rc_ink(), 0);
        lv_obj_set_style_radius(go_b, 10, 0);
        lv_obj_set_flex_flow(go_b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(go_b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(go_b, 10, 0);
        if (font_icon_xs_) r_icon(go_b, icons::ICON_SEARCH, font_icon_xs_, rc_ink());
        char gbuf[96];
        if (reader_toc_filter_.empty()) {
            std::snprintf(gbuf, sizeof(gbuf), "Go to chapter...  (now at %d / %d)",
                          cur_chapter_ + 1, std::max(1, book_.chapter_count()));
        } else {
            std::snprintf(gbuf, sizeof(gbuf), "Filter: \"%s\"  (tap to change)", reader_toc_filter_.c_str());
        }
        r_label(go_b, gbuf, f_sm(), rc_ink());
        lv_obj_add_event_cb(go_b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            KeyboardConfig kc;
            kc.title = "Go to Chapter (Name or Number)";
            kc.placeholder = "Type chapter number or title...";
            kc.initial_text = a->reader_toc_filter_;
            kc.submit_label = "Go";
            kc.max_length = 40;
            kc.on_submit = [a](const std::string& q) {
                // If user typed a pure number, jump directly to that 1-based chapter!
                bool all_digits = !q.empty();
                for (unsigned char c : q) if (!std::isdigit(c)) all_digits = false;
                if (all_digits) {
                    int target = std::atoi(q.c_str()) - 1;
                    a->jump_to_chapter(std::clamp(target, 0, std::max(0, a->book_.chapter_count() - 1)), 0);
                    return;
                }
                a->reader_toc_filter_ = q;
                a->reader_toc_page_ = 0;
                a->open_reader_modal(ReaderModal::Toc);
            };
            a->open_keyboard(kc);
        }, LV_EVENT_CLICKED, this);

        // Paginated chapter rows (11 per page, zero scrolling, fast jump!)
        constexpr int kTocPerPage = 11;
        int total_pages = std::max(1, static_cast<int>((filtered.size() + kTocPerPage - 1) / kTocPerPage));
        reader_toc_total_pages_ = total_pages;
        // Auto-open to the page containing the current chapter on initial open
        if (reader_toc_page_ < 0) {
            int active_pos = 0;
            for (size_t i = 0; i < filtered.size(); ++i) {
                if (filtered[i].chapter_idx == cur_chapter_) {
                    active_pos = static_cast<int>(i);
                    break;
                }
            }
            reader_toc_page_ = active_pos / kTocPerPage;
        }
        reader_toc_page_ = std::clamp(reader_toc_page_, 0, total_pages - 1);
        int start = reader_toc_page_ * kTocPerPage;
        int end = std::min<int>(static_cast<int>(filtered.size()), start + kTocPerPage);

        lv_obj_t* list = lv_obj_create(reader_modal_backdrop_);
        lv_obj_set_size(list, kDisplayWidth - 48, kDisplayHeight - 250);
        lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 166);
        lv_obj_add_style(list, &st_flat_, 0);
        lv_obj_clear_flag(list, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(list, 6, 0);

        for (int i = start; i < end; ++i) {
            const auto& ti = filtered[static_cast<size_t>(i)];
            bool active = (ti.chapter_idx == cur_chapter_);
            lv_obj_t* row = lv_button_create(list);
            lv_obj_set_size(row, kDisplayWidth - 48, 64);
            lv_obj_add_style(row, active ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_width(row, 2, 0);
            lv_obj_set_style_border_color(row, rc_ink(), 0);
            lv_obj_set_style_radius(row, 10, 0);
            lv_obj_set_style_pad_ver(row, 0, 0);
            lv_obj_t* l = make_ui_text(row, ti.title.c_str(), f_md(), active ? rc_paper() : rc_ink(),
                                       kDisplayWidth - 130, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
            char cn[16];
            std::snprintf(cn, sizeof(cn), "%d", ti.chapter_idx + 1);
            lv_obj_align(r_label(row, cn, f_xs(), active ? rc_paper() : rc_muted()), LV_ALIGN_RIGHT_MID, 0, 0);
            lv_obj_set_user_data(row, reinterpret_cast<void*>(filtered_raw_idx[static_cast<size_t>(i)]));
            lv_obj_add_event_cb(row, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                size_t raw_i = reinterpret_cast<size_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                const auto& rtoc = a->book_.toc();
                if (raw_i >= rtoc.size()) return;
                const TocItem ti = rtoc[raw_i];
                if (!ti.fragment.empty()) {
                    std::vector<Paragraph> loaded;
                    const std::vector<Paragraph>* pvec = &a->cur_paragraphs_;
                    if (ti.chapter_idx != a->cur_chapter_) {
                        if (a->book_.load_chapter(ti.chapter_idx, loaded)) pvec = &loaded;
                        else pvec = nullptr;
                    }
                    int target_para = -1;
                    if (pvec) {
                        for (int pi = 0; pi < static_cast<int>(pvec->size()); ++pi) {
                            const auto& aids = (*pvec)[static_cast<size_t>(pi)].anchor_ids;
                            if (std::find(aids.begin(), aids.end(), ti.fragment) != aids.end()) {
                                target_para = pi;
                                break;
                            }
                        }
                    }
                    if (!loaded.empty() && ti.chapter_idx != a->cur_chapter_) {
                        a->preloaded_chapter_idx_ = ti.chapter_idx;
                        a->preloaded_chapter_paras_ = std::move(loaded);
                        a->preloaded_chapter_page0_ready_ = false;
                        a->preloaded_chapter_pages_.clear();
                        a->renderer_.clear_preloaded_chapter();
                    }
                    if (target_para >= 0) {
                        a->jump_to_anchor(ti.chapter_idx, target_para, false);
                        return;
                    }
                }
                a->jump_to_chapter(ti.chapter_idx, 0);
            }, LV_EVENT_CLICKED, this);
        }

        // Bottom TOC pagination bar with -10 / +10 fast-jump buttons
        lv_obj_t* pfoot = lv_obj_create(reader_modal_backdrop_);
        lv_obj_set_size(pfoot, kDisplayWidth, 74);
        lv_obj_align(pfoot, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_style(pfoot, &st_flat_, 0);
        lv_obj_clear_flag(pfoot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_border_side(pfoot, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(pfoot, 1, 0);
        lv_obj_set_style_border_color(pfoot, rc_rule(), 0);
        lv_obj_set_style_pad_hor(pfoot, 18, 0);

        auto mk_tp = [&](const char* txt, bool en, lv_align_t al, int x_off, int bw, int delta) {
            lv_obj_t* b = lv_button_create(pfoot);
            lv_obj_set_size(b, bw, 46);
            lv_obj_align(b, al, x_off, 0);
            lv_obj_add_style(b, en ? &st_btn_ : &st_row_, 0);
            if (!en) {
                lv_obj_set_style_bg_color(b, lv_color_hex(0xEBEBEB), 0);
                lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
                lv_obj_set_style_border_width(b, 1, 0);
                lv_obj_set_style_border_color(b, lv_color_hex(0xC2C2C2), 0);
            } else {
                lv_obj_set_style_border_color(b, rc_ink(), 0);
            }
            lv_obj_set_style_radius(b, 23, 0);
            lv_obj_set_style_pad_hor(b, 0, 0);
            lv_obj_center(r_label(b, txt, f_xs(), en ? rc_ink() : lv_color_hex(0x969696)));
            if (en) {
                lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
                lv_obj_add_event_cb(b, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    int d = static_cast<int>(reinterpret_cast<intptr_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                    if (a->turn_list_page(a->reader_toc_page_, a->reader_toc_total_pages_, d)) {
                        a->open_reader_modal(ReaderModal::Toc);
                    }
                }, LV_EVENT_CLICKED, this);
            } else {
                lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
            }
        };
        mk_tp("« -10", reader_toc_page_ > 0, LV_ALIGN_LEFT_MID, 0, 76, -10);
        mk_tp("‹ Prev", reader_toc_page_ > 0, LV_ALIGN_LEFT_MID, 84, 102, -1);
        char pbuf[32];
        std::snprintf(pbuf, sizeof(pbuf), "%d / %d", reader_toc_page_ + 1, total_pages);
        lv_obj_align(r_label(pfoot, pbuf, f_sm(), rc_ink()), LV_ALIGN_CENTER, 0, 0);
        mk_tp("Next ›", reader_toc_page_ + 1 < total_pages, LV_ALIGN_RIGHT_MID, -84, 102, +1);
        mk_tp("+10 »", reader_toc_page_ + 1 < total_pages, LV_ALIGN_RIGHT_MID, 0, 76, +10);
        return;
    }

    // =========================================================================
    // 5. MARKS (EQUAL-HEIGHT 3-TAB BAR: BOOKMARKS | HIGHLIGHTS | VOCAB + DELETE)
    // =========================================================================
    if (modal == ReaderModal::Marks) {
        vocab_store_.load();
        build_reader_sub_header("Marks");

        lv_obj_t* tabs = lv_obj_create(reader_modal_backdrop_);
        lv_obj_set_size(tabs, kDisplayWidth - 48, 50);
        lv_obj_align(tabs, LV_ALIGN_TOP_MID, 0, 94);
        lv_obj_add_style(tabs, &st_flat_, 0);
        lv_obj_clear_flag(tabs, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(tabs, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(tabs, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(tabs, 10, 0);

        auto add_mtab = [&](const char* ic, const std::string& lbl, int idx) {
            bool act = (reader_marks_tab_ == idx);
            lv_obj_t* b = lv_button_create(tabs);
            lv_obj_set_size(b, 204, 46);
            lv_obj_add_style(b, act ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_border_color(b, rc_ink(), 0);
            lv_obj_set_style_radius(b, 10, 0);
            lv_obj_set_style_pad_hor(b, 10, 0);
            lv_obj_set_style_pad_ver(b, 0, 0);
            lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(b, 6, 0);
            lv_color_t fg = act ? rc_paper() : rc_ink();
            if (font_icon_xs_) r_icon(b, ic, font_icon_xs_, fg);
            r_label(b, lbl.c_str(), f_xs(), fg);
            lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(idx)));
            lv_obj_add_event_cb(b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int t = static_cast<int>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->open_reader_marks(t);
            }, LV_EVENT_CLICKED, this);
        };
        add_mtab(icons::ICON_BOOKMARK, "Bookmarks (" + std::to_string(book_prog_.bookmarks.size()) + ")", 0);
        add_mtab(icons::ICON_HIGHLIGHTER, "Highlights (" + std::to_string(book_prog_.highlights.size()) + ")", 1);
        add_mtab(icons::ICON_BOOK_A, "Vocab (" + std::to_string(vocab_store_.entries().size()) + ")", 2);

        lv_obj_t* list = lv_obj_create(reader_modal_backdrop_);
        lv_obj_set_size(list, kDisplayWidth - 48, kDisplayHeight - 168);
        lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 156);
        lv_obj_add_style(list, &st_flat_, 0);
        lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(list, 10, 0);
        lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

        auto add_del_btn = [&](lv_obj_t* parent, size_t idx, lv_event_cb_t cb) {
            lv_obj_t* db = lv_button_create(parent);
            lv_obj_set_size(db, 46, 46);
            lv_obj_align(db, LV_ALIGN_RIGHT_MID, 0, 0);
            lv_obj_set_style_bg_opa(db, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(db, 0, 0);
            lv_obj_set_style_shadow_width(db, 0, 0);
            lv_obj_set_style_pad_all(db, 0, 0);
            lv_obj_set_ext_click_area(db, 10);
            lv_obj_clear_flag(db, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_clear_flag(db, LV_OBJ_FLAG_EVENT_BUBBLE);
            if (font_icon_sm_) lv_obj_center(r_icon(db, icons::ICON_TRASH, font_icon_sm_, rc_muted()));
            else lv_obj_center(r_label(db, "×", f_md(), rc_muted()));
            lv_obj_set_user_data(db, reinterpret_cast<void*>(idx));
            lv_obj_add_event_cb(db, cb, LV_EVENT_CLICKED, this);
        };

        if (reader_marks_tab_ == 0) {
            if (book_prog_.bookmarks.empty()) {
                r_label(list, "No bookmarks yet.\nTap the bookmark icon in the reader header to save any page.",
                        f_sm(), rc_muted());
            } else {
                for (size_t i = 0; i < book_prog_.bookmarks.size(); ++i) {
                    const auto& bm = book_prog_.bookmarks[i];
                    lv_obj_t* row = lv_button_create(list);
                    lv_obj_set_size(row, kDisplayWidth - 48, 86);
                    lv_obj_add_style(row, &st_row_, 0);
                    lv_obj_set_style_border_color(row, rc_ink(), 0);
                    lv_obj_t* l = r_label(row, bm.excerpt.c_str(), f_sm(), rc_ink());
                    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
                    lv_obj_set_size(l, kDisplayWidth - 150, 28);
                    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 0, 12);
                    char sb[40];
                    std::snprintf(sb, sizeof(sb), "Chapter %d · Page %d", bm.chapter_idx + 1, bm.page_idx + 1);
                    lv_obj_align(r_label(row, sb, f_xs(), rc_muted()), LV_ALIGN_BOTTOM_LEFT, 0, -12);
                    lv_obj_set_user_data(row, reinterpret_cast<void*>(i));
                    lv_obj_add_event_cb(row, [](lv_event_t* e) {
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        size_t idx = reinterpret_cast<size_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_current_target(e))));
                        if (idx < a->book_prog_.bookmarks.size()) {
                            auto b = a->book_prog_.bookmarks[idx];
                            a->jump_to_chapter(b.chapter_idx, b.page_idx);
                        }
                    }, LV_EVENT_CLICKED, this);
                    add_del_btn(row, i, [](lv_event_t* e) {
                        lv_event_stop_bubbling(e);
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        size_t idx = reinterpret_cast<size_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_current_target(e))));
                        if (idx < a->book_prog_.bookmarks.size()) {
                            a->book_prog_.bookmarks.erase(a->book_prog_.bookmarks.begin() + static_cast<ptrdiff_t>(idx));
                            a->clippings_dirty_ = true;
                            a->clippings_dirty_ms_ = a->last_tick_ms_;
                            a->save_current_progress();
                            {
                                std::lock_guard<std::mutex> clk(a->companion_mu_);
                                BookProgressStore::export_koreader_sdr(a->book_.meta().path, a->book_prog_);
                            }
                            a->reader_marks_page_dirty_ = true;
                            a->open_reader_marks(0);
                        }
                    });
                }
            }
        } else if (reader_marks_tab_ == 1) {
            if (book_prog_.highlights.empty()) {
                r_label(list, "No highlights yet.\nLong-press any word while reading, extend the range, and tap Highlight.",
                        f_sm(), rc_muted());
            } else {
                for (size_t i = 0; i < book_prog_.highlights.size(); ++i) {
                    const auto& hl = book_prog_.highlights[i];
                    lv_obj_t* row = lv_button_create(list);
                    lv_obj_set_size(row, kDisplayWidth - 48, 96);
                    lv_obj_add_style(row, &st_row_, 0);
                    lv_obj_set_style_border_color(row, rc_ink(), 0);
                    lv_obj_t* l = make_ui_text(row, ("\"" + hl.text + "\"").c_str(), f_sm(), rc_ink(),
                                               kDisplayWidth - 220, 1, LV_TEXT_ALIGN_LEFT);
                    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 0, 10);
                    char sb[160];
                    if (!hl.note.empty()) {
                        std::snprintf(sb, sizeof(sb), "Ch %d · Note: %s", hl.chapter_idx + 1, hl.note.c_str());
                    } else {
                        std::snprintf(sb, sizeof(sb), "Chapter %d · Page %d", hl.chapter_idx + 1, hl.page_idx + 1);
                    }
                    lv_obj_t* sub = make_ui_text(row, sb, f_xs(), rc_muted(),
                                                 kDisplayWidth - 220, 1, LV_TEXT_ALIGN_LEFT);
                    lv_obj_align(sub, LV_ALIGN_BOTTOM_LEFT, 0, -10);
                    lv_obj_set_user_data(row, reinterpret_cast<void*>(i));
                    lv_obj_add_event_cb(row, [](lv_event_t* e) {
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        size_t idx = reinterpret_cast<size_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_current_target(e))));
                        if (idx < a->book_prog_.highlights.size()) {
                            auto h = a->book_prog_.highlights[idx];
                            a->jump_to_clipping_in_reader(h.chapter_idx, h.page_idx, h.text,
                                                          h.start_para, h.start_para_word);
                        }
                    }, LV_EVENT_CLICKED, this);

                    lv_obj_t* nb = lv_button_create(row);
                    lv_obj_set_size(nb, 44, 44);
                    lv_obj_align(nb, LV_ALIGN_RIGHT_MID, -52, 0);
                    lv_obj_add_style(nb, &st_row_, 0);
                    lv_obj_set_style_border_color(nb, rc_ink(), 0);
                    lv_obj_set_style_radius(nb, 22, 0);
                    lv_obj_set_style_pad_all(nb, 0, 0);
                    lv_obj_clear_flag(nb, LV_OBJ_FLAG_EVENT_BUBBLE);
                    lv_obj_center(font_icon_xs_ ? r_icon(nb, icons::ICON_FILE_TEXT, font_icon_xs_, rc_ink())
                                                 : r_label(nb, "N", f_xs(), rc_ink()));
                    lv_obj_set_user_data(nb, reinterpret_cast<void*>(i));
                    lv_obj_add_event_cb(nb, [](lv_event_t* e) {
                        lv_event_stop_bubbling(e);
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        size_t idx = reinterpret_cast<size_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_current_target(e))));
                        if (idx >= a->book_prog_.highlights.size()) return;
                        KeyboardConfig kc;
                        kc.title = "Highlight Note";
                        kc.placeholder = "Add a note to this clipping...";
                        kc.initial_text = a->book_prog_.highlights[idx].note;
                        kc.submit_label = "Save";
                        kc.max_length = 240;
                        kc.on_submit = [a, idx](const std::string& note_val) {
                            if (idx < a->book_prog_.highlights.size()) {
                                a->book_prog_.highlights[idx].note = note_val;
                                a->clippings_dirty_ = true;
                                a->clippings_dirty_ms_ = a->last_tick_ms_;
                                a->save_current_progress();
                                {
                                    std::lock_guard<std::mutex> clk(a->companion_mu_);
                                    BookProgressStore::export_koreader_sdr(a->book_.meta().path, a->book_prog_);
                                }
                            }
                            a->open_reader_marks(1);
                        };
                        a->open_keyboard(kc);
                    }, LV_EVENT_CLICKED, this);

                    add_del_btn(row, i, [](lv_event_t* e) {
                        lv_event_stop_bubbling(e);
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        size_t idx = reinterpret_cast<size_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_current_target(e))));
                        if (idx < a->book_prog_.highlights.size()) {
                            const int rm_ch = a->book_prog_.highlights[idx].chapter_idx;
                            a->book_prog_.highlights.erase(a->book_prog_.highlights.begin() + static_cast<ptrdiff_t>(idx));
                            a->invalidate_page_cache_chapter(rm_ch);
                            a->clippings_dirty_ = true;
                            a->clippings_dirty_ms_ = a->last_tick_ms_;
                            a->reader_marks_page_dirty_ = true;
                            a->save_current_progress();
                            {
                                std::lock_guard<std::mutex> clk(a->companion_mu_);
                                BookProgressStore::export_koreader_sdr(a->book_.meta().path, a->book_prog_);
                            }
                            a->open_reader_marks(1);
                        }
                    });
                }
            }
        } else {
            const auto& vlist = vocab_store_.entries();
            if (vlist.empty()) {
                r_label(list, "No saved vocabulary yet.\nSelect any word while reading and tap + Vocab.",
                        f_sm(), rc_muted());
            } else {
                for (size_t i = 0; i < vlist.size(); ++i) {
                    const auto& ve = vlist[i];
                    lv_obj_t* row = lv_button_create(list);
                    lv_obj_set_size(row, kDisplayWidth - 48, 88);
                    lv_obj_add_style(row, &st_row_, 0);
                    lv_obj_set_style_border_color(row, rc_ink(), 0);
                    lv_obj_t* l = make_ui_text(row, ve.word.c_str(), f_md(), rc_ink(),
                                               kDisplayWidth - 150, 1, LV_TEXT_ALIGN_LEFT);
                    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 0, 10);
                    lv_obj_t* dl = make_ui_text(row, ve.definition.empty() ? "Tap to look up" : ve.definition.c_str(),
                                                f_xs(), rc_muted(), kDisplayWidth - 150, 1, LV_TEXT_ALIGN_LEFT);
                    lv_obj_align(dl, LV_ALIGN_BOTTOM_LEFT, 0, -10);
                    lv_obj_set_user_data(row, reinterpret_cast<void*>(i));
                    lv_obj_add_event_cb(row, [](lv_event_t* e) {
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        size_t idx = reinterpret_cast<size_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_current_target(e))));
                        const auto& vs = a->vocab_store_.entries();
                        if (idx < vs.size()) a->show_dictionary_lookup(vs[idx].word);
                    }, LV_EVENT_CLICKED, this);
                    add_del_btn(row, i, [](lv_event_t* e) {
                        lv_event_stop_bubbling(e);
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        size_t idx = reinterpret_cast<size_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_current_target(e))));
                        const auto& vs = a->vocab_store_.entries();
                        if (idx < vs.size()) {
                            std::string w = vs[idx].word;
                            a->vocab_store_.remove_word(w);
                            a->open_reader_marks(2);
                        }
                    });
                }
            }
        }
        return;
    }

    // =========================================================================
    // 6. IN-BOOK FULL-TEXT SEARCH RESULTS (Interactive Query Bar + Jump Cards)
    // =========================================================================
    if (modal == ReaderModal::Search) {
        build_reader_sub_header("Book Search", icons::ICON_SEARCH, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->reader_open_search_keyboard();
        });

        // Tappable search query bar
        lv_obj_t* qbar = lv_button_create(reader_modal_backdrop_);
        lv_obj_set_size(qbar, kDisplayWidth - 48, 52);
        lv_obj_align(qbar, LV_ALIGN_TOP_MID, 0, 94);
        lv_obj_add_style(qbar, &st_row_, 0);
        lv_obj_set_style_border_color(qbar, rc_ink(), 0);
        lv_obj_set_style_pad_hor(qbar, 16, 0);
        lv_obj_set_flex_flow(qbar, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(qbar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        std::string qlbl = reader_search_query_.empty() ? "Tap to search book..."
                                                        : ("\"" + reader_search_query_ + "\"");
        r_label(qbar, qlbl.c_str(), f_sm(), rc_ink());
        std::string cnt_lbl = std::to_string(reader_search_hits_.size()) + " match" +
                              (reader_search_hits_.size() == 1 ? "" : "es");
        r_label(qbar, cnt_lbl.c_str(), f_xs(), rc_muted());
        lv_obj_add_event_cb(qbar, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->reader_open_search_keyboard();
        }, LV_EVENT_CLICKED, this);

        lv_obj_t* list = lv_obj_create(reader_modal_backdrop_);
        lv_obj_set_size(list, kDisplayWidth - 48, kDisplayHeight - 168);
        lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 158);
        lv_obj_add_style(list, &st_flat_, 0);
        lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(list, 10, 0);
        lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

        if (reader_search_hits_.empty()) {
            r_label(list, "No matches found in this book.\nTap the search bar above to try another word.",
                    f_sm(), rc_muted());
        } else {
            for (size_t i = 0; i < reader_search_hits_.size(); ++i) {
                const auto& h = reader_search_hits_[i];
                lv_obj_t* row = lv_button_create(list);
                lv_obj_set_size(row, kDisplayWidth - 48, 96);
                lv_obj_add_style(row, &st_row_, 0);
                lv_obj_set_style_border_color(row, rc_ink(), 0);
                lv_obj_align(make_ui_text(row, h.chapter_title.c_str(), f_xs(), rc_muted(),
                                          kDisplayWidth - 96, 1, LV_TEXT_ALIGN_LEFT), LV_ALIGN_TOP_LEFT, 0, 10);
                lv_obj_t* sn = make_ui_text(row, h.snippet.c_str(), f_sm(), rc_ink(),
                                            kDisplayWidth - 96, 2, LV_TEXT_ALIGN_LEFT);
                lv_obj_align(sn, LV_ALIGN_BOTTOM_LEFT, 0, -8);
                lv_obj_set_user_data(row, reinterpret_cast<void*>(i));
                lv_obj_add_event_cb(row, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    size_t idx = reinterpret_cast<size_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                    if (idx < a->reader_search_hits_.size()) {
                        const auto h = a->reader_search_hits_[idx];
                        a->jump_to_anchor(h.chapter_idx, h.para_idx, true);
                    }
                }, LV_EVENT_CLICKED, this);
            }
        }
        return;
    }

    // =========================================================================
    // 7. DICTIONARY & VOCABULARY BOTTOM SHEET (On-the-go dismiss with [X] or tap outside)
    // =========================================================================
    if (modal == ReaderModal::Dictionary) {
        const std::string headword = dict_found_ ? dict_result_.headword : dict_query_;
        const bool saved_vocab = vocab_store_.contains(headword);

        constexpr int kSheetH = 560;
        lv_obj_t* sheet = lv_obj_create(reader_modal_backdrop_);
        lv_obj_set_size(sheet, LV_PCT(100), kSheetH);
        lv_obj_align(sheet, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_style(sheet, &st_flat_, 0);
        lv_obj_clear_flag(sheet, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(sheet, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_border_side(sheet, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(sheet, 3, 0);
        lv_obj_set_style_border_color(sheet, rc_ink(), 0);
        lv_obj_set_style_radius(sheet, 16, 0);
        lv_obj_set_style_pad_hor(sheet, 22, 0);
        lv_obj_set_style_pad_top(sheet, 14, 0);
        lv_obj_set_style_pad_bottom(sheet, 16, 0);

        // Header row: Headword + [+ Vocab] + [Search] + [Close X]
        lv_obj_t* hrow = lv_obj_create(sheet);
        lv_obj_set_size(hrow, LV_PCT(100), 56);
        lv_obj_align(hrow, LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_add_style(hrow, &st_flat_, 0);
        lv_obj_clear_flag(hrow, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(hrow, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(hrow, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

        lv_obj_t* hw = make_ui_text(hrow, headword.c_str(), f_lg(), rc_ink(), 340, 1, LV_TEXT_ALIGN_LEFT);
        lv_obj_align(hw, LV_ALIGN_LEFT_MID, 0, 0);

        lv_obj_t* actions = lv_obj_create(hrow);
        lv_obj_set_size(actions, LV_SIZE_CONTENT, 56);
        lv_obj_align(actions, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_style(actions, &st_flat_, 0);
        lv_obj_clear_flag(actions, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(actions, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(actions, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(actions, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(actions, 8, 0);

        lv_obj_t* vb = lv_button_create(actions);
        lv_obj_set_height(vb, 46);
        lv_obj_add_style(vb, saved_vocab ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(vb, 2, 0);
        lv_obj_set_style_border_color(vb, rc_ink(), 0);
        lv_obj_set_style_radius(vb, 23, 0);
        lv_obj_set_style_pad_hor(vb, 14, 0);
        lv_obj_set_style_pad_ver(vb, 0, 0);
        lv_obj_set_ext_click_area(vb, 8);
        lv_obj_clear_flag(vb, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_flex_flow(vb, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(vb, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(vb, 6, 0);
        r_icon(vb, saved_vocab ? icons::ICON_CHECK : icons::ICON_PLUS, font_icon_xs_,
               saved_vocab ? rc_paper() : rc_ink());
        r_label(vb, saved_vocab ? "Saved" : "Vocab", f_xs(), saved_vocab ? rc_paper() : rc_ink());
        lv_obj_add_event_cb(vb, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            const std::string w = a->dict_found_ ? a->dict_result_.headword : a->dict_query_;
            bool now_saved = false;
            if (a->vocab_store_.contains(w)) {
                a->vocab_store_.remove_word(w);
            } else {
                a->vocab_store_.add_word(w, a->dict_found_ ? a->dict_result_.definition : "");
                now_saved = true;
            }
            auto* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
            lv_obj_set_style_bg_color(btn, now_saved ? rc_ink() : rc_paper(), 0);
            if (lv_obj_t* ic = lv_obj_get_child(btn, 0)) {
                lv_label_set_text(ic, now_saved ? icons::ICON_CHECK : icons::ICON_PLUS);
                lv_obj_set_style_text_color(ic, now_saved ? rc_paper() : rc_ink(), 0);
            }
            if (lv_obj_t* lb = lv_obj_get_child(btn, 1)) {
                lv_label_set_text(lb, now_saved ? "Saved" : "Vocab");
                lv_obj_set_style_text_color(lb, now_saved ? rc_paper() : rc_ink(), 0);
            }
        }, LV_EVENT_CLICKED, this);

        lv_obj_t* sb = lv_button_create(actions);
        lv_obj_set_size(sb, 48, 48);
        lv_obj_add_style(sb, &st_row_, 0);
        lv_obj_set_style_border_width(sb, 2, 0);
        lv_obj_set_style_border_color(sb, rc_ink(), 0);
        lv_obj_set_style_radius(sb, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_all(sb, 0, 0);
        lv_obj_set_ext_click_area(sb, 8);
        lv_obj_clear_flag(sb, LV_OBJ_FLAG_GESTURE_BUBBLE);
        if (font_icon_xs_) lv_obj_center(r_icon(sb, icons::ICON_SEARCH, font_icon_xs_, rc_ink()));
        lv_obj_add_event_cb(sb, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->close_reader_modal(false);
            KeyboardConfig kc;
            kc.title = "Dictionary Lookup";
            kc.placeholder = "Type an English word...";
            kc.initial_text = a->dict_query_;
            kc.submit_label = "Lookup";
            kc.max_length = 48;
            kc.on_submit = [a](const std::string& w) {
                if (!w.empty()) a->show_dictionary_lookup(w);
            };
            a->open_keyboard(kc);
        }, LV_EVENT_CLICKED, this);

        lv_obj_t* xb = lv_button_create(actions);
        lv_obj_set_size(xb, 52, 48);
        lv_obj_add_style(xb, &st_row_, 0);
        lv_obj_set_style_border_width(xb, 2, 0);
        lv_obj_set_style_border_color(xb, rc_ink(), 0);
        lv_obj_set_style_radius(xb, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_all(xb, 0, 0);
        lv_obj_set_ext_click_area(xb, 14);
        lv_obj_clear_flag(xb, LV_OBJ_FLAG_GESTURE_BUBBLE);
        if (font_icon_xs_) lv_obj_center(r_icon(xb, icons::ICON_CLOSE, font_icon_xs_, rc_ink()));
        lv_obj_add_event_cb(xb, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_reader_modal();
        }, LV_EVENT_CLICKED, this);

        // Dictionary source sub-line + divider
        ensure_dict_open();
        std::string sub = dict_.is_open() ? dict_.name() : "No dictionary in /dict/";
        lv_obj_align(r_label(sheet, sub.c_str(), f_xs(), rc_muted()), LV_ALIGN_TOP_LEFT, 0, 56);

        lv_obj_t* div = lv_obj_create(sheet);
        lv_obj_set_size(div, vw - 44, 1);
        lv_obj_align(div, LV_ALIGN_TOP_MID, 0, 82);
        lv_obj_set_style_bg_color(div, rc_rule(), 0);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(div, 0, 0);

        // Render full Bangla + English definition via shared HarfBuzz PageRenderer helper
        lv_obj_t* canvas_wrap = lv_obj_create(sheet);
        lv_obj_set_size(canvas_wrap, vw - 44, kSheetH - 116);
        lv_obj_align(canvas_wrap, LV_ALIGN_TOP_MID, 0, 90);
        lv_obj_add_style(canvas_wrap, &st_flat_, 0);
        lv_obj_clear_flag(canvas_wrap, LV_OBJ_FLAG_SCROLLABLE);
        render_dict_definition_canvas(canvas_wrap, vw - 44, kSheetH - 120);
        return;
    }

    // =========================================================================
    // 8. FOOTNOTE POPUP BOTTOM SHEET (Shared HarfBuzz English/Bangla/Arabic canvas)
    // =========================================================================
    if (modal == ReaderModal::Footnote) {
        const int kSheetH = std::min(440, vh - 120);
        lv_obj_t* sheet = lv_obj_create(reader_modal_backdrop_);
        lv_obj_set_size(sheet, LV_PCT(100), kSheetH);
        lv_obj_align(sheet, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_style(sheet, &st_flat_, 0);
        lv_obj_clear_flag(sheet, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(sheet, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_clear_flag(sheet, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_border_side(sheet, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(sheet, 3, 0);
        lv_obj_set_style_border_color(sheet, rc_ink(), 0);
        lv_obj_set_style_radius(sheet, 16, 0);
        lv_obj_set_style_pad_hor(sheet, 22, 0);
        lv_obj_set_style_pad_top(sheet, 14, 0);
        lv_obj_set_style_pad_bottom(sheet, 16, 0);

        lv_obj_t* hrow = lv_obj_create(sheet);
        lv_obj_set_size(hrow, LV_PCT(100), 56);
        lv_obj_align(hrow, LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_add_style(hrow, &st_flat_, 0);
        lv_obj_clear_flag(hrow, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(hrow, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(hrow, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

        lv_obj_t* ft = make_ui_text(hrow, footnote_title_.c_str(), f_lg(), rc_ink(), 360, 1, LV_TEXT_ALIGN_LEFT);
        lv_obj_align(ft, LV_ALIGN_LEFT_MID, 0, 0);

        lv_obj_t* actions = lv_obj_create(hrow);
        lv_obj_set_size(actions, LV_SIZE_CONTENT, 56);
        lv_obj_align(actions, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_style(actions, &st_flat_, 0);
        lv_obj_clear_flag(actions, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(actions, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(actions, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(actions, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(actions, 10, 0);

        if (footnote_target_chapter_ >= 0) {
            lv_obj_t* jb = lv_button_create(actions);
            lv_obj_set_height(jb, 46);
            lv_obj_add_style(jb, &st_row_, 0);
            lv_obj_set_style_border_width(jb, 2, 0);
            lv_obj_set_style_border_color(jb, rc_ink(), 0);
            lv_obj_set_style_radius(jb, 23, 0);
            lv_obj_set_style_pad_hor(jb, 16, 0);
            lv_obj_set_style_pad_ver(jb, 0, 0);
            lv_obj_set_ext_click_area(jb, 8);
            lv_obj_clear_flag(jb, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_center(r_label(jb, "Go to Note", f_xs(), rc_ink()));
            lv_obj_add_event_cb(jb, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int tch = a->footnote_target_chapter_;
                int tp = a->footnote_target_para_;
                a->close_reader_modal();
                a->jump_to_anchor(tch, tp, true);
            }, LV_EVENT_CLICKED, this);
        }

        lv_obj_t* xb = lv_button_create(actions);
        lv_obj_set_size(xb, 52, 48);
        lv_obj_add_style(xb, &st_row_, 0);
        lv_obj_set_style_border_width(xb, 2, 0);
        lv_obj_set_style_border_color(xb, rc_ink(), 0);
        lv_obj_set_style_radius(xb, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_all(xb, 0, 0);
        lv_obj_set_ext_click_area(xb, 14);
        lv_obj_clear_flag(xb, LV_OBJ_FLAG_GESTURE_BUBBLE);
        if (font_icon_xs_) lv_obj_center(r_icon(xb, icons::ICON_CLOSE, font_icon_xs_, rc_ink()));
        lv_obj_add_event_cb(xb, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_reader_modal();
        }, LV_EVENT_CLICKED, this);

        lv_obj_t* div = lv_obj_create(sheet);
        lv_obj_set_size(div, vw - 44, 1);
        lv_obj_align(div, LV_ALIGN_TOP_MID, 0, 64);
        lv_obj_set_style_bg_color(div, rc_rule(), 0);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(div, 0, 0);

        lv_obj_t* canvas_wrap = lv_obj_create(sheet);
        lv_obj_set_size(canvas_wrap, vw - 44, kSheetH - 100);
        lv_obj_align(canvas_wrap, LV_ALIGN_TOP_MID, 0, 74);
        lv_obj_add_style(canvas_wrap, &st_flat_, 0);
        lv_obj_clear_flag(canvas_wrap, LV_OBJ_FLAG_SCROLLABLE);
        render_shaped_text_canvas(canvas_wrap, footnote_body_, vw - 44, kSheetH - 106, 23);
        return;
    }

    // =========================================================================
    // 9. FINISHED READING & NEXT IN SERIES AUTO-PROMPT (Live Bottom Sheet)
    // =========================================================================
    if (modal == ReaderModal::FinishPrompt) {
        std::string next_path;
        std::string next_title;
        if (book_.is_open()) {
            std::lock_guard<std::mutex> clk(companion_mu_);
            next_path = library_index_.find_next_in_series(book_.meta().path);
            if (!next_path.empty()) {
                auto it = library_index_.entries().find(next_path);
                next_title = (it != library_index_.entries().end() && !it->second.title.empty())
                                 ? it->second.title
                                 : fs::path(next_path).stem().string();
            }
        }
        lv_obj_t* sheet = lv_obj_create(reader_modal_backdrop_);
        lv_obj_set_size(sheet, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_align(sheet, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_style(sheet, &st_flat_, 0);
        lv_obj_set_style_border_side(sheet, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(sheet, 3, 0);
        lv_obj_set_style_border_color(sheet, rc_ink(), 0);
        lv_obj_set_style_radius(sheet, 16, 0);
        lv_obj_set_style_pad_all(sheet, 22, 0);
        lv_obj_set_flex_flow(sheet, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(sheet, 12, 0);
        lv_obj_clear_flag(sheet, LV_OBJ_FLAG_SCROLLABLE);

        char hbuf[96];
        std::snprintf(hbuf, sizeof(hbuf), "Finished Reading? (%u%%)", static_cast<unsigned>(book_prog_.progress_pct));
        r_label(sheet, hbuf, f_lg(), rc_ink());
        make_ui_text(sheet, book_.is_open() ? book_.meta().title.c_str() : cfg_.current_book_title.c_str(),
                     f_sm(), rc_muted(), kDisplayWidth - 44, 1, LV_TEXT_ALIGN_LEFT);

        auto mk_act = [&](const char* txt, bool solid, lv_event_cb_t cb) {
            lv_obj_t* b = lv_button_create(sheet);
            lv_obj_set_size(b, kDisplayWidth - 44, 52);
            lv_obj_add_style(b, solid ? &st_btn_solid_ : &st_btn_, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_center(r_label(b, txt, f_sm(), solid ? rc_paper() : rc_ink()));
            lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
        };
        if (!next_path.empty()) {
            std::string nt = "Next in Series: " + next_title + "  \xe2\x80\xba";
            lv_obj_t* nb = lv_button_create(sheet);
            lv_obj_set_size(nb, kDisplayWidth - 44, 54);
            lv_obj_add_style(nb, &st_btn_solid_, 0);
            lv_obj_set_style_pad_all(nb, 0, 0);
            lv_obj_center(r_label(nb, nt.c_str(), f_sm(), rc_paper()));
            static std::string s_next_series_path;
            s_next_series_path = next_path;
            lv_obj_add_event_cb(nb, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                a->book_prog_.finished = true;
                a->book_prog_.progress_pct = 100;
                a->save_current_progress();
                if (a->cfg_.auto_move_finished && a->book_.is_open()) {
                    a->move_book_file(a->book_.meta().path, a->paths_.books_dir() + "/Finished");
                }
                a->close_reader_modal(false);
                a->request_open_book(s_next_series_path);
            }, LV_EVENT_CLICKED, this);
        }
        mk_act("Mark as Finished", next_path.empty(), [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->book_prog_.finished = true;
            a->book_prog_.progress_pct = 100;
            a->save_current_progress();
            a->library_cache_valid_ = false;
            a->close_reader_modal();
        });
        mk_act("Mark & Move to Finished/", false, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->book_prog_.finished = true;
            a->book_prog_.progress_pct = 100;
            a->save_current_progress();
            if (a->book_.is_open()) {
                a->move_book_file(a->book_.meta().path, a->paths_.books_dir() + "/Finished");
            }
            a->close_reader_modal();
        });
        mk_act("Keep Reading", false, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_reader_modal();
        });
        return;
    }

    // =========================================================================
    // 10. QUICK PAGE PEEK OVERLAY (Hold BezelNext for instant TOC / bookmark preview)
    // =========================================================================
    if (modal == ReaderModal::PagePeek) {
        lv_obj_t* sheet = lv_obj_create(reader_modal_backdrop_);
        lv_obj_set_size(sheet, kDisplayWidth - 40, 420);
        lv_obj_align(sheet, LV_ALIGN_CENTER, 0, 0);
        lv_obj_add_style(sheet, &st_card_, 0);
        lv_obj_set_style_border_width(sheet, 3, 0);
        lv_obj_set_style_border_color(sheet, rc_ink(), 0);
        lv_obj_set_style_pad_all(sheet, 18, 0);
        lv_obj_set_flex_flow(sheet, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(sheet, 8, 0);
        lv_obj_clear_flag(sheet, LV_OBJ_FLAG_SCROLLABLE);

        r_label(sheet, "PAGE PEEK  ·  Release key to return", f_xs(), rc_muted());
        const auto& toc = book_.toc();
        int shown = 0;
        for (const auto& ti : toc) {
            if (shown >= 8) break;
            bool cur = (ti.chapter_idx == cur_chapter_);
            make_ui_text(sheet, ti.title.c_str(), f_sm(), cur ? rc_ink() : rc_muted(),
                         kDisplayWidth - 84, 1, LV_TEXT_ALIGN_LEFT);
            ++shown;
        }
        if (shown == 0) r_label(sheet, "No Table of Contents entries.", f_sm(), rc_muted());
        return;
    }
}

}  // namespace avocado

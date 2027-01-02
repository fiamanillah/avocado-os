#include "avocado/ui/reader/reader_internal.h"

namespace avocado {

void AvocadoApp::clear_reader_selection() {
    if (sel_start_idx_ < 0 && sel_end_idx_ < 0) return;
    sel_start_idx_ = -1;
    sel_end_idx_ = -1;
    if (screen_ == ScreenId::Reader && root_) {
        lv_obj_clean(root_);
        render_reader();
    }
}

void AvocadoApp::select_reader_word_at(int word_idx, bool extend) {
    if (cur_word_boxes_.empty()) return;
    int max_i = static_cast<int>(cur_word_boxes_.size()) - 1;
    word_idx = std::clamp(word_idx, 0, max_i);
    if (!extend || !reader_selection_active()) {
        sel_start_idx_ = word_idx;
        sel_end_idx_ = word_idx;
    } else {
        int lo = std::min(sel_start_idx_, sel_end_idx_);
        int hi = std::max(sel_start_idx_, sel_end_idx_);
        if (word_idx > hi) {
            sel_start_idx_ = lo;
            sel_end_idx_ = word_idx;
        } else if (word_idx < lo) {
            sel_start_idx_ = word_idx;
            sel_end_idx_ = hi;
        } else {
            sel_end_idx_ = word_idx;
        }
    }
    if (screen_ == ScreenId::Reader && root_) {
        close_reader_modal();
        lv_obj_clean(root_);
        render_reader();
    }
}

std::string AvocadoApp::selected_reader_text() const {
    if (!reader_selection_active() || cur_word_boxes_.empty()) return "";
    int max_i = static_cast<int>(cur_word_boxes_.size()) - 1;
    int lo = std::clamp(std::min(sel_start_idx_, sel_end_idx_), 0, max_i);
    int hi = std::clamp(std::max(sel_start_idx_, sel_end_idx_), 0, max_i);
    std::string out;
    for (int i = lo; i <= hi; ++i) {
        if (i > lo) out.push_back(' ');
        out += cur_word_boxes_[static_cast<size_t>(i)].word;
    }
    return out;
}

bool AvocadoApp::reader_selection_is_highlighted() const {
    if (!reader_selection_active() || cur_word_boxes_.empty()) return false;
    int max_i = static_cast<int>(cur_word_boxes_.size()) - 1;
    int lo = std::clamp(std::min(sel_start_idx_, sel_end_idx_), 0, max_i);
    int hi = std::clamp(std::max(sel_start_idx_, sel_end_idx_), 0, max_i);

    std::unordered_set<int> sel_lines;
    for (int i = lo; i <= hi; ++i) sel_lines.insert(cur_word_boxes_[static_cast<size_t>(i)].line_idx);

    const auto& wb_lo = cur_word_boxes_[static_cast<size_t>(lo)];
    const auto& wb_hi = cur_word_boxes_[static_cast<size_t>(hi)];
    const bool has_sel_anchor = (wb_lo.para_idx >= 0 && wb_hi.para_idx >= 0 &&
                                 wb_lo.para_word_idx >= 0 && wb_hi.para_word_idx >= 0);

    for (const auto& h : book_prog_.highlights) {
        if (h.chapter_idx != cur_chapter_) continue;
        int hsp = h.start_para, hspw = h.start_para_word, hep = h.end_para, hepw = h.end_para_word;
        if ((hsp < 0 || hep < 0) && !cur_paragraphs_.empty()) {
            (void)resolve_highlight_para_span(h, cur_paragraphs_, hsp, hspw, hep, hepw);
        }
        if (has_sel_anchor && hsp >= 0 && hep >= 0) {
            const bool ends_before = (hep < wb_lo.para_idx) || (hep == wb_lo.para_idx && hepw < wb_lo.para_word_idx);
            const bool starts_after = (hsp > wb_hi.para_idx) || (hsp == wb_hi.para_idx && hspw > wb_hi.para_word_idx);
            if (!ends_before && !starts_after) return true;
            continue;
        }
        if (h.page_idx != cur_page_) continue;
        if (h.start_word >= 0 && h.end_word >= 0) {
            if (h.start_word <= hi && h.end_word >= lo) return true;
        } else if (sel_lines.count(h.line_idx) > 0) {
            return true;
        }
    }
    return false;
}

void AvocadoApp::reader_highlight_selection() {
    if (!reader_selection_active() || cur_word_boxes_.empty()) return;
    int max_i = static_cast<int>(cur_word_boxes_.size()) - 1;
    int lo = std::clamp(std::min(sel_start_idx_, sel_end_idx_), 0, max_i);
    int hi = std::clamp(std::max(sel_start_idx_, sel_end_idx_), 0, max_i);
    int first_line = cur_word_boxes_[static_cast<size_t>(lo)].line_idx;

    std::unordered_set<int> sel_lines;
    for (int i = lo; i <= hi; ++i) sel_lines.insert(cur_word_boxes_[static_cast<size_t>(i)].line_idx);

    const auto& wb_lo = cur_word_boxes_[static_cast<size_t>(lo)];
    const auto& wb_hi = cur_word_boxes_[static_cast<size_t>(hi)];
    const bool has_sel_anchor = (wb_lo.para_idx >= 0 && wb_hi.para_idx >= 0 &&
                                 wb_lo.para_word_idx >= 0 && wb_hi.para_word_idx >= 0);

    if (reader_selection_is_highlighted()) {
        // Remove all highlights overlapping this selection (anchor-aware across any font/size reflow)
        auto& hls = book_prog_.highlights;
        hls.erase(std::remove_if(hls.begin(), hls.end(), [&](const Highlight& h) {
            if (h.chapter_idx != cur_chapter_) return false;
            int hsp = h.start_para, hspw = h.start_para_word, hep = h.end_para, hepw = h.end_para_word;
            if ((hsp < 0 || hep < 0) && !cur_paragraphs_.empty()) {
                (void)resolve_highlight_para_span(h, cur_paragraphs_, hsp, hspw, hep, hepw);
            }
            if (has_sel_anchor && hsp >= 0 && hep >= 0) {
                const bool ends_before = (hep < wb_lo.para_idx) || (hep == wb_lo.para_idx && hepw < wb_lo.para_word_idx);
                const bool starts_after = (hsp > wb_hi.para_idx) || (hsp == wb_hi.para_idx && hspw > wb_hi.para_word_idx);
                return !ends_before && !starts_after;
            }
            if (h.page_idx != cur_page_) return false;
            if (h.start_word >= 0 && h.end_word >= 0) return (h.start_word <= hi && h.end_word >= lo);
            return sel_lines.count(h.line_idx) > 0;
        }), hls.end());
    } else {
        // Save full word-exact highlight/clipping range with chapter text anchor so font/size reflows never shift it!
        std::string excerpt = selected_reader_text();
        if (excerpt.size() > 2048) excerpt = excerpt.substr(0, 2045) + "...";
        Highlight hl;
        hl.chapter_idx = cur_chapter_;
        hl.page_idx = cur_page_;
        hl.line_idx = first_line;
        hl.text = std::move(excerpt);
        hl.start_word = lo;
        hl.end_word = hi;
        hl.created_ts = rtc_epoch_sec();
        hl.start_para = wb_lo.para_idx;
        hl.start_para_word = wb_lo.para_word_idx;
        hl.end_para = wb_hi.para_idx;
        hl.end_para_word = wb_hi.para_word_idx;
        book_prog_.highlights.push_back(std::move(hl));
    }

    invalidate_page_cache_chapter(cur_chapter_);
    clippings_dirty_ = true;
    clippings_dirty_ms_ = last_tick_ms_;
    progress_dirty_ms_ = last_tick_ms_;
    save_current_progress();
    sel_start_idx_ = -1;
    sel_end_idx_ = -1;
    lv_obj_clean(root_);
    render_reader();
}

void AvocadoApp::render_selection_action_panel(int top_h, int foot_h, int canvas_h) {
    if (!reader_selection_active() || cur_word_boxes_.empty()) return;
    int max_i = static_cast<int>(cur_word_boxes_.size()) - 1;
    int lo = std::clamp(std::min(sel_start_idx_, sel_end_idx_), 0, max_i);
    int hi = std::clamp(std::max(sel_start_idx_, sel_end_idx_), 0, max_i);

    int min_y = cur_word_boxes_[static_cast<size_t>(lo)].y;
    int max_y = cur_word_boxes_[static_cast<size_t>(hi)].y + cur_word_boxes_[static_cast<size_t>(hi)].h;
    int sel_mid_y = (min_y + max_y) / 2;
    const bool dock_top = (sel_mid_y > canvas_h / 2);

    const bool dark = cfg_.dark_mode;
    const int panel_h = 128;
    lv_obj_t* panel = lv_obj_create(root_);
    lv_obj_set_size(panel, kDisplayWidth - 32, panel_h);
    if (dock_top) {
        lv_obj_align(panel, LV_ALIGN_TOP_MID, 0, top_h + 10);
    } else {
        lv_obj_align(panel, LV_ALIGN_BOTTOM_MID, 0, -(foot_h + 12));
    }
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(panel, rc_paper(dark), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(panel, rc_ink(dark), 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_radius(panel, 14, 0);
    lv_obj_set_style_shadow_width(panel, 0, 0);
    lv_obj_set_style_pad_hor(panel, 16, 0);
    lv_obj_set_style_pad_ver(panel, 10, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 10, 0);

    // Header row: selected excerpt + word count & range hint
    lv_obj_t* hdr = lv_obj_create(panel);
    lv_obj_set_size(hdr, kDisplayWidth - 68, 28);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(hdr, 0, 0);
    lv_obj_set_style_pad_all(hdr, 0, 0);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    std::string sel_txt = selected_reader_text();
    int wc = hi - lo + 1;
    std::string preview = "\"" + sel_txt + "\"";
    lv_obj_t* pl = r_label(hdr, preview.c_str(), f_xs(), rc_ink(dark));
    lv_label_set_long_mode(pl, LV_LABEL_LONG_DOT);
    lv_obj_set_size(pl, 370, 24);
    lv_obj_align(pl, LV_ALIGN_LEFT_MID, 0, 0);

    std::string hint = std::to_string(wc) + (wc == 1 ? " word · Tap to extend" : " words · Tap to extend");
    lv_obj_align(r_label(hdr, hint.c_str(), f_xs(), rc_muted(dark)), LV_ALIGN_RIGHT_MID, 0, 0);

    // Action buttons row: Dictionary | Highlight | + Vocab | Cancel
    lv_obj_t* brow = lv_obj_create(panel);
    lv_obj_set_size(brow, kDisplayWidth - 68, 62);
    lv_obj_set_style_bg_opa(brow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(brow, 0, 0);
    lv_obj_set_style_pad_all(brow, 0, 0);
    lv_obj_clear_flag(brow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(brow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    vocab_store_.load();
    bool in_vocab = vocab_store_.contains(sel_txt);

    auto mk_act = [&](const char* icon, const char* lbl, bool solid, lv_event_cb_t cb) {
        lv_obj_t* b = lv_button_create(brow);
        lv_obj_set_size(b, 146, 54);
        lv_obj_set_style_bg_color(b, solid ? rc_ink(dark) : rc_paper(dark), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(b, rc_ink(dark), 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_pad_hor(b, 8, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 6, 0);
        lv_color_t fg = solid ? rc_paper(dark) : rc_ink(dark);
        if (icon && font_icon_xs_) r_icon(b, icon, font_icon_xs_, fg);
        r_label(b, lbl, f_xs(), fg);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
    };

    mk_act(icons::ICON_BOOK_A, "Dictionary", false, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        std::string q = a->selected_reader_text();
        a->sel_start_idx_ = -1;
        a->sel_end_idx_ = -1;
        lv_obj_clean(a->root_);
        a->render_reader();
        a->show_dictionary_lookup(q);
    });
    const bool already_hl = reader_selection_is_highlighted();
    mk_act(already_hl ? icons::ICON_TRASH : icons::ICON_HIGHLIGHTER,
           already_hl ? "Remove" : "Clip", true, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->reader_highlight_selection();
    });
    mk_act(in_vocab ? icons::ICON_CHECK : icons::ICON_PLUS, in_vocab ? "Saved" : "Vocab", in_vocab,
           [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        std::string w = a->selected_reader_text();
        if (w.empty()) return;
        a->vocab_store_.load();
        if (a->vocab_store_.contains(w)) {
            a->vocab_store_.remove_word(w);
        } else {
            DictEntry de;
            std::string def = (a->ensure_dict_open() && a->dict_.lookup(w, de)) ? de.definition : "";
            a->vocab_store_.add_word(w, def);
        }
        lv_obj_clean(a->root_);
        a->render_reader();
    });
    mk_act(icons::ICON_CLOSE, "Cancel", false, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->clear_reader_selection();
    });
}

void AvocadoApp::close_kosync_resume_dialog() {
    if (kosync_dialog_backdrop_) {
        lv_obj_delete(kosync_dialog_backdrop_);
        kosync_dialog_backdrop_ = nullptr;
    }
}

void AvocadoApp::apply_kosync_remote_progress(const KoSyncProgress& remote) {
    if (!book_.is_open()) return;
    int ch = -1;
    int pg = -1;
    if (remote.progress_xpath.size() >= 4 &&
        remote.progress_xpath[0] == 'c' && remote.progress_xpath[1] == 'h') {
        auto ppos = remote.progress_xpath.find('p', 2);
        if (ppos != std::string::npos && ppos + 1 < remote.progress_xpath.size()) {
            ch = std::atoi(remote.progress_xpath.substr(2, ppos - 2).c_str());
            pg = std::atoi(remote.progress_xpath.substr(ppos + 1).c_str());
        }
    }
    if (ch >= 0 && pg >= 0 && ch < book_.chapter_count()) {
        jump_to_chapter(ch, pg);
    } else {
        int target_ch = 0;
        float ch_frac = 0.0f;
        map_percentage_to_chapter_page(book_.chapter_byte_sizes(), remote.percentage, target_ch, ch_frac);
        target_ch = std::clamp(target_ch, 0, std::max(0, book_.chapter_count() - 1));
        std::vector<Paragraph> loaded_paras;
        if (!load_chapter_or_retry(target_ch, loaded_paras) || loaded_paras.empty()) {
            reader_toast_ = "Sync failed: couldn't load chapter";
            refresh_status_bar();
            return;
        }
        sel_start_idx_ = sel_end_idx_ = -1;
        clear_page_cache(false);
        cur_chapter_ = target_ch;
        cur_paragraphs_ = std::move(loaded_paras);
        configure_page_renderer();
        renderer_.paginate(cur_paragraphs_, cur_pages_);
        const int max_pg = std::max(0, static_cast<int>(cur_pages_.size()) - 1);
        cur_page_ = std::clamp(static_cast<int>(std::lround(ch_frac * max_pg)), 0, max_pg);
        set_chapter_page_count(cur_chapter_, static_cast<int>(cur_pages_.size()));
        if (screen_ == ScreenId::Reader) {
            close_reader_modal();
            lv_obj_clean(root_);
            render_reader();
        }
    }
    save_current_progress();
    refresh_status_bar();
}

void AvocadoApp::show_kosync_resume_dialog(const KoSyncProgress& remote) {
    close_kosync_resume_dialog();
    kosync_pending_remote_ = remote;

    kosync_dialog_backdrop_ = lv_obj_create(lv_layer_top());
    lv_obj_set_size(kosync_dialog_backdrop_, kDisplayWidth, kDisplayHeight);
    lv_obj_align(kosync_dialog_backdrop_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(kosync_dialog_backdrop_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(kosync_dialog_backdrop_, rc_ink(), 0);
    lv_obj_set_style_bg_opa(kosync_dialog_backdrop_, LV_OPA_30, 0);
    lv_obj_set_style_border_width(kosync_dialog_backdrop_, 0, 0);
    lv_obj_set_style_pad_all(kosync_dialog_backdrop_, 0, 0);
    lv_obj_add_event_cb(kosync_dialog_backdrop_, [](lv_event_t* e) {
        if (lv_event_get_target(e) == lv_event_get_current_target(e)) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_kosync_resume_dialog();
        }
    }, LV_EVENT_CLICKED, this);

    lv_obj_t* card = lv_obj_create(kosync_dialog_backdrop_);
    lv_obj_set_size(card, 560, LV_SIZE_CONTENT);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_style(card, &st_card_, 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_style_border_color(card, rc_ink(), 0);
    lv_obj_set_style_radius(card, 14, 0);
    lv_obj_set_style_pad_all(card, 24, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 14, 0);

    // Header row with title + top-right X close button
    lv_obj_t* hdr = lv_obj_create(card);
    lv_obj_set_size(hdr, 512, 46);
    lv_obj_add_style(hdr, &st_flat_, 0);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* hleft = lv_obj_create(hdr);
    lv_obj_set_size(hleft, 440, 44);
    lv_obj_align(hleft, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_style(hleft, &st_flat_, 0);
    lv_obj_clear_flag(hleft, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(hleft, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hleft, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hleft, 10, 0);
    if (font_icon_md_) r_icon(hleft, icons::ICON_REFRESH, font_icon_md_, rc_ink());
    r_label(hleft, "Sync Progress Available", f_md(), rc_ink());

    lv_obj_t* xb = lv_button_create(hdr);
    lv_obj_set_size(xb, 44, 44);
    lv_obj_align(xb, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_style(xb, &st_row_, 0);
    lv_obj_set_style_border_color(xb, rc_ink(), 0);
    lv_obj_set_style_radius(xb, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_all(xb, 0, 0);
    lv_obj_set_ext_click_area(xb, 8);
    if (font_icon_sm_) lv_obj_center(r_icon(xb, icons::ICON_CLOSE, font_icon_sm_, rc_ink()));
    else lv_obj_center(r_label(xb, "x", f_sm(), rc_ink()));
    lv_obj_add_event_cb(xb, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_kosync_resume_dialog();
    }, LV_EVENT_CLICKED, this);

    const int remote_pct = std::clamp(static_cast<int>(std::lround(remote.percentage * 100.0f)), 0, 100);
    char body_buf[192];
    std::snprintf(body_buf, sizeof(body_buf),
                  "Another device synced reading progress for this book.\n"
                  "Remote: %d%% (%s)   ·   Current: %u%%",
                  remote_pct,
                  remote.device.empty() ? "KOReader" : remote.device.c_str(),
                  cfg_.current_book_progress);
    lv_obj_t* desc = r_label(card, body_buf, f_sm(), rc_muted());
    lv_label_set_long_mode(desc, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(desc, 512);

    lv_obj_t* brow = lv_obj_create(card);
    lv_obj_set_size(brow, 512, 54);
    lv_obj_add_style(brow, &st_flat_, 0);
    lv_obj_clear_flag(brow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(brow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t* stay_b = lv_button_create(brow);
    lv_obj_set_size(stay_b, 244, 50);
    lv_obj_add_style(stay_b, &st_btn_, 0);
    lv_obj_set_style_pad_all(stay_b, 0, 0);
    lv_obj_set_ext_click_area(stay_b, 6);
    lv_obj_center(r_label(stay_b, "Stay Here", f_sm(), rc_ink()));
    lv_obj_add_event_cb(stay_b, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_kosync_resume_dialog();
    }, LV_EVENT_CLICKED, this);

    char res_lbl[32];
    std::snprintf(res_lbl, sizeof(res_lbl), "Resume %d%%", remote_pct);
    lv_obj_t* res_b = lv_button_create(brow);
    lv_obj_set_size(res_b, 244, 50);
    lv_obj_add_style(res_b, &st_btn_solid_, 0);
    lv_obj_set_style_pad_all(res_b, 0, 0);
    lv_obj_set_ext_click_area(res_b, 6);
    lv_obj_center(r_label(res_b, res_lbl, f_sm(), rc_paper()));
    lv_obj_add_event_cb(res_b, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        KoSyncProgress r = a->kosync_pending_remote_;
        a->close_kosync_resume_dialog();
        a->apply_kosync_remote_progress(r);
    }, LV_EVENT_CLICKED, this);
}


}  // namespace avocado

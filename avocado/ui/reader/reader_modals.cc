#include "avocado/ui/reader/reader_internal.h"

namespace avocado {

lv_obj_t* AvocadoApp::build_reader_sub_header(const char* heading, const char* right_ic,
                                              lv_event_cb_t right_cb) {
    lv_obj_t* bar = lv_obj_create(reader_modal_backdrop_);
    lv_obj_set_size(bar, LV_PCT(100), 80);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_add_style(bar, &st_flat_, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, rc_ink(), 0);

    lv_obj_t* bk = lv_button_create(bar);
    lv_obj_set_size(bk, 52, 52);
    lv_obj_align(bk, LV_ALIGN_LEFT_MID, 16, 0);
    lv_obj_set_style_bg_opa(bk, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bk, 0, 0);
    lv_obj_set_style_shadow_width(bk, 0, 0);
    lv_obj_set_ext_click_area(bk, 12);
    lv_obj_clear_flag(bk, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_center(r_icon(bk, icons::ICON_CHEVRON_LEFT,
                         font_icon_back_ ? font_icon_back_ : font_icon_lg_, rc_ink()));
    lv_obj_add_event_cb(bk, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->go_back();
    }, LV_EVENT_CLICKED, this);

    lv_obj_align(r_label(bar, heading, f_lg(), rc_ink()), LV_ALIGN_LEFT_MID, 76, 0);

    if (right_ic && right_cb) {
        lv_obj_t* rb = lv_button_create(bar);
        lv_obj_set_size(rb, 48, 48);
        lv_obj_align(rb, LV_ALIGN_RIGHT_MID, -20, 0);
        lv_obj_add_style(rb, &st_row_, 0);
        lv_obj_set_style_border_color(rb, rc_ink(), 0);
        lv_obj_set_style_radius(rb, 10, 0);
        lv_obj_set_style_pad_all(rb, 0, 0);
        lv_obj_set_ext_click_area(rb, 10);
        lv_obj_clear_flag(rb, LV_OBJ_FLAG_GESTURE_BUBBLE);
        if (font_icon_sm_) lv_obj_center(r_icon(rb, right_ic, font_icon_sm_, rc_ink()));
        lv_obj_add_event_cb(rb, right_cb, LV_EVENT_CLICKED, this);
    }
    return bar;
}

void AvocadoApp::open_reader_modal(ReaderModal modal) {
    close_reader_modal(false);
    reader_modal_ = modal;
    sync_glyph_aa_mode();

    const bool live_overlay = (modal == ReaderModal::Controls || modal == ReaderModal::Display ||
                               modal == ReaderModal::Dictionary || modal == ReaderModal::Footnote ||
                               modal == ReaderModal::FinishPrompt || modal == ReaderModal::PagePeek);
    const int top_y = (modal == ReaderModal::Controls) ? reader_top_bar_h() : 0;

    const int vw = reader_view_w();
    const int vh = reader_view_h();
    reader_modal_backdrop_ = lv_obj_create(lv_layer_top());
    lv_obj_set_size(reader_modal_backdrop_, vw, vh - top_y);
    lv_obj_align(reader_modal_backdrop_, LV_ALIGN_TOP_MID, 0, top_y);
    lv_obj_clear_flag(reader_modal_backdrop_, LV_OBJ_FLAG_SCROLLABLE);
    // Keep book text crystal-clear & undimmed in Controls & Display live preview!
    lv_obj_set_style_bg_color(reader_modal_backdrop_, rc_paper(false), 0);
    lv_obj_set_style_bg_opa(reader_modal_backdrop_, live_overlay ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(reader_modal_backdrop_, 0, 0);
    lv_obj_set_style_pad_all(reader_modal_backdrop_, 0, 0);
    lv_obj_set_style_radius(reader_modal_backdrop_, 0, 0);
    if (live_overlay) {
        lv_obj_add_event_cb(reader_modal_backdrop_, [](lv_event_t* e) {
            if (lv_event_get_target(e) == lv_event_get_current_target(e)) {
                static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_reader_modal();
            }
        }, LV_EVENT_CLICKED, this);
    }


    if (modal == ReaderModal::Controls || modal == ReaderModal::Display ||
        modal == ReaderModal::StatusLines) {
        build_reader_modal_hub(modal, vw, vh);
    } else {
        build_reader_modal_sheets(modal, vw, vh);
    }
}


void apply_stepper_btn_state(lv_obj_t* btn, bool enabled) {
    if (!btn) return;
    if (enabled) {
        lv_obj_set_style_bg_color(btn, rc_paper(), 0);
        lv_obj_set_style_border_width(btn, 2, 0);
        lv_obj_set_style_border_color(btn, rc_ink(), 0);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_set_style_bg_color(btn, lv_color_hex(0xEBEBEB), 0);
        lv_obj_set_style_border_width(btn, 1, 0);
        lv_obj_set_style_border_color(btn, lv_color_hex(0xC2C2C2), 0);
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    }
    const uint32_t cnt = lv_obj_get_child_count(btn);
    for (uint32_t i = 0; i < cnt; ++i) {
        lv_obj_t* ch = lv_obj_get_child(btn, i);
        if (ch) lv_obj_set_style_text_color(ch, enabled ? rc_ink() : lv_color_hex(0x969696), 0);
    }
}

void apply_pill_btn_active(lv_obj_t* btn, bool active) {
    if (!btn) return;
    lv_obj_set_style_bg_color(btn, active ? rc_ink() : rc_paper(), 0);
    lv_obj_set_style_border_color(btn, rc_ink(), 0);
    lv_obj_set_style_border_width(btn, 2, 0);
    const uint32_t cnt = lv_obj_get_child_count(btn);
    for (uint32_t i = 0; i < cnt; ++i) {
        lv_obj_t* ch = lv_obj_get_child(btn, i);
        if (ch) lv_obj_set_style_text_color(ch, active ? rc_paper() : rc_ink(), 0);
    }
}

void AvocadoApp::update_reader_hub_stepper_in_place(uint8_t k, int filled_boxes, const std::string& val_txt) {
    (void)filled_boxes;
    if (k >= 3 || !reader_modal_backdrop_) return;
    if (reader_hub_vals_[k]) {
        lv_label_set_text(reader_hub_vals_[k], val_txt.c_str());
    }
    if (k == 0) {
        const auto fl = hal_.get_frontlight();
        const int br = fl.enabled ? fl.brightness : 0;
        apply_stepper_btn_state(reader_hub_dec_[0], br > 0);
        apply_stepper_btn_state(reader_hub_inc_[0], br < 100);
    } else if (k == 1) {
        const auto fl = hal_.get_frontlight();
        apply_stepper_btn_state(reader_hub_dec_[1], fl.warmth > 0);
        apply_stepper_btn_state(reader_hub_inc_[1], fl.warmth < 100);
    } else {
        const uint8_t cur_fs = active_reading_font_size();
        apply_stepper_btn_state(reader_hub_dec_[2], cur_fs > 18);
        apply_stepper_btn_state(reader_hub_inc_[2], cur_fs < 44);
    }
}

void AvocadoApp::update_reader_hub_chapter_in_place() {
    if (reader_modal_ != ReaderModal::Controls || !reader_modal_backdrop_) return;
    if (reader_hub_ch_lbl_) {
        char ch_buf[40];
        std::snprintf(ch_buf, sizeof(ch_buf), "Chapter %d/%d", cur_chapter_ + 1, std::max(1, book_.chapter_count()));
        lv_label_set_text(reader_hub_ch_lbl_, ch_buf);
    }
    if (reader_hub_pg_lbl_) {
        char pg_buf[40];
        std::snprintf(pg_buf, sizeof(pg_buf), "Page %d/%zu", cur_page_ + 1, std::max<size_t>(1, cur_pages_.size()));
        lv_label_set_text(reader_hub_pg_lbl_, pg_buf);
    }
}

void AvocadoApp::update_reader_hub_dark_btn_in_place() {
    if (reader_modal_ != ReaderModal::Controls || !reader_hub_dark_btn_) return;
    const bool dm = cfg_.dark_mode;
    lv_color_t fg = dm ? rc_paper() : rc_ink();
    lv_obj_set_style_bg_color(reader_hub_dark_btn_, dm ? rc_ink() : rc_paper(), 0);
    if (lv_obj_t* ic = lv_obj_get_child(reader_hub_dark_btn_, 0)) {
        if (font_icon_md_) {
            lv_label_set_text(ic, dm ? icons::ICON_SUN : icons::ICON_MOON);
            lv_obj_set_style_text_color(ic, fg, 0);
        } else {
            lv_label_set_text(ic, dm ? "Light Page" : "Dark Page");
            lv_obj_set_style_text_color(ic, fg, 0);
        }
    }
    if (lv_obj_get_child_count(reader_hub_dark_btn_) > 1) {
        if (lv_obj_t* lb = lv_obj_get_child(reader_hub_dark_btn_, 1)) {
            lv_label_set_text(lb, dm ? "Light Page" : "Dark Page");
            lv_obj_set_style_text_color(lb, fg, 0);
        }
    }
}

void AvocadoApp::reader_toggle_highlight_line(int line_idx) {
    if (cur_page_ < 0 || cur_page_ >= static_cast<int>(cur_pages_.size())) return;
    const auto& page = cur_pages_[static_cast<size_t>(cur_page_)];
    if (line_idx < 0 || line_idx >= static_cast<int>(page.lines.size())) return;

    auto& hls = book_prog_.highlights;
    for (auto it = hls.begin(); it != hls.end(); ++it) {
        if (it->chapter_idx == cur_chapter_ && it->page_idx == cur_page_ && it->line_idx == line_idx) {
            hls.erase(it);
            for (auto& slot : page_cache_) {
                if (slot.chapter == cur_chapter_) {
                    slot.chapter = -1;
                    slot.page = -1;
                    slot.pixels.clear();
                    slot.words.clear();
                }
            }
            clippings_dirty_ = true;
            clippings_dirty_ms_ = last_tick_ms_;
            save_current_progress();
            BookProgressStore::export_koreader_sdr(book_.meta().path, book_prog_);
            reader_toast_ = "Highlight removed";
            if (!update_reader_in_place()) {
                lv_obj_clean(root_);
                render_reader();
            }
            return;
        }
    }

    std::string text;
    for (size_t i = 0; i < page.lines[static_cast<size_t>(line_idx)].words.size(); ++i) {
        if (i) text.push_back(' ');
        text += page.lines[static_cast<size_t>(line_idx)].words[i];
    }
    Highlight hl;
    hl.chapter_idx = cur_chapter_;
    hl.page_idx = cur_page_;
    hl.line_idx = line_idx;
    hl.text = std::move(text);
    hl.created_ts = rtc_epoch_sec();
    hls.push_back(std::move(hl));
    clippings_dirty_ = true;
    clippings_dirty_ms_ = last_tick_ms_;
    progress_dirty_ms_ = last_tick_ms_;
    save_current_progress();
    reader_toast_ = "Highlight saved";
    lv_obj_clean(root_);
    render_reader();
}

void AvocadoApp::reader_run_kosync() {
    if (is_power_saver()) {
        kosync_status_ = "Disabled in Light Mode";
        reader_toast_ = "Sync disabled in Light Mode (switch to Full Mode)";
        return;
    }
    if (cfg_.kosync_user.empty()) {
        reader_toast_ = "Configure KOReader Sync in Settings first";
        return;
    }
    if (kosync_push_job_.active.load(std::memory_order_acquire)) {
        reader_toast_ = "Sync already running...";
        return;
    }
    if (kosync_push_job_.worker.joinable()) kosync_push_job_.worker.join();
    kosync_push_job_.cancel.store(false, std::memory_order_relaxed);
    kosync_push_job_.done.store(false, std::memory_order_relaxed);
    kosync_push_job_.status.clear();
    kosync_push_job_.active.store(true, std::memory_order_release);

    const std::string book_path = cfg_.current_book_path;
    const bool by_name = cfg_.kosync_match_filename;
    const std::string url = cfg_.kosync_url;
    const std::string user = cfg_.kosync_user;
    const std::string pass = cfg_.kosync_pass;
    const int ch = cur_chapter_;
    const int pg = cur_page_;
    const float pct_f = cfg_.current_book_progress / 100.0f;

    kosync_status_ = "Syncing...";
    reader_toast_ = "Syncing reading progress...";

    kosync_push_job_.worker = std::thread([this, book_path, by_name, url, user, pass, ch, pg, pct_f]() {
        std::string hash = by_name ? KoSyncClient::document_filename_md5(book_path)
                                   : KoSyncClient::document_partial_md5(book_path);
        KoSyncProgress p;
        p.document_hash = hash;
        p.progress_xpath = "ch" + std::to_string(ch) + "p" + std::to_string(pg);
        p.percentage = pct_f;
        std::string err;
        bool was_on = false;
        std::string st;
        if (kosync_push_job_.cancel.load(std::memory_order_relaxed)) {
            st = "Sync cancelled";
        } else if (!ensure_wifi_connected_brief(was_on)) {
            if (was_on) hal_.set_wifi_enabled(false);
            st = "Sync failed: No Wi-Fi connection";
        } else {
            bool ok = KoSyncClient::push_progress(hal_, url, user, pass, p, &err);
            if (was_on) hal_.set_wifi_enabled(false);
            st = ok ? ("Synced (" + hash.substr(0, 8) + "…)") : ("Sync failed: " + err);
        }
        kosync_push_job_.status = std::move(st);
        kosync_push_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::process_kosync_push_tick() {
    if (!kosync_push_job_.done.exchange(false, std::memory_order_acquire)) return;
    if (kosync_push_job_.worker.joinable()) kosync_push_job_.worker.join();
    kosync_push_job_.active.store(false, std::memory_order_release);
    if (!kosync_push_job_.status.empty()) {
        kosync_status_ = kosync_push_job_.status;
        reader_toast_ = kosync_status_;
        if (screen_ == ScreenId::Reader && book_.is_open() && reader_modal_ == ReaderModal::None) {
            lv_obj_clean(root_);
            render_reader();
        }
    }
}

void AvocadoApp::reader_open_search_keyboard() {
    close_reader_modal(false);
    KeyboardConfig kc;
    kc.title = "Search in Book";
    kc.placeholder = "Word or phrase...";
    kc.initial_text = reader_search_query_;
    kc.submit_label = "Search";
    kc.max_length = 64;
    kc.on_submit = [this](const std::string& q) {
        reader_search_query_ = q;
        book_.search_text(q, reader_search_hits_, 40);
        open_reader_modal(ReaderModal::Search);
    };
    open_keyboard(kc);
}

void AvocadoApp::close_reader_modal(bool full_refresh) {
    flush_pending_reader_repaginate();
    for (int k = 0; k < 3; ++k) {
        reader_hub_vals_[k] = nullptr;
        reader_hub_dec_[k] = nullptr;
        reader_hub_inc_[k] = nullptr;
    }
    reader_hub_ch_lbl_ = nullptr;
    reader_hub_pg_lbl_ = nullptr;
    reader_hub_dark_btn_ = nullptr;
    for (int i = 0; i < 6; ++i) {
        reader_disp_val_[i] = nullptr;
        reader_disp_dec_[i] = nullptr;
        reader_disp_inc_[i] = nullptr;
    }
    for (int i = 0; i < 4; ++i) reader_display_tabs_[i] = nullptr;
    reader_display_font_val_ = nullptr;
    reader_display_sheet_ = nullptr;
    reader_display_body_ = nullptr;
    const bool had_backdrop = (reader_modal_backdrop_ != nullptr);
    if (reader_modal_backdrop_) {
        lv_obj_delete(reader_modal_backdrop_);
        reader_modal_backdrop_ = nullptr;
    }
    reader_modal_ = ReaderModal::None;
    sync_glyph_aa_mode();
    if (reader_marks_page_dirty_) {
        reader_marks_page_dirty_ = false;
        if (screen_ == ScreenId::Reader && book_.is_open()) {
            if (!update_reader_in_place()) {
                lv_obj_clean(root_);
                render_reader();
            }
        }
    }
    if (had_backdrop && full_refresh) {
        hal_.request_full_refresh();
    }
}

void AvocadoApp::open_reader_display(int tab) {
    reader_display_tab_ = std::clamp(tab, 0, 3);
    reader_font_picker_open_ = false;
    if (reader_modal_ == ReaderModal::Display && reader_modal_backdrop_ && reader_display_body_) {
        // Fast in-place tab switch: zero backdrop/header teardown!
        for (int ti = 0; ti < 4; ++ti) {
            if (!reader_display_tabs_[ti]) continue;
            const bool active = (reader_display_tab_ == ti);
            lv_obj_set_style_border_width(reader_display_tabs_[ti], active ? 3 : 0, 0);
            lv_color_t tc = active ? rc_ink() : rc_muted();
            const uint32_t cnt = lv_obj_get_child_count(reader_display_tabs_[ti]);
            for (uint32_t c = 0; c < cnt; ++c) {
                lv_obj_t* ch = lv_obj_get_child(reader_display_tabs_[ti], c);
                if (ch) lv_obj_set_style_text_color(ch, tc, 0);
            }
        }
        if (reader_display_sheet_) {
            lv_obj_set_style_pad_row(reader_display_sheet_, 12, 0);
        }
        populate_reader_display_body();
        return;
    }
    open_reader_modal(ReaderModal::Display);
}

void AvocadoApp::update_reader_bars_in_place() {
    // Reuse existing cached widgets without deleting/recreating bars or polling I2C battery!
    if (reader_foot_bar_) {
        update_reader_footer_only();
    }
}

void AvocadoApp::reader_start_page_peek(bool is_prev) {
    if (page_peek_active_ || !book_.is_open()) return;
    page_peek_active_ = true;
    page_peek_swapped_prev_ = false;
    page_peek_slot_idx_ = -1;
    if (is_prev) {
        const int si = find_page_cache_slot(cur_chapter_, cur_page_ - 1);
        if (cfg_.page_peek_target == 0 && si >= 0 && reader_page_img_) {
            const lv_image_dsc_t* dsc = renderer_.swap_prerendered_buffer(page_cache_[si].pixels);
            if (dsc) {
                lv_image_set_src(reader_page_img_, dsc);
                lv_obj_invalidate(reader_page_img_);
                page_peek_swapped_prev_ = true;
                page_peek_slot_idx_ = si;
                return;
            }
        }
        open_reader_modal(ReaderModal::PagePeek);
    } else {
        open_reader_modal(ReaderModal::PagePeek);
    }
}

void AvocadoApp::reader_end_page_peek() {
    if (!page_peek_active_) return;
    page_peek_active_ = false;
    if (page_peek_swapped_prev_ && page_peek_slot_idx_ >= 0 && page_peek_slot_idx_ < kPageCacheSlots && reader_page_img_) {
        // Restore exact cached current page buffer with zero re-render!
        const lv_image_dsc_t* dsc = renderer_.swap_prerendered_buffer(page_cache_[page_peek_slot_idx_].pixels);
        if (dsc) {
            lv_image_set_src(reader_page_img_, dsc);
            lv_obj_invalidate(reader_page_img_);
        }
        page_peek_swapped_prev_ = false;
        page_peek_slot_idx_ = -1;
    }
    if (reader_modal_ == ReaderModal::PagePeek) {
        close_reader_modal();
    }
}


}  // namespace avocado

#include "avocado/ui/apps/apps_internal.h"

namespace avocado {

void AvocadoApp::recorder_open_rename(size_t idx) {
    if (idx >= recordings_list_.size()) return;
    const std::string old_str = recordings_list_[idx].full_path;
    fs::path old_p(old_str);
    const std::string ext = old_p.extension().string().empty() ? ".wav" : old_p.extension().string();

    KeyboardConfig kc;
    kc.title = "Rename Recording";
    kc.placeholder = "Enter clip name...";
    kc.initial_text = old_p.stem().string();
    kc.submit_label = "Rename";
    kc.max_length = 64;
    kc.on_submit = [this, old_str, ext](const std::string& raw) {
        std::string clean = raw;
        while (!clean.empty() && std::isspace(static_cast<unsigned char>(clean.front()))) clean.erase(clean.begin());
        while (!clean.empty() && std::isspace(static_cast<unsigned char>(clean.back()))) clean.pop_back();
        if (clean.empty() || clean == "." || clean.find('/') != std::string::npos ||
            clean.find('\\') != std::string::npos || clean.find("..") != std::string::npos) {
            recorder_status_ = "Invalid recording name.";
            show_screen(ScreenId::Recorder, -1, false);
            return;
        }
        fs::path op(old_str);
        fs::path np = op.parent_path() / (clean + ext);
        if (np == op) {
            show_screen(ScreenId::Recorder, -1, false);
            return;
        }
        std::error_code ec;
        if (fs::exists(np, ec)) {
            recorder_status_ = "A recording with that name already exists.";
            show_screen(ScreenId::Recorder, -1, false);
            return;
        }
        if (recorder_.active_path() == old_str) recorder_.stop_all();
        fs::rename(op, np, ec);
        if (ec) {
            recorder_status_ = "Rename failed: " + ec.message();
        } else {
            refresh_recordings_list();
            recorder_status_ = "Renamed to " + np.filename().string();
        }
        rec_confirm_delete_path_.clear();
        show_screen(ScreenId::Recorder, -1, false);
    };
    open_keyboard(kc);
}

void AvocadoApp::render_recorder_app() {
    const RecorderState st = recorder_.state();
    const bool rec_active = (st == RecorderState::Recording || st == RecorderState::Paused);
    const bool play_active = (st == RecorderState::Playing);
    const char* badge = (st == RecorderState::Recording) ? "REC"
                        : (st == RecorderState::Paused ? "PAUSED"
                           : (play_active ? "PLAYING" : "Ready"));
    build_title_bar(root_, "Voice Recorder", badge);

    constexpr int kPagBarH = 76;
    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - kPagBarH - 12);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 14, 0);

    // 1. Studio Control Deck Card (320px)
    lv_obj_t* card = lv_obj_create(body);
    lv_obj_set_size(card, kContentW, 320);
    lv_obj_add_style(card, &st_card_, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(card, 22, 0);
    lv_obj_set_style_pad_ver(card, 20, 0);

    // Top deck row: crisp state pill + spec / active filename
    lv_obj_t* dtop = lv_obj_create(card);
    lv_obj_set_size(dtop, kContentW - 48, 34);
    lv_obj_align(dtop, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_add_style(dtop, &st_flat_, 0);
    lv_obj_set_style_bg_opa(dtop, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(dtop, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* sp = lv_obj_create(dtop);
    lv_obj_set_size(sp, LV_SIZE_CONTENT, 30);
    lv_obj_align(sp, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_clear_flag(sp, LV_OBJ_FLAG_SCROLLABLE);
    const bool solid_state = (st == RecorderState::Recording || play_active);
    lv_obj_set_style_bg_color(sp, solid_state ? ac_ink() : ac_paper(), 0);
    lv_obj_set_style_bg_opa(sp, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(sp, ac_ink(), 0);
    lv_obj_set_style_border_width(sp, 2, 0);
    lv_obj_set_style_radius(sp, 15, 0);
    lv_obj_set_style_pad_hor(sp, 12, 0);
    lv_obj_set_style_pad_ver(sp, 0, 0);
    lv_obj_set_flex_flow(sp, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sp, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(sp, 6, 0);
    if (st == RecorderState::Recording) {
        lv_obj_t* dot = lv_obj_create(sp);
        lv_obj_set_size(dot, 8, 8);
        lv_obj_set_style_bg_color(dot, ac_paper(), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(dot, 0, 0);
        lv_obj_set_style_radius(dot, 4, 0);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
    } else if (play_active && font_icon_xs_) {
        a_icon(sp, icons::ICON_PLAY, font_icon_xs_, ac_paper());
    }
    const char* st_txt = (st == RecorderState::Recording) ? "RECORDING"
                         : (st == RecorderState::Paused ? "PAUSED"
                            : (play_active ? "PLAYING" : "READY"));
    a_label(sp, st_txt, f_xs(), solid_state ? ac_paper() : ac_ink());

    std::string spec_txt = play_active ? fs::path(recorder_.active_path()).filename().string()
                                       : "16 kHz · MONO WAV";
    lv_obj_t* sl = a_label(dtop, spec_txt.c_str(), f_xs(), ac_muted());
    lv_label_set_long_mode(sl, LV_LABEL_LONG_DOT);
    lv_obj_set_size(sl, kContentW - 210, 22);
    lv_obj_set_style_text_align(sl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(sl, LV_ALIGN_RIGHT_MID, 0, 0);

    // Hero Timer Display (updated in-place at 1 Hz in AvocadoApp::tick)
    std::string tstr = fmt_mmss(recorder_.elapsed_sec());
    if (play_active && recorder_.playback_duration_sec() > 0) {
        tstr += " / " + fmt_mmss(recorder_.playback_duration_sec());
    }
    rec_time_lbl_ = a_label(card, tstr.c_str(), f_count_big(), ac_ink());
    lv_obj_align(rec_time_lbl_, LV_ALIGN_TOP_MID, 0, 54);

    // 12-Segment Monochrome E-Ink VU / Progress Bar
    lv_obj_t* vu_row = lv_obj_create(card);
    lv_obj_set_size(vu_row, kContentW - 48, 36);
    lv_obj_align(vu_row, LV_ALIGN_TOP_MID, 0, 142);
    lv_obj_add_style(vu_row, &st_flat_, 0);
    lv_obj_set_style_bg_opa(vu_row, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(vu_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(vu_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vu_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);

    const uint8_t meter_pct = play_active ? recorder_.playback_progress_pct() : recorder_.level_pct();
    const int lit = static_cast<int>((meter_pct * 12 + 50) / 100);
    static const int kBarH[12] = {16, 20, 24, 28, 32, 34, 34, 32, 28, 24, 20, 16};
    for (int i = 0; i < 12; ++i) {
        lv_obj_t* seg = lv_obj_create(vu_row);
        lv_obj_set_size(seg, 38, play_active ? 18 : kBarH[i]);
        lv_obj_clear_flag(seg, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(seg, (i < lit) ? ac_ink() : ac_paper(), 0);
        lv_obj_set_style_bg_opa(seg, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(seg, ac_ink(), 0);
        lv_obj_set_style_border_width(seg, 2, 0);
        lv_obj_set_style_radius(seg, 5, 0);
        lv_obj_set_style_pad_all(seg, 0, 0);
        rec_vu_bars_[i] = seg;
    }

    // Primary Transport Controls
    lv_obj_t* crow = lv_obj_create(card);
    lv_obj_set_size(crow, kContentW - 48, 60);
    lv_obj_align(crow, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_style(crow, &st_flat_, 0);
    lv_obj_set_style_bg_opa(crow, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(crow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(crow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(crow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    if (play_active) {
        lv_obj_t* stop_p = lv_button_create(crow);
        lv_obj_set_size(stop_p, kContentW - 48, 56);
        lv_obj_add_style(stop_p, &st_btn_solid_, 0);
        lv_obj_set_style_pad_all(stop_p, 0, 0);
        lv_obj_set_flex_flow(stop_p, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(stop_p, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(stop_p, 10, 0);
        if (font_icon_sm_) a_icon(stop_p, icons::ICON_PAUSE, font_icon_sm_, ac_paper());
        a_label(stop_p, "Stop Playback", f_md(), ac_paper());
        lv_obj_add_event_cb(stop_p, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->recorder_.stop_playback();
            a->recorder_status_.clear();
            a->show_screen(ScreenId::Recorder, -1, false);
        }, LV_EVENT_CLICKED, this);
    } else {
        lv_obj_t* rec_b = lv_button_create(crow);
        lv_obj_set_size(rec_b, rec_active ? ((kContentW - 60) / 2) : (kContentW - 48), 56);
        lv_obj_add_style(rec_b, &st_btn_solid_, 0);
        lv_obj_set_style_pad_all(rec_b, 0, 0);
        lv_obj_set_flex_flow(rec_b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(rec_b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(rec_b, 10, 0);
        const char* rec_ic = (st == RecorderState::Recording) ? icons::ICON_PAUSE : icons::ICON_AUDIO_LINES;
        const char* rec_lbl = (st == RecorderState::Recording) ? "Pause"
                              : (st == RecorderState::Paused ? "Resume" : "Start Recording");
        if (font_icon_sm_) a_icon(rec_b, rec_ic, font_icon_sm_, ac_paper());
        a_label(rec_b, rec_lbl, f_md(), ac_paper());
        lv_obj_add_event_cb(rec_b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->rec_confirm_delete_path_.clear();
            auto s = a->recorder_.state();
            if (s == RecorderState::Recording || s == RecorderState::Paused) {
                a->recorder_.toggle_pause();
                a->recorder_status_ = (a->recorder_.state() == RecorderState::Paused)
                                          ? "Recording paused — tap Resume or Stop & Save."
                                          : "Recording resumed...";
            } else {
                a->audio_player_.close();
                if (a->recorder_.start_recording(a->paths_.recordings_dir(), a->hal_.get_time())) {
                    a->recorder_status_ = "Recording to /recordings/...";
                } else {
                    a->recorder_status_ = "Could not start microphone capture.";
                }
            }
            a->show_screen(ScreenId::Recorder, -1, false);
        }, LV_EVENT_CLICKED, this);

        if (rec_active) {
            lv_obj_t* stop_b = lv_button_create(crow);
            lv_obj_set_size(stop_b, (kContentW - 60) / 2, 56);
            lv_obj_add_style(stop_b, &st_btn_, 0);
            lv_obj_set_style_pad_all(stop_b, 0, 0);
            lv_obj_set_flex_flow(stop_b, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(stop_b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(stop_b, 8, 0);
            if (font_icon_sm_) a_icon(stop_b, icons::ICON_CHECK, font_icon_sm_, ac_ink());
            a_label(stop_b, "Stop & Save", f_md(), ac_ink());
            lv_obj_add_event_cb(stop_b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                std::string saved = a->recorder_.stop_recording();
                a->refresh_recordings_list();
                a->storage_stats_valid_ = false;
                a->rec_confirm_delete_path_.clear();
                a->recorder_status_ = saved.empty() ? "" : ("Saved " + fs::path(saved).filename().string());
                a->show_screen(ScreenId::Recorder, -1, false);
            }, LV_EVENT_CLICKED, this);
        }
    }

    if (!recorder_status_.empty()) {
        lv_obj_t* st_bar = lv_obj_create(body);
        lv_obj_set_size(st_bar, kContentW, 38);
        lv_obj_add_style(st_bar, &st_row_, 0);
        lv_obj_set_style_border_color(st_bar, ac_rule(), 0);
        lv_obj_set_style_radius(st_bar, 10, 0);
        lv_obj_set_style_pad_hor(st_bar, 14, 0);
        lv_obj_set_style_pad_ver(st_bar, 0, 0);
        lv_obj_clear_flag(st_bar, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t* sl = a_label(st_bar, recorder_status_.c_str(), f_xs(), ac_ink());
        lv_label_set_long_mode(sl, LV_LABEL_LONG_DOT);
        lv_obj_set_width(sl, kContentW - 32);
        lv_obj_align(sl, LV_ALIGN_LEFT_MID, 0, 0);
    }

    // 2. Saved Recordings List (exclude any currently-being-written recording file)
    std::vector<size_t> visible_rec_idx;
    visible_rec_idx.reserve(recordings_list_.size());
    for (size_t i = 0; i < recordings_list_.size(); ++i) {
        if (rec_active && recordings_list_[i].full_path == recorder_.active_path()) continue;
        visible_rec_idx.push_back(i);
    }

    char shdr[48];
    std::snprintf(shdr, sizeof(shdr), "SAVED RECORDINGS  ·  %zu", visible_rec_idx.size());
    make_app_section_hdr(body, shdr, f_xs(), kContentW);

    const int kPerPage = recorder_status_.empty() ? 5 : 4;
    recorder_total_pages_ = std::max(1, static_cast<int>((visible_rec_idx.size() + kPerPage - 1) / kPerPage));
    recorder_page_ = std::clamp(recorder_page_, 0, recorder_total_pages_ - 1);

    if (visible_rec_idx.empty()) {
        lv_obj_t* em = lv_obj_create(body);
        lv_obj_set_size(em, kContentW, 130);
        lv_obj_add_style(em, &st_row_, 0);
        lv_obj_set_style_border_color(em, ac_rule(), 0);
        lv_obj_set_style_radius(em, 12, 0);
        lv_obj_clear_flag(em, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_center(a_label(em, "No recordings yet. Tap Start Recording above.", f_sm(), ac_muted()));
    } else {
        const size_t start = static_cast<size_t>(recorder_page_ * kPerPage);
        const size_t end = std::min(visible_rec_idx.size(), start + kPerPage);
        for (size_t vi = start; vi < end; ++vi) {
            const size_t i = visible_rec_idx[vi];
            const auto& rec = recordings_list_[i];
            const bool playing_this = (play_active && recorder_.active_path() == rec.full_path);
            const bool confirm_del = (rec_confirm_delete_path_ == rec.full_path);

            lv_obj_t* row = lv_obj_create(body);
            lv_obj_set_size(row, kContentW, 88);
            lv_obj_add_style(row, playing_this ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_color(row, ac_ink(), 0);
            lv_obj_set_style_radius(row, 12, 0);
            lv_obj_set_style_pad_hor(row, 16, 0);
            lv_obj_set_style_pad_ver(row, 0, 0);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

            lv_color_t fg = playing_this ? ac_paper() : ac_ink();
            lv_color_t sub = playing_this ? lv_color_hex(0xDCDCDC) : ac_muted();

            if (font_icon_sm_) {
                lv_obj_align(a_icon(row, playing_this ? icons::ICON_VOLUME : icons::ICON_AUDIO_LINES,
                                    font_icon_sm_, fg),
                             LV_ALIGN_LEFT_MID, 0, 0);
            }

            lv_obj_t* nl = a_label(row, rec.name.c_str(), f_sm(), fg);
            lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
            lv_obj_set_size(nl, 336, 26);
            lv_obj_align(nl, LV_ALIGN_TOP_LEFT, 36, 15);

            const uint32_t dur = (i < recordings_dur_sec_.size()) ? recordings_dur_sec_[i] : 0u;
            std::string meta = fmt_mmss(dur) + "  ·  " + fmt_size(rec.size_bytes) + "  ·  WAV";
            lv_obj_align(a_label(row, meta.c_str(), f_xs(), sub), LV_ALIGN_BOTTOM_LEFT, 36, -13);

            // Play/Stop button
            lv_obj_t* pb = lv_button_create(row);
            lv_obj_set_size(pb, 84, 42);
            lv_obj_align(pb, LV_ALIGN_RIGHT_MID, -100, 0);
            lv_obj_add_style(pb, &st_row_, 0);
            lv_obj_set_style_border_color(pb, playing_this ? ac_paper() : ac_ink(), 0);
            lv_obj_set_style_radius(pb, 21, 0);
            lv_obj_set_style_pad_all(pb, 0, 0);
            lv_obj_center(a_label(pb, playing_this ? "Stop" : "Play", f_xs(), ac_ink()));
            lv_obj_set_user_data(pb, reinterpret_cast<void*>(i));
            lv_obj_add_event_cb(pb, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                size_t idx = reinterpret_cast<size_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                if (idx >= a->recordings_list_.size()) return;
                a->rec_confirm_delete_path_.clear();
                const std::string& path = a->recordings_list_[idx].full_path;
                if (a->recorder_.state() == RecorderState::Playing && a->recorder_.active_path() == path) {
                    a->recorder_.stop_playback();
                } else {
                    a->audio_player_.close();
                    if (!a->recorder_.start_playback(path)) {
                        a->recorder_status_ = "Could not play this WAV file.";
                    } else {
                        a->recorder_status_.clear();
                    }
                }
                a->show_screen(ScreenId::Recorder, -1, false);
            }, LV_EVENT_CLICKED, this);

            // Rename button
            lv_obj_t* rb = lv_button_create(row);
            lv_obj_set_size(rb, 44, 44);
            lv_obj_align(rb, LV_ALIGN_RIGHT_MID, -52, 0);
            lv_obj_add_style(rb, &st_row_, 0);
            lv_obj_set_style_border_color(rb, playing_this ? ac_paper() : ac_ink(), 0);
            lv_obj_set_style_radius(rb, 22, 0);
            lv_obj_set_style_pad_all(rb, 0, 0);
            lv_obj_set_ext_click_area(rb, 10);
            lv_obj_clear_flag(rb, LV_OBJ_FLAG_GESTURE_BUBBLE);
            if (font_icon_xs_) lv_obj_center(a_icon(rb, icons::ICON_TYPE, font_icon_xs_, ac_ink()));
            lv_obj_set_user_data(rb, reinterpret_cast<void*>(i));
            lv_obj_add_event_cb(rb, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                size_t idx = reinterpret_cast<size_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                a->recorder_open_rename(idx);
            }, LV_EVENT_CLICKED, this);

            // Delete button (2-tap confirm)
            lv_obj_t* db = lv_button_create(row);
            lv_obj_set_size(db, 44, 44);
            lv_obj_align(db, LV_ALIGN_RIGHT_MID, 0, 0);
            lv_obj_add_style(db, confirm_del ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_color(db, playing_this ? ac_paper() : ac_ink(), 0);
            lv_obj_set_style_radius(db, 22, 0);
            lv_obj_set_style_pad_all(db, 0, 0);
            lv_obj_set_ext_click_area(db, 10);
            lv_obj_clear_flag(db, LV_OBJ_FLAG_GESTURE_BUBBLE);
            if (confirm_del) {
                lv_obj_center(a_label(db, "?", f_sm(), ac_paper()));
            } else if (font_icon_xs_) {
                lv_obj_center(a_icon(db, icons::ICON_TRASH, font_icon_xs_, ac_ink()));
            }
            lv_obj_set_user_data(db, reinterpret_cast<void*>(i));
            lv_obj_add_event_cb(db, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                size_t idx = reinterpret_cast<size_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                if (idx >= a->recordings_list_.size()) return;
                const std::string path = a->recordings_list_[idx].full_path;
                if (a->rec_confirm_delete_path_ != path) {
                    a->rec_confirm_delete_path_ = path;
                    a->recorder_status_ = "Tap '?' again to delete " + a->recordings_list_[idx].name;
                    a->show_screen(ScreenId::Recorder, -1, false);
                    return;
                }
                if (a->recorder_.active_path() == path) a->recorder_.stop_all();
                std::error_code ec;
                fs::remove(path, ec);
                a->rec_confirm_delete_path_.clear();
                a->refresh_recordings_list();
                a->storage_stats_valid_ = false;
                a->recorder_status_ = "Deleted recording.";
                a->show_screen(ScreenId::Recorder, -1, false);
            }, LV_EVENT_CLICKED, this);
        }
    }

    // 3. Docked Bottom Pagination Bar (76px): [ < Prev ]  Page X / Y  [ Next > ]
    lv_obj_t* pfoot = lv_obj_create(root_);
    lv_obj_set_size(pfoot, kDisplayWidth, kPagBarH);
    lv_obj_align(pfoot, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_style(pfoot, &st_flat_, 0);
    lv_obj_clear_flag(pfoot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_side(pfoot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(pfoot, 1, 0);
    lv_obj_set_style_border_color(pfoot, ac_rule(), 0);
    lv_obj_set_style_pad_hor(pfoot, 24, 0);

    auto mk_rp = [&](const char* txt, const char* ic, bool left_ic, bool enabled, lv_align_t al, int delta) {
        lv_obj_t* b = lv_button_create(pfoot);
        lv_obj_set_size(b, 152, 48);
        lv_obj_align(b, al, 0, 0);
        lv_obj_add_style(b, enabled ? &st_btn_ : &st_row_, 0);
        if (!enabled) {
            lv_obj_set_style_bg_color(b, lv_color_hex(0xEBEBEB), 0);
            lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(b, 1, 0);
            lv_obj_set_style_border_color(b, lv_color_hex(0xC2C2C2), 0);
        } else {
            lv_obj_set_style_border_color(b, ac_ink(), 0);
        }
        lv_obj_set_style_radius(b, 24, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 6, 0);
        lv_color_t fg = enabled ? ac_ink() : lv_color_hex(0x969696);
        if (left_ic && font_icon_xs_) a_icon(b, ic, font_icon_xs_, fg);
        a_label(b, txt, f_sm(), fg);
        if (!left_ic && font_icon_xs_) a_icon(b, ic, font_icon_xs_, fg);
        if (enabled) {
            lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
            lv_obj_add_event_cb(b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int d = static_cast<int>(reinterpret_cast<intptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                if (a->turn_list_page(a->recorder_page_, a->recorder_total_pages_, d)) {
                    a->show_screen(ScreenId::Recorder, -1, false);
                }
            }, LV_EVENT_CLICKED, this);
        } else {
            lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
        }
    };
    mk_rp("Prev", icons::ICON_CHEVRON_LEFT, true, recorder_page_ > 0, LV_ALIGN_LEFT_MID, -1);
    char rpbuf[32];
    std::snprintf(rpbuf, sizeof(rpbuf), "Page %d / %d", recorder_page_ + 1, recorder_total_pages_);
    lv_obj_align(a_label(pfoot, rpbuf, f_md(), ac_ink()), LV_ALIGN_CENTER, 0, 0);
    mk_rp("Next", icons::ICON_CHEVRON_RIGHT, false, recorder_page_ + 1 < recorder_total_pages_, LV_ALIGN_RIGHT_MID, +1);
}


}  // namespace avocado

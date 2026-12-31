#include "avocado/ui/avocado_app.h"
#include "avocado/ui/avocado_ui_helpers.h"
#include "avocado/ui/theme/avocado_icons.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace avocado {

namespace {

void current_screen_dims(int& out_w, int& out_h) {
    out_w = kDisplayWidth;
    out_h = kDisplayHeight;
    if (lv_display_t* d = lv_display_get_default()) {
        int dw = lv_display_get_horizontal_resolution(d);
        int dh = lv_display_get_vertical_resolution(d);
        if (dw > 0) out_w = dw;
        if (dh > 0) out_h = dh;
    }
}

}  // namespace

void AvocadoApp::render_audiobook_player() {
    last_audio_ui_sec_ = -1;
    const auto& st = audio_player_.state();
    if (st.tracks.empty()) {
        build_title_bar(root_, "Audiobook");
        lv_obj_align(ui::label(root_, "Select an audiobook or track to listen.", f_md(), ui::muted()),
                     LV_ALIGN_CENTER, 0, 0);
        return;
    }

    int disp_w = kDisplayWidth;
    int disp_h = kDisplayHeight;
    current_screen_dims(disp_w, disp_h);
    const int margin_x = std::max(24, disp_w / 19);
    const int content_w = std::max(280, disp_w - margin_x * 2);
    const int body_top = ui::kShellStatusH + ui::kShellTitleBarH + 12;
    const int body_h = std::max(400, disp_h - body_top - 22);

    const int n_tracks = static_cast<int>(st.tracks.size());
    const std::string& tr_title = (st.track_idx >= 0 && st.track_idx < n_tracks)
                                      ? st.tracks[static_cast<size_t>(st.track_idx)].title
                                      : "No chapter";
    const std::string tr_path = audio_player_.current_track_path();
    const std::string tr_group = audio_player_.current_track_group();
    std::string art_path = tr_path;
    if (art_path.empty() || cover_cache_.is_known_missing(art_path)) {
        std::string fcov = AudiobookPlayer::find_folder_cover(st.book_dir);
        if (!fcov.empty()) art_path = fcov;
    }

    char ch_meta[48];
    std::snprintf(ch_meta, sizeof(ch_meta), "Ch %d of %d", st.track_idx + 1, n_tracks);
    build_title_bar(root_, audio_chapters_open_ ? "Chapters" : "Audiobook", ch_meta,
                    audio_chapters_open_ ? icons::ICON_CLOSE : icons::ICON_LIST,
                    [](lv_event_t* e) {
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        a->set_audio_chapters_open(!a->audio_chapters_open_);
                    });

    // =========================================================================
    // MODE B: ADAPTIVE PAGINATED CHAPTERS VIEW
    // =========================================================================
    if (audio_chapters_open_) {
        constexpr int kHdrH = 84;
        constexpr int kFootH = 76;
        constexpr int kRowH = 92;
        constexpr int kRowGap = 10;

        lv_obj_t* hdr = lv_obj_create(root_);
        lv_obj_set_size(hdr, content_w, kHdrH);
        lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, body_top);
        lv_obj_add_style(hdr, &st_card_, 0);
        lv_obj_set_style_pad_hor(hdr, 14, 0);
        lv_obj_set_style_pad_ver(hdr, 0, 0);
        lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t* mth = lv_obj_create(hdr);
        lv_obj_set_size(mth, 60, 60);
        lv_obj_align(mth, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_add_style(mth, &st_row_, 0);
        lv_obj_set_style_border_color(mth, ui::ink(), 0);
        lv_obj_set_style_radius(mth, 8, 0);
        lv_obj_set_style_pad_all(mth, 0, 0);
        lv_obj_set_style_clip_corner(mth, true, 0);
        lv_obj_clear_flag(mth, LV_OBJ_FLAG_SCROLLABLE);
        const lv_image_dsc_t* mcov = art_path.empty() ? nullptr : cover_cache_.get_cached_only(art_path, 56, 56, true);
        if (mcov) {
            lv_obj_t* img = lv_image_create(mth);
            lv_image_set_src(img, mcov);
            lv_obj_center(img);
        } else {
            if (font_icon_sm_) lv_obj_center(ui::icon(mth, icons::ICON_BOOK_OPEN, font_icon_sm_, ui::ink()));
            if (!art_path.empty() && !cover_cache_.is_known_missing(art_path)) {
                pending_covers_.push_back(PendingCoverSlot{art_path, 56, 56, mth, library_render_gen_, true, nullptr});
            }
        }

        lv_obj_t* hb = make_ui_text(hdr, st.book_name.c_str(), f_xs(), ui::muted(), content_w - 170, 1, LV_TEXT_ALIGN_LEFT);
        lv_obj_align(hb, LV_ALIGN_TOP_LEFT, 74, 14);
        lv_obj_t* ht = make_ui_text(hdr, tr_title.c_str(), f_sm(), ui::ink(), content_w - 170, 1, LV_TEXT_ALIGN_LEFT);
        lv_obj_align(ht, LV_ALIGN_BOTTOM_LEFT, 74, -14);

        lv_obj_t* ppb = lv_button_create(hdr);
        lv_obj_set_size(ppb, 50, 50);
        lv_obj_align(ppb, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_style(ppb, &st_btn_solid_, 0);
        lv_obj_set_style_radius(ppb, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_all(ppb, 0, 0);
        if (font_icon_sm_) {
            lv_obj_center(ui::icon(ppb, st.playing ? icons::ICON_PAUSE : icons::ICON_PLAY,
                                    font_icon_sm_, ui::paper()));
        }
        lv_obj_add_event_cb(ppb, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->toggle_audio_playback();
        }, LV_EVENT_CLICKED, this);

        const int list_top = body_top + kHdrH + 14;
        const int list_h = std::max(kRowH, disp_h - list_top - kFootH - 10);
        const int ch_per_page = std::clamp((list_h + kRowGap) / (kRowH + kRowGap), 3, 10);
        audio_chapters_total_pages_ = std::max(1, (n_tracks + ch_per_page - 1) / ch_per_page);
        audio_chapters_page_ = std::clamp(audio_chapters_page_, 0, audio_chapters_total_pages_ - 1);
        const int c_start = audio_chapters_page_ * ch_per_page;
        const int c_end = std::min(n_tracks, c_start + ch_per_page);

        lv_obj_t* chlist = lv_obj_create(root_);
        lv_obj_set_size(chlist, content_w, list_h);
        lv_obj_align(chlist, LV_ALIGN_TOP_MID, 0, list_top);
        lv_obj_add_style(chlist, &st_flat_, 0);
        lv_obj_clear_flag(chlist, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(chlist, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(chlist, kRowGap, 0);

        for (int i = c_start; i < c_end; ++i) {
            const auto& tr = st.tracks[static_cast<size_t>(i)];
            const bool cur = (i == st.track_idx);
            lv_obj_t* r = lv_button_create(chlist);
            lv_obj_set_size(r, content_w, kRowH);
            lv_obj_add_style(r, cur ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_color(r, ui::ink(), 0);
            lv_obj_set_style_pad_hor(r, 16, 0);
            lv_obj_set_style_pad_ver(r, 0, 0);
            lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);

            lv_color_t fg = cur ? ui::paper() : ui::ink();
            lv_color_t sub_fg = cur ? ui::paper() : ui::muted();

            lv_obj_t* nbox = lv_obj_create(r);
            lv_obj_set_size(nbox, 42, 42);
            lv_obj_align(nbox, LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_set_style_bg_color(nbox, cur ? ui::paper() : ui::card(), 0);
            lv_obj_set_style_bg_opa(nbox, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(nbox, cur ? ui::paper() : ui::ink(), 0);
            lv_obj_set_style_border_width(nbox, 2, 0);
            lv_obj_set_style_radius(nbox, 8, 0);
            lv_obj_set_style_pad_all(nbox, 0, 0);
            lv_obj_clear_flag(nbox, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(nbox, LV_OBJ_FLAG_CLICKABLE);
            char nbuf[12];
            std::snprintf(nbuf, sizeof(nbuf), "%02d", i + 1);
            lv_obj_center(ui::label(nbox, nbuf, f_xs(), ui::ink()));

            const bool has_grp = !tr.group.empty();
            lv_obj_t* l = make_ui_text(r, tr.title.c_str(), f_md(), fg, content_w - 140, 1, LV_TEXT_ALIGN_LEFT);
            if (has_grp) {
                lv_obj_align(l, LV_ALIGN_TOP_LEFT, 56, 15);
                lv_obj_t* gl = make_ui_text(r, tr.group.c_str(), f_xs(), sub_fg, content_w - 140, 1, LV_TEXT_ALIGN_LEFT);
                lv_obj_align(gl, LV_ALIGN_BOTTOM_LEFT, 56, -15);
            } else {
                lv_obj_align(l, LV_ALIGN_LEFT_MID, 56, 0);
            }

            if (cur && font_icon_sm_) {
                lv_obj_align(ui::icon(r, st.playing ? icons::ICON_AUDIO_LINES : icons::ICON_PLAY,
                                       font_icon_sm_, ui::paper()),
                             LV_ALIGN_RIGHT_MID, -4, 0);
            }

            lv_obj_set_user_data(r, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
            lv_obj_add_event_cb(r, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int idx = static_cast<int>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->audio_player_.select_track(idx);
                a->last_audio_track_idx_ = a->audio_player_.state().track_idx;
                a->audio_chapters_open_ = false;
                a->show_screen(ScreenId::AudiobookPlayer, -1, false);
            }, LV_EVENT_CLICKED, this);
        }

        lv_obj_t* pfoot = lv_obj_create(root_);
        lv_obj_set_size(pfoot, disp_w, kFootH);
        lv_obj_align(pfoot, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_style(pfoot, &st_flat_, 0);
        lv_obj_clear_flag(pfoot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_border_side(pfoot, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(pfoot, 1, 0);
        lv_obj_set_style_border_color(pfoot, ui::rule(), 0);
        lv_obj_set_style_pad_hor(pfoot, margin_x, 0);

        auto mk_cp = [&](const char* txt, const char* ic, bool left, bool en, lv_align_t al, int delta) {
            lv_obj_t* b = lv_button_create(pfoot);
            lv_obj_set_size(b, 152, 50);
            lv_obj_align(b, al, 0, 0);
            lv_obj_add_style(b, en ? &st_btn_ : &st_row_, 0);
            lv_obj_set_style_border_color(b, en ? ui::ink() : ui::rule(), 0);
            lv_obj_set_style_radius(b, 25, 0);
            lv_obj_set_style_pad_hor(b, 14, 0);
            lv_obj_set_style_pad_ver(b, 0, 0);
            lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(b, 8, 0);
            lv_color_t fg = en ? ui::ink() : ui::muted();
            if (left && font_icon_sm_) ui::icon(b, ic, font_icon_sm_, fg);
            ui::label(b, txt, f_sm(), fg);
            if (!left && font_icon_sm_) ui::icon(b, ic, font_icon_sm_, fg);
            if (en) {
                lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
                lv_obj_add_event_cb(b, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    int d = static_cast<int>(reinterpret_cast<intptr_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                    if (a->turn_list_page(a->audio_chapters_page_, a->audio_chapters_total_pages_, d)) {
                        a->show_screen(ScreenId::AudiobookPlayer, -1, false);
                    }
                }, LV_EVENT_CLICKED, this);
            } else {
                lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
            }
        };
        mk_cp("Prev", icons::ICON_CHEVRON_LEFT, true, audio_chapters_page_ > 0, LV_ALIGN_LEFT_MID, -1);
        char cpbuf[32];
        std::snprintf(cpbuf, sizeof(cpbuf), "Page %d / %d", audio_chapters_page_ + 1, audio_chapters_total_pages_);
        lv_obj_align(ui::label(pfoot, cpbuf, f_md(), ui::ink()), LV_ALIGN_CENTER, 0, 0);
        mk_cp("Next", icons::ICON_CHEVRON_RIGHT, false,
              audio_chapters_page_ + 1 < audio_chapters_total_pages_, LV_ALIGN_RIGHT_MID, +1);
        return;
    }

    // =========================================================================
    // MODE A: ADAPTIVE AUDIOBOOK-FIRST NOW PLAYING VIEW
    // - Scales cleanly to screen dimensions with flex layout (no hardcoded Y)
    // - Preserves native cover aspect ratio (portrait jacket, square, or wide)
    // - Pure 1-bit B&W scrubber keeps live timer ticks calm DU (zero GL16 flash)
    // - Dedicated -15s / Play / +30s primary row, separate chapter stepper below
    // =========================================================================
    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, content_w, body_h);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, body_top);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    // 1. Adaptive Cover Frame (fits within max bounds without cropping or stretching)
    const int art_max_w = std::min(content_w - 40, 440);
    const int art_max_h = std::clamp(body_h - 600, 150, 420);

    lv_obj_t* art_zone = lv_obj_create(body);
    lv_obj_set_size(art_zone, content_w, art_max_h + 8);
    lv_obj_add_style(art_zone, &st_flat_, 0);
    lv_obj_clear_flag(art_zone, LV_OBJ_FLAG_SCROLLABLE);

    const lv_image_dsc_t* cov =
        art_path.empty() ? nullptr : cover_cache_.get_cached_only(art_path, art_max_w, art_max_h, true);
    const int init_w = cov ? static_cast<int>(cov->header.w) : std::min(art_max_w, (art_max_h * 2) / 3);
    const int init_h = cov ? static_cast<int>(cov->header.h) : art_max_h;

    lv_obj_t* art_frame = lv_obj_create(art_zone);
    lv_obj_set_size(art_frame, init_w + 4, init_h + 4);
    lv_obj_center(art_frame);
    lv_obj_add_style(art_frame, &st_card_, 0);
    lv_obj_set_style_border_width(art_frame, 2, 0);
    lv_obj_set_style_border_color(art_frame, ui::ink(), 0);
    lv_obj_set_style_radius(art_frame, 14, 0);
    lv_obj_set_style_pad_all(art_frame, 0, 0);
    lv_obj_set_style_clip_corner(art_frame, true, 0);
    lv_obj_clear_flag(art_frame, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* art_slot = lv_obj_create(art_frame);
    lv_obj_set_size(art_slot, init_w, init_h);
    lv_obj_center(art_slot);
    lv_obj_add_style(art_slot, &st_flat_, 0);
    lv_obj_set_style_bg_opa(art_slot, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(art_slot, LV_OBJ_FLAG_SCROLLABLE);

    if (cov) {
        lv_obj_t* img = lv_image_create(art_slot);
        lv_image_set_src(img, cov);
        lv_obj_center(img);
    } else {
        // Editorial book-jacket placeholder
        if (font_icon_lg_) {
            lv_obj_align(ui::icon(art_slot, st.playing ? icons::ICON_AUDIO_LINES : icons::ICON_BOOK_OPEN,
                                   font_icon_lg_, ui::ink()),
                         LV_ALIGN_CENTER, 0, -28);
        }
        lv_obj_t* ph = make_ui_text(art_slot, st.book_name.c_str(), f_sm(), ui::muted(),
                                    std::max(120, init_w - 28), 3, LV_TEXT_ALIGN_CENTER);
        lv_obj_align(ph, LV_ALIGN_CENTER, 0, 36);

        if (!art_path.empty() && !cover_cache_.is_known_missing(art_path)) {
            pending_covers_.push_back(
                PendingCoverSlot{art_path, art_max_w, art_max_h, art_slot, library_render_gen_, true, art_frame});
        }
    }

    // 2. Book-First Metadata (Book Title eyebrow + 2-line Chapter Title)
    lv_obj_t* meta = lv_obj_create(body);
    lv_obj_set_size(meta, content_w, LV_SIZE_CONTENT);
    lv_obj_add_style(meta, &st_flat_, 0);
    lv_obj_clear_flag(meta, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(meta, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(meta, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(meta, 6, 0);

    std::string book_line = st.book_name;
    if (!tr_group.empty()) book_line += "  ·  " + tr_group;
    make_ui_text(meta, book_line.c_str(), f_sm(), ui::muted(), content_w, 1, LV_TEXT_ALIGN_CENTER);
    make_ui_text(meta, tr_title.c_str(), f_lg(), ui::ink(), content_w, 2, LV_TEXT_ALIGN_CENTER);

    // 3. Calm Pure-B&W Scrubber + Elapsed / Remaining Readout (fast DU refreshes, zero GL16 flash!)
    lv_obj_t* prog_box = lv_obj_create(body);
    lv_obj_set_size(prog_box, content_w, LV_SIZE_CONTENT);
    lv_obj_add_style(prog_box, &st_flat_, 0);
    lv_obj_clear_flag(prog_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(prog_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(prog_box, 10, 0);

    audio_slider_ = lv_slider_create(prog_box);
    lv_obj_set_size(audio_slider_, content_w, 18);
    lv_obj_set_ext_click_area(audio_slider_, 16);
    lv_slider_set_range(audio_slider_, 0, std::max(1, st.duration_sec));
    lv_slider_set_value(audio_slider_, std::clamp(st.elapsed_sec, 0, std::max(1, st.duration_sec)),
                        LV_ANIM_OFF);
    lv_obj_set_style_bg_color(audio_slider_, ui::paper(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(audio_slider_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(audio_slider_, 2, LV_PART_MAIN);
    lv_obj_set_style_border_color(audio_slider_, ui::ink(), LV_PART_MAIN);
    lv_obj_set_style_border_opa(audio_slider_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(audio_slider_, 9, LV_PART_MAIN);
    lv_obj_set_style_bg_color(audio_slider_, ui::ink(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(audio_slider_, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(audio_slider_, 9, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(audio_slider_, ui::paper(), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(audio_slider_, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_border_width(audio_slider_, 3, LV_PART_KNOB);
    lv_obj_set_style_border_color(audio_slider_, ui::ink(), LV_PART_KNOB);
    lv_obj_set_style_border_opa(audio_slider_, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(audio_slider_, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(audio_slider_, 7, LV_PART_KNOB);
    lv_obj_add_event_cb(audio_slider_, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        int sec = static_cast<int>(lv_slider_get_value(static_cast<lv_obj_t*>(lv_event_get_target(e))));
        a->audio_player_.seek_absolute(sec);
        a->last_audio_ui_sec_ = -1;
        a->update_audio_live_labels();
    }, LV_EVENT_RELEASED, this);

    lv_obj_t* trow = lv_obj_create(prog_box);
    lv_obj_set_size(trow, content_w, 28);
    lv_obj_add_style(trow, &st_flat_, 0);
    lv_obj_clear_flag(trow, LV_OBJ_FLAG_SCROLLABLE);

    audio_time_lbl_ = ui::label(trow, ui::format_mmss(st.elapsed_sec).c_str(), f_sm(), ui::ink());
    lv_obj_align(audio_time_lbl_, LV_ALIGN_LEFT_MID, 0, 0);

    int rem = std::max(0, st.duration_sec - st.elapsed_sec);
    std::string rem_s = "-" + ui::format_mmss(rem) + "  ·  " + ui::format_mmss(st.duration_sec);
    audio_rem_lbl_ = ui::label(trow, rem_s.c_str(), f_sm(), ui::ink());
    lv_obj_align(audio_rem_lbl_, LV_ALIGN_RIGHT_MID, 0, 0);
    last_audio_ui_sec_ = st.elapsed_sec;

    if (n_tracks > 1) {
        int book_pct = std::clamp(((st.track_idx + 1) * 100) / n_tracks, 1, 100);
        char bbuf[64];
        std::snprintf(bbuf, sizeof(bbuf), "Chapter %d of %d  ·  %d%% of book", st.track_idx + 1, n_tracks, book_pct);
        make_ui_text(prog_box, bbuf, f_xs(), ui::muted(), content_w, 1, LV_TEXT_ALIGN_CENTER);
    }

    // 4. Primary Audiobook Transport: [-15s]   [Play / Pause]   [+30s]
    const int trans_w = std::min(content_w, 460);
    lv_obj_t* trans = lv_obj_create(body);
    lv_obj_set_size(trans, trans_w, 114);
    lv_obj_add_style(trans, &st_flat_, 0);
    lv_obj_clear_flag(trans, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(trans, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(trans, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto tbtn = [&](const char* ic, const char* cap, int w, int h, bool solid, lv_event_cb_t cb) {
        lv_obj_t* b = lv_button_create(trans);
        lv_obj_set_size(b, w, h);
        lv_obj_add_style(b, solid ? &st_btn_solid_ : &st_btn_, 0);
        lv_obj_set_style_radius(b, solid ? LV_RADIUS_CIRCLE : 18, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(b, 2, 0);
        lv_color_t fg = solid ? ui::paper() : ui::ink();
        if (ic && font_icon_md_) ui::icon(b, ic, solid ? font_icon_lg_ : font_icon_md_, fg);
        if (cap && cap[0]) ui::label(b, cap, f_xs(), fg);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
    };

    tbtn(icons::ICON_REWIND, "-15s", 118, 84, false, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->audio_player_.seek_relative(-15);
        a->last_audio_ui_sec_ = -1;
        a->update_audio_live_labels();
    });
    tbtn(st.playing ? icons::ICON_PAUSE : icons::ICON_PLAY, "", 112, 112, true, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->toggle_audio_playback();
    });
    tbtn(icons::ICON_FORWARD, "+30s", 118, 84, false, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->audio_player_.seek_relative(+30);
        a->last_audio_ui_sec_ = -1;
        a->update_audio_live_labels();
    });

    // 5. Dedicated Chapter Navigation Row: [‹ Prev Ch] | [☰ Chapters X / Y] | [Next Ch ›]
    lv_obj_t* crow = lv_obj_create(body);
    lv_obj_set_size(crow, content_w, 56);
    lv_obj_add_style(crow, &st_flat_, 0);
    lv_obj_clear_flag(crow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(crow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(crow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    const bool has_prev_ch = (st.track_idx > 0);
    const bool has_next_ch = (st.track_idx + 1 < n_tracks);
    auto mk_ch_nav = [&](const char* txt, const char* ic, bool left, bool en, lv_event_cb_t cb) {
        lv_obj_t* b = lv_button_create(crow);
        lv_obj_set_size(b, 146, 52);
        lv_obj_add_style(b, en ? &st_btn_ : &st_row_, 0);
        lv_obj_set_style_border_color(b, en ? ui::ink() : ui::rule(), 0);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_set_style_pad_hor(b, 10, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 4, 0);
        lv_color_t fg = en ? ui::ink() : ui::muted();
        if (left && font_icon_xs_) ui::icon(b, ic, font_icon_xs_, fg);
        ui::label(b, txt, f_sm(), fg);
        if (!left && font_icon_xs_) ui::icon(b, ic, font_icon_xs_, fg);
        if (en) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
        else lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
    };

    mk_ch_nav("Prev Ch", icons::ICON_CHEVRON_LEFT, true, has_prev_ch, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->audio_player_.select_track(a->audio_player_.state().track_idx - 1);
        a->last_audio_track_idx_ = a->audio_player_.state().track_idx;
        a->show_screen(ScreenId::AudiobookPlayer, -1, false);
    });

    const int ch_btn_w = std::max(180, content_w - 312);
    lv_obj_t* ch_tog = lv_button_create(crow);
    lv_obj_set_size(ch_tog, ch_btn_w, 52);
    lv_obj_add_style(ch_tog, &st_btn_, 0);
    lv_obj_set_style_radius(ch_tog, 12, 0);
    lv_obj_set_style_pad_hor(ch_tog, 12, 0);
    lv_obj_set_style_pad_ver(ch_tog, 0, 0);
    lv_obj_set_flex_flow(ch_tog, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ch_tog, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(ch_tog, 8, 0);
    if (font_icon_sm_) ui::icon(ch_tog, icons::ICON_LIST, font_icon_sm_, ui::ink());
    char ctb[40];
    std::snprintf(ctb, sizeof(ctb), "Chapters  %d / %d", st.track_idx + 1, n_tracks);
    ui::label(ch_tog, ctb, f_sm(), ui::ink());
    lv_obj_add_event_cb(ch_tog, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->set_audio_chapters_open(true);
    }, LV_EVENT_CLICKED, this);

    mk_ch_nav("Next Ch", icons::ICON_CHEVRON_RIGHT, false, has_next_ch, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->audio_player_.next_track();
        a->last_audio_track_idx_ = a->audio_player_.state().track_idx;
        a->show_screen(ScreenId::AudiobookPlayer, -1, false);
    });

    // 6. Utility Pills Row: Speed | Sleep Timer | Output
    const int pill_w = (content_w - 24) / 3;
    lv_obj_t* util = lv_obj_create(body);
    lv_obj_set_size(util, content_w, 56);
    lv_obj_add_style(util, &st_flat_, 0);
    lv_obj_clear_flag(util, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(util, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(util, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto pill = [&](const char* ic, const std::string& txt, lv_event_cb_t cb) {
        lv_obj_t* b = lv_button_create(util);
        lv_obj_set_size(b, pill_w, 52);
        lv_obj_add_style(b, &st_btn_, 0);
        lv_obj_set_style_pad_hor(b, 8, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 8, 0);
        if (ic && font_icon_sm_) ui::icon(b, ic, font_icon_sm_, ui::ink());
        ui::label(b, txt.c_str(), f_sm(), ui::ink());
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
    };

    char spd[24];
    std::snprintf(spd, sizeof(spd), "%.2gx", st.speed_x100 / 100.0);
    pill(nullptr, std::string("Speed ") + spd, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->audio_player_.cycle_speed();
        lv_obj_t* trig = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
        if (lv_obj_t* lbl = trig ? lv_obj_get_child(trig, lv_obj_get_child_count(trig) - 1) : nullptr) {
            char buf[24];
            std::snprintf(buf, sizeof(buf), "Speed %.2gx", a->audio_player_.state().speed_x100 / 100.0);
            lv_label_set_text(lbl, buf);
        }
    });

    std::string tmr = (st.sleep_timer_sec > 0)
                          ? ("Sleep " + std::to_string((st.sleep_timer_sec + 59) / 60) + "m")
                          : "Sleep Off";
    pill(icons::ICON_TIMER, tmr, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->audio_player_.cycle_sleep_timer();
        lv_obj_t* trig = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
        if (lv_obj_t* lbl = trig ? lv_obj_get_child(trig, lv_obj_get_child_count(trig) - 1) : nullptr) {
            const int rem = a->audio_player_.state().sleep_timer_sec;
            std::string nt = (rem > 0) ? ("Sleep " + std::to_string((rem + 59) / 60) + "m") : "Sleep Off";
            lv_label_set_text(lbl, nt.c_str());
        }
    });

    pill(icons::ICON_HEADPHONES, hal_.bt_audio_mode() == BtAudioMode::HeadphonesTx ? "BT Audio" : "Speaker",
         [](lv_event_t* e) {
             auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
             if (a->is_power_saver() && a->hal_.bt_audio_mode() != BtAudioMode::HeadphonesTx) return;
             auto next = (a->hal_.bt_audio_mode() == BtAudioMode::HeadphonesTx)
                             ? BtAudioMode::Speaker
                             : BtAudioMode::HeadphonesTx;
             a->hal_.set_bt_audio_mode(next);
             if (next == BtAudioMode::HeadphonesTx && !a->cfg_.bt_audio_paired_addr.empty() &&
                 a->hal_.bt_audio_device().empty()) {
                 a->hal_.connect_bt_audio(a->cfg_.bt_audio_paired_addr);
             }
             a->refresh_status_bar();
             lv_obj_t* trig = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
             if (lv_obj_t* lbl = trig ? lv_obj_get_child(trig, lv_obj_get_child_count(trig) - 1) : nullptr) {
                 lv_label_set_text(lbl, a->hal_.bt_audio_mode() == BtAudioMode::HeadphonesTx ? "BT Audio" : "Speaker");
             }
         });

    // 7. Volume 10-Box Stepper (updated in place so dragging LV_EVENT_PRESSING never destroys target)
    lv_obj_t* vol_wrap = lv_obj_create(body);
    lv_obj_set_size(vol_wrap, content_w, 54);
    lv_obj_add_style(vol_wrap, &st_flat_, 0);
    lv_obj_clear_flag(vol_wrap, LV_OBJ_FLAG_SCROLLABLE);

    int vol_boxes = std::clamp((cfg_.audio_volume + 5) / 10, 0, 10);
    build_box_stepper(vol_wrap, icons::ICON_VOLUME, vol_boxes,
                      std::to_string(cfg_.audio_volume) + "%", 2,
                      [](lv_event_t* e) {
                          auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                          lv_obj_t* trig = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
                          uintptr_t pk = reinterpret_cast<uintptr_t>(lv_obj_get_user_data(trig));
                          uint8_t code = static_cast<uint8_t>(pk & 0xFF);
                          int v = a->cfg_.audio_volume;
                          if (code == 2) {
                              if (v > 0) {
                                  a->prev_volume_ = static_cast<uint8_t>(v);
                                  v = 0;
                              } else {
                                  v = (a->prev_volume_ > 0) ? a->prev_volume_ : 60;
                              }
                          } else {
                              if (code == 0) v = std::max(0, v - 10);
                              else if (code == 1) v = std::min(100, v + 10);
                              else v = (code - 10) * 10;
                              if (v > 0) a->prev_volume_ = static_cast<uint8_t>(v);
                          }
                          const uint8_t new_vol = static_cast<uint8_t>(v);
                          if (new_vol != a->cfg_.audio_volume) {
                              a->set_audio_volume(new_vol);
                              lv_obj_t* row = trig ? lv_obj_get_parent(trig) : nullptr;
                              if (row) {
                                  const int boxes = std::clamp((static_cast<int>(new_vol) + 5) / 10, 0, 10);
                                  if (lv_obj_t* segs = lv_obj_get_child(row, 2)) {
                                      for (int bi = 0; bi < 10; ++bi) {
                                          if (lv_obj_t* bx = lv_obj_get_child(segs, static_cast<uint32_t>(bi))) {
                                              lv_obj_set_style_bg_color(bx, (bi < boxes) ? ui::ink() : ui::paper(), 0);
                                          }
                                      }
                                  }
                                  if (lv_obj_t* vl = lv_obj_get_child(row, 4)) {
                                      lv_label_set_text(vl, (std::to_string(new_vol) + "%").c_str());
                                  }
                              }
                          }
                      },
                      content_w);
}

}  // namespace avocado

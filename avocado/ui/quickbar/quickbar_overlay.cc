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

lv_obj_t* AvocadoApp::build_box_stepper(lv_obj_t* parent, const char* icon, int filled_boxes,
                                       const std::string& val_txt, uintptr_t kind_tag,
                                       lv_event_cb_t cb, int row_w,
                                       lv_obj_t** out_boxes, lv_obj_t** out_val_lbl) {
    lv_obj_t* row = lv_obj_create(parent);
    lv_obj_set_size(row, row_w, 50);
    lv_obj_add_style(row, &st_flat_, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t* ic_box = lv_button_create(row);
    lv_obj_set_size(ic_box, 44, 44);
    lv_obj_add_style(ic_box, &st_row_, 0);
    lv_obj_set_style_border_width(ic_box, 2, 0);
    lv_obj_set_style_border_color(ic_box, ui::ink(), 0);
    lv_obj_set_style_radius(ic_box, 8, 0);
    lv_obj_set_style_pad_all(ic_box, 0, 0);
    lv_obj_clear_flag(ic_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_ext_click_area(ic_box, 8);
    if (font_icon_sm_ && icon) lv_obj_center(ui::icon(ic_box, icon, font_icon_sm_, ui::ink()));
    uintptr_t ic_packed = (kind_tag << 8) | 2u;
    lv_obj_set_user_data(ic_box, reinterpret_cast<void*>(ic_packed));
    lv_obj_add_event_cb(ic_box, cb, LV_EVENT_CLICKED, this);

    auto mk_pm = [&](const char* pm_icon, uint8_t code) {
        lv_obj_t* b = lv_button_create(row);
        lv_obj_set_size(b, 44, 42);
        lv_obj_add_style(b, &st_row_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, ui::ink(), 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_ext_click_area(b, 6);
        if (font_icon_xs_) lv_obj_center(ui::icon(b, pm_icon, font_icon_xs_, ui::ink()));
        uintptr_t packed = (kind_tag << 8) | static_cast<uintptr_t>(code);
        lv_obj_set_user_data(b, reinterpret_cast<void*>(packed));
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
    };

    mk_pm(icons::ICON_MINUS, 0);

    // Whole segment bar is one continuous touch target (zero dead gaps between boxes!).
    const int segs_w = std::max(270, row_w - 242);
    const int box_w = std::max(21, (segs_w - 9 * 6) / 10);
    lv_obj_t* segs = lv_obj_create(row);
    lv_obj_set_size(segs, segs_w, 44);
    lv_obj_add_style(segs, &st_flat_, 0);
    lv_obj_clear_flag(segs, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(segs, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(segs, 6);
    lv_obj_set_flex_flow(segs, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(segs, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    for (int box = 1; box <= 10; ++box) {
        bool on = (box <= filled_boxes);
        lv_obj_t* sb = lv_obj_create(segs);
        lv_obj_set_size(sb, box_w, 26);
        lv_obj_set_style_bg_color(sb, on ? ui::ink() : ui::paper(), 0);
        lv_obj_set_style_bg_opa(sb, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(sb, ui::ink(), 0);
        lv_obj_set_style_border_width(sb, 2, 0);
        lv_obj_set_style_radius(sb, 4, 0);
        lv_obj_set_style_shadow_width(sb, 0, 0);
        lv_obj_set_style_pad_all(sb, 0, 0);
        lv_obj_clear_flag(sb, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(sb, LV_OBJ_FLAG_CLICKABLE);
        if (out_boxes) out_boxes[box - 1] = sb;
    }

    // Pre-callback resolves exact touch X -> box 1..10, then cb handles it (supports click & drag/scrub!).
    auto seg_pos_cb = [](lv_event_t* e) {
        auto* target = static_cast<lv_obj_t*>(lv_event_get_target(e));
        uintptr_t ktag = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
        lv_indev_t* indev = lv_indev_active();
        int box = 5;
        if (indev) {
            lv_point_t pt{};
            lv_indev_get_point(indev, &pt);
            lv_area_t coords{};
            lv_obj_get_coords(target, &coords);
            const int w = std::max(1, static_cast<int>(coords.x2 - coords.x1 + 1));
            box = std::clamp(1 + ((static_cast<int>(pt.x) - static_cast<int>(coords.x1)) * 10) / w, 1, 10);
        }
        lv_obj_set_user_data(target, reinterpret_cast<void*>((ktag << 8) | static_cast<uintptr_t>(10 + box)));
    };
    lv_obj_add_event_cb(segs, seg_pos_cb, LV_EVENT_CLICKED, reinterpret_cast<void*>(kind_tag));
    lv_obj_add_event_cb(segs, cb, LV_EVENT_CLICKED, this);
    lv_obj_add_event_cb(segs, seg_pos_cb, LV_EVENT_PRESSING, reinterpret_cast<void*>(kind_tag));
    lv_obj_add_event_cb(segs, cb, LV_EVENT_PRESSING, this);

    mk_pm(icons::ICON_PLUS, 1);

    lv_obj_t* vl = ui::label(row, val_txt.c_str(), f_xs(), ui::ink());
    lv_obj_set_width(vl, 58);
    lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
    if (out_val_lbl) *out_val_lbl = vl;
    return row;
}

void AvocadoApp::update_quickbar_stepper_in_place(uint8_t k, int filled_boxes, const std::string& val_txt) {
    if (k >= 3 || !quickbar_backdrop_) return;
    for (int i = 0; i < 10; ++i) {
        if (qb_stepper_boxes_[k][i]) {
            lv_obj_set_style_bg_color(qb_stepper_boxes_[k][i], (i < filled_boxes) ? ui::ink() : ui::paper(), 0);
        }
    }
    if (qb_stepper_val_[k]) {
        lv_label_set_text(qb_stepper_val_[k], val_txt.c_str());
    }
}

void AvocadoApp::toggle_quickbar() {
    if (quickbar_open()) close_quickbar();
    else open_quickbar();
}

void AvocadoApp::on_top_swipe_down() {
    handle_vertical_swipe(false);
}

void AvocadoApp::close_quickbar(bool full_refresh) {
    for (int k = 0; k < 3; ++k) {
        qb_stepper_val_[k] = nullptr;
        for (int i = 0; i < 10; ++i) qb_stepper_boxes_[k][i] = nullptr;
    }
    if (!quickbar_backdrop_) return;
    lv_obj_delete(quickbar_backdrop_);
    quickbar_backdrop_ = nullptr;
    if (quickbar_paused_touch_lock_) {
        quickbar_paused_touch_lock_ = false;
        hal_.set_touch_locked(true);
        if (screen_ == ScreenId::Reader) update_reader_footer_only();
    }
    sync_glyph_aa_mode();
    if (full_refresh) hal_.request_full_refresh();
    if (config_dirty_) flush_pending_saves(true);
    refresh_status_bar();
}

void AvocadoApp::open_quickbar() {
    if (screen_ == ScreenId::Boot || screen_ == ScreenId::Sleep) return;
    const bool was_paused_tlock = quickbar_paused_touch_lock_;
    quickbar_paused_touch_lock_ = false;
    close_quickbar(false);
    if (was_paused_tlock || hal_.touch_locked()) {
        quickbar_paused_touch_lock_ = true;
        hal_.set_touch_locked(false);
        if (screen_ == ScreenId::Reader) update_reader_footer_only();
    }

    const int vw = reader_view_w();
    const int vh = reader_view_h();
    const int top_y = (screen_ == ScreenId::Reader) ? reader_top_bar_h() : ui::kShellStatusH;
    quickbar_backdrop_ = lv_obj_create(lv_layer_top());
    sync_glyph_aa_mode();
    lv_obj_set_size(quickbar_backdrop_, vw, vh - top_y);
    lv_obj_align(quickbar_backdrop_, LV_ALIGN_TOP_MID, 0, top_y);
    lv_obj_clear_flag(quickbar_backdrop_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(quickbar_backdrop_, ui::ink(), 0);
    lv_obj_set_style_bg_opa(quickbar_backdrop_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(quickbar_backdrop_, 0, 0);
    lv_obj_set_style_pad_all(quickbar_backdrop_, 0, 0);
    lv_obj_set_style_radius(quickbar_backdrop_, 0, 0);
    lv_obj_add_event_cb(quickbar_backdrop_, [](lv_event_t* e) {
        if (lv_event_get_target(e) == lv_event_get_current_target(e)) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_quickbar();
        }
    }, LV_EVENT_CLICKED, this);

    // Top-docked panel (centered in Landscape, full-width in Portrait)
    const int panel_w = std::min(vw, kDisplayWidth);
    lv_obj_t* panel = lv_obj_create(quickbar_backdrop_);
    lv_obj_set_size(panel, panel_w, LV_SIZE_CONTENT);
    lv_obj_align(panel, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_add_style(panel, &st_flat_, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_side(panel, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_border_color(panel, ui::ink(), 0);
    lv_obj_set_style_pad_hor(panel, 20, 0);
    lv_obj_set_style_pad_top(panel, 14, 0);
    lv_obj_set_style_pad_bottom(panel, 18, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 12, 0);

    const int inner_w = panel_w - 40;

    // Header Row: Title + Close [×] button (Settings moved into 4x3 Quick Actions grid)
    lv_obj_t* hdr = lv_obj_create(panel);
    lv_obj_set_size(hdr, LV_PCT(100), 50);
    lv_obj_add_style(hdr, &st_flat_, 0);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(hdr, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_align(ui::label(hdr, "Quick Controls", f_md(), ui::ink()), LV_ALIGN_LEFT_MID, 0, 0);

    const bool light_mode = is_power_saver();

    lv_obj_t* close_b = lv_button_create(hdr);
    lv_obj_set_size(close_b, 116, 46);
    lv_obj_align(close_b, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_style(close_b, &st_btn_solid_, 0);
    lv_obj_set_style_radius(close_b, 10, 0);
    lv_obj_set_style_pad_hor(close_b, 10, 0);
    lv_obj_set_style_pad_ver(close_b, 0, 0);
    lv_obj_set_ext_click_area(close_b, 12);
    lv_obj_clear_flag(close_b, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_flex_flow(close_b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(close_b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(close_b, 6, 0);
    if (font_icon_xs_) ui::icon(close_b, icons::ICON_CLOSE, font_icon_xs_, ui::paper());
    ui::label(close_b, "Close", f_xs(), ui::paper());
    lv_obj_add_event_cb(close_b, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_quickbar();
    }, LV_EVENT_CLICKED, this);

    // 3x Clickable 10-Box Steppers: Brightness, Warmth, Volume (in-place updates, debounced SD save!)
    auto stepper_cb = [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        uintptr_t pk = reinterpret_cast<uintptr_t>(
            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
        uint8_t k = static_cast<uint8_t>((pk >> 8) & 0xFF);
        uint8_t code = static_cast<uint8_t>(pk & 0xFF);  // 0=minus, 1=plus, 2=icon toggle, 11..20=box 1..10
        if (k == 0) {
            auto fl = a->hal_.get_frontlight();
            if (code == 2) {
                if (fl.enabled && fl.brightness > 0) {
                    a->prev_brightness_ = fl.brightness;
                    fl.enabled = false;
                } else {
                    fl.enabled = true;
                    fl.brightness = (a->prev_brightness_ > 0) ? a->prev_brightness_ : 35;
                }
            } else {
                int v = fl.enabled ? fl.brightness : 0;
                if (code == 0) v = std::max(0, v - 5);
                else if (code == 1) v = std::min(100, v + 5);
                else v = (code - 10) * 10;
                fl.brightness = static_cast<uint8_t>(v);
                fl.enabled = (v > 0);
                if (fl.brightness > 0) a->prev_brightness_ = fl.brightness;
            }
            a->fl_idle_dimmed_ = false;
            a->cfg_.frontlight = fl;
            a->hal_.set_frontlight(fl);
            a->mark_config_dirty();
            int boxes = fl.enabled ? std::clamp((fl.brightness + 5) / 10, 0, 10) : 0;
            a->update_quickbar_stepper_in_place(0, boxes, std::to_string(fl.enabled ? fl.brightness : 0) + "%");
        } else if (k == 1) {
            auto fl = a->hal_.get_frontlight();
            if (code == 2) {
                fl.warmth = (fl.warmth >= 50) ? 0 : 100;
            } else {
                int v = fl.warmth;
                if (code == 0) v = std::max(0, v - 10);
                else if (code == 1) v = std::min(100, v + 10);
                else v = (code - 10) * 10;
                fl.warmth = static_cast<uint8_t>(v);
            }
            a->fl_idle_dimmed_ = false;
            a->cfg_.frontlight = fl;
            a->hal_.set_frontlight(fl);
            a->mark_config_dirty();
            int boxes = std::clamp((fl.warmth + 5) / 10, 0, 10);
            a->update_quickbar_stepper_in_place(1, boxes, std::to_string(fl.warmth) + "%");
        } else {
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
                if (v > 0) a->prev_volume_ = static_cast<uint8_t>(std::min(v, 100));
            }
            a->cfg_.audio_volume = static_cast<uint8_t>(std::min(v, 100));
            a->hal_.set_audio_volume(a->cfg_.audio_volume);
            a->mark_config_dirty();
            int boxes = std::clamp((a->cfg_.audio_volume + 5) / 10, 0, 10);
            a->update_quickbar_stepper_in_place(2, boxes, std::to_string(a->cfg_.audio_volume) + "%");
        }
    };

    auto fl = hal_.get_frontlight();
    int br_boxes = fl.enabled ? std::clamp((fl.brightness + 5) / 10, 0, 10) : 0;
    int wm_boxes = std::clamp((fl.warmth + 5) / 10, 0, 10);
    int vol_boxes = std::clamp((cfg_.audio_volume + 5) / 10, 0, 10);

    build_box_stepper(panel, icons::ICON_SUN, br_boxes,
                      std::to_string(fl.enabled ? fl.brightness : 0) + "%", 0, stepper_cb, inner_w,
                      qb_stepper_boxes_[0], &qb_stepper_val_[0]);
    build_box_stepper(panel, icons::ICON_FLAME, wm_boxes,
                      std::to_string(fl.warmth) + "%", 1, stepper_cb, inner_w,
                      qb_stepper_boxes_[1], &qb_stepper_val_[1]);
    build_box_stepper(panel, icons::ICON_VOLUME, vol_boxes,
                      std::to_string(cfg_.audio_volume) + "%", 2, stepper_cb, inner_w,
                      qb_stepper_boxes_[2], &qb_stepper_val_[2]);

    // Background Audio Now-Playing Mini-Card (only when an audio track/book is loaded)
    if (audio_player_.is_open()) {
        const auto& ast = audio_player_.state();
        const std::string tr_title =
            (ast.track_idx >= 0 && ast.track_idx < static_cast<int>(ast.tracks.size()))
                ? ast.tracks[static_cast<size_t>(ast.track_idx)].title
                : ast.book_name;

        lv_obj_t* mcard = lv_obj_create(panel);
        lv_obj_set_size(mcard, LV_PCT(100), 76);
        lv_obj_add_style(mcard, &st_row_, 0);
        lv_obj_set_style_border_color(mcard, ui::ink(), 0);
        lv_obj_set_style_radius(mcard, 12, 0);
        lv_obj_set_style_pad_hor(mcard, 12, 0);
        lv_obj_set_style_pad_ver(mcard, 0, 0);
        lv_obj_clear_flag(mcard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(mcard, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

        // Tap left/center area to jump to Audio Player
        lv_obj_t* info_btn = lv_button_create(mcard);
        lv_obj_set_size(info_btn, inner_w - 236, 68);
        lv_obj_align(info_btn, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_set_style_bg_opa(info_btn, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(info_btn, 0, 0);
        lv_obj_set_style_shadow_width(info_btn, 0, 0);
        lv_obj_set_style_pad_all(info_btn, 0, 0);
        lv_obj_clear_flag(info_btn, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(info_btn, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->close_quickbar(false);
            a->show_screen(ScreenId::AudiobookPlayer);
        }, LV_EVENT_CLICKED, this);

        lv_obj_t* th = lv_obj_create(info_btn);
        lv_obj_set_size(th, 54, 54);
        lv_obj_align(th, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_add_style(th, &st_row_, 0);
        lv_obj_set_style_bg_color(th, ui::card(), 0);
        lv_obj_set_style_border_color(th, ui::ink(), 0);
        lv_obj_set_style_radius(th, 8, 0);
        lv_obj_set_style_pad_all(th, 0, 0);
        lv_obj_set_style_clip_corner(th, true, 0);
        lv_obj_clear_flag(th, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(th, LV_OBJ_FLAG_CLICKABLE);

        const std::string tpath = audio_player_.current_track_path();
        const lv_image_dsc_t* mcov = tpath.empty() ? nullptr : cover_cache_.get_cached_only(tpath, 52, 52);
        if (mcov) {
            lv_obj_t* img = lv_image_create(th);
            lv_image_set_src(img, mcov);
            lv_obj_center(img);
        } else if (font_icon_sm_) {
            lv_obj_center(ui::icon(th, ast.playing ? icons::ICON_AUDIO_LINES : icons::ICON_HEADPHONES,
                                    font_icon_sm_, ui::ink()));
        }

        lv_obj_t* mt = make_ui_text(info_btn, tr_title.c_str(), f_sm(), ui::ink(), inner_w - 306, 1, LV_TEXT_ALIGN_LEFT);
        lv_obj_align(mt, LV_ALIGN_TOP_LEFT, 66, 8);

        std::string msub = std::string(ast.playing ? "Playing · " : "Paused · ") +
                           ui::format_mmss(ast.elapsed_sec) + " / " + ui::format_mmss(ast.duration_sec);
        lv_obj_t* ms = ui::label(info_btn, msub.c_str(), f_xs(), ui::muted());
        lv_label_set_long_mode(ms, LV_LABEL_LONG_DOT);
        lv_obj_set_size(ms, inner_w - 306, 22);
        lv_obj_align(ms, LV_ALIGN_BOTTOM_LEFT, 66, -8);

        // Mini transport controls: Prev | Play/Pause | Next | Kill [×]
        lv_obj_t* mctrl = lv_obj_create(mcard);
        lv_obj_set_size(mctrl, 210, 58);
        lv_obj_align(mctrl, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_style(mctrl, &st_flat_, 0);
        lv_obj_set_style_bg_opa(mctrl, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(mctrl, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(mctrl, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(mctrl, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_set_flex_flow(mctrl, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(mctrl, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        auto mk_mbtn = [&](const char* ic, int sz, bool solid, lv_event_cb_t cb) {
            lv_obj_t* b = lv_button_create(mctrl);
            lv_obj_set_size(b, sz, sz);
            lv_obj_add_style(b, solid ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_color(b, ui::ink(), 0);
            lv_obj_set_style_radius(b, solid ? LV_RADIUS_CIRCLE : 10, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_set_ext_click_area(b, 8);
            lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
            if (font_icon_xs_) lv_obj_center(ui::icon(b, ic, font_icon_xs_, solid ? ui::paper() : ui::ink()));
            lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
        };
        mk_mbtn(icons::ICON_SKIP_BACK, 46, false, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->audio_player_.prev_track();
            a->open_quickbar();
        });
        mk_mbtn(ast.playing ? icons::ICON_PAUSE : icons::ICON_PLAY, 46, true, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->toggle_audio_playback();
        });
        mk_mbtn(icons::ICON_SKIP_FWD, 46, false, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->audio_player_.next_track();
            a->open_quickbar();
        });
        mk_mbtn(icons::ICON_CLOSE, 46, false, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->stop_background_audio();
        });
    }

    // Subtle divider before 4x2 Quick Action & App Grid
    lv_obj_t* div = lv_obj_create(panel);
    lv_obj_set_size(div, LV_PCT(100), 1);
    lv_obj_set_style_bg_color(div, ui::rule(), 0);
    lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(div, 0, 0);

    // 4x3 Full-Width Tactile Quick Action & App Cards (151x78 each)
    lv_obj_t* grid = lv_obj_create(panel);
    lv_obj_set_size(grid, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_add_style(grid, &st_flat_, 0);
    lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(grid, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(grid, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(grid, 10, 0);
    lv_obj_set_style_pad_column(grid, 12, 0);

    const bool bt_active = !light_mode && (hal_.bt_audio_mode() == BtAudioMode::HeadphonesTx || hal_.ble_pager_enabled());
    const bool wifi_active = !light_mode && hal_.wifi_enabled();
    const bool wifi_conn = wifi_active && (!hal_.local_ip().empty() || !hal_.wifi_ssid().empty());
    const bool fl_on = fl.enabled && fl.brightness > 0;
    const bool land_on = (screen_ == ScreenId::Reader) ? (reader_orient_ != 0) : cfg_.landscape_mode;
    const bool tlock_on = hal_.touch_locked() || quickbar_paused_touch_lock_;
    struct QuickAct { const char* icon; const char* label; bool active; bool disabled; int id; };
    const QuickAct acts[12] = {
        // Row 1: Radios & Power/Frontlight
        {!wifi_active ? icons::ICON_WIFI_OFF : (wifi_conn ? icons::ICON_WIFI : icons::ICON_WIFI_LOW),
         "Wi-Fi", wifi_active, light_mode, 0},
        {icons::ICON_BLUETOOTH, "Bluetooth", bt_active, light_mode, 1},
        {light_mode ? icons::ICON_LEAF : icons::ICON_ZAP, light_mode ? "Light Mode" : "Full Mode", light_mode, false, 4},
        {icons::ICON_SUN, fl_on ? "Light On" : "Light Off", fl_on, false, 5},
        // Row 2: Display Orientation, Touch & Refresh
        {icons::ICON_FORWARD, land_on ? "Landscape" : "Portrait", land_on, false, 7},
        {icons::ICON_REWIND, cfg_.orientation_auto ? "Auto-Rot On" : "Auto-Rotate", cfg_.orientation_auto, false, 9},
        {icons::ICON_LOCK, tlock_on ? "Touch Off" : "Touch Lock", tlock_on, false, 8},
        {icons::ICON_REFRESH, "Refresh", false, false, 2},
        // Row 3: Media, Navigation & Sleep
        {icons::ICON_HEADPHONES, "Audio", audio_player_.state().playing, false, 6},
        {icons::ICON_GRID, "Apps", false, false, 10},
        {icons::ICON_SETTINGS, "Settings", false, false, 11},
        {icons::ICON_MOON, "Sleep", false, false, 3},
    };

    for (const auto& ac : acts) {
        lv_obj_t* cell = lv_button_create(grid);
        lv_obj_set_size(cell, 151, 78);
        lv_obj_add_style(cell, ac.active ? &st_btn_solid_ : &st_row_, 0);
        if (ac.disabled) {
            lv_obj_set_style_bg_color(cell, lv_color_hex(0xE8E8E8), 0);
            lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(cell, 1, 0);
            lv_obj_set_style_border_color(cell, lv_color_hex(0xB8B8B8), 0);
            lv_obj_clear_flag(cell, LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_set_style_border_color(cell, ui::ink(), 0);
        }
        lv_obj_set_style_radius(cell, 12, 0);
        lv_obj_set_style_pad_hor(cell, 6, 0);
        lv_obj_set_style_pad_ver(cell, 0, 0);
        lv_obj_set_ext_click_area(cell, 4);
        lv_obj_clear_flag(cell, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(cell, 6, 0);

        lv_color_t fg = ac.active ? ui::paper() : (ac.disabled ? lv_color_hex(0x888888) : ui::ink());
        if (font_icon_md_) {
            ui::icon(cell, ac.icon, font_icon_md_, fg);
        }
        ui::label(cell, ac.label, f_xs(), fg);

        if (!ac.disabled) {
            lv_obj_set_user_data(cell, reinterpret_cast<void*>(static_cast<uintptr_t>(ac.id)));
            lv_obj_add_event_cb(cell, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            int id = static_cast<int>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            switch (id) {
                case 0:
                    if (a->is_power_saver()) break;  // Disabled in Light Mode
                    a->hal_.set_wifi_enabled(!a->hal_.wifi_enabled());
                    a->refresh_status_bar();
                    a->open_quickbar();
                    break;
                case 1: {
                    if (a->is_power_saver()) break;  // Disabled in Light Mode
                    if (a->hal_.bt_audio_mode() == BtAudioMode::HeadphonesTx) {
                        a->hal_.set_bt_audio_mode(a->audio_player_.state().playing ? BtAudioMode::Speaker
                                                                                   : BtAudioMode::Off);
                    } else {
                        a->hal_.set_bt_audio_mode(BtAudioMode::HeadphonesTx);
                    }
                    a->refresh_status_bar();
                    a->open_quickbar();
                    break;
                }
                case 2:
                    a->close_quickbar(true);
                    break;
                case 3:
                    a->execute_key_action(KeyAction::SleepWake);
                    break;
                case 4:
                    a->set_power_mode(a->is_power_saver() ? CpuPowerMode::Normal : CpuPowerMode::PowerSaving);
                    a->open_quickbar();
                    break;
                case 5: {
                    auto f = a->hal_.get_frontlight();
                    if (f.enabled && f.brightness > 0) {
                        a->prev_brightness_ = f.brightness;
                        f.enabled = false;
                    } else {
                        f.enabled = true;
                        f.brightness = (a->prev_brightness_ > 0) ? a->prev_brightness_ : 35;
                    }
                    a->fl_idle_dimmed_ = false;
                    a->cfg_.frontlight = f;
                    a->hal_.set_frontlight(f);
                    a->mark_config_dirty();
                    a->refresh_status_bar();
                    a->open_quickbar();
                    break;
                }
                case 6:
                    a->quickbar_paused_touch_lock_ = false;
                    a->close_quickbar(false);
                    if (a->audio_player_.is_open()) a->show_screen(ScreenId::AudiobookPlayer);
                    else a->show_screen(ScreenId::Audiobooks);
                    break;
                case 7:
                    if (a->screen_ == ScreenId::Reader) {
                        a->close_quickbar(false);
                        a->apply_reader_orientation(a->reader_orient_ == 0 ? 1 : 0, /*persist=*/true);
                    } else {
                        a->cfg_.landscape_mode = !a->cfg_.landscape_mode;
                        a->mark_config_dirty();
                        a->open_quickbar();
                    }
                    break;
                case 8:
                    a->quickbar_paused_touch_lock_ = false;
                    a->close_quickbar(false);
                    a->execute_key_action(KeyAction::TouchLock);
                    break;
                case 9:
                    a->cfg_.orientation_auto = !a->cfg_.orientation_auto;
                    if (a->screen_ == ScreenId::Reader) a->hal_.set_orientation_auto(a->cfg_.orientation_auto);
                    a->mark_config_dirty();
                    a->open_quickbar();
                    break;
                case 10:
                    a->quickbar_paused_touch_lock_ = false;
                    a->close_quickbar(false);
                    a->open_apps_menu();
                    break;
                case 11:
                    a->quickbar_paused_touch_lock_ = false;
                    a->close_quickbar(false);
                    a->show_screen(ScreenId::Settings);
                    break;
                default: break;
            }
        }, LV_EVENT_CLICKED, this);
        }
    }
}


}  // namespace avocado

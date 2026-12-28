#include "avocado/ui/display/display_internal.h"

namespace avocado {

void AvocadoApp::render_lockscreen_settings() {
    static const char* kStyleShort[] = {"Book Cover", "Wallpaper", "Reading Stats", "Avocado"};
    const char* cur_s = kStyleShort[std::min<uint8_t>(cfg_.sleep_style, 3)];
    build_title_bar(root_, "Lock Screen", cur_s);

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 18);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 14, 0);

    // 1. Visual 2x2 Background Style Cards
    d_label(body, "LOCK SCREEN STYLE", f_xs(), dc_muted());

    lv_obj_t* sgrid = lv_obj_create(body);
    lv_obj_set_size(sgrid, kContentW, 240);
    lv_obj_add_style(sgrid, &st_flat_, 0);
    lv_obj_clear_flag(sgrid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(sgrid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(sgrid, 14, 0);
    lv_obj_set_style_pad_row(sgrid, 12, 0);

    struct StyleDef { const char* icon; const char* title; const char* desc; uint8_t id; };
    const StyleDef styles[4] = {
        {icons::ICON_BOOK_OPEN, "Book Cover", "Full-bleed active book art", 0},
        {icons::ICON_SUN, "Wallpaper", "Custom image from /wallpapers/", 1},
        {icons::ICON_CLOCK, "Reading Stats", "Clock, date & today's goal", 2},
        {icons::ICON_LEAF, "Minimal Avocado", "Clean Avocado mark & time", 3},
    };
    const int cw = (kContentW - 14) / 2;  // 307 px
    for (const auto& s : styles) {
        bool act = (cfg_.sleep_style == s.id);
        lv_obj_t* c = lv_button_create(sgrid);
        lv_obj_set_size(c, cw, 114);
        lv_obj_add_style(c, act ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_color(c, dc_ink(), 0);
        lv_obj_set_style_radius(c, 12, 0);
        lv_obj_set_style_pad_hor(c, 16, 0);
        lv_obj_set_style_pad_ver(c, 14, 0);
        lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);

        lv_color_t fg = act ? dc_paper() : dc_ink();
        lv_color_t sub_fg = act ? lv_color_hex(0xDCDCDC) : dc_muted();
        if (font_icon_sm_) lv_obj_align(d_icon(c, s.icon, font_icon_sm_, fg), LV_ALIGN_TOP_LEFT, 0, 0);
        lv_obj_align(d_label(c, s.title, f_sm(), fg), LV_ALIGN_BOTTOM_LEFT, 0, -24);
        lv_obj_t* dl = d_label(c, s.desc, f_xs(), sub_fg);
        lv_label_set_long_mode(dl, LV_LABEL_LONG_DOT);
        lv_obj_set_size(dl, cw - 34, 20);
        lv_obj_align(dl, LV_ALIGN_BOTTOM_LEFT, 0, 0);
        if (font_icon_xs_) {
            lv_obj_t* ck = d_icon(c, icons::ICON_CHECK, font_icon_xs_, fg);
            lv_obj_align(ck, LV_ALIGN_TOP_RIGHT, 0, 2);
            if (!act) lv_obj_add_flag(ck, LV_OBJ_FLAG_HIDDEN);
        }

        lv_obj_set_user_data(c, reinterpret_cast<void*>(static_cast<uintptr_t>(s.id)));
        lv_obj_add_event_cb(c, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
            const uint8_t chosen = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)));
            a->cfg_.sleep_style = chosen;
            a->hal_.set_preserve_sleep_on_poweroff(chosen == 0 || chosen == 1);
            a->save_config();
            lv_obj_t* grid = lv_obj_get_parent(btn);
            const uint32_t card_cnt = lv_obj_get_child_count(grid);
            const bool has_chk = (a->font_icon_xs_ != nullptr);
            for (uint32_t i = 0; i < card_cnt; ++i) {
                lv_obj_t* card = lv_obj_get_child(grid, i);
                const bool is_act = (static_cast<uint8_t>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(card))) == chosen);
                lv_obj_remove_style(card, &a->st_btn_solid_, 0);
                lv_obj_remove_style(card, &a->st_row_, 0);
                lv_obj_add_style(card, is_act ? &a->st_btn_solid_ : &a->st_row_, 0);
                lv_obj_set_style_border_color(card, dc_ink(), 0);
                const uint32_t ch_cnt = lv_obj_get_child_count(card);
                const uint32_t desc_idx = has_chk ? (ch_cnt - 2) : (ch_cnt - 1);
                lv_color_t c_fg = is_act ? dc_paper() : dc_ink();
                lv_color_t c_sub = is_act ? lv_color_hex(0xDCDCDC) : dc_muted();
                for (uint32_t ci = 0; ci < ch_cnt; ++ci) {
                    lv_obj_t* ch = lv_obj_get_child(card, ci);
                    lv_obj_set_style_text_color(ch, (ci == desc_idx) ? c_sub : c_fg, 0);
                    if (has_chk && ci == ch_cnt - 1) {
                        if (is_act) lv_obj_clear_flag(ch, LV_OBJ_FLAG_HIDDEN);
                        else lv_obj_add_flag(ch, LV_OBJ_FLAG_HIDDEN);
                    }
                }
            }
            if (lv_obj_t* tbar = lv_obj_get_child(a->root_, 0)) {
                static const char* kShort[] = {"Book Cover", "Wallpaper", "Reading Stats", "Avocado"};
                for (uint32_t ti = 0; ti < lv_obj_get_child_count(tbar); ++ti) {
                    lv_obj_t* tc = lv_obj_get_child(tbar, ti);
                    if (lv_obj_check_type(tc, &lv_label_class) &&
                        lv_obj_get_style_align(tc, LV_PART_MAIN) == LV_ALIGN_RIGHT_MID) {
                        lv_label_set_text(tc, kShort[std::min<uint8_t>(chosen, 3)]);
                        break;
                    }
                }
            }
        }, LV_EVENT_CLICKED, this);
    }

    // 2. 2x2 Lock Screen Overlay Toggles (All OFF = clean full-screen image, zero header/footer bars)
    lv_obj_t* ov_hdr = lv_obj_create(body);
    lv_obj_set_size(ov_hdr, kContentW, 32);
    lv_obj_add_style(ov_hdr, &st_flat_, 0);
    lv_obj_clear_flag(ov_hdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(d_label(ov_hdr, "OVERLAY ELEMENTS (ALL OFF = CLEAN)", f_xs(), dc_muted()), LV_ALIGN_LEFT_MID, 0, 0);
    const bool any_ov = cfg_.lock_show_clock || cfg_.lock_show_progress || cfg_.lock_show_owner || cfg_.lock_show_battery;
    lv_obj_t* all_btn = lv_button_create(ov_hdr);
    lv_obj_set_size(all_btn, LV_SIZE_CONTENT, 30);
    lv_obj_align(all_btn, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_style(all_btn, &st_row_, 0);
    lv_obj_set_style_border_color(all_btn, dc_ink(), 0);
    lv_obj_set_style_radius(all_btn, 15, 0);
    lv_obj_set_style_pad_hor(all_btn, 12, 0);
    lv_obj_set_style_pad_ver(all_btn, 0, 0);
    lv_obj_center(d_label(all_btn, any_ov ? "Hide All" : "Show Default", f_xs(), dc_ink()));
    struct OvSync {
        static void apply(AvocadoApp* a, lv_obj_t* all_b, lv_obj_t* grid_obj) {
            const bool vals[4] = {
                a->cfg_.lock_show_clock,
                a->cfg_.lock_show_progress,
                a->cfg_.lock_show_owner,
                a->cfg_.lock_show_battery,
            };
            const bool any = vals[0] || vals[1] || vals[2] || vals[3];
            if (all_b) {
                if (lv_obj_t* lbl = lv_obj_get_child(all_b, 0)) {
                    lv_label_set_text(lbl, any ? "Hide All" : "Show Default");
                }
            }
            if (grid_obj) {
                const uint32_t n = std::min<uint32_t>(4, lv_obj_get_child_count(grid_obj));
                for (uint32_t i = 0; i < n; ++i) {
                    lv_obj_t* pill = lv_obj_get_child(grid_obj, i);
                    const bool on = vals[i];
                    lv_obj_remove_style(pill, &a->st_btn_solid_, 0);
                    lv_obj_remove_style(pill, &a->st_row_, 0);
                    lv_obj_add_style(pill, on ? &a->st_btn_solid_ : &a->st_row_, 0);
                    lv_obj_set_style_border_color(pill, dc_ink(), 0);
                    const uint32_t cn = lv_obj_get_child_count(pill);
                    const lv_color_t fg = on ? dc_paper() : dc_ink();
                    for (uint32_t j = 0; j + 1 < cn; ++j) {
                        lv_obj_set_style_text_color(lv_obj_get_child(pill, j), fg, 0);
                    }
                    if (cn > 0) {
                        lv_obj_t* state_lbl = lv_obj_get_child(pill, cn - 1);
                        lv_label_set_text(state_lbl, on ? "ON" : "OFF");
                        lv_obj_set_style_text_color(state_lbl, on ? dc_paper() : dc_muted(), 0);
                    }
                }
            }
        }
    };
    lv_obj_set_user_data(all_btn, nullptr);
    lv_obj_t* ogrid = lv_obj_create(body);
    lv_obj_set_size(ogrid, kContentW, 146);
    lv_obj_add_style(ogrid, &st_flat_, 0);
    lv_obj_clear_flag(ogrid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(ogrid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(ogrid, 14, 0);
    lv_obj_set_style_pad_row(ogrid, 12, 0);

    lv_obj_set_user_data(all_btn, ogrid);
    lv_obj_add_event_cb(all_btn, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        auto* all_b = static_cast<lv_obj_t*>(lv_event_get_target(e));
        auto* grid_obj = static_cast<lv_obj_t*>(lv_obj_get_user_data(all_b));
        const bool any = a->cfg_.lock_show_clock || a->cfg_.lock_show_progress ||
                         a->cfg_.lock_show_owner || a->cfg_.lock_show_battery;
        if (any) {
            a->cfg_.lock_show_clock = false;
            a->cfg_.lock_show_progress = false;
            a->cfg_.lock_show_owner = false;
            a->cfg_.lock_show_battery = false;
        } else {
            a->cfg_.lock_show_clock = true;
            a->cfg_.lock_show_progress = true;
            a->cfg_.lock_show_battery = true;
        }
        a->save_config();
        OvSync::apply(a, all_b, grid_obj);
    }, LV_EVENT_CLICKED, this);

    struct OvDef { const char* icon; const char* label; bool on; uint8_t id; };
    const OvDef ovs[4] = {
        {icons::ICON_CLOCK, "Clock & Date", cfg_.lock_show_clock, 0},
        {icons::ICON_BOOK_OPEN, "Book Progress", cfg_.lock_show_progress, 1},
        {icons::ICON_USER, "Owner Info", cfg_.lock_show_owner, 2},
        {icons::ICON_BATTERY, "Battery Level", cfg_.lock_show_battery, 3},
    };
    for (const auto& o : ovs) {
        lv_obj_t* b = lv_button_create(ogrid);
        lv_obj_set_size(b, cw, 66);
        lv_obj_add_style(b, o.on ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_color(b, dc_ink(), 0);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_set_style_pad_hor(b, 16, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_color_t fg = o.on ? dc_paper() : dc_ink();
        if (font_icon_xs_) lv_obj_align(d_icon(b, o.icon, font_icon_xs_, fg), LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_align(d_label(b, o.label, f_sm(), fg), LV_ALIGN_LEFT_MID, 30, 0);
        lv_obj_align(d_label(b, o.on ? "ON" : "OFF", f_xs(), o.on ? dc_paper() : dc_muted()),
                     LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(o.id)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
            uint8_t id = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)));
            if (id == 0) a->cfg_.lock_show_clock = !a->cfg_.lock_show_clock;
            else if (id == 1) a->cfg_.lock_show_progress = !a->cfg_.lock_show_progress;
            else if (id == 2) a->cfg_.lock_show_owner = !a->cfg_.lock_show_owner;
            else a->cfg_.lock_show_battery = !a->cfg_.lock_show_battery;
            a->save_config();
            lv_obj_t* grid_obj = lv_obj_get_parent(btn);
            lv_obj_t* ov_hdr_obj = lv_obj_get_child(lv_obj_get_parent(grid_obj), 2);
            lv_obj_t* all_b = (ov_hdr_obj && lv_obj_get_child_count(ov_hdr_obj) > 1)
                                  ? lv_obj_get_child(ov_hdr_obj, lv_obj_get_child_count(ov_hdr_obj) - 1)
                                  : nullptr;
            OvSync::apply(a, all_b, grid_obj);
        }, LV_EVENT_CLICKED, this);
    }

    // 3. Customization Shortcuts (Owner Info + Wallpaper Picker)
    d_label(body, "PERSONALIZATION", f_xs(), dc_muted());

    lv_obj_t* own_row = lv_button_create(body);
    lv_obj_set_size(own_row, kContentW, 80);
    lv_obj_add_style(own_row, &st_row_, 0);
    lv_obj_set_style_border_color(own_row, dc_ink(), 0);
    lv_obj_set_style_pad_hor(own_row, 18, 0);
    lv_obj_set_style_pad_ver(own_row, 0, 0);
    if (font_icon_sm_) lv_obj_align(d_icon(own_row, icons::ICON_USER, font_icon_sm_, dc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(d_label(own_row, "Owner Information", f_sm(), dc_ink()), LV_ALIGN_TOP_LEFT, 36, 12);
    std::string own_val = cfg_.formatted_owner_line();
    std::string own_txt = own_val.empty() ? "Tap to edit owner name, contact & lock message" : own_val;
    lv_obj_t* ol = d_label(own_row, own_txt.c_str(), f_xs(), dc_muted());
    lv_label_set_long_mode(ol, LV_LABEL_LONG_DOT);
    lv_obj_set_size(ol, kContentW - 110, 22);
    lv_obj_align(ol, LV_ALIGN_BOTTOM_LEFT, 36, -12);
    if (font_icon_sm_) lv_obj_align(d_icon(own_row, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, dc_muted()), LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(own_row, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_owner_settings();
    }, LV_EVENT_CLICKED, this);

    const auto& walls = get_wallpapers();
    lv_obj_t* wrow = lv_button_create(body);
    lv_obj_set_size(wrow, kContentW, 80);
    lv_obj_add_style(wrow, &st_row_, 0);
    lv_obj_set_style_border_color(wrow, dc_ink(), 0);
    lv_obj_set_style_pad_hor(wrow, 18, 0);
    lv_obj_set_style_pad_ver(wrow, 0, 0);
    if (font_icon_sm_) lv_obj_align(d_icon(wrow, icons::ICON_SUN, font_icon_sm_, dc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(d_label(wrow, "Choose Wallpaper", f_sm(), dc_ink()), LV_ALIGN_TOP_LEFT, 36, 12);
    std::string wsub = (cfg_.selected_wallpaper == "__random__")
                           ? "Selected: Random (rotates each sleep)"
                           : (cfg_.selected_wallpaper.empty()
                                  ? (std::to_string(walls.size()) + " wallpaper(s) in /wallpapers/")
                                  : ("Selected: " + clean_stem(cfg_.selected_wallpaper)));
    lv_obj_t* wl = d_label(wrow, wsub.c_str(), f_xs(), dc_muted());
    lv_label_set_long_mode(wl, LV_LABEL_LONG_DOT);
    lv_obj_set_size(wl, kContentW - 110, 22);
    lv_obj_align(wl, LV_ALIGN_BOTTOM_LEFT, 36, -12);
    if (font_icon_sm_) lv_obj_align(d_icon(wrow, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, dc_muted()), LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(wrow, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_wallpaper_picker();
    }, LV_EVENT_CLICKED, this);

    // 4. Live Sleep Screen Preview Button
    lv_obj_t* pbtn = lv_button_create(body);
    lv_obj_set_size(pbtn, kContentW, 56);
    lv_obj_add_style(pbtn, &st_btn_solid_, 0);
    lv_obj_set_style_radius(pbtn, 12, 0);
    lv_obj_set_style_pad_ver(pbtn, 0, 0);
    lv_obj_center(d_label(pbtn, "Preview Lock Screen", f_sm(), dc_paper()));
    lv_obj_add_event_cb(pbtn, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->prev_screen_ = ScreenId::LockScreenSettings;
        a->sleep_is_preview_ = true;
        a->show_screen(ScreenId::Sleep);
    }, LV_EVENT_CLICKED, this);
}

// ============================================================================
// 3. PAGINATED WALLPAPER PICKER (Lazy .athm 3x3 Grid + Instant Filename List)
// ============================================================================
void AvocadoApp::render_wallpaper_picker() {
    const auto& walls = get_wallpapers();
    std::string cnt_str = std::to_string(walls.size());
    build_title_bar(root_, "Wallpapers", "Files",
                    cfg_.wallpaper_grid_view ? icons::ICON_LIST : icons::ICON_GRID,
                    [](lv_event_t* e) {
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        a->cfg_.wallpaper_grid_view = !a->cfg_.wallpaper_grid_view;
                        a->wallpaper_page_ = 0;
                        a->save_config();
                        a->show_screen(ScreenId::WallpaperPicker);
                    },
                    nullptr, cnt_str.c_str());

    const int total_items = walls.empty() ? 0 : (static_cast<int>(walls.size()) + 1);  // +1 for Random slot at index 0
    const int per_page = cfg_.wallpaper_grid_view ? 9 : 8;
    wallpaper_total_pages_ = std::max(1, (total_items + per_page - 1) / per_page);
    wallpaper_page_ = std::clamp(wallpaper_page_, 0, wallpaper_total_pages_ - 1);
    const int start = wallpaper_page_ * per_page;
    const int end = std::min(total_items, start + per_page);

    lv_obj_t* area = lv_obj_create(root_);
    lv_obj_set_size(area, kContentW, kDisplayHeight - kBodyTop - 86);
    lv_obj_align(area, LV_ALIGN_TOP_MID, 0, kBodyTop + 4);
    lv_obj_add_style(area, &st_flat_, 0);
    lv_obj_clear_flag(area, LV_OBJ_FLAG_SCROLLABLE);

    if (walls.empty()) {
        lv_obj_align(d_label(area, "No wallpapers found.\nDrop .jpg or .png images into /wallpapers/.",
                             f_sm(), dc_muted()), LV_ALIGN_CENTER, 0, 0);
    } else if (cfg_.wallpaper_grid_view) {
        // 3x3 Thumbnail Grid backed by pin-safe, .athm-cached lazy CoverCache
        lv_obj_set_flex_flow(area, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_flex_align(area, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_column(area, 12, 0);
        lv_obj_set_style_pad_row(area, 12, 0);

        const int cw = (kContentW - 24) / 3;  // 201 px
        const int th = 274;
        for (int i = start; i < end; ++i) {
            const bool is_random = (i == 0);
            const bool sel = is_random ? (cfg_.selected_wallpaper == "__random__")
                                       : (walls[static_cast<size_t>(i - 1)].name == cfg_.selected_wallpaper);

            lv_obj_t* card = lv_button_create(area);
            lv_obj_set_size(card, cw, 314);
            lv_obj_add_style(card, &st_row_, 0);
            lv_obj_set_style_border_width(card, sel ? 3 : 2, 0);
            lv_obj_set_style_border_color(card, sel ? dc_ink() : dc_rule(), 0);
            lv_obj_set_style_pad_all(card, 0, 0);
            lv_obj_set_style_clip_corner(card, true, 0);
            lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

            lv_obj_t* slot = lv_obj_create(card);
            lv_obj_set_size(slot, cw - 4, th);
            lv_obj_align(slot, LV_ALIGN_TOP_MID, 0, 0);
            lv_obj_set_style_bg_color(slot, dc_card(), 0);
            lv_obj_set_style_bg_opa(slot, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(slot, 0, 0);
            lv_obj_set_style_pad_all(slot, 0, 0);
            lv_obj_set_style_radius(slot, 0, 0);
            lv_obj_clear_flag(slot, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(slot, LV_OBJ_FLAG_CLICKABLE);

            if (is_random) {
                if (font_icon_lg_) {
                    lv_obj_align(d_icon(slot, icons::ICON_REFRESH, font_icon_lg_, dc_ink()),
                                 LV_ALIGN_CENTER, 0, -28);
                }
                lv_obj_t* rt = d_label(slot, "Random", f_sm(), dc_ink());
                lv_obj_align(rt, LV_ALIGN_CENTER, 0, 20);
                lv_obj_t* rs = d_label(slot, "Rotates each sleep", f_xs(), dc_muted());
                lv_obj_set_style_text_align(rs, LV_TEXT_ALIGN_CENTER, 0);
                lv_obj_set_width(rs, cw - 20);
                lv_obj_align(rs, LV_ALIGN_CENTER, 0, 52);
            } else {
                const auto& w = walls[static_cast<size_t>(i - 1)];
                if (const auto* dsc = cover_cache_.get_cached_only(w.full_path, cw - 4, th)) {
                    lv_obj_t* img = lv_image_create(slot);
                    lv_image_set_src(img, dsc);
                    lv_obj_center(img);
                } else {
                    lv_obj_center(d_label(slot, "Loading…", f_xs(), dc_muted()));
                    pending_covers_.push_back({w.full_path, cw - 4, th, slot, library_render_gen_});
                }
            }

            if (sel) {
                lv_obj_t* badge = lv_obj_create(card);
                lv_obj_set_size(badge, 28, 28);
                lv_obj_align(badge, LV_ALIGN_TOP_RIGHT, -6, 6);
                lv_obj_set_style_bg_color(badge, dc_ink(), 0);
                lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
                lv_obj_set_style_border_width(badge, 0, 0);
                lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
                lv_obj_clear_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_clear_flag(badge, LV_OBJ_FLAG_CLICKABLE);
                if (font_icon_xs_) lv_obj_center(d_icon(badge, icons::ICON_CHECK, font_icon_xs_, dc_paper()));
            }

            std::string cap = is_random ? "Random Order" : clean_stem(walls[static_cast<size_t>(i - 1)].name);
            lv_obj_t* cl = d_label(card, cap.c_str(), f_xs(), dc_ink());
            lv_label_set_long_mode(cl, LV_LABEL_LONG_DOT);
            lv_obj_set_size(cl, cw - 12, 34);
            lv_obj_align(cl, LV_ALIGN_BOTTOM_MID, 0, -4);
            lv_obj_set_style_text_align(cl, LV_TEXT_ALIGN_CENTER, 0);

            lv_obj_set_user_data(card, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
            lv_obj_add_event_cb(card, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                size_t idx = reinterpret_cast<size_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                if (idx == 0) {
                    a->cfg_.selected_wallpaper = "__random__";
                    a->cfg_.sleep_style = 1;
                    a->hal_.set_preserve_sleep_on_poweroff(true);
                    a->save_config();
                    a->show_screen(ScreenId::WallpaperPicker, -1, false);
                    return;
                }
                const auto& ws = a->get_wallpapers();
                if (idx - 1 < ws.size()) {
                    a->cfg_.selected_wallpaper = ws[idx - 1].name;
                    a->cfg_.sleep_style = 1;  // Switch lock screen to Wallpaper automatically
                    a->hal_.set_preserve_sleep_on_poweroff(true);
                    a->save_config();
                    a->queue_active_lockscreen_precache();
                    a->show_screen(ScreenId::WallpaperPicker, -1, false);
                }
            }, LV_EVENT_CLICKED, this);
        }
        // Pre-cache next page's 3x3 thumbnails in background
        if (end < total_items && precache_jobs_.size() < 24) {
            const int nend = std::min(total_items, end + per_page);
            for (int i = end; i < nend && precache_jobs_.size() < 24; ++i) {
                if (i == 0) continue;
                const auto& w = walls[static_cast<size_t>(i - 1)];
                if (cover_cache_.has_disk_cache(w.full_path, cw - 4, th) ||
                    cover_cache_.is_known_missing(w.full_path)) {
                    continue;
                }
                bool dup = false;
                for (const auto& j : precache_jobs_) {
                    if (j.path == w.full_path && j.w == cw - 4 && j.h == th) { dup = true; break; }
                }
                if (!dup) precache_jobs_.push_back(PrecacheJob{w.full_path, cw - 4, th});
            }
        }
    } else {
        // Zero-decode fast filename List Mode (8/page, Random at top)
        lv_obj_set_flex_flow(area, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(area, 10, 0);
        for (int i = start; i < end; ++i) {
            const bool is_random = (i == 0);
            const bool sel = is_random ? (cfg_.selected_wallpaper == "__random__")
                                       : (walls[static_cast<size_t>(i - 1)].name == cfg_.selected_wallpaper);
            lv_obj_t* row = lv_button_create(area);
            lv_obj_set_size(row, kContentW, 84);
            lv_obj_add_style(row, sel ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_color(row, dc_ink(), 0);
            lv_obj_set_style_pad_hor(row, 18, 0);
            lv_obj_set_style_pad_ver(row, 0, 0);
            lv_color_t fg = sel ? dc_paper() : dc_ink();
            lv_color_t sfg = sel ? lv_color_hex(0xDCDCDC) : dc_muted();
            const std::string title = is_random ? "Random Wallpaper" : clean_stem(walls[static_cast<size_t>(i - 1)].name);
            const std::string sub = is_random ? "Picks a different wallpaper each time" : walls[static_cast<size_t>(i - 1)].name;
            lv_obj_align(d_label(row, title.c_str(), f_sm(), fg), LV_ALIGN_TOP_LEFT, 0, 14);
            lv_obj_align(d_label(row, sub.c_str(), f_xs(), sfg), LV_ALIGN_BOTTOM_LEFT, 0, -14);
            if (sel && font_icon_sm_) {
                lv_obj_align(d_icon(row, icons::ICON_CHECK, font_icon_sm_, dc_paper()), LV_ALIGN_RIGHT_MID, 0, 0);
            }
            lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
            lv_obj_add_event_cb(row, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                size_t idx = reinterpret_cast<size_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                if (idx == 0) {
                    a->cfg_.selected_wallpaper = "__random__";
                    a->cfg_.sleep_style = 1;
                    a->hal_.set_preserve_sleep_on_poweroff(true);
                    a->save_config();
                    a->show_screen(ScreenId::WallpaperPicker, -1, false);
                    return;
                }
                const auto& ws = a->get_wallpapers();
                if (idx - 1 < ws.size()) {
                    a->cfg_.selected_wallpaper = ws[idx - 1].name;
                    a->cfg_.sleep_style = 1;
                    a->hal_.set_preserve_sleep_on_poweroff(true);
                    a->save_config();
                    a->queue_active_lockscreen_precache();
                    a->show_screen(ScreenId::WallpaperPicker, -1, false);
                }
            }, LV_EVENT_CLICKED, this);
        }
    }

    // Bottom Pagination Bar
    lv_obj_t* pfoot = lv_obj_create(root_);
    lv_obj_set_size(pfoot, kDisplayWidth, 74);
    lv_obj_align(pfoot, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_style(pfoot, &st_flat_, 0);
    lv_obj_clear_flag(pfoot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_side(pfoot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(pfoot, 1, 0);
    lv_obj_set_style_border_color(pfoot, dc_rule(), 0);
    lv_obj_set_style_pad_hor(pfoot, 28, 0);

    auto mk_wp = [&](const char* txt, bool en, lv_align_t al, int delta) {
        lv_obj_t* b = lv_button_create(pfoot);
        lv_obj_set_size(b, 144, 48);
        lv_obj_align(b, al, 0, 0);
        lv_obj_add_style(b, en ? &st_btn_ : &st_row_, 0);
        if (!en) {
            lv_obj_set_style_bg_color(b, lv_color_hex(0xEBEBEB), 0);
            lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(b, 1, 0);
            lv_obj_set_style_border_color(b, lv_color_hex(0xC2C2C2), 0);
        } else {
            lv_obj_set_style_border_color(b, dc_ink(), 0);
        }
        lv_obj_set_style_radius(b, 24, 0);
        lv_obj_center(d_label(b, txt, f_sm(), en ? dc_ink() : lv_color_hex(0x969696)));
        if (en) {
            lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
            lv_obj_add_event_cb(b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                const int d = static_cast<int>(reinterpret_cast<intptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                if (a->turn_list_page(a->wallpaper_page_, a->wallpaper_total_pages_, d)) {
                    a->show_screen(ScreenId::WallpaperPicker, -1, false);
                }
            }, LV_EVENT_CLICKED, this);
        } else {
            lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
        }
    };
    mk_wp("‹ Prev", wallpaper_page_ > 0, LV_ALIGN_LEFT_MID, -1);
    char wp_buf[32];
    std::snprintf(wp_buf, sizeof(wp_buf), "%d / %d", wallpaper_page_ + 1, wallpaper_total_pages_);
    lv_obj_align(d_label(pfoot, wp_buf, f_md(), dc_ink()), LV_ALIGN_CENTER, 0, 0);
    mk_wp("Next ›", wallpaper_page_ + 1 < wallpaper_total_pages_, LV_ALIGN_RIGHT_MID, +1);
}


}  // namespace avocado

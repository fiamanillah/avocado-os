#include "avocado/ui/reader/reader_internal.h"

namespace avocado {

void AvocadoApp::build_reader_modal_hub(ReaderModal modal, int vw, int vh) {
    // =========================================================================
    // 1. CENTER-TAP READER COMMAND HUB (Top Bar + Chapter + 3x 10-Box Steppers + 5x3 Grid)
    // =========================================================================
    if (modal == ReaderModal::Controls) {
        // Top Command Bar (< Library | Chapter & Book Title | Quick Bookmark)
        lv_obj_t* top_bar = lv_obj_create(reader_modal_backdrop_);
        lv_obj_set_size(top_bar, vw, 78);
        lv_obj_align(top_bar, LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_add_style(top_bar, &st_flat_, 0);
        lv_obj_clear_flag(top_bar, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_border_side(top_bar, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(top_bar, 2, 0);
        lv_obj_set_style_border_color(top_bar, rc_ink(), 0);
        lv_obj_set_style_pad_hor(top_bar, 18, 0);

        lv_obj_t* lib_b = lv_button_create(top_bar);
        lv_obj_set_size(lib_b, 134, 48);
        lv_obj_align(lib_b, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_add_style(lib_b, &st_row_, 0);
        lv_obj_set_style_border_color(lib_b, rc_ink(), 0);
        lv_obj_set_style_radius(lib_b, 10, 0);
        lv_obj_set_style_pad_hor(lib_b, 10, 0);
        lv_obj_set_flex_flow(lib_b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(lib_b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(lib_b, 4, 0);
        if (font_icon_sm_) r_icon(lib_b, icons::ICON_CHEVRON_LEFT, font_icon_sm_, rc_ink());
        r_label(lib_b, "Library", f_sm(), rc_ink());
        lv_obj_add_event_cb(lib_b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->close_reader_modal(false);
            a->save_current_progress();
            a->request_open_library();
        }, LV_EVENT_CLICKED, this);

        const int title_max_w = std::max(180, vw - 250);
        std::string ch_t = reader_current_chapter_title();
        lv_obj_t* ct = make_ui_text(top_bar, ch_t.c_str(), f_sm(), rc_ink(), title_max_w, 1, LV_TEXT_ALIGN_LEFT);
        lv_obj_align(ct, LV_ALIGN_TOP_LEFT, 150, 10);

        lv_obj_t* bt = make_ui_text(top_bar, book_.meta().title.c_str(), f_xs(), rc_muted(), title_max_w, 1, LV_TEXT_ALIGN_LEFT);
        lv_obj_align(bt, LV_ALIGN_BOTTOM_LEFT, 150, -10);

        bool bmed = is_current_page_bookmarked();
        lv_obj_t* bm_b = lv_button_create(top_bar);
        lv_obj_set_size(bm_b, 52, 48);
        lv_obj_align(bm_b, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_style(bm_b, bmed ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_color(bm_b, rc_ink(), 0);
        lv_obj_set_style_radius(bm_b, 10, 0);
        lv_obj_set_style_pad_all(bm_b, 0, 0);
        if (font_icon_md_) {
            lv_obj_center(r_icon(bm_b, icons::ICON_BOOKMARK, font_icon_md_, bmed ? rc_paper() : rc_ink()));
        } else {
            lv_obj_center(r_label(bm_b, bmed ? "*" : "+", f_sm(), bmed ? rc_paper() : rc_ink()));
        }
        lv_obj_add_event_cb(bm_b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->toggle_current_bookmark();
            const bool now_bm = a->is_current_page_bookmarked();
            if (a->reader_bmk_icon_) {
                if (now_bm) lv_obj_clear_flag(a->reader_bmk_icon_, LV_OBJ_FLAG_HIDDEN);
                else lv_obj_add_flag(a->reader_bmk_icon_, LV_OBJ_FLAG_HIDDEN);
            }
            auto* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
            lv_obj_set_style_bg_color(btn, now_bm ? rc_ink() : rc_paper(), 0);
            if (lv_obj_t* ch = lv_obj_get_child(btn, 0)) {
                lv_obj_set_style_text_color(ch, now_bm ? rc_paper() : rc_ink(), 0);
            }
        }, LV_EVENT_CLICKED, this);

        // Bottom Control Hub (Chapter Stepper + Compact 3-Stepper Strip + 4x2 Icon Action Grid)
        const int inner_w = vw - 40;
        lv_obj_t* hub = lv_obj_create(reader_modal_backdrop_);
        lv_obj_set_size(hub, vw, LV_SIZE_CONTENT);
        lv_obj_align(hub, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_style(hub, &st_flat_, 0);
        lv_obj_clear_flag(hub, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_border_side(hub, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(hub, 2, 0);
        lv_obj_set_style_border_color(hub, rc_ink(), 0);
        lv_obj_set_style_pad_hor(hub, 20, 0);
        lv_obj_set_style_pad_top(hub, 12, 0);
        lv_obj_set_style_pad_bottom(hub, 14, 0);
        lv_obj_set_flex_flow(hub, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(hub, 10, 0);

        if (!reader_toast_.empty()) {
            lv_obj_t* tl = r_label(hub, reader_toast_.c_str(), f_xs(), rc_ink());
            lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_width(tl, inner_w);
            reader_toast_.clear();
        }

        // Row 1: Chapter Stepper (< Chapter | Chapter X/Y · Page A/B | Chapter >)
        lv_obj_t* crow = lv_obj_create(hub);
        lv_obj_set_size(crow, inner_w, 54);
        lv_obj_add_style(crow, &st_flat_, 0);
        lv_obj_clear_flag(crow, LV_OBJ_FLAG_SCROLLABLE);

        auto mk_ch_btn = [&](const char* txt, bool left, lv_align_t al, int delta) {
            const int tgt = cur_chapter_ + delta;
            const bool en = (tgt >= 0 && tgt < book_.chapter_count());
            lv_color_t fg = en ? rc_ink() : rc_muted();
            lv_obj_t* b = lv_button_create(crow);
            lv_obj_set_size(b, 152, 46);
            lv_obj_align(b, al, 0, 0);
            lv_obj_add_style(b, &st_row_, 0);
            lv_obj_set_style_border_color(b, fg, 0);
            lv_obj_set_style_radius(b, 10, 0);
            lv_obj_set_style_pad_hor(b, 10, 0);
            lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(b, 4, 0);
            if (!en) lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
            if (left && font_icon_xs_) r_icon(b, icons::ICON_CHEVRON_LEFT, font_icon_xs_, fg);
            r_label(b, txt, f_sm(), fg);
            if (!left && font_icon_xs_) r_icon(b, icons::ICON_CHEVRON_RIGHT, font_icon_xs_, fg);
            lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
            lv_obj_add_event_cb(b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int d = static_cast<int>(reinterpret_cast<intptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                const int tgt = a->cur_chapter_ + d;
                if (tgt >= 0 && tgt < a->book_.chapter_count()) {
                    a->jump_to_chapter(tgt, 0);
                }
            }, LV_EVENT_CLICKED, this);
        };
        mk_ch_btn("Chapter", true, LV_ALIGN_LEFT_MID, -1);
        mk_ch_btn("Chapter", false, LV_ALIGN_RIGHT_MID, +1);

        lv_obj_t* cinfo = lv_obj_create(crow);
        lv_obj_set_size(cinfo, std::max(180, inner_w - 320), 50);
        lv_obj_align(cinfo, LV_ALIGN_CENTER, 0, 0);
        lv_obj_add_style(cinfo, &st_flat_, 0);
        lv_obj_clear_flag(cinfo, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(cinfo, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(cinfo, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(cinfo, 2, 0);

        char ch_buf[40], pg_buf[40];
        std::snprintf(ch_buf, sizeof(ch_buf), "Chapter %d/%d", cur_chapter_ + 1, std::max(1, book_.chapter_count()));
        std::snprintf(pg_buf, sizeof(pg_buf), "Page %d/%zu", cur_page_ + 1, std::max<size_t>(1, cur_pages_.size()));
        reader_hub_ch_lbl_ = r_label(cinfo, ch_buf, f_sm(), rc_ink());
        reader_hub_pg_lbl_ = r_label(cinfo, pg_buf, f_xs(), rc_muted());

        // Row 2: Compact 3-Stepper Quick Strip (Light, Warmth, Text Size in one clean horizontal row)
        auto reader_stepper_cb = [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            uintptr_t pk = reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
            uint8_t k = static_cast<uint8_t>((pk >> 8) & 0xFF);
            uint8_t code = static_cast<uint8_t>(pk & 0xFF);  // 0=minus, 1=plus, 2=icon quick-toggle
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
                    v = (code == 0) ? std::max(0, v - 10) : std::min(100, v + 10);
                    fl.brightness = static_cast<uint8_t>(v);
                    fl.enabled = (v > 0);
                    if (fl.brightness > 0) a->prev_brightness_ = fl.brightness;
                }
                a->cfg_.frontlight = fl;
                a->hal_.set_frontlight(fl);
                a->mark_config_dirty();
                a->update_reader_hub_stepper_in_place(0, std::to_string(fl.enabled ? fl.brightness : 0) + "%");
            } else if (k == 1) {
                auto fl = a->hal_.get_frontlight();
                if (code == 2) {
                    fl.warmth = (fl.warmth >= 50) ? 0 : 100;
                } else {
                    int v = fl.warmth;
                    v = (code == 0) ? std::max(0, v - 10) : std::min(100, v + 10);
                    fl.warmth = static_cast<uint8_t>(v);
                }
                a->cfg_.frontlight = fl;
                a->hal_.set_frontlight(fl);
                a->mark_config_dirty();
                a->update_reader_hub_stepper_in_place(1, std::to_string(fl.warmth) + "%");
            } else {
                bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                auto& fs_ref = pb ? a->book_prog_.fmt.font_size : a->cfg_.reading_font_size;
                int v = fs_ref;
                if (code == 2) v = 28;
                else if (code == 0) v = std::max(18, v - 2);
                else v = std::min(44, v + 2);
                fs_ref = static_cast<uint8_t>(v);
                a->update_reader_hub_stepper_in_place(2, std::to_string(fs_ref));
                if (pb) a->mark_progress_dirty(); else a->mark_config_dirty();
                a->schedule_reader_repaginate(220);
            }
        };

        auto fl = hal_.get_frontlight();
        const uint8_t cur_fs = active_reading_font_size();
        const int br_cur = fl.enabled ? fl.brightness : 0;

        lv_obj_t* srow = lv_obj_create(hub);
        lv_obj_set_size(srow, inner_w, 52);
        lv_obj_add_style(srow, &st_flat_, 0);
        lv_obj_clear_flag(srow, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(srow, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(srow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        struct PillDef { const char* ic; std::string val; bool can_dec; bool can_inc; uint8_t k; };
        const PillDef pills[3] = {
            {icons::ICON_SUN, std::to_string(br_cur) + "%", br_cur > 0, br_cur < 100, 0},
            {icons::ICON_FLAME, std::to_string(fl.warmth) + "%", fl.warmth > 0, fl.warmth < 100, 1},
            {icons::ICON_TYPE, std::to_string(cur_fs), cur_fs > 18, cur_fs < 44, 2},
        };
        const int pill_w = (inner_w - 16) / 3;
        for (const auto& pd : pills) {
            lv_obj_t* card = lv_obj_create(srow);
            lv_obj_set_size(card, pill_w, 48);
            lv_obj_add_style(card, &st_row_, 0);
            lv_obj_set_style_border_color(card, rc_ink(), 0);
            lv_obj_set_style_radius(card, 10, 0);
            lv_obj_set_style_pad_hor(card, 6, 0);
            lv_obj_set_style_pad_ver(card, 0, 0);
            lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

            lv_obj_t* ic_btn = lv_button_create(card);
            lv_obj_set_size(ic_btn, 32, 36);
            lv_obj_set_style_bg_opa(ic_btn, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(ic_btn, 0, 0);
            lv_obj_set_style_shadow_width(ic_btn, 0, 0);
            lv_obj_set_style_pad_all(ic_btn, 0, 0);
            if (font_icon_xs_) lv_obj_center(r_icon(ic_btn, pd.ic, font_icon_xs_, rc_ink()));
            lv_obj_set_user_data(ic_btn, reinterpret_cast<void*>(static_cast<uintptr_t>((pd.k << 8) | 2u)));
            lv_obj_add_event_cb(ic_btn, reader_stepper_cb, LV_EVENT_CLICKED, this);

            lv_obj_t* dm = lv_button_create(card);
            lv_obj_set_size(dm, 38, 36);
            lv_obj_set_style_radius(dm, 8, 0);
            lv_obj_set_style_pad_all(dm, 0, 0);
            lv_obj_set_ext_click_area(dm, 4);
            lv_obj_center(r_label(dm, "-", f_md(), rc_ink()));
            apply_stepper_btn_state(dm, pd.can_dec);
            lv_obj_set_user_data(dm, reinterpret_cast<void*>(static_cast<uintptr_t>((pd.k << 8) | 0u)));
            lv_obj_add_event_cb(dm, reader_stepper_cb, LV_EVENT_CLICKED, this);
            reader_hub_dec_[pd.k] = dm;

            reader_hub_vals_[pd.k] = r_label(card, pd.val.c_str(), f_xs(), rc_ink());

            lv_obj_t* dp = lv_button_create(card);
            lv_obj_set_size(dp, 38, 36);
            lv_obj_set_style_radius(dp, 8, 0);
            lv_obj_set_style_pad_all(dp, 0, 0);
            lv_obj_set_ext_click_area(dp, 4);
            lv_obj_center(r_label(dp, "+", f_md(), rc_ink()));
            apply_stepper_btn_state(dp, pd.can_inc);
            lv_obj_set_user_data(dp, reinterpret_cast<void*>(static_cast<uintptr_t>((pd.k << 8) | 1u)));
            lv_obj_add_event_cb(dp, reader_stepper_cb, LV_EVENT_CLICKED, this);
            reader_hub_inc_[pd.k] = dp;
        }

        // Subtle divider before clean 4x2 Essential Action Grid (8 spacious controls)
        lv_obj_t* div = lv_obj_create(hub);
        lv_obj_set_size(div, inner_w, 1);
        lv_obj_set_style_bg_color(div, rc_rule(), 0);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(div, 0, 0);

        lv_obj_t* grid = lv_obj_create(hub);
        lv_obj_set_size(grid, inner_w, LV_SIZE_CONTENT);
        lv_obj_add_style(grid, &st_flat_, 0);
        lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_row(grid, 10, 0);
        lv_obj_set_style_pad_column(grid, 12, 0);

        struct ActDef { const char* icon; const char* label; bool active; int id; };
        const ActDef acts[8] = {
            {icons::ICON_LIST, "Contents", false, 0},
            {icons::ICON_BOOKMARK, "Marks", false, 1},
            {icons::ICON_SEARCH, "Search", false, 2},
            {icons::ICON_BOOK_A, "Dictionary", false, 3},
            {icons::ICON_TYPE, "Display", false, 4},
            {cfg_.dark_mode ? icons::ICON_SUN : icons::ICON_MOON, cfg_.dark_mode ? "Light Page" : "Dark Page", cfg_.dark_mode, 5},
            {icons::ICON_REFRESH, "Refresh", false, 6},
            {icons::ICON_SETTINGS, "Settings", false, 7},
        };

        for (const auto& ac : acts) {
            lv_obj_t* cell = lv_button_create(grid);
            lv_obj_set_size(cell, (inner_w - 36) / 4, 80);
            lv_obj_add_style(cell, ac.active ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_color(cell, rc_ink(), 0);
            lv_obj_set_style_radius(cell, 12, 0);
            lv_obj_set_style_pad_hor(cell, 6, 0);
            lv_obj_set_style_pad_ver(cell, 0, 0);
            lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(cell, 6, 0);
            if (ac.id == 5) reader_hub_dark_btn_ = cell;

            lv_color_t fg = ac.active ? rc_paper() : rc_ink();
            if (font_icon_md_) {
                r_icon(cell, ac.icon, font_icon_md_, fg);
            }
            r_label(cell, ac.label, f_xs(), fg);

            lv_obj_set_user_data(cell, reinterpret_cast<void*>(static_cast<uintptr_t>(ac.id)));
            lv_obj_add_event_cb(cell, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int id = static_cast<int>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                switch (id) {
                    case 0: a->open_reader_toc(); break;
                    case 1: a->open_reader_marks(0); break;
                    case 2: a->reader_open_search_keyboard(); break;
                    case 3:
                        if (a->dict_query_.empty()) {
                            a->close_reader_modal(false);
                            KeyboardConfig kc;
                            kc.title = "Dictionary Lookup";
                            kc.placeholder = "Type a word...";
                            kc.submit_label = "Lookup";
                            kc.max_length = 48;
                            kc.on_submit = [a](const std::string& w) {
                                if (!w.empty()) a->show_dictionary_lookup(w);
                            };
                            a->open_keyboard(kc);
                        } else {
                            a->show_dictionary_lookup(a->dict_query_);
                        }
                        break;
                    case 4: a->open_reader_display(0); break;
                    case 5:
                        a->cfg_.dark_mode = !a->cfg_.dark_mode;
                        a->save_config();
                        a->hal_.request_full_refresh();
                        a->reader_refresh_page_only();
                        a->update_reader_hub_dark_btn_in_place();
                        break;
                    case 6:
                        a->close_reader_modal(true);
                        break;
                    case 7:
                        a->close_reader_modal(false);
                        a->save_current_progress();
                        a->show_screen(ScreenId::Settings);
                        break;
                    default: break;
                }
            }, LV_EVENT_CLICKED, this);
        }
        return;
    }

    // =========================================================================
    // 2. 4-TAB LIVE DISPLAY SHEET (Text | Layout | Page | Page turn)
    // =========================================================================
    if (modal == ReaderModal::Display) {
        lv_obj_t* sheet = lv_obj_create(reader_modal_backdrop_);
        reader_display_sheet_ = sheet;
        lv_obj_set_size(sheet, vw, LV_SIZE_CONTENT);
        lv_obj_align(sheet, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_style(sheet, &st_flat_, 0);
        lv_obj_clear_flag(sheet, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(sheet, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_set_style_border_side(sheet, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(sheet, 2, 0);
        lv_obj_set_style_border_color(sheet, rc_ink(), 0);
        lv_obj_set_style_pad_hor(sheet, 22, 0);
        lv_obj_set_style_pad_top(sheet, 12, 0);
        lv_obj_set_style_pad_bottom(sheet, 18, 0);
        lv_obj_set_flex_flow(sheet, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(sheet, 12, 0);

        // Top Tab Bar: Text | Spacing | Page | Turn   [ X ]
        lv_obj_t* thdr = lv_obj_create(sheet);
        lv_obj_set_size(thdr, vw - 44, 54);
        lv_obj_add_style(thdr, &st_flat_, 0);
        lv_obj_clear_flag(thdr, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_border_side(thdr, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(thdr, 1, 0);
        lv_obj_set_style_border_color(thdr, rc_rule(), 0);
        lv_obj_add_flag(thdr, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_clear_flag(thdr, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_flex_flow(thdr, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(thdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        const char* tab_names[] = {"Text", "Spacing", "Page", "Turn"};
        const char* tab_icons[] = {icons::ICON_TYPE, icons::ICON_SLIDERS, icons::ICON_FILE_TEXT, icons::ICON_BOOK_OPEN};
        for (int ti = 0; ti < 4; ++ti) {
            bool active = (reader_display_tab_ == ti);
            lv_obj_t* tb = lv_button_create(thdr);
            reader_display_tabs_[ti] = tb;
            lv_obj_set_size(tb, LV_SIZE_CONTENT, 46);
            lv_obj_set_style_bg_opa(tb, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_side(tb, LV_BORDER_SIDE_BOTTOM, 0);
            lv_obj_set_style_border_width(tb, active ? 3 : 0, 0);
            lv_obj_set_style_border_color(tb, rc_ink(), 0);
            lv_obj_set_style_radius(tb, 0, 0);
            lv_obj_set_style_shadow_width(tb, 0, 0);
            lv_obj_set_style_pad_hor(tb, 8, 0);
            lv_obj_set_style_pad_ver(tb, 4, 0);
            lv_obj_set_ext_click_area(tb, 6);
            lv_obj_set_flex_flow(tb, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(tb, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(tb, 6, 0);
            lv_color_t tc = active ? rc_ink() : rc_muted();
            if (font_icon_xs_) r_icon(tb, tab_icons[ti], font_icon_xs_, tc);
            r_label(tb, tab_names[ti], f_sm(), tc);
            lv_obj_set_user_data(tb, reinterpret_cast<void*>(static_cast<uintptr_t>(ti)));
            lv_obj_add_event_cb(tb, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int t = static_cast<int>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->open_reader_display(t);
            }, LV_EVENT_CLICKED, this);
        }

        lv_obj_t* xbtn = lv_button_create(thdr);
        lv_obj_set_size(xbtn, 54, 48);
        lv_obj_add_style(xbtn, &st_row_, 0);
        lv_obj_set_style_border_color(xbtn, rc_ink(), 0);
        lv_obj_set_style_radius(xbtn, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_all(xbtn, 0, 0);
        lv_obj_set_ext_click_area(xbtn, 16);
        lv_obj_clear_flag(xbtn, LV_OBJ_FLAG_GESTURE_BUBBLE);
        if (font_icon_xs_) lv_obj_center(r_icon(xbtn, icons::ICON_CLOSE, font_icon_xs_, rc_ink()));
        lv_obj_add_event_cb(xbtn, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_reader_modal();
        }, LV_EVENT_CLICKED, this);

        reader_display_body_ = lv_obj_create(sheet);
        lv_obj_set_size(reader_display_body_, vw - 44, LV_SIZE_CONTENT);
        lv_obj_add_style(reader_display_body_, &st_flat_, 0);
        lv_obj_clear_flag(reader_display_body_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(reader_display_body_, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(reader_display_body_, 12, 0);
        populate_reader_display_body();
        return;
    }

    // Helper for full-screen Reader sub-screens (StatusLines, Toc, Marks, Search, Dictionary)
    // =========================================================================
    // 3. 3-ZONE STATUS BAR CUSTOMIZER (Live Preview + True Left / Center / Right)
    // =========================================================================
    if (modal == ReaderModal::StatusLines) {
        build_reader_sub_header("Status Bar");

        lv_obj_t* body = lv_obj_create(reader_modal_backdrop_);
        lv_obj_set_size(body, vw - 48, vh - 96);
        lv_obj_align(body, LV_ALIGN_TOP_MID, 0, 90);
        lv_obj_add_style(body, &st_flat_, 0);
        lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(body, 14, 0);
        lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);

        // Live 3-Zone Preview Card (kept in reader_display_sheet_ for in-place updates)
        lv_obj_t* pcard = lv_obj_create(body);
        lv_obj_set_size(pcard, vw - 48, 152);
        lv_obj_add_style(pcard, &st_row_, 0);
        lv_obj_set_style_border_color(pcard, rc_ink(), 0);
        lv_obj_set_style_pad_all(pcard, 0, 0);
        lv_obj_clear_flag(pcard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(pcard, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(pcard, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        reader_display_sheet_ = pcard;

        auto mk_pill_row = [&]() {
            lv_obj_t* r = lv_obj_create(body);
            lv_obj_set_size(r, vw - 48, 46);
            lv_obj_add_style(r, &st_flat_, 0);
            lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(r, 10, 0);
            return r;
        };

        auto add_pill_btn = [&](lv_obj_t* parent, const std::string& txt, bool solid,
                                uintptr_t tag, lv_event_cb_t cb) {
            lv_obj_t* b = lv_button_create(parent);
            lv_obj_set_height(b, 42);
            lv_obj_add_style(b, solid ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_border_color(b, rc_ink(), 0);
            lv_obj_set_style_radius(b, 20, 0);
            lv_obj_set_style_pad_hor(b, 16, 0);
            lv_obj_set_style_pad_ver(b, 0, 0);
            lv_obj_center(r_label(b, txt.c_str(), f_sm(), solid ? rc_paper() : rc_ink()));
            lv_obj_set_user_data(b, reinterpret_cast<void*>(tag));
            lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
        };

        // Master Show / Hide + Progress Line row
        lv_obj_t* mr = mk_pill_row();
        reader_disp_inc_[0] = mr;
        add_pill_btn(mr, "Show", cfg_.reader_status.show_all, 1, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.reader_status.show_all = true;
            a->refresh_status_lines_modal_in_place();
            a->mark_config_dirty();
            a->schedule_reader_repaginate(180);
        });
        add_pill_btn(mr, "Hide all", !cfg_.reader_status.show_all, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.reader_status.show_all = false;
            a->refresh_status_lines_modal_in_place();
            a->mark_config_dirty();
            a->schedule_reader_repaginate(180);
        });
        add_pill_btn(mr, cfg_.reader_status.progress_line ? "Progress: On" : "Progress: Off",
                     cfg_.reader_status.progress_line, 2, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.reader_status.progress_line = !a->cfg_.reader_status.progress_line;
            a->refresh_status_lines_modal_in_place();
            a->mark_config_dirty();
            a->schedule_reader_repaginate(180);
        });

        // Zone stepper builder (packs bar_idx [0=top,1=footer], zone [0..2], dir [0=-1,1=+1])
        auto add_zone_group = [&](const char* group_title, int bar_idx,
                                  const std::array<StatusSlot, 3>& zones) {
            r_label(body, group_title, f_xs(), rc_muted());
            const char* znames[3] = {"Left", "Center", "Right"};
            for (int zi = 0; zi < 3; ++zi) {
                lv_obj_t* r = lv_obj_create(body);
                lv_obj_set_size(r, vw - 48, 56);
                lv_obj_add_style(r, &st_row_, 0);
                lv_obj_set_style_border_color(r, rc_ink(), 0);
                lv_obj_set_style_pad_hor(r, 16, 0);
                lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
                lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

                r_label(r, znames[zi], f_sm(), rc_ink());

                lv_obj_t* cg = lv_obj_create(r);
                lv_obj_set_size(cg, LV_SIZE_CONTENT, 44);
                lv_obj_add_style(cg, &st_flat_, 0);
                lv_obj_clear_flag(cg, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_set_flex_flow(cg, LV_FLEX_FLOW_ROW);
                lv_obj_set_flex_align(cg, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
                lv_obj_set_style_pad_column(cg, 8, 0);

                auto mk_zbtn = [&](const char* sym, int dir_bit) {
                    lv_obj_t* b = lv_button_create(cg);
                    lv_obj_set_size(b, 48, 40);
                    lv_obj_add_style(b, &st_row_, 0);
                    lv_obj_set_style_border_width(b, 2, 0);
                    lv_obj_set_style_border_color(b, rc_ink(), 0);
                    lv_obj_set_style_radius(b, 8, 0);
                    lv_obj_set_style_pad_all(b, 0, 0);
                    lv_obj_center(r_label(b, sym, f_sm(), rc_ink()));
                    uintptr_t pk = (static_cast<uintptr_t>(bar_idx) << 4) |
                                   (static_cast<uintptr_t>(zi) << 1) |
                                   static_cast<uintptr_t>(dir_bit & 1);
                    lv_obj_set_user_data(b, reinterpret_cast<void*>(pk));
                    lv_obj_add_event_cb(b, [](lv_event_t* e) {
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        uintptr_t p = reinterpret_cast<uintptr_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                        int bi = static_cast<int>((p >> 4) & 1);
                        int z = static_cast<int>((p >> 1) & 3);
                        int d = (p & 1) ? +1 : -1;
                        auto& arr = (bi == 0) ? a->cfg_.reader_status.top : a->cfg_.reader_status.footer;
                        arr[static_cast<size_t>(z)] = StatusBarConfig::cycle_slot(arr[static_cast<size_t>(z)], d);
                        a->refresh_status_lines_modal_in_place();
                        a->mark_config_dirty();
                        a->schedule_reader_repaginate(180);
                    }, LV_EVENT_CLICKED, this);
                };

                mk_zbtn("<", 0);
                lv_obj_t* vl = r_label(cg, StatusBarConfig::slot_name(zones[static_cast<size_t>(zi)]),
                                       f_sm(), zones[static_cast<size_t>(zi)] == StatusSlot::None ? rc_muted() : rc_ink());
                lv_obj_set_width(vl, 152);
                lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_CENTER, 0);
                reader_disp_val_[bar_idx * 3 + zi] = vl;
                mk_zbtn(">", 1);
            }
        };

        add_zone_group("TOP BAR (Left · True Center · Right)", 0, cfg_.reader_status.top);
        add_zone_group("FOOTER (Left · True Center · Right)", 1, cfg_.reader_status.footer);

        // Style (Icons & text / Icons / Text)
        r_label(body, "Style", f_xs(), rc_muted());
        lv_obj_t* str = mk_pill_row();
        reader_disp_inc_[1] = str;
        const char* st_names[] = {"Icons & text", "Icons only", "Text only"};
        for (int si = 0; si < 3; ++si) {
            add_pill_btn(str, st_names[si], cfg_.reader_status.style == si, static_cast<uintptr_t>(si),
                         [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                a->cfg_.reader_status.style = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->refresh_status_lines_modal_in_place();
                a->mark_config_dirty();
                a->schedule_reader_page_refresh(120);
            });
        }

        // Font size (Small / Medium)
        r_label(body, "Size", f_xs(), rc_muted());
        lv_obj_t* fsr = mk_pill_row();
        reader_disp_inc_[2] = fsr;
        add_pill_btn(fsr, "Small", cfg_.reader_status.font_size == 0, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.reader_status.font_size = 0;
            a->refresh_status_lines_modal_in_place();
            a->mark_config_dirty();
            a->schedule_reader_repaginate(180);
        });
        add_pill_btn(fsr, "Medium", cfg_.reader_status.font_size == 1, 1, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.reader_status.font_size = 1;
            a->refresh_status_lines_modal_in_place();
            a->mark_config_dirty();
            a->schedule_reader_repaginate(180);
        });
        refresh_status_lines_modal_in_place();
        return;
    }

}

void AvocadoApp::refresh_status_lines_modal_in_place() {
    if (reader_modal_ != ReaderModal::StatusLines) return;
    if (reader_display_sheet_) {
        const int vw = reader_view_w();
        lv_obj_clean(reader_display_sheet_);
        if (cfg_.reader_status.has_top()) {
            render_reader_status_line(reader_display_sheet_, cfg_.reader_status.top, true,
                                      cfg_.reader_status.font_size == 1 ? 42 : 36, false);
        } else {
            lv_obj_t* sp = lv_obj_create(reader_display_sheet_);
            lv_obj_set_size(sp, 10, 12);
            lv_obj_set_style_bg_opa(sp, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(sp, 0, 0);
        }

        lv_obj_t* mid_lbl = r_label(reader_display_sheet_, cfg_.reader_status.show_all
                                                               ? "— Live Page Preview · Center Truly Aligned —"
                                                               : "All status bars hidden (Full-screen reading)",
                                    f_xs(), rc_muted());
        lv_obj_set_style_text_align(mid_lbl, LV_TEXT_ALIGN_CENTER, 0);

        lv_obj_t* pbot = lv_obj_create(reader_display_sheet_);
        lv_obj_set_size(pbot, vw - 52, LV_SIZE_CONTENT);
        lv_obj_add_style(pbot, &st_flat_, 0);
        lv_obj_clear_flag(pbot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(pbot, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(pbot, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(pbot, 2, 0);
        if (cfg_.reader_status.show_all && cfg_.reader_status.progress_line) {
            ui::progress_bar(pbot, vw - 84, 5, cfg_.current_book_progress, 2,
                             lv_color_hex(0xDCDCDC), lv_color_hex(0x888888));
        }
        if (cfg_.reader_status.has_footer()) {
            render_reader_status_line(pbot, cfg_.reader_status.footer, false,
                                      cfg_.reader_status.font_size == 1 ? 42 : 36, false);
        }
    }
    if (reader_disp_inc_[0] && lv_obj_get_child_count(reader_disp_inc_[0]) >= 3) {
        apply_pill_btn_active(lv_obj_get_child(reader_disp_inc_[0], 0), cfg_.reader_status.show_all);
        apply_pill_btn_active(lv_obj_get_child(reader_disp_inc_[0], 1), !cfg_.reader_status.show_all);
        lv_obj_t* pb_btn = lv_obj_get_child(reader_disp_inc_[0], 2);
        if (pb_btn && lv_obj_get_child_count(pb_btn) > 0) {
            lv_label_set_text(lv_obj_get_child(pb_btn, 0),
                              cfg_.reader_status.progress_line ? "Progress: On" : "Progress: Off");
        }
        apply_pill_btn_active(pb_btn, cfg_.reader_status.progress_line);
    }
    for (int bi = 0; bi < 2; ++bi) {
        const auto& arr = (bi == 0) ? cfg_.reader_status.top : cfg_.reader_status.footer;
        for (int zi = 0; zi < 3; ++zi) {
            lv_obj_t* vl = reader_disp_val_[bi * 3 + zi];
            if (!vl) continue;
            const StatusSlot sl = arr[static_cast<size_t>(zi)];
            lv_label_set_text(vl, StatusBarConfig::slot_name(sl));
            lv_obj_set_style_text_color(vl, sl == StatusSlot::None ? rc_muted() : rc_ink(), 0);
        }
    }
    if (reader_disp_inc_[1]) {
        const uint32_t cnt = lv_obj_get_child_count(reader_disp_inc_[1]);
        for (uint32_t i = 0; i < cnt; ++i) {
            apply_pill_btn_active(lv_obj_get_child(reader_disp_inc_[1], i), cfg_.reader_status.style == i);
        }
    }
    if (reader_disp_inc_[2]) {
        const uint32_t cnt = lv_obj_get_child_count(reader_disp_inc_[2]);
        for (uint32_t i = 0; i < cnt; ++i) {
            apply_pill_btn_active(lv_obj_get_child(reader_disp_inc_[2], i), cfg_.reader_status.font_size == i);
        }
    }
}

}  // namespace avocado

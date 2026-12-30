#include "avocado/ui/reader/reader_internal.h"

namespace avocado {

void AvocadoApp::populate_reader_display_body() {
    if (!reader_display_body_) return;
    lv_obj_clean(reader_display_body_);
    for (int i = 0; i < 6; ++i) {
        reader_disp_val_[i] = nullptr;
        reader_disp_dec_[i] = nullptr;
        reader_disp_inc_[i] = nullptr;
    }
    reader_display_font_val_ = nullptr;
    lv_obj_set_style_pad_row(reader_display_body_, 12, 0);

    lv_obj_t* sheet = reader_display_body_;
    const int disp_w = reader_view_w();
    const int row_h = 52;
    // Scope selector pill row: Per-Book Formatting Memory vs Global Default
    if (book_.is_open() && (reader_display_tab_ == 0 || reader_display_tab_ == 1)) {
        lv_obj_t* sr = lv_obj_create(sheet);
        lv_obj_set_size(sr, disp_w - 44, 42);
        lv_obj_add_style(sr, &st_flat_, 0);
        lv_obj_clear_flag(sr, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(sr, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(sr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        r_label(sr, "Apply to", f_xs(), rc_muted());
        lv_obj_t* sg = lv_obj_create(sr);
        lv_obj_set_size(sg, LV_SIZE_CONTENT, 38);
        lv_obj_add_style(sg, &st_flat_, 0);
        lv_obj_set_flex_flow(sg, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(sg, 6, 0);
        auto mk_scope = [&](const char* lbl, bool active, lv_event_cb_t cb) {
            lv_obj_t* b = lv_button_create(sg);
            lv_obj_set_height(b, 34);
            lv_obj_add_style(b, active ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_border_color(b, rc_ink(), 0);
            lv_obj_set_style_radius(b, 17, 0);
            lv_obj_set_style_pad_hor(b, 12, 0);
            lv_obj_set_style_pad_ver(b, 0, 0);
            lv_obj_center(r_label(b, lbl, f_xs(), active ? rc_paper() : rc_ink()));
            lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
        };
        mk_scope("This Book", reader_scope_per_book_, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (!a->book_prog_.fmt.enabled) {
                a->book_prog_.fmt.enabled = true;
                a->book_prog_.fmt.reading_font = a->cfg_.reading_font;
                a->book_prog_.fmt.font_size = a->cfg_.reading_font_size;
                a->book_prog_.fmt.line_spacing_pct = a->cfg_.line_spacing_pct;
                a->book_prog_.fmt.letter_spacing_px = a->cfg_.letter_spacing_px;
                a->book_prog_.fmt.word_spacing = a->cfg_.word_spacing;
                a->book_prog_.fmt.margin_px = a->cfg_.margin_px;
                a->book_prog_.fmt.margin_y_px = a->cfg_.margin_y_px;
                a->book_prog_.fmt.weight_boost = a->cfg_.weight_boost;
                a->book_prog_.fmt.text_align = a->cfg_.text_align;
                a->book_prog_.fmt.first_line_indent = a->cfg_.first_line_indent;
                a->book_prog_.fmt.paragraph_spacing = a->cfg_.paragraph_spacing;
                a->book_prog_.fmt.para_spacing_px = a->cfg_.para_spacing_px;
                a->save_current_progress();
            }
            a->reader_scope_per_book_ = true;
            a->populate_reader_display_body();
        });
        mk_scope("Global", !reader_scope_per_book_, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->reader_scope_per_book_ = false;
            a->populate_reader_display_body();
        });
        if (book_prog_.fmt.enabled) {
            mk_scope("Reset", false, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                a->book_prog_.fmt.enabled = false;
                a->reader_scope_per_book_ = false;
                a->save_current_progress();
                a->schedule_reader_repaginate(40);
                a->populate_reader_display_body();
            });
        }
    }

    auto mk_row = [&](const char* lbl_txt) -> lv_obj_t* {
        lv_obj_t* r = lv_obj_create(sheet);
        lv_obj_set_size(r, disp_w - 44, row_h);
        lv_obj_add_style(r, &st_flat_, 0);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        if (lbl_txt && lbl_txt[0]) r_label(r, lbl_txt, f_sm(), rc_ink());
        return r;
    };

    auto mk_ctrl_grp = [&](lv_obj_t* row) -> lv_obj_t* {
        lv_obj_t* g = lv_obj_create(row);
        lv_obj_set_size(g, LV_SIZE_CONTENT, row_h - 2);
        lv_obj_add_style(g, &st_flat_, 0);
        lv_obj_clear_flag(g, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(g, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(g, 8, 0);
        return g;
    };

    auto mk_small_btn = [&](lv_obj_t* parent, const char* txt, bool solid, int min_w, lv_event_cb_t cb) {
        lv_obj_t* b = lv_button_create(parent);
        const int bh = 44;
        if (min_w > 0) lv_obj_set_size(b, min_w, bh);
        else lv_obj_set_height(b, bh);
        lv_obj_add_style(b, solid ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, rc_ink(), 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_pad_hor(b, min_w > 0 ? 0 : 12, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_set_ext_click_area(b, 6);
        lv_obj_center(r_label(b, txt, f_sm(), solid ? rc_paper() : rc_ink()));
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
        return b;
    };

    auto add_stepper_row = [&](int slot, const char* name, const std::string& val,
                               const char* left_sym, const char* right_sym,
                               bool can_dec, bool can_inc,
                               lv_event_cb_t dec_cb, lv_event_cb_t inc_cb) {
        lv_obj_t* r = mk_row(name);
        lv_obj_t* g = mk_ctrl_grp(r);
        lv_obj_t* db = mk_small_btn(g, left_sym, false, 52, dec_cb);
        lv_obj_t* vl = r_label(g, val.c_str(), f_sm(), rc_ink());
        lv_obj_set_width(vl, 118);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t* ib = mk_small_btn(g, right_sym, false, 52, inc_cb);
        apply_stepper_btn_state(db, can_dec);
        apply_stepper_btn_state(ib, can_inc);
        if (slot >= 0 && slot < 6) {
            reader_disp_dec_[slot] = db;
            reader_disp_val_[slot] = vl;
            reader_disp_inc_[slot] = ib;
        }
    };

    auto use_pb = [&]() { return reader_scope_per_book_ && book_.is_open() && book_prog_.fmt.enabled; };
    auto& active_font = use_pb() ? book_prog_.fmt.reading_font : cfg_.reading_font;
    auto& active_font_size = use_pb() ? book_prog_.fmt.font_size : cfg_.reading_font_size;
    auto& active_weight = use_pb() ? book_prog_.fmt.weight_boost : cfg_.weight_boost;
    auto& active_line_sp = use_pb() ? book_prog_.fmt.line_spacing_pct : cfg_.line_spacing_pct;
    auto& active_margin_x = use_pb() ? book_prog_.fmt.margin_px : cfg_.margin_px;
    auto& active_margin_y = use_pb() ? book_prog_.fmt.margin_y_px : cfg_.margin_y_px;
    auto& active_align = use_pb() ? book_prog_.fmt.text_align : cfg_.text_align;

    if (reader_display_tab_ == 0) {
        // TAB 0: TEXT (Fonts, Font size, Weight, Line spacing, Alignment)
        if (reader_font_picker_open_) {
            lv_obj_t* r = mk_row("Select Reading Font");
            mk_small_btn(mk_ctrl_grp(r), "Back", false, 0, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                a->reader_font_picker_open_ = false;
                a->populate_reader_display_body();
            });
            const auto& fonts = get_font_entries();
            lv_obj_t* flist = lv_obj_create(sheet);
            lv_obj_set_size(flist, disp_w - 44, 240);
            lv_obj_add_style(flist, &st_flat_, 0);
            lv_obj_set_flex_flow(flist, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_row(flist, 8, 0);
            if (fonts.empty()) {
                lv_obj_t* empty_card = lv_obj_create(flist);
                lv_obj_set_size(empty_card, disp_w - 52, 130);
                lv_obj_add_style(empty_card, &st_row_, 0);
                lv_obj_set_style_border_color(empty_card, rc_ink(), 0);
                lv_obj_set_flex_flow(empty_card, LV_FLEX_FLOW_COLUMN);
                lv_obj_set_flex_align(empty_card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
                lv_obj_set_style_pad_row(empty_card, 6, 0);
                r_label(empty_card, "No custom fonts found in /fonts", f_sm(), rc_ink());
                r_label(empty_card, "Using built-in fallback font", f_xs(), rc_muted());
            } else {
                for (size_t i = 0; i < fonts.size(); ++i) {
                    bool cur = (fonts[i].name == active_font);
                    lv_obj_t* fb = lv_button_create(flist);
                    lv_obj_set_size(fb, disp_w - 52, 50);
                    lv_obj_add_style(fb, cur ? &st_btn_solid_ : &st_row_, 0);
                    lv_obj_set_style_border_color(fb, rc_ink(), 0);
                    lv_obj_align(r_label(fb, fs::path(fonts[i].name).stem().string().c_str(),
                                         f_sm(), cur ? rc_paper() : rc_ink()),
                                 LV_ALIGN_LEFT_MID, 0, 0);
                    lv_obj_set_user_data(fb, reinterpret_cast<void*>(i));
                    lv_obj_add_event_cb(fb, [](lv_event_t* e) {
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        size_t idx = reinterpret_cast<size_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                        const auto& fls = a->get_font_entries();
                        if (idx < fls.size()) {
                            if (a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled) {
                                a->book_prog_.fmt.reading_font = fls[idx].name;
                                a->save_current_progress();
                            } else {
                                a->cfg_.reading_font = fls[idx].name;
                                a->mark_config_dirty();
                            }
                            a->reader_font_picker_open_ = false;
                            a->populate_reader_display_body();
                            a->schedule_reader_repaginate(100);
                        }
                    }, LV_EVENT_CLICKED, this);
                }
            }
        } else {
            lv_obj_t* fr = mk_row("Fonts");
            const bool font_missing = !active_font.empty() && resolve_font_file(active_font).empty();
            std::string fstem = font_missing
                                    ? "Default (Fallback)"
                                    : (active_font.empty() ? "Default" : fs::path(active_font).stem().string());
            if (fstem.size() > 22) fstem = fstem.substr(0, 21) + "…";
            mk_small_btn(mk_ctrl_grp(fr), (fstem + "  ›").c_str(), false, 0, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                a->reader_font_picker_open_ = true;
                a->populate_reader_display_body();
            });

            add_stepper_row(0, "Font size", std::to_string(active_font_size) + " px", "-", "+",
                active_font_size > 18, active_font_size < 44,
                [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                    auto& fs_ref = pb ? a->book_prog_.fmt.font_size : a->cfg_.reading_font_size;
                    if (!a->reader_repaginate_pending_) a->reader_repaginate_old_size_ = fs_ref;
                    if (fs_ref > 18) fs_ref -= 2;
                    if (a->reader_disp_val_[0]) {
                        std::string s = std::to_string(fs_ref) + " px";
                        lv_label_set_text(a->reader_disp_val_[0], s.c_str());
                    }
                    apply_stepper_btn_state(a->reader_disp_dec_[0], fs_ref > 18);
                    apply_stepper_btn_state(a->reader_disp_inc_[0], fs_ref < 44);
                    if (pb) a->save_current_progress(); else a->mark_config_dirty();
                    a->schedule_reader_repaginate(180);
                },
                [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                    auto& fs_ref = pb ? a->book_prog_.fmt.font_size : a->cfg_.reading_font_size;
                    if (!a->reader_repaginate_pending_) a->reader_repaginate_old_size_ = fs_ref;
                    if (fs_ref < 44) fs_ref += 2;
                    if (a->reader_disp_val_[0]) {
                        std::string s = std::to_string(fs_ref) + " px";
                        lv_label_set_text(a->reader_disp_val_[0], s.c_str());
                    }
                    apply_stepper_btn_state(a->reader_disp_dec_[0], fs_ref > 18);
                    apply_stepper_btn_state(a->reader_disp_inc_[0], fs_ref < 44);
                    if (pb) a->save_current_progress(); else a->mark_config_dirty();
                    a->schedule_reader_repaginate(180);
                });
            reader_display_font_val_ = reader_disp_val_[0];

            add_stepper_row(1, "Weight", weight_name(active_weight), "-", "+",
                active_weight > 0, active_weight < 5,
                [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                    auto& w_ref = pb ? a->book_prog_.fmt.weight_boost : a->cfg_.weight_boost;
                    if (w_ref > 0) --w_ref;
                    if (a->reader_disp_val_[1]) lv_label_set_text(a->reader_disp_val_[1], weight_name(w_ref));
                    apply_stepper_btn_state(a->reader_disp_dec_[1], w_ref > 0);
                    apply_stepper_btn_state(a->reader_disp_inc_[1], w_ref < 5);
                    if (pb) a->save_current_progress(); else a->mark_config_dirty();
                    a->schedule_reader_page_refresh(120);
                },
                [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                    auto& w_ref = pb ? a->book_prog_.fmt.weight_boost : a->cfg_.weight_boost;
                    if (w_ref < 5) ++w_ref;
                    if (a->reader_disp_val_[1]) lv_label_set_text(a->reader_disp_val_[1], weight_name(w_ref));
                    apply_stepper_btn_state(a->reader_disp_dec_[1], w_ref > 0);
                    apply_stepper_btn_state(a->reader_disp_inc_[1], w_ref < 5);
                    if (pb) a->save_current_progress(); else a->mark_config_dirty();
                    a->schedule_reader_page_refresh(120);
                });

            add_stepper_row(2, "Line spacing", std::to_string(active_line_sp) + "%", "-", "+",
                active_line_sp > 100, active_line_sp < 180,
                [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                    auto& ls_ref = pb ? a->book_prog_.fmt.line_spacing_pct : a->cfg_.line_spacing_pct;
                    if (ls_ref > 100) ls_ref = std::max<uint8_t>(100, ls_ref - 10);
                    if (a->reader_disp_val_[2]) {
                        std::string s = std::to_string(ls_ref) + "%";
                        lv_label_set_text(a->reader_disp_val_[2], s.c_str());
                    }
                    apply_stepper_btn_state(a->reader_disp_dec_[2], ls_ref > 100);
                    apply_stepper_btn_state(a->reader_disp_inc_[2], ls_ref < 180);
                    if (pb) a->save_current_progress(); else a->mark_config_dirty();
                    a->schedule_reader_repaginate(180);
                },
                [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                    auto& ls_ref = pb ? a->book_prog_.fmt.line_spacing_pct : a->cfg_.line_spacing_pct;
                    if (ls_ref < 180) ls_ref = std::min<uint8_t>(180, ls_ref + 10);
                    if (a->reader_disp_val_[2]) {
                        std::string s = std::to_string(ls_ref) + "%";
                        lv_label_set_text(a->reader_disp_val_[2], s.c_str());
                    }
                    apply_stepper_btn_state(a->reader_disp_dec_[2], ls_ref > 100);
                    apply_stepper_btn_state(a->reader_disp_inc_[2], ls_ref < 180);
                    if (pb) a->save_current_progress(); else a->mark_config_dirty();
                    a->schedule_reader_repaginate(180);
                });

            lv_obj_t* alr = mk_row("Alignment");
            lv_obj_t* alg = mk_ctrl_grp(alr);
            const char* aicons[] = {icons::ICON_ALIGN_LEFT, icons::ICON_ALIGN_JUSTIFY,
                                    icons::ICON_ALIGN_CENTER, icons::ICON_ALIGN_RIGHT};
            const char* afallb[] = {"L", "J", "C", "R"};
            for (int ai = 0; ai < 4; ++ai) {
                bool on = (active_align == ai);
                lv_obj_t* ab = lv_button_create(alg);
                lv_obj_set_size(ab, 54, 42);
                lv_obj_add_style(ab, on ? &st_btn_solid_ : &st_row_, 0);
                lv_obj_set_style_border_width(ab, 2, 0);
                lv_obj_set_style_border_color(ab, rc_ink(), 0);
                lv_obj_set_style_radius(ab, 8, 0);
                lv_obj_set_style_pad_all(ab, 0, 0);
                lv_obj_set_ext_click_area(ab, 6);
                if (font_icon_sm_) lv_obj_center(r_icon(ab, aicons[ai], font_icon_sm_, on ? rc_paper() : rc_ink()));
                else lv_obj_center(r_label(ab, afallb[ai], f_xs(), on ? rc_paper() : rc_ink()));
                lv_obj_set_user_data(ab, reinterpret_cast<void*>(static_cast<uintptr_t>(ai)));
                lv_obj_add_event_cb(ab, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    lv_obj_t* tgt = static_cast<lv_obj_t*>(lv_event_get_target(e));
                    uint8_t val = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(tgt)));
                    bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                    if (pb) {
                        a->book_prog_.fmt.text_align = val;
                        a->save_current_progress();
                    } else {
                        a->cfg_.text_align = val;
                        a->mark_config_dirty();
                    }
                    lv_obj_t* g = lv_obj_get_parent(tgt);
                    for (uint32_t c = 0; c < lv_obj_get_child_count(g); ++c) {
                        apply_pill_btn_active(lv_obj_get_child(g, c), c == val);
                    }
                    a->schedule_reader_repaginate(140);
                }, LV_EVENT_CLICKED, this);
            }
        }
    } else if (reader_display_tab_ == 1) {
        // TAB 1: SPACING (Side margins, Top & bottom, Letter spacing, Word spacing, Paragraphs + inline gap)
        add_stepper_row(2, "Side margins", std::to_string(active_margin_x) + " px", "-", "+",
            active_margin_x > 12, active_margin_x < 68,
            [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                auto& mx_ref = pb ? a->book_prog_.fmt.margin_px : a->cfg_.margin_px;
                mx_ref = static_cast<uint8_t>(std::max(12, static_cast<int>(mx_ref) - 6));
                if (a->reader_disp_val_[2]) {
                    std::string s = std::to_string(mx_ref) + " px";
                    lv_label_set_text(a->reader_disp_val_[2], s.c_str());
                }
                apply_stepper_btn_state(a->reader_disp_dec_[2], mx_ref > 12);
                apply_stepper_btn_state(a->reader_disp_inc_[2], mx_ref < 68);
                if (pb) a->save_current_progress(); else a->mark_config_dirty();
                a->schedule_reader_repaginate(180);
            },
            [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                auto& mx_ref = pb ? a->book_prog_.fmt.margin_px : a->cfg_.margin_px;
                mx_ref = static_cast<uint8_t>(std::min(68, static_cast<int>(mx_ref) + 6));
                if (a->reader_disp_val_[2]) {
                    std::string s = std::to_string(mx_ref) + " px";
                    lv_label_set_text(a->reader_disp_val_[2], s.c_str());
                }
                apply_stepper_btn_state(a->reader_disp_dec_[2], mx_ref > 12);
                apply_stepper_btn_state(a->reader_disp_inc_[2], mx_ref < 68);
                if (pb) a->save_current_progress(); else a->mark_config_dirty();
                a->schedule_reader_repaginate(180);
            });

        add_stepper_row(3, "Top & bottom", std::to_string(active_margin_y) + " px", "-", "+",
            active_margin_y > 8, active_margin_y < 48,
            [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                auto& my_ref = pb ? a->book_prog_.fmt.margin_y_px : a->cfg_.margin_y_px;
                my_ref = static_cast<uint8_t>(std::max(8, static_cast<int>(my_ref) - 4));
                if (a->reader_disp_val_[3]) {
                    std::string s = std::to_string(my_ref) + " px";
                    lv_label_set_text(a->reader_disp_val_[3], s.c_str());
                }
                apply_stepper_btn_state(a->reader_disp_dec_[3], my_ref > 8);
                apply_stepper_btn_state(a->reader_disp_inc_[3], my_ref < 48);
                if (pb) a->save_current_progress(); else a->mark_config_dirty();
                a->schedule_reader_repaginate(180);
            },
            [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                auto& my_ref = pb ? a->book_prog_.fmt.margin_y_px : a->cfg_.margin_y_px;
                my_ref = static_cast<uint8_t>(std::min(48, static_cast<int>(my_ref) + 4));
                if (a->reader_disp_val_[3]) {
                    std::string s = std::to_string(my_ref) + " px";
                    lv_label_set_text(a->reader_disp_val_[3], s.c_str());
                }
                apply_stepper_btn_state(a->reader_disp_dec_[3], my_ref > 8);
                apply_stepper_btn_state(a->reader_disp_inc_[3], my_ref < 48);
                if (pb) a->save_current_progress(); else a->mark_config_dirty();
                a->schedule_reader_repaginate(180);
            });

        const uint8_t cur_lsp = use_pb() ? book_prog_.fmt.letter_spacing_px : cfg_.letter_spacing_px;
        add_stepper_row(1, "Letter spacing", std::to_string(cur_lsp) + " px", "-", "+",
            cur_lsp > 0, cur_lsp < 4,
            [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                auto& lsp_ref = pb ? a->book_prog_.fmt.letter_spacing_px : a->cfg_.letter_spacing_px;
                if (lsp_ref > 0) --lsp_ref;
                if (a->reader_disp_val_[1]) {
                    std::string s = std::to_string(lsp_ref) + " px";
                    lv_label_set_text(a->reader_disp_val_[1], s.c_str());
                }
                apply_stepper_btn_state(a->reader_disp_dec_[1], lsp_ref > 0);
                apply_stepper_btn_state(a->reader_disp_inc_[1], lsp_ref < 4);
                if (pb) a->save_current_progress(); else a->mark_config_dirty();
                a->schedule_reader_repaginate(180);
            },
            [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                auto& lsp_ref = pb ? a->book_prog_.fmt.letter_spacing_px : a->cfg_.letter_spacing_px;
                if (lsp_ref < 4) ++lsp_ref;
                if (a->reader_disp_val_[1]) {
                    std::string s = std::to_string(lsp_ref) + " px";
                    lv_label_set_text(a->reader_disp_val_[1], s.c_str());
                }
                apply_stepper_btn_state(a->reader_disp_dec_[1], lsp_ref > 0);
                apply_stepper_btn_state(a->reader_disp_inc_[1], lsp_ref < 4);
                if (pb) a->save_current_progress(); else a->mark_config_dirty();
                a->schedule_reader_repaginate(180);
            });

        {
            static const char* kWSpNames[] = {"Tight", "Normal", "Wide"};
            const uint8_t cur_wsp = use_pb() ? book_prog_.fmt.word_spacing : cfg_.word_spacing;
            lv_obj_t* wsr = mk_row("Word spacing");
            lv_obj_t* wsg = mk_ctrl_grp(wsr);
            for (int wi = 0; wi < 3; ++wi) {
                lv_obj_t* wb = mk_small_btn(wsg, kWSpNames[wi], cur_wsp == wi, 0, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    lv_obj_t* tgt = static_cast<lv_obj_t*>(lv_event_get_target(e));
                    uint8_t val = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(tgt)));
                    bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
                    if (pb) {
                        a->book_prog_.fmt.word_spacing = val;
                        a->save_current_progress();
                    } else {
                        a->cfg_.word_spacing = val;
                        a->mark_config_dirty();
                    }
                    lv_obj_t* g = lv_obj_get_parent(tgt);
                    for (uint32_t c = 0; c < lv_obj_get_child_count(g); ++c) {
                        apply_pill_btn_active(lv_obj_get_child(g, c), c == val);
                    }
                    a->schedule_reader_repaginate(160);
                });
                lv_obj_set_user_data(wb, reinterpret_cast<void*>(static_cast<uintptr_t>(wi)));
            }
        }

        // Combined Paragraph controls: [Indent] [Gap] [-  12 px  +] on one clean row
        lv_obj_t* pr = mk_row("Paragraphs");
        lv_obj_t* pg = mk_ctrl_grp(pr);
        auto mk_icon_toggle = [&](const char* ic, const char* lbl, bool on, lv_event_cb_t cb) {
            lv_obj_t* b = lv_button_create(pg);
            lv_obj_set_height(b, 42);
            lv_obj_add_style(b, on ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_border_color(b, rc_ink(), 0);
            lv_obj_set_style_radius(b, 8, 0);
            lv_obj_set_style_pad_hor(b, 8, 0);
            lv_obj_set_style_pad_ver(b, 0, 0);
            lv_obj_set_ext_click_area(b, 6);
            lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(b, 4, 0);
            lv_color_t fg = on ? rc_paper() : rc_ink();
            if (font_icon_xs_) r_icon(b, ic, font_icon_xs_, fg);
            r_label(b, lbl, f_xs(), fg);
            lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
            return b;
        };
        const bool cur_ind = use_pb() ? book_prog_.fmt.first_line_indent : cfg_.first_line_indent;
        const bool cur_pgap = use_pb() ? book_prog_.fmt.paragraph_spacing : cfg_.paragraph_spacing;
        const uint8_t cur_ppx = use_pb() ? book_prog_.fmt.para_spacing_px : cfg_.para_spacing_px;
        mk_icon_toggle(icons::ICON_INDENT, "Indent", cur_ind, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
            bool& ind_ref = pb ? a->book_prog_.fmt.first_line_indent : a->cfg_.first_line_indent;
            ind_ref = !ind_ref;
            apply_pill_btn_active(static_cast<lv_obj_t*>(lv_event_get_target(e)), ind_ref);
            if (pb) a->save_current_progress(); else a->mark_config_dirty();
            a->schedule_reader_repaginate(140);
        });
        mk_icon_toggle(icons::ICON_PILCROW, "Gap", cur_pgap, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
            bool& pgap_ref = pb ? a->book_prog_.fmt.paragraph_spacing : a->cfg_.paragraph_spacing;
            uint8_t ppx = pb ? a->book_prog_.fmt.para_spacing_px : a->cfg_.para_spacing_px;
            pgap_ref = !pgap_ref;
            apply_pill_btn_active(static_cast<lv_obj_t*>(lv_event_get_target(e)), pgap_ref);
            if (a->reader_disp_val_[4]) {
                std::string s = pgap_ref ? (std::to_string(ppx) + " px") : "Off";
                lv_label_set_text(a->reader_disp_val_[4], s.c_str());
            }
            apply_stepper_btn_state(a->reader_disp_dec_[4], pgap_ref && ppx > 0);
            apply_stepper_btn_state(a->reader_disp_inc_[4], !pgap_ref || ppx < 36);
            if (pb) a->save_current_progress(); else a->mark_config_dirty();
            a->schedule_reader_repaginate(140);
        });
        lv_obj_t* gdec = mk_small_btn(pg, "-", false, 40, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
            bool& pgap_ref = pb ? a->book_prog_.fmt.paragraph_spacing : a->cfg_.paragraph_spacing;
            uint8_t& ppx_ref = pb ? a->book_prog_.fmt.para_spacing_px : a->cfg_.para_spacing_px;
            pgap_ref = true;
            ppx_ref = static_cast<uint8_t>(std::max(0, static_cast<int>(ppx_ref) - 4));
            if (a->reader_disp_val_[4]) {
                std::string s = std::to_string(ppx_ref) + " px";
                lv_label_set_text(a->reader_disp_val_[4], s.c_str());
            }
            apply_stepper_btn_state(a->reader_disp_dec_[4], ppx_ref > 0);
            apply_stepper_btn_state(a->reader_disp_inc_[4], ppx_ref < 36);
            if (pb) a->save_current_progress(); else a->mark_config_dirty();
            a->schedule_reader_repaginate(180);
        });
        lv_obj_t* gval = r_label(pg, cur_pgap ? (std::to_string(cur_ppx) + " px").c_str() : "Off", f_xs(), rc_ink());
        lv_obj_set_width(gval, 58);
        lv_obj_set_style_text_align(gval, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t* ginc = mk_small_btn(pg, "+", false, 40, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            bool pb = a->reader_scope_per_book_ && a->book_.is_open() && a->book_prog_.fmt.enabled;
            bool& pgap_ref = pb ? a->book_prog_.fmt.paragraph_spacing : a->cfg_.paragraph_spacing;
            uint8_t& ppx_ref = pb ? a->book_prog_.fmt.para_spacing_px : a->cfg_.para_spacing_px;
            if (!pgap_ref) pgap_ref = true;
            else ppx_ref = static_cast<uint8_t>(std::min(36, static_cast<int>(ppx_ref) + 4));
            if (a->reader_disp_val_[4]) {
                std::string s = std::to_string(ppx_ref) + " px";
                lv_label_set_text(a->reader_disp_val_[4], s.c_str());
            }
            apply_stepper_btn_state(a->reader_disp_dec_[4], ppx_ref > 0);
            apply_stepper_btn_state(a->reader_disp_inc_[4], ppx_ref < 36);
            if (pb) a->save_current_progress(); else a->mark_config_dirty();
            a->schedule_reader_repaginate(180);
        });
        apply_stepper_btn_state(gdec, cur_pgap && cur_ppx > 0);
        apply_stepper_btn_state(ginc, !cur_pgap || cur_ppx < 36);
        reader_disp_dec_[4] = gdec;
        reader_disp_val_[4] = gval;
        reader_disp_inc_[4] = ginc;
    } else if (reader_display_tab_ == 2) {
        // TAB 2: PAGE (Theme, Contrast, Anti-aliasing, Ruled lines, Page frame, Status bar)
        lv_obj_t* bgr = mk_row("Theme");
        lv_obj_t* bgg = mk_ctrl_grp(bgr);
        auto mk_theme_tab = [&](const char* ic, const char* lbl, bool on, lv_event_cb_t cb) {
            lv_obj_t* b = lv_button_create(bgg);
            lv_obj_set_size(b, 108, 44);
            lv_obj_add_style(b, on ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_border_color(b, rc_ink(), 0);
            lv_obj_set_style_radius(b, 8, 0);
            lv_obj_set_style_pad_hor(b, 10, 0);
            lv_obj_set_style_pad_ver(b, 0, 0);
            lv_obj_set_ext_click_area(b, 6);
            lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(b, 6, 0);
            lv_color_t fg = on ? rc_paper() : rc_ink();
            if (font_icon_xs_) r_icon(b, ic, font_icon_xs_, fg);
            r_label(b, lbl, f_sm(), fg);
            lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
        };
        mk_theme_tab(icons::ICON_SUN, "Light", !cfg_.dark_mode, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.dark_mode = false;
            lv_obj_t* g = lv_obj_get_parent(static_cast<lv_obj_t*>(lv_event_get_target(e)));
            apply_pill_btn_active(lv_obj_get_child(g, 0), true);
            apply_pill_btn_active(lv_obj_get_child(g, 1), false);
            a->hal_.request_full_refresh();
            a->reader_refresh_page_only();
        });
        mk_theme_tab(icons::ICON_MOON, "Dark", cfg_.dark_mode, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.dark_mode = true;
            lv_obj_t* g = lv_obj_get_parent(static_cast<lv_obj_t*>(lv_event_get_target(e)));
            apply_pill_btn_active(lv_obj_get_child(g, 0), false);
            apply_pill_btn_active(lv_obj_get_child(g, 1), true);
            a->hal_.request_full_refresh();
            a->reader_refresh_page_only();
        });

        add_stepper_row(2, "Contrast", contrast_name(cfg_.contrast), "-", "+",
            cfg_.contrast > 0, cfg_.contrast < 3,
            [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                if (a->cfg_.contrast > 0) --a->cfg_.contrast;
                if (a->reader_disp_val_[2]) lv_label_set_text(a->reader_disp_val_[2], contrast_name(a->cfg_.contrast));
                apply_stepper_btn_state(a->reader_disp_dec_[2], a->cfg_.contrast > 0);
                apply_stepper_btn_state(a->reader_disp_inc_[2], a->cfg_.contrast < 3);
                a->mark_config_dirty();
                a->schedule_reader_page_refresh(120);
            },
            [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                if (a->cfg_.contrast < 3) ++a->cfg_.contrast;
                if (a->reader_disp_val_[2]) lv_label_set_text(a->reader_disp_val_[2], contrast_name(a->cfg_.contrast));
                apply_stepper_btn_state(a->reader_disp_dec_[2], a->cfg_.contrast > 0);
                apply_stepper_btn_state(a->reader_disp_inc_[2], a->cfg_.contrast < 3);
                a->mark_config_dirty();
                a->schedule_reader_page_refresh(120);
            });

        lv_obj_t* aar = mk_row("Anti-aliasing");
        lv_obj_t* aag = mk_ctrl_grp(aar);
        const bool raa = reader_aa_enabled();
        mk_small_btn(aag, "On", raa, 76, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->set_reader_aa(true);
            lv_obj_t* g = lv_obj_get_parent(static_cast<lv_obj_t*>(lv_event_get_target(e)));
            apply_pill_btn_active(lv_obj_get_child(g, 0), true);
            apply_pill_btn_active(lv_obj_get_child(g, 1), false);
            a->schedule_reader_page_refresh(120);
        });
        mk_small_btn(aag, "Off", !raa, 76, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->set_reader_aa(false);
            lv_obj_t* g = lv_obj_get_parent(static_cast<lv_obj_t*>(lv_event_get_target(e)));
            apply_pill_btn_active(lv_obj_get_child(g, 0), false);
            apply_pill_btn_active(lv_obj_get_child(g, 1), true);
            a->schedule_reader_page_refresh(120);
        });

        lv_obj_t* rlr = mk_row("Ruled lines");
        lv_obj_t* rlg = mk_ctrl_grp(rlr);
        const char* rnames[] = {"No", "Solid", "Dither"};
        for (int ri = 0; ri < 3; ++ri) {
            lv_obj_t* rb = mk_small_btn(rlg, rnames[ri], cfg_.ruled_lines == ri, 0, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                lv_obj_t* tgt = static_cast<lv_obj_t*>(lv_event_get_target(e));
                uint8_t val = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(tgt)));
                a->cfg_.ruled_lines = val;
                lv_obj_t* g = lv_obj_get_parent(tgt);
                for (uint32_t c = 0; c < lv_obj_get_child_count(g); ++c) {
                    apply_pill_btn_active(lv_obj_get_child(g, c), c == val);
                }
                a->mark_config_dirty();
                a->schedule_reader_page_refresh(120);
            });
            lv_obj_set_user_data(rb, reinterpret_cast<void*>(static_cast<uintptr_t>(ri)));
        }

        add_stepper_row(0, "Page frame", frame_name(cfg_.page_frame), "-", "+",
            cfg_.page_frame > 0, cfg_.page_frame < 2,
            [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                if (a->cfg_.page_frame > 0) --a->cfg_.page_frame;
                if (a->reader_disp_val_[0]) lv_label_set_text(a->reader_disp_val_[0], frame_name(a->cfg_.page_frame));
                apply_stepper_btn_state(a->reader_disp_dec_[0], a->cfg_.page_frame > 0);
                apply_stepper_btn_state(a->reader_disp_inc_[0], a->cfg_.page_frame < 2);
                a->mark_config_dirty();
                a->schedule_reader_repaginate(160);
            },
            [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                if (a->cfg_.page_frame < 2) ++a->cfg_.page_frame;
                if (a->reader_disp_val_[0]) lv_label_set_text(a->reader_disp_val_[0], frame_name(a->cfg_.page_frame));
                apply_stepper_btn_state(a->reader_disp_dec_[0], a->cfg_.page_frame > 0);
                apply_stepper_btn_state(a->reader_disp_inc_[0], a->cfg_.page_frame < 2);
                a->mark_config_dirty();
                a->schedule_reader_repaginate(160);
            });

        lv_obj_t* sbr = mk_row("Status bar");
        mk_small_btn(mk_ctrl_grp(sbr), "Customise  ›", false, 0, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_reader_status_lines();
        });
    } else {
        // TAB 3: TURN & VIEW (View/Auto-rotate, Full refresh, Tap zones/Next side, Buttons/Hold, Auto turn/Wave, Page peek)
        lv_obj_t* ovr = mk_row("Reading view");
        lv_obj_t* ovg = mk_ctrl_grp(ovr);
        mk_small_btn(ovg, "Portrait", !cfg_.landscape_mode, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->apply_reader_orientation(0, true);
        });
        mk_small_btn(ovg, "Landscape", cfg_.landscape_mode, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->apply_reader_orientation(1, true);
        });
        mk_small_btn(ovg, "Auto", cfg_.orientation_auto, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.orientation_auto = !a->cfg_.orientation_auto;
            a->hal_.set_orientation_auto(a->cfg_.orientation_auto);
            apply_pill_btn_active(static_cast<lv_obj_t*>(lv_event_get_target(e)), a->cfg_.orientation_auto);
            a->mark_config_dirty();
        });

        lv_obj_t* frr = mk_row("Full refresh every");
        lv_obj_t* frg = mk_ctrl_grp(frr);
        const std::pair<const char*, uint8_t> fr_opts[] = {{"No", 0}, {"5", 5}, {"10", 10}, {"20", 20}};
        for (const auto& fo : fr_opts) {
            lv_obj_t* fb = mk_small_btn(frg, fo.first, cfg_.full_refresh_interval == fo.second, 56, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                lv_obj_t* tgt = static_cast<lv_obj_t*>(lv_event_get_target(e));
                uint8_t val = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(tgt)));
                a->cfg_.full_refresh_interval = val;
                a->hal_.set_full_refresh_interval(val);
                static const uint8_t kVals[] = {0, 5, 10, 20};
                lv_obj_t* g = lv_obj_get_parent(tgt);
                for (uint32_t c = 0; c < lv_obj_get_child_count(g) && c < 4; ++c) {
                    apply_pill_btn_active(lv_obj_get_child(g, c), kVals[c] == val);
                }
                a->mark_config_dirty();
            });
            lv_obj_set_user_data(fb, reinterpret_cast<void*>(static_cast<uintptr_t>(fo.second)));
        }

        lv_obj_t* tr = mk_row("Tap turn");
        lv_obj_t* tg = mk_ctrl_grp(tr);
        mk_small_btn(tg, (std::string(touch_mode_name(cfg_.touch_zone_mode)) + "  ›").c_str(),
                     false, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.touch_zone_mode = static_cast<uint8_t>((a->cfg_.touch_zone_mode + 1) % 3);
            lv_obj_t* ch = lv_obj_get_child(static_cast<lv_obj_t*>(lv_event_get_target(e)), 0);
            if (ch) {
                std::string s = std::string(touch_mode_name(a->cfg_.touch_zone_mode)) + "  ›";
                lv_label_set_text(ch, s.c_str());
            }
            a->mark_config_dirty();
        });
        mk_small_btn(tg, cfg_.next_on_left ? "Next: Left" : "Next: Right", cfg_.next_on_left, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.next_on_left = !a->cfg_.next_on_left;
            lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
            apply_pill_btn_active(btn, a->cfg_.next_on_left);
            if (lv_obj_t* ch = lv_obj_get_child(btn, 0)) {
                lv_label_set_text(ch, a->cfg_.next_on_left ? "Next: Left" : "Next: Right");
            }
            a->mark_config_dirty();
        });

        lv_obj_t* br = mk_row("Buttons");
        lv_obj_t* bg = mk_ctrl_grp(br);
        mk_small_btn(bg, cfg_.volume_keys_turn ? "Vol: Page" : "Vol: Audio", cfg_.volume_keys_turn, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.volume_keys_turn = !a->cfg_.volume_keys_turn;
            lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
            apply_pill_btn_active(btn, a->cfg_.volume_keys_turn);
            if (lv_obj_t* ch = lv_obj_get_child(btn, 0)) {
                lv_label_set_text(ch, a->cfg_.volume_keys_turn ? "Vol: Page" : "Vol: Audio");
            }
            a->mark_config_dirty();
        });
        mk_small_btn(bg, cfg_.hold_keep_turning ? "Hold: Multi" : "Hold: 1 Page", cfg_.hold_keep_turning, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.hold_keep_turning = !a->cfg_.hold_keep_turning;
            lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
            apply_pill_btn_active(btn, a->cfg_.hold_keep_turning);
            if (lv_obj_t* ch = lv_obj_get_child(btn, 0)) {
                lv_label_set_text(ch, a->cfg_.hold_keep_turning ? "Hold: Multi" : "Hold: 1 Page");
            }
            a->mark_config_dirty();
        });

        lv_obj_t* atr = mk_row("Auto turn");
        lv_obj_t* atg = mk_ctrl_grp(atr);
        lv_obj_t* adec = mk_small_btn(atg, "-", false, 44, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.auto_turn_sec = (a->cfg_.auto_turn_sec >= 15) ? (a->cfg_.auto_turn_sec - 15) : 0;
            if (a->cfg_.auto_turn_sec == 0) a->reader_auto_turn_active_ = false;
            if (a->reader_disp_val_[0]) {
                std::string s = (a->cfg_.auto_turn_sec == 0) ? "Off" : (std::to_string(a->cfg_.auto_turn_sec) + "s");
                lv_label_set_text(a->reader_disp_val_[0], s.c_str());
            }
            apply_stepper_btn_state(a->reader_disp_dec_[0], a->cfg_.auto_turn_sec > 0);
            apply_stepper_btn_state(a->reader_disp_inc_[0], a->cfg_.auto_turn_sec < 90);
            a->mark_config_dirty();
        });
        std::string at_lbl = (cfg_.auto_turn_sec == 0) ? "Off" : (std::to_string(cfg_.auto_turn_sec) + "s");
        lv_obj_t* aval = r_label(atg, at_lbl.c_str(), f_sm(), rc_ink());
        lv_obj_set_width(aval, 64);
        lv_obj_set_style_text_align(aval, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t* ainc = mk_small_btn(atg, "+", false, 44, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.auto_turn_sec = std::min<uint8_t>(90, a->cfg_.auto_turn_sec + 15);
            if (a->reader_disp_val_[0]) {
                std::string s = std::to_string(a->cfg_.auto_turn_sec) + "s";
                lv_label_set_text(a->reader_disp_val_[0], s.c_str());
            }
            apply_stepper_btn_state(a->reader_disp_dec_[0], a->cfg_.auto_turn_sec > 0);
            apply_stepper_btn_state(a->reader_disp_inc_[0], a->cfg_.auto_turn_sec < 90);
            a->mark_config_dirty();
        });
        apply_stepper_btn_state(adec, cfg_.auto_turn_sec > 0);
        apply_stepper_btn_state(ainc, cfg_.auto_turn_sec < 90);
        reader_disp_dec_[0] = adec;
        reader_disp_val_[0] = aval;
        reader_disp_inc_[0] = ainc;
        mk_small_btn(atg, "Wave", cfg_.reader_wave_anim, 78, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.reader_wave_anim = !a->cfg_.reader_wave_anim;
            apply_pill_btn_active(static_cast<lv_obj_t*>(lv_event_get_target(e)), a->cfg_.reader_wave_anim);
            a->mark_config_dirty();
        });

        // Quick Page Peek mode selector (hold BezelPrev / BezelNext)
        auto peek_label = [](bool en, uint8_t tgt) -> const char* {
            if (!en) return "Off  ›";
            return (tgt == 1) ? "Bookmark / TOC  ›" : "Prev / TOC  ›";
        };
        lv_obj_t* ppr = mk_row("Page peek");
        mk_small_btn(mk_ctrl_grp(ppr), peek_label(cfg_.page_peek_enabled, cfg_.page_peek_target),
                     cfg_.page_peek_enabled, 0, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (!a->cfg_.page_peek_enabled) {
                a->cfg_.page_peek_enabled = true;
                a->cfg_.page_peek_target = 0;
            } else if (a->cfg_.page_peek_target == 0) {
                a->cfg_.page_peek_target = 1;
            } else {
                a->cfg_.page_peek_enabled = false;
                a->cfg_.page_peek_target = 0;
            }
            lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_target(e));
            apply_pill_btn_active(btn, a->cfg_.page_peek_enabled);
            if (lv_obj_t* ch = lv_obj_get_child(btn, 0)) {
                const char* lbl = !a->cfg_.page_peek_enabled ? "Off  ›"
                                  : (a->cfg_.page_peek_target == 1 ? "Bookmark / TOC  ›" : "Prev / TOC  ›");
                lv_label_set_text(ch, lbl);
            }
            a->mark_config_dirty();
        });
    }
}


}  // namespace avocado

#include "avocado/ui/display/display_internal.h"

namespace avocado {

void AvocadoApp::render_fonts_settings() {
    invalidate_font_cache();
    const auto& fonts = get_font_entries();
    fonts_cache_names_.clear();
    fonts_cache_names_.reserve(fonts.size());
    for (const auto& f : fonts) fonts_cache_names_.push_back(f.name);
    std::string cnt_str = std::to_string(fonts.size());
    build_title_bar(root_, "Fonts", "Installed", nullptr, nullptr, nullptr, cnt_str.c_str());

    // Live Multi-Script Preview Card (Latin + Bengali + RTL Arabic)
    lv_obj_t* pcard = lv_obj_create(root_);
    lv_obj_set_size(pcard, kContentW, 144);
    lv_obj_align(pcard, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(pcard, &st_row_, 0);
    lv_obj_set_style_border_color(pcard, dc_ink(), 0);
    lv_obj_set_style_pad_all(pcard, 6, 0);
    lv_obj_clear_flag(pcard, LV_OBJ_FLAG_SCROLLABLE);

    {
        const std::string& target_font = (fonts_tab_ == 0) ? cfg_.reading_font : cfg_.ui_font;
        std::string primary_path = resolve_font_file(target_font);
        if (primary_path.empty()) primary_path = resolve_font_file("NotoSerif-Regular.ttf");
        const std::string pkey = primary_path + "|" +
                                 std::to_string(cfg_.system_font_weight) + "|" +
                                 std::to_string(cfg_.system_font_contrast) + "|" +
                                 std::to_string(cfg_.aa_scope != 3 ? 1 : 0);
        if (font_preview_cache_key_ != pkey || !font_preview_dsc_) {
            RenderStyle ps;
            ps.width = kContentW - 18;
            ps.height = 130;
            ps.margin_x = 12;
            ps.margin_y = 8;
            ps.font_size = 24;
            ps.line_spacing_pct = 124;
            ps.paragraph_spacing = true;
            ps.para_spacing_px = 4;
            static constexpr int kSysToReaderWeight[4] = {0, 1, 3, 5};
            ps.weight_level = kSysToReaderWeight[std::min<uint8_t>(cfg_.system_font_weight, 3)];
            ps.contrast = cfg_.system_font_contrast;
            ps.anti_aliasing = (cfg_.aa_scope != 3);
            ps.text_align = 0;
            ps.primary_font_path = primary_path;
            ps.fallback_font_paths = build_script_fallback_fonts(ps.primary_font_path);
            font_preview_renderer_.configure(ps);

            std::vector<Paragraph> sample = {
                {"The quick brown fox jumps over the lazy dog.", false, false, false, ""},
                {"বাংলা বই পড়া সহজ — শান্ত, পরিষ্কার ই-ইঙ্ক পড়া।", false, false, false, ""},
                {"بِسْمِ اللَّهِ الرَّحْمَٰنِ الرَّحِيمِ", false, false, true, ""},
            };
            std::vector<RenderedPage> spages;
            font_preview_renderer_.paginate(sample, spages);
            std::vector<WordBox> unused;
            font_preview_dsc_ = font_preview_renderer_.render_page(spages[0], unused);
            font_preview_cache_key_ = pkey;
        }
        lv_obj_t* im = lv_image_create(pcard);
        lv_image_set_src(im, font_preview_dsc_);
        lv_obj_center(im);
    }

    // Global Weight + Contrast Controls Card
    lv_obj_t* gcard = lv_obj_create(root_);
    lv_obj_set_size(gcard, kContentW, 118);
    lv_obj_align(gcard, LV_ALIGN_TOP_MID, 0, kBodyTop + 156);
    lv_obj_add_style(gcard, &st_row_, 0);
    lv_obj_set_style_border_color(gcard, dc_ink(), 0);
    lv_obj_set_style_pad_hor(gcard, 16, 0);
    lv_obj_set_style_pad_ver(gcard, 10, 0);
    lv_obj_clear_flag(gcard, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(gcard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(gcard, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    auto mk_fpill = [&](lv_obj_t* parent, const char* txt, bool solid, uintptr_t tag, lv_event_cb_t cb) {
        lv_obj_t* b = lv_button_create(parent);
        lv_obj_set_size(b, 98, 38);
        lv_obj_add_style(b, solid ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, dc_ink(), 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_center(d_label(b, txt, f_xs(), solid ? dc_paper() : dc_ink()));
        lv_obj_set_user_data(b, reinterpret_cast<void*>(tag));
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
    };

    // Weight row: Light | Normal | Bold | Heavy
    lv_obj_t* wrow = lv_obj_create(gcard);
    lv_obj_set_size(wrow, kContentW - 36, 42);
    lv_obj_add_style(wrow, &st_flat_, 0);
    lv_obj_clear_flag(wrow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(wrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(wrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    d_label(wrow, "Text weight", f_sm(), dc_ink());
    lv_obj_t* wg = lv_obj_create(wrow);
    lv_obj_set_size(wg, LV_SIZE_CONTENT, 40);
    lv_obj_add_style(wg, &st_flat_, 0);
    lv_obj_clear_flag(wg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(wg, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(wg, 6, 0);
    const char* wnames[] = {"Light", "Normal", "Bold", "Heavy"};
    for (int i = 0; i < 4; ++i) {
        mk_fpill(wg, wnames[i], cfg_.system_font_weight == i, static_cast<uintptr_t>(i), [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            uint8_t w = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            a->cfg_.system_font_weight = w;
            static constexpr uint8_t kMap[4] = {0, 1, 3, 5};
            a->cfg_.weight_boost = kMap[std::min<uint8_t>(w, 3)];
            a->configure_page_renderer();
            a->save_config();
            a->show_screen(ScreenId::SettingsDetail, 1);
        });
    }

    // Contrast row: Soft | Normal | Crisp | Ultra
    lv_obj_t* crow = lv_obj_create(gcard);
    lv_obj_set_size(crow, kContentW - 36, 42);
    lv_obj_add_style(crow, &st_flat_, 0);
    lv_obj_clear_flag(crow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(crow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(crow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    d_label(crow, "Contrast", f_sm(), dc_ink());
    lv_obj_t* cg = lv_obj_create(crow);
    lv_obj_set_size(cg, LV_SIZE_CONTENT, 40);
    lv_obj_add_style(cg, &st_flat_, 0);
    lv_obj_clear_flag(cg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(cg, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(cg, 6, 0);
    const char* cnames[] = {"Soft", "Normal", "Crisp", "Ultra"};
    for (int i = 0; i < 4; ++i) {
        mk_fpill(cg, cnames[i], cfg_.system_font_contrast == i, static_cast<uintptr_t>(i), [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            uint8_t c = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            a->cfg_.system_font_contrast = c;
            a->cfg_.contrast = c;
            a->configure_page_renderer();
            a->save_config();
            a->show_screen(ScreenId::SettingsDetail, 1);
        });
    }

    // Target Tabs: Book Font | System UI Font
    lv_obj_t* ftabs = lv_obj_create(root_);
    lv_obj_set_size(ftabs, kContentW, 48);
    lv_obj_align(ftabs, LV_ALIGN_TOP_MID, 0, kBodyTop + 286);
    lv_obj_add_style(ftabs, &st_flat_, 0);
    lv_obj_clear_flag(ftabs, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(ftabs, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ftabs, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto add_ftab = [&](const char* ic, const char* lbl, int idx) {
        bool act = (fonts_tab_ == idx);
        lv_obj_t* b = lv_button_create(ftabs);
        lv_obj_set_size(b, (kContentW - 12) / 2, 44);
        lv_obj_add_style(b, act ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, dc_ink(), 0);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 8, 0);
        lv_color_t fg = act ? dc_paper() : dc_ink();
        if (font_icon_xs_) d_icon(b, ic, font_icon_xs_, fg);
        d_label(b, lbl, f_sm(), fg);
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(idx)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->fonts_tab_ = static_cast<int>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            a->fonts_page_ = 0;
            a->show_screen(ScreenId::SettingsDetail, 1);
        }, LV_EVENT_CLICKED, this);
    };
    add_ftab(icons::ICON_BOOK_OPEN, "Book Font", 0);
    add_ftab(icons::ICON_TYPE, "System UI Font", 1);

    // Paginated Font List (5 fonts per page — NO infinite scroll!)
    constexpr int kFontsPerPage = 5;
    fonts_total_pages_ = std::max(1, static_cast<int>((fonts.size() + kFontsPerPage - 1) / kFontsPerPage));
    fonts_page_ = std::clamp(fonts_page_, 0, fonts_total_pages_ - 1);
    const int fstart = fonts_page_ * kFontsPerPage;
    const int fend = std::min<int>(static_cast<int>(fonts.size()), fstart + kFontsPerPage);

    lv_obj_t* flist = lv_obj_create(root_);
    lv_obj_set_size(flist, kContentW, kDisplayHeight - (kBodyTop + 346) - 82);
    lv_obj_align(flist, LV_ALIGN_TOP_MID, 0, kBodyTop + 346);
    lv_obj_add_style(flist, &st_flat_, 0);
    lv_obj_clear_flag(flist, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(flist, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(flist, 10, 0);

    const std::string& active_name = (fonts_tab_ == 0) ? cfg_.reading_font : cfg_.ui_font;
    for (int i = fstart; i < fend; ++i) {
        const auto& fe = fonts[static_cast<size_t>(i)];
        bool act = (fe.name == active_name);
        lv_obj_t* row = lv_button_create(flist);
        lv_obj_set_size(row, kContentW, 78);
        lv_obj_add_style(row, act ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_color(row, dc_ink(), 0);
        lv_obj_set_style_pad_hor(row, 18, 0);
        lv_obj_set_style_pad_ver(row, 0, 0);

        lv_color_t fg = act ? dc_paper() : dc_ink();
        lv_color_t mg = act ? dc_paper() : dc_muted();
        lv_obj_t* nl = d_label(row, clean_stem(fe.name).c_str(), f_sm(), fg);
        lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
        lv_obj_set_size(nl, kContentW - 110, 28);
        lv_obj_align(nl, LV_ALIGN_TOP_LEFT, 0, 12);

        std::string sub = fe.name;
        if (fe.name == cfg_.reading_font && fe.name == cfg_.ui_font) sub += " · Book & System";
        else if (fe.name == cfg_.reading_font) sub += " · Active Book Font";
        else if (fe.name == cfg_.ui_font) sub += " · Active System Font";
        lv_obj_t* sl = d_label(row, sub.c_str(), f_xs(), mg);
        lv_label_set_long_mode(sl, LV_LABEL_LONG_DOT);
        lv_obj_set_size(sl, kContentW - 110, 22);
        lv_obj_align(sl, LV_ALIGN_BOTTOM_LEFT, 0, -12);

        if (act && font_icon_sm_) {
            lv_obj_align(d_icon(row, icons::ICON_CHECK, font_icon_sm_, dc_paper()), LV_ALIGN_RIGHT_MID, 0, 0);
        }

        lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
        lv_obj_add_event_cb(row, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            size_t idx = reinterpret_cast<size_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
            if (idx < a->fonts_cache_names_.size()) {
                if (a->fonts_tab_ == 0) {
                    a->cfg_.reading_font = a->fonts_cache_names_[idx];
                    a->configure_page_renderer();
                } else {
                    a->cfg_.ui_font = a->fonts_cache_names_[idx];
                    a->reload_ui_fonts();
                }
                a->save_config();
                a->show_screen(ScreenId::SettingsDetail, 1);
            }
        }, LV_EVENT_CLICKED, this);
    }

    // Bottom Button Pagination Bar (no infinite scroll!)
    lv_obj_t* pfoot = lv_obj_create(root_);
    lv_obj_set_size(pfoot, kDisplayWidth, 74);
    lv_obj_align(pfoot, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_style(pfoot, &st_flat_, 0);
    lv_obj_clear_flag(pfoot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_side(pfoot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(pfoot, 1, 0);
    lv_obj_set_style_border_color(pfoot, dc_rule(), 0);
    lv_obj_set_style_pad_hor(pfoot, 28, 0);

    auto mk_fp = [&](const char* txt, bool en, lv_align_t al, int delta) {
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
                if (a->turn_list_page(a->fonts_page_, a->fonts_total_pages_, d)) {
                    a->show_screen(ScreenId::SettingsDetail, 1, false);
                }
            }, LV_EVENT_CLICKED, this);
        } else {
            lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
        }
    };
    mk_fp("‹ Prev", fonts_page_ > 0, LV_ALIGN_LEFT_MID, -1);
    char fp_buf[32];
    std::snprintf(fp_buf, sizeof(fp_buf), "%d / %d", fonts_page_ + 1, fonts_total_pages_);
    lv_obj_align(d_label(pfoot, fp_buf, f_md(), dc_ink()), LV_ALIGN_CENTER, 0, 0);
    mk_fp("Next ›", fonts_page_ + 1 < fonts_total_pages_, LV_ALIGN_RIGHT_MID, +1);
}


}  // namespace avocado

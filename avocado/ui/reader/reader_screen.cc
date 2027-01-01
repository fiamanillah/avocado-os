#include "avocado/ui/reader/reader_internal.h"

namespace avocado {

int AvocadoApp::reader_top_bar_h() const {
    if (!cfg_.reader_status.has_top()) return 0;
    return cfg_.reader_status.font_size == 1 ? 46 : 38;
}

int AvocadoApp::reader_footer_bar_h() const {
    if (!cfg_.reader_status.show_all) return 0;
    int h = cfg_.reader_status.has_footer() ? (cfg_.reader_status.font_size == 1 ? 46 : 38) : 0;
    if (cfg_.reader_status.progress_line) h += 6;
    return h;
}

std::string AvocadoApp::reader_current_chapter_title() const {
    const auto& toc = book_.toc();
    std::string best;
    for (const auto& t : toc) {
        if (t.chapter_idx <= cur_chapter_) best = t.title;
        else break;
    }
    if (!best.empty()) return best;
    return "Chapter " + std::to_string(cur_chapter_ + 1);
}

void AvocadoApp::reader_refresh_page_only() {
    clear_page_cache(false);
    configure_page_renderer();
    mark_config_dirty();
    reader_refresh_only_pending_ = false;
    if (reader_bar_aa_rendered_ != reader_aa_enabled() || !update_reader_in_place(/*allow_modal=*/true)) {
        lv_obj_clean(root_);
        render_reader();
    }
}

void AvocadoApp::reader_repaginate_keep_pos(bool force_rebuild) {
    clear_page_cache(false);
    int anchor_para = -1;
    int anchor_pw = -1;
    if (!cur_pages_.empty() && cur_page_ >= 0 && cur_page_ < static_cast<int>(cur_pages_.size())) {
        for (const auto& ln : cur_pages_[static_cast<size_t>(cur_page_)].lines) {
            if (ln.para_idx >= 0) {
                anchor_para = ln.para_idx;
                anchor_pw = ln.words.empty() ? -1 : ln.word_para_idx(0);
                break;
            }
        }
    }
    reader_repaginate_pending_ = false;
    reader_repaginate_at_ms_ = 0;

    configure_page_renderer();
    renderer_.paginate_begin(cur_paragraphs_, cur_pages_, 0);
    if (anchor_para >= 0) {
        while (!renderer_.pagination_complete()) {
            bool passed = false;
            if (!cur_pages_.empty() && !cur_pages_.back().lines.empty()) {
                for (const auto& ln : cur_pages_.back().lines) {
                    if (ln.para_idx > anchor_para) {
                        passed = true;
                        break;
                    }
                    if (ln.para_idx == anchor_para) {
                        if (anchor_pw < 0 || ln.words.empty() ||
                            ln.word_para_idx(ln.words.size() - 1) >= anchor_pw) {
                            passed = true;
                            break;
                        }
                    }
                }
            }
            if (passed) break;
            if (!renderer_.paginate_step(cur_pages_, 16)) break;
        }
        cur_page_ = PageRenderer::find_page_for_para(cur_pages_, anchor_para);
        if (anchor_pw >= 0) {
            for (int p = cur_page_; p < static_cast<int>(cur_pages_.size()); ++p) {
                for (const auto& ln : cur_pages_[static_cast<size_t>(p)].lines) {
                    if (ln.para_idx != anchor_para || ln.words.empty()) continue;
                    int lo_w = ln.word_para_idx(0);
                    int hi_w = ln.word_para_idx(ln.words.size() - 1);
                    if (anchor_pw >= lo_w && anchor_pw <= hi_w) {
                        cur_page_ = p;
                        goto found_repag_page;
                    }
                }
            }
        }
    } else {
        cur_page_ = 0;
    }
found_repag_page:
    cur_page_ = std::clamp(cur_page_, 0, std::max(0, static_cast<int>(cur_pages_.size()) - 1));
    if (renderer_.pagination_complete()) {
        chapter_page_counts_[cur_chapter_] = static_cast<int>(cur_pages_.size());
    }
    update_current_progress_in_memory();
    progress_dirty_ = true;
    progress_dirty_ms_ = last_tick_ms_;
    mark_config_dirty();

    if (force_rebuild || !update_reader_in_place(/*allow_modal=*/true)) {
        lv_obj_clean(root_);
        render_reader();
    }
}

void AvocadoApp::schedule_reader_repaginate(uint32_t delay_ms) {
    reader_repaginate_pending_ = true;
    reader_refresh_only_pending_ = false;
    reader_repaginate_at_ms_ = last_tick_ms_ + delay_ms;
}

void AvocadoApp::schedule_reader_page_refresh(uint32_t delay_ms) {
    if (!reader_repaginate_pending_) {
        reader_refresh_only_pending_ = true;
        reader_repaginate_at_ms_ = last_tick_ms_ + delay_ms;
    }
}

void AvocadoApp::flush_pending_reader_repaginate() {
    if (reader_repaginate_pending_) {
        reader_repaginate_pending_ = false;
        reader_refresh_only_pending_ = false;
        reader_repaginate_at_ms_ = 0;
        if (screen_ == ScreenId::Reader && book_.is_open()) {
            reader_repaginate_keep_pos();
        }
        return;
    }
    if (reader_refresh_only_pending_) {
        reader_refresh_only_pending_ = false;
        reader_repaginate_at_ms_ = 0;
        if (screen_ == ScreenId::Reader && book_.is_open()) {
            reader_refresh_page_only();
        }
    }
}

void AvocadoApp::reset_reader_zone_widgets() {
    for (auto& z : reader_top_zones_) z = ReaderStatusZoneWidgets{};
    for (auto& z : reader_foot_zones_) z = ReaderStatusZoneWidgets{};
}

namespace {

struct FormattedStatusSlot {
    const char* ic = nullptr;
    const char* ic2 = nullptr;
    bool force_ic2 = false;
    std::string txt;
    bool is_long_title = false;
};

FormattedStatusSlot format_status_slot_content(StatusSlot s, const std::string& title,
                                               const std::string& chapter, const std::string& clock_str,
                                               bool touch_locked,
                                               int cur_page, size_t total_pages, uint8_t progress_pct,
                                               int mins_left, const BatteryState& bat,
                                               const FrontlightState& fl, bool wifi_on, bool wifi_connected,
                                               bool bt_on) {
    FormattedStatusSlot out;
    switch (s) {
        case StatusSlot::Title:
            out.txt = title;
            out.is_long_title = true;
            break;
        case StatusSlot::Chapter:
            out.txt = chapter;
            out.is_long_title = true;
            break;
        case StatusSlot::Clock:
            out.ic = icons::ICON_CLOCK;
            out.ic2 = touch_locked ? icons::ICON_LOCK : nullptr;
            out.force_ic2 = touch_locked;
            out.txt = clock_str;
            break;
        case StatusSlot::Page:
            out.ic = icons::ICON_FILE_TEXT;
            out.txt = std::to_string(cur_page + 1) + "/" + std::to_string(std::max<size_t>(1, total_pages));
            break;
        case StatusSlot::Percent:
            out.txt = std::to_string(progress_pct) + "%";
            break;
        case StatusSlot::TimeLeft:
            out.ic = icons::ICON_HOURGLASS;
            out.txt = std::to_string(mins_left) + " min";
            break;
        case StatusSlot::TimeAndPct:
            out.ic = icons::ICON_HOURGLASS;
            out.txt = std::to_string(mins_left) + "m · " + std::to_string(progress_pct) + "%";
            break;
        case StatusSlot::Battery:
            out.ic = bat.charging ? icons::ICON_BATTERY_CHARGING : icons::ICON_BATTERY;
            out.txt = std::to_string(bat.percent) + "%";
            break;
        case StatusSlot::WifiAndBat:
            out.ic = !wifi_on ? icons::ICON_WIFI_OFF
                              : (wifi_connected ? icons::ICON_WIFI : icons::ICON_WIFI_LOW);
            out.ic2 = bat.charging ? icons::ICON_BATTERY_CHARGING : icons::ICON_BATTERY;
            out.txt = std::to_string(bat.percent) + "%";
            break;
        case StatusSlot::Frontlight:
            out.ic = icons::ICON_SUN;
            out.txt = fl.enabled ? (std::to_string(fl.brightness) + "%") : "Off";
            break;
        case StatusSlot::Wifi:
            out.ic = !wifi_on ? icons::ICON_WIFI_OFF
                              : (wifi_connected ? icons::ICON_WIFI : icons::ICON_WIFI_LOW);
            out.txt = !wifi_on ? "Off" : (wifi_connected ? "Wi-Fi" : "No Net");
            break;
        case StatusSlot::Bluetooth:
            out.ic = icons::ICON_BLUETOOTH;
            out.txt = bt_on ? "BT" : "Off";
            break;
        default: break;
    }
    return out;
}

template <typename IconFn, typename LabelFn, typename ComplexFn>
void populate_status_zone(lv_obj_t* item, StatusSlot s, const FormattedStatusSlot& fmt,
                          bool show_icons, bool show_text, const lv_font_t* ic_f,
                          const lv_font_t* txt_f, lv_color_t fg, int mw, lv_text_align_t align,
                          ReaderStatusZoneWidgets* zw, IconFn&& mk_icon, LabelFn&& mk_lbl,
                          ComplexFn&& mk_complex) {
    lv_obj_t* w_ic1 = nullptr;
    lv_obj_t* w_ic2 = nullptr;
    lv_obj_t* w_lbl = nullptr;
    if (show_icons && fmt.ic && ic_f) w_ic1 = mk_icon(item, fmt.ic, ic_f, fg);
    if ((show_icons || fmt.force_ic2) && fmt.ic2 && ic_f) w_ic2 = mk_icon(item, fmt.ic2, ic_f, fg);
    const bool render_txt = (s == StatusSlot::WifiAndBat) ? (show_text || !show_icons)
                                                          : (show_text || fmt.ic == nullptr);
    if (render_txt && !fmt.txt.empty()) {
        if (fmt.is_long_title || needs_complex_shaping(fmt.txt)) {
            lv_obj_t* tw = mk_complex(item, fmt.txt.c_str(), txt_f, fg, mw, 1, align);
            if (!needs_complex_shaping(fmt.txt)) w_lbl = tw;
        } else {
            w_lbl = mk_lbl(item, fmt.txt.c_str(), txt_f, fg);
        }
    }
    if (zw) {
        zw->ic1 = w_ic1;
        zw->ic2 = w_ic2;
        zw->lbl = w_lbl;
        zw->max_w = mw;
        zw->align = align;
        zw->last_ic1 = fmt.ic;
        zw->last_ic2 = fmt.ic2;
        zw->last_txt = fmt.txt;
    }
}

}  // namespace

lv_obj_t* AvocadoApp::render_reader_status_line(lv_obj_t* parent, const std::array<StatusSlot, 3>& zones,
                                                bool is_top, int bar_h, bool interactive,
                                                ReaderStatusZoneWidgets* out_zones) {
    if (bar_h <= 0) return nullptr;
    if (zones[0] == StatusSlot::None && zones[1] == StatusSlot::None && zones[2] == StatusSlot::None) return nullptr;

    const bool dark = interactive ? cfg_.dark_mode : false;
    const bool binary_bar = interactive && !reader_aa_enabled();
    const lv_color_t paper_col = (binary_bar && dark) ? lv_color_black() : rc_paper(dark);
    const lv_color_t fg = binary_bar ? rc_ink(dark) : rc_muted(dark);
    const bool show_icons = (cfg_.reader_status.style != 2);
    const bool show_text = (cfg_.reader_status.style != 1);
    const lv_font_t* txt_f = (cfg_.reader_status.font_size == 1) ? f_sm() : f_xs();
    const lv_font_t* ic_f = (cfg_.reader_status.font_size == 1) ? font_icon_sm_ : font_icon_xs_;

    ui_shaper_.set_monochrome(interactive ? !reader_aa_enabled() : !ui_aa_enabled());

    lv_obj_t* bar = lv_obj_create(parent);
    const int bar_w = interactive ? reader_view_w() : (kDisplayWidth - 52);
    lv_obj_set_size(bar, interactive ? LV_PCT(100) : bar_w, bar_h);
    if (interactive) lv_obj_align(bar, is_top ? LV_ALIGN_TOP_MID : LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(bar, paper_col, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_radius(bar, 0, 0);
    lv_obj_set_style_shadow_width(bar, 0, 0);
    lv_obj_set_style_pad_hor(bar, interactive ? 24 : 16, 0);
    lv_obj_set_style_pad_ver(bar, 0, 0);
    if (interactive) {
        lv_obj_add_flag(bar, LV_OBJ_FLAG_CLICKABLE);
        if (is_top) {
            lv_obj_add_event_cb(bar, [](lv_event_t* e) {
                static_cast<AvocadoApp*>(lv_event_get_user_data(e))->toggle_quickbar();
            }, LV_EVENT_CLICKED, this);
        } else {
            lv_obj_add_event_cb(bar, [](lv_event_t* e) {
                static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_reader_modal(ReaderModal::Controls);
            }, LV_EVENT_CLICKED, this);
        }
    }

    // Use cached battery/frontlight state so page turns never block on I2C reads!
    BatteryState bat{};
    bat.percent = (last_bat_pct_ <= 100) ? last_bat_pct_ : 84;
    bat.charging = last_bat_charging_;
    const FrontlightState fl = cfg_.frontlight;
    const int rem_pages = std::max(0, static_cast<int>(cur_pages_.size()) - 1 - cur_page_);
    const int mins_left = estimate_minutes_left(rem_pages);
    const std::string title_str = book_.is_open() ? book_.meta().title : cfg_.current_book_title;
    const std::string ch_str = book_.is_open() ? reader_current_chapter_title() : "Chapter 1";
    const std::string clk_str = format_clock();
    const bool touch_locked = hal_.touch_locked();
    const bool wifi_on = hal_.wifi_enabled();
    const bool wifi_connected = wifi_on && (!hal_.local_ip().empty() || !hal_.wifi_ssid().empty());
    const bool bt_on = (hal_.ble_pager_enabled() || hal_.bt_audio_mode() == BtAudioMode::HeadphonesTx);

    if (out_zones) {
        for (int zi = 0; zi < 3; ++zi) out_zones[zi] = ReaderStatusZoneWidgets{};
    }

    const bool has_l = (zones[0] != StatusSlot::None);
    const bool has_c = (zones[1] != StatusSlot::None);
    const bool has_r = (zones[2] != StatusSlot::None);
    const int inner_w = bar_w - (interactive ? 48 : 32);

    // Dynamic geometric width budgets: Center is ALWAYS truly centered, never collides with Left/Right!
    const int side_max_w = has_c ? std::max(120, inner_w * 26 / 100) : std::max(180, inner_w * 47 / 100);
    const int center_max_w = (has_l || has_r) ? std::max(180, inner_w - 2 * side_max_w - 20)
                                              : (inner_w - 8);

    const lv_align_t aligns[3] = {LV_ALIGN_LEFT_MID, LV_ALIGN_CENTER, LV_ALIGN_RIGHT_MID};
    const lv_text_align_t taligns[3] = {LV_TEXT_ALIGN_LEFT, LV_TEXT_ALIGN_CENTER, LV_TEXT_ALIGN_RIGHT};

    for (int zi = 0; zi < 3; ++zi) {
        StatusSlot s = zones[static_cast<size_t>(zi)];
        if (s == StatusSlot::None) continue;

        auto fmt = format_status_slot_content(s, title_str, ch_str, clk_str, touch_locked,
                                              cur_page_, cur_pages_.size(),
                                              cfg_.current_book_progress, mins_left, bat, fl, wifi_on,
                                              wifi_connected, bt_on);

        lv_obj_t* item = lv_obj_create(bar);
        lv_obj_set_size(item, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_align(item, aligns[zi], 0, 0);
        lv_obj_clear_flag(item, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(item, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(item, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(item, 0, 0);
        lv_obj_set_style_pad_all(item, 0, 0);
        lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(item, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(item, 5, 0);

        const int mw = (zi == 1) ? center_max_w : side_max_w;
        ReaderStatusZoneWidgets* zw_out = out_zones ? &out_zones[zi] : nullptr;
        if (zw_out) zw_out->box = item;
        populate_status_zone(
            item, s, fmt, show_icons, show_text, ic_f, txt_f, fg, mw, taligns[zi], zw_out,
            [&](lv_obj_t* p, const char* g, const lv_font_t* f, lv_color_t c) { return r_icon(p, g, f, c); },
            [&](lv_obj_t* p, const char* t, const lv_font_t* f, lv_color_t c) { return r_label(p, t, f, c); },
            [&](lv_obj_t* p, const char* t, const lv_font_t* f, lv_color_t c, int w, int lines, lv_text_align_t a) {
                return make_ui_text(p, t, f, c, w, lines, a);
            });
    }
    sync_glyph_aa_mode();
    return bar;
}

void AvocadoApp::refresh_reader_status_line(const std::array<StatusSlot, 3>& zones,
                                            ReaderStatusZoneWidgets* zw, bool interactive) {
    if (!zw) return;
    const bool dark = interactive ? cfg_.dark_mode : false;
    const bool binary_bar = interactive && !reader_aa_enabled();
    const lv_color_t fg = binary_bar ? rc_ink(dark) : rc_muted(dark);
    const bool show_icons = (cfg_.reader_status.style != 2);
    const bool show_text = (cfg_.reader_status.style != 1);
    const lv_font_t* txt_f = (cfg_.reader_status.font_size == 1) ? f_sm() : f_xs();
    const lv_font_t* ic_f = (cfg_.reader_status.font_size == 1) ? font_icon_sm_ : font_icon_xs_;

    BatteryState bat{};
    bat.percent = (last_bat_pct_ <= 100) ? last_bat_pct_ : 84;
    bat.charging = last_bat_charging_;
    const FrontlightState fl = cfg_.frontlight;
    const int rem_pages = std::max(0, static_cast<int>(cur_pages_.size()) - 1 - cur_page_);
    const int mins_left = estimate_minutes_left(rem_pages);
    const std::string title_str = book_.is_open() ? book_.meta().title : cfg_.current_book_title;
    const std::string ch_str = book_.is_open() ? reader_current_chapter_title() : "Chapter 1";
    const std::string clk_str = format_clock();
    const bool touch_locked = hal_.touch_locked();
    const bool wifi_on = hal_.wifi_enabled();
    const bool wifi_connected = wifi_on && (!hal_.local_ip().empty() || !hal_.wifi_ssid().empty());
    const bool bt_on = (hal_.ble_pager_enabled() || hal_.bt_audio_mode() == BtAudioMode::HeadphonesTx);

    for (int zi = 0; zi < 3; ++zi) {
        const StatusSlot s = zones[static_cast<size_t>(zi)];
        if (s == StatusSlot::None || !zw[zi].box) continue;
        auto fmt = format_status_slot_content(s, title_str, ch_str, clk_str, touch_locked,
                                              cur_page_, cur_pages_.size(),
                                              cfg_.current_book_progress, mins_left, bat, fl, wifi_on,
                                              wifi_connected, bt_on);
        const bool ic1_vis_changed = ((show_icons && fmt.ic != nullptr && ic_f != nullptr) != (zw[zi].ic1 != nullptr));
        const bool ic2_vis_changed = (((show_icons || fmt.force_ic2) && fmt.ic2 != nullptr && ic_f != nullptr) != (zw[zi].ic2 != nullptr));
        const bool txt_changed = (fmt.txt != zw[zi].last_txt);
        const bool complex_now = needs_complex_shaping(fmt.txt);
        if (ic1_vis_changed || ic2_vis_changed || (txt_changed && (!zw[zi].lbl || complex_now))) {
            ui_shaper_.set_monochrome(interactive ? !reader_aa_enabled() : !ui_aa_enabled());
            lv_obj_clean(zw[zi].box);
            populate_status_zone(
                zw[zi].box, s, fmt, show_icons, show_text, ic_f, txt_f, fg, zw[zi].max_w, zw[zi].align, &zw[zi],
                [&](lv_obj_t* p, const char* g, const lv_font_t* f, lv_color_t c) { return r_icon(p, g, f, c); },
                [&](lv_obj_t* p, const char* t, const lv_font_t* f, lv_color_t c) { return r_label(p, t, f, c); },
                [&](lv_obj_t* p, const char* t, const lv_font_t* f, lv_color_t c, int w, int lines, lv_text_align_t a) {
                    return make_ui_text(p, t, f, c, w, lines, a);
                });
            sync_glyph_aa_mode();
            continue;
        }
        if (zw[zi].ic1 && fmt.ic && fmt.ic != zw[zi].last_ic1) {
            lv_label_set_text(zw[zi].ic1, fmt.ic);
            zw[zi].last_ic1 = fmt.ic;
        }
        if (zw[zi].ic2 && fmt.ic2 && fmt.ic2 != zw[zi].last_ic2) {
            lv_label_set_text(zw[zi].ic2, fmt.ic2);
            zw[zi].last_ic2 = fmt.ic2;
        }
        if (txt_changed && zw[zi].lbl) {
            lv_label_set_text(zw[zi].lbl, fmt.txt.c_str());
            zw[zi].last_txt = std::move(fmt.txt);
        }
    }
}

void AvocadoApp::update_reader_footer_only() {
    if (screen_ != ScreenId::Reader || !book_.is_open() || cur_pages_.empty()) return;
    if (reader_prog_bar_ && lv_bar_get_value(reader_prog_bar_) != cfg_.current_book_progress) {
        lv_bar_set_value(reader_prog_bar_, cfg_.current_book_progress, LV_ANIM_OFF);
    }
    if (reader_top_bar_) {
        refresh_reader_status_line(cfg_.reader_status.top, reader_top_zones_, true);
    }
    if (reader_foot_bar_) {
        refresh_reader_status_line(cfg_.reader_status.footer, reader_foot_zones_, true);
    }
}

bool AvocadoApp::update_reader_in_place(bool allow_modal) {
    if (screen_ != ScreenId::Reader || !book_.is_open() || cur_pages_.empty() ||
        !reader_page_img_ || reader_highlight_mode_ || reader_selection_active() ||
        (!allow_modal && reader_modal_ != ReaderModal::None)) {
        return false;
    }
    const int top_h = reader_top_bar_h();
    const int foot_h = reader_footer_bar_h();
    const int canvas_h = std::max(320, reader_view_h() - top_h - foot_h);
    if (renderer_.height() != canvas_h) return false;

    const auto& cur_page_obj = cur_pages_[static_cast<size_t>(cur_page_)];
    std::unordered_set<int> hl_lines;
    std::vector<std::pair<int, int>> hl_word_ranges;
    collect_page_highlights(cur_chapter_, cur_page_, &cur_page_obj, &cur_paragraphs_,
                            hl_word_ranges, hl_lines);

    const lv_image_dsc_t* dsc = nullptr;
    const bool has_hl = !hl_lines.empty() || !hl_word_ranges.empty();
    if (!has_hl && sel_start_idx_ < 0 && sel_end_idx_ < 0) {
        const size_t want_sz = static_cast<size_t>(renderer_.width()) * static_cast<size_t>(renderer_.height());
        const int si = find_page_cache_slot(cur_chapter_, cur_page_);
        if (si >= 0 && page_cache_[si].pixels.size() == want_sz) {
            auto& slot = page_cache_[si];
            std::vector<uint8_t> old_pix = std::move(slot.pixels);
            std::vector<WordBox> new_words = std::move(slot.words);
            slot.chapter = -1;
            slot.page = -1;
            slot.words.clear();
            dsc = renderer_.swap_prerendered_buffer(old_pix);
            if (dsc) {
                // Reuse the consumed slot to keep the just-left page hot for instant back-turns!
                std::vector<WordBox> old_words = std::move(cur_word_boxes_);
                cur_word_boxes_ = std::move(new_words);
                if (last_rendered_chapter_ >= 0 && last_rendered_page_ >= 0 &&
                    (last_rendered_chapter_ != cur_chapter_ || last_rendered_page_ != cur_page_) &&
                    old_pix.size() == want_sz) {
                    const RenderedPage* prev_pg =
                        (last_rendered_chapter_ == cur_chapter_ &&
                         last_rendered_page_ < static_cast<int>(cur_pages_.size()))
                            ? &cur_pages_[static_cast<size_t>(last_rendered_page_)]
                            : nullptr;
                    const std::vector<Paragraph>* prev_p =
                        (last_rendered_chapter_ == cur_chapter_) ? &cur_paragraphs_ : nullptr;
                    if (!page_has_highlights(last_rendered_chapter_, last_rendered_page_, prev_pg, prev_p)) {
                        slot.chapter = last_rendered_chapter_;
                        slot.page = last_rendered_page_;
                        slot.pixels = std::move(old_pix);
                        slot.words = std::move(old_words);
                    }
                }
            }
        }
    }
    if (!dsc) {
        dsc = renderer_.render_page(cur_page_obj, cur_word_boxes_,
                                    hl_lines.empty() ? nullptr : &hl_lines,
                                    sel_start_idx_, sel_end_idx_,
                                    hl_word_ranges.empty() ? nullptr : &hl_word_ranges);
    }
    last_rendered_chapter_ = cur_chapter_;
    last_rendered_page_ = cur_page_;
    const bool cur_has_img = rendered_page_has_image(cur_pages_[static_cast<size_t>(cur_page_)]);
    hal_.set_page_image_role(reader_page_img_, reader_aa_enabled(), cur_has_img);
    lv_image_set_src(reader_page_img_, dsc);
    lv_obj_invalidate(reader_page_img_);

    if (cur_has_img || reader_last_page_had_image_) {
        hal_.request_full_refresh();
        turns_since_full_refresh_ = 0;
    }
    reader_last_page_had_image_ = cur_has_img;

    if (reader_prog_bar_ && lv_bar_get_value(reader_prog_bar_) != cfg_.current_book_progress) {
        lv_bar_set_value(reader_prog_bar_, cfg_.current_book_progress, LV_ANIM_OFF);
    }
    if (reader_bmk_icon_) {
        if (is_current_page_bookmarked()) lv_obj_clear_flag(reader_bmk_icon_, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(reader_bmk_icon_, LV_OBJ_FLAG_HIDDEN);
    }
    if (reader_back_pill_) {
        if (reader_link_back_stack_.empty()) lv_obj_add_flag(reader_back_pill_, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(reader_back_pill_, LV_OBJ_FLAG_HIDDEN);
    }
    if (reader_resume_pill_) {
        if (!clipping_peek_active_) lv_obj_add_flag(reader_resume_pill_, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(reader_resume_pill_, LV_OBJ_FLAG_HIDDEN);
    }
    if (reader_top_bar_) {
        refresh_reader_status_line(cfg_.reader_status.top, reader_top_zones_, true);
    }
    if (reader_foot_bar_) {
        refresh_reader_status_line(cfg_.reader_status.footer, reader_foot_zones_, true);
    }
    return true;
}

void AvocadoApp::render_reader() {
    reader_page_img_ = nullptr;
    reader_top_bar_ = nullptr;
    reader_foot_bar_ = nullptr;
    reader_prog_bar_ = nullptr;
    reader_bmk_icon_ = nullptr;
    reader_back_pill_ = nullptr;
    reader_resume_pill_ = nullptr;
    reset_reader_zone_widgets();

    if (!book_.is_open() || cur_pages_.empty()) {
        build_title_bar(root_, "Reader");
        lv_obj_align(r_label(root_, "Open a book from Library.", f_md(), rc_muted()), LV_ALIGN_CENTER, 0, 0);
        return;
    }

    const bool dark = cfg_.dark_mode;
    const bool aa_on = reader_aa_enabled();
    reader_bar_aa_rendered_ = aa_on;
    const lv_color_t paper_col = (!aa_on && dark) ? lv_color_black() : rc_paper(dark);
    lv_obj_set_style_bg_color(root_, paper_col, 0);

    const int top_h = reader_top_bar_h();
    const int foot_h = reader_footer_bar_h();
    const int canvas_h = std::max(320, reader_view_h() - top_h - foot_h);

    // Ensure PageRenderer height & fonts are active before drawing
    if (!renderer_.has_fonts() || renderer_.height() != canvas_h || renderer_.width() != reader_view_w()) {
        const int prev_para = (!cur_pages_.empty() && cur_page_ >= 0 &&
                               cur_page_ < static_cast<int>(cur_pages_.size()) &&
                               !cur_pages_[static_cast<size_t>(cur_page_)].lines.empty())
                                  ? cur_pages_[static_cast<size_t>(cur_page_)].lines.front().para_idx
                                  : -1;
        configure_page_renderer();
        renderer_.paginate_begin(cur_paragraphs_, cur_pages_, prev_para >= 0 ? 0 : cur_page_);
        if (prev_para >= 0) {
            while (!renderer_.pagination_complete()) {
                bool passed = false;
                if (!cur_pages_.empty() && !cur_pages_.back().lines.empty()) {
                    for (const auto& ln : cur_pages_.back().lines) {
                        if (ln.para_idx >= prev_para) { passed = true; break; }
                    }
                }
                if (passed) break;
                if (!renderer_.paginate_step(cur_pages_, 16)) break;
            }
            cur_page_ = PageRenderer::find_page_for_para(cur_pages_, prev_para);
        }
        cur_page_ = std::clamp(cur_page_, 0, std::max(0, static_cast<int>(cur_pages_.size()) - 1));
    }

    const auto& cur_page_obj = cur_pages_[static_cast<size_t>(cur_page_)];
    // Collect layout-anchored highlights for current chapter/page
    std::unordered_set<int> hl_lines;
    std::vector<std::pair<int, int>> hl_word_ranges;
    collect_page_highlights(cur_chapter_, cur_page_, &cur_page_obj, &cur_paragraphs_,
                            hl_word_ranges, hl_lines);

    const lv_image_dsc_t* dsc = nullptr;
    const bool has_hl = !hl_lines.empty() || !hl_word_ranges.empty();
    if (!has_hl && sel_start_idx_ < 0 && sel_end_idx_ < 0) {
        const size_t want_sz = static_cast<size_t>(renderer_.width()) * static_cast<size_t>(renderer_.height());
        const int si = find_page_cache_slot(cur_chapter_, cur_page_);
        if (si >= 0 && page_cache_[si].pixels.size() == want_sz) {
            auto& slot = page_cache_[si];
            std::vector<uint8_t> old_pix = std::move(slot.pixels);
            std::vector<WordBox> new_words = std::move(slot.words);
            slot.chapter = -1;
            slot.page = -1;
            slot.words.clear();
            dsc = renderer_.swap_prerendered_buffer(old_pix);
            if (dsc) cur_word_boxes_ = std::move(new_words);
        }
    }
    if (!dsc && renderer_.has_fonts()) {
        dsc = renderer_.render_page(cur_page_obj, cur_word_boxes_,
                                    hl_lines.empty() ? nullptr : &hl_lines,
                                    sel_start_idx_, sel_end_idx_,
                                    hl_word_ranges.empty() ? nullptr : &hl_word_ranges);
    }
    last_rendered_chapter_ = cur_chapter_;
    last_rendered_page_ = cur_page_;

    if (top_h > 0) {
        reader_top_bar_ = render_reader_status_line(root_, cfg_.reader_status.top, true, top_h, true, reader_top_zones_);
    }

    if (!renderer_.has_fonts() || !dsc || !dsc->data || dsc->data_size == 0) {
        lv_obj_t* err_lbl = r_label(root_,
                                    "No readable font loaded.\nAdd a .ttf font to /fonts and reopen.",
                                    f_sm(), rc_ink(dark));
        lv_obj_set_style_text_align(err_lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(err_lbl);
        lv_obj_invalidate(root_);
        return;
    }

    lv_obj_t* page_img = lv_image_create(root_);
    reader_page_img_ = page_img;
    const bool cur_has_img = rendered_page_has_image(cur_pages_[static_cast<size_t>(cur_page_)]);
    hal_.set_page_image_role(page_img, aa_on, cur_has_img);
    lv_image_set_src(page_img, dsc);
    lv_obj_align(page_img, LV_ALIGN_TOP_MID, 0, top_h);
    lv_obj_add_flag(page_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_invalidate(root_);

    {
        if (cur_has_img || reader_last_page_had_image_) {
            hal_.request_full_refresh();
            turns_since_full_refresh_ = 0;
        }
        reader_last_page_had_image_ = cur_has_img;
    }

    // Long-press any word -> starts interactive word selection & shows adaptive Top/Bottom Action Panel!
    lv_obj_add_event_cb(page_img, [](lv_event_t* e) {
        auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (app->reader_modal_ != ReaderModal::None) return;
        lv_indev_t* indev = lv_indev_active();
        if (!indev) return;
        lv_point_t pt{};
        lv_indev_get_point(indev, &pt);
        int rx = pt.x;
        int ry = pt.y - app->reader_top_bar_h();
        int best_i = -1;
        int best_d = 100000;
        for (int i = 0; i < static_cast<int>(app->cur_word_boxes_.size()); ++i) {
            const auto& wb = app->cur_word_boxes_[static_cast<size_t>(i)];
            if (ry >= wb.y - 8 && ry <= wb.y + wb.h + 8) {
                if (rx >= wb.x - 8 && rx <= wb.x + wb.w + 8) { best_i = i; break; }
                int dx = std::abs(rx - (wb.x + wb.w / 2));
                if (dx < best_d) { best_d = dx; best_i = i; }
            }
        }
        if (best_i >= 0) {
            app->select_reader_word_at(best_i, false);
        }
    }, LV_EVENT_LONG_PRESSED, this);

    // Tap zones / Active multi-word selection extension / Highlight-Select mode
    lv_obj_add_event_cb(page_img, [](lv_event_t* e) {
        auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (app->reader_modal_ != ReaderModal::None) return;
        lv_indev_t* indev = lv_indev_active();
        if (!indev) return;
        lv_point_t pt{};
        lv_indev_get_point(indev, &pt);
        int rx = pt.x;
        int ry = pt.y - app->reader_top_bar_h();

        if (app->reader_selection_active() || app->reader_highlight_mode_) {
            int best_i = -1;
            int best_d = 100000;
            for (int i = 0; i < static_cast<int>(app->cur_word_boxes_.size()); ++i) {
                const auto& wb = app->cur_word_boxes_[static_cast<size_t>(i)];
                if (ry >= wb.y - 10 && ry <= wb.y + wb.h + 10) {
                    if (rx >= wb.x - 8 && rx <= wb.x + wb.w + 8) { best_i = i; break; }
                    int dx = std::abs(rx - (wb.x + wb.w / 2));
                    if (dx < best_d) { best_d = dx; best_i = i; }
                }
            }
            if (best_i >= 0) {
                app->select_reader_word_at(best_i, app->reader_selection_active());
            } else if (app->reader_selection_active()) {
                app->clear_reader_selection();
            }
            return;
        }

        if (app->handle_reader_link_tap(rx, ry)) return;

        const int vw = app->reader_view_w();
        const int next_delta = app->cfg_.next_on_left ? -1 : +1;
        if (app->cfg_.touch_zone_mode == 2) {  // Swipe only: tap anywhere opens controls
            app->open_reader_modal(ReaderModal::Controls);
        } else if (app->cfg_.touch_zone_mode == 1) {  // Two halves (center narrow strip opens controls)
            if (pt.x < vw * 42 / 100) app->reader_turn_page(-next_delta);
            else if (pt.x > vw * 58 / 100) app->reader_turn_page(next_delta);
            else app->open_reader_modal(ReaderModal::Controls);
        } else {  // Three tap zones (default)
            if (pt.x < vw * 28 / 100) app->reader_turn_page(-next_delta);
            else if (pt.x > vw * 72 / 100) app->reader_turn_page(next_delta);
            else app->open_reader_modal(ReaderModal::Controls);
        }
    }, LV_EVENT_SHORT_CLICKED, this);

    // Horizontal swipe gesture for page turns
    lv_obj_add_event_cb(page_img, [](lv_event_t* e) {
        auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (!app->cfg_.swipe_gestures || app->reader_modal_ != ReaderModal::None) return;
        lv_indev_t* indev = lv_indev_active();
        if (!indev) return;
        lv_dir_t dir = lv_indev_get_gesture_dir(indev);
        if (dir == LV_DIR_LEFT) app->reader_turn_page(+1);
        else if (dir == LV_DIR_RIGHT) app->reader_turn_page(-1);
    }, LV_EVENT_GESTURE, this);

    // Bookmark corner ribbon (created once and toggled in place on page turns)
    if (font_icon_md_) {
        reader_bmk_icon_ = r_icon(root_, icons::ICON_BOOKMARK, font_icon_md_, rc_ink(dark));
        lv_obj_align(reader_bmk_icon_, LV_ALIGN_TOP_RIGHT, -18, top_h + 8);
        if (!is_current_page_bookmarked()) lv_obj_add_flag(reader_bmk_icon_, LV_OBJ_FLAG_HIDDEN);
    }

    // Highlight/Select mode banner (only when no active selection panel is open)
    if (reader_highlight_mode_ && !reader_selection_active()) {
        lv_obj_t* hb = lv_obj_create(root_);
        lv_obj_set_size(hb, kDisplayWidth - 48, 48);
        lv_obj_align(hb, LV_ALIGN_TOP_MID, 0, top_h + 8);
        lv_obj_add_style(hb, &st_btn_solid_, 0);
        lv_obj_set_style_pad_hor(hb, 16, 0);
        lv_obj_set_style_pad_ver(hb, 0, 0);
        lv_obj_clear_flag(hb, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(r_label(hb, "Select mode · Tap a word to start selection", f_xs(), rc_paper(false)),
                     LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t* done_hl = lv_button_create(hb);
        lv_obj_align(done_hl, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_set_style_bg_color(done_hl, rc_paper(false), 0);
        lv_obj_set_style_bg_opa(done_hl, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(done_hl, 0, 0);
        lv_obj_set_style_radius(done_hl, 8, 0);
        lv_obj_set_style_pad_hor(done_hl, 12, 0);
        lv_obj_set_style_pad_ver(done_hl, 4, 0);
        r_label(done_hl, "Done", f_xs(), rc_ink(false));
        lv_obj_add_event_cb(done_hl, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->reader_highlight_mode_ = false;
            a->sel_start_idx_ = -1;
            a->sel_end_idx_ = -1;
            lv_obj_clean(a->root_);
            a->render_reader();
        }, LV_EVENT_CLICKED, this);
    }

    // Adaptive Top / Bottom Selection Action Panel (never covers selected text!)
    if (reader_selection_active()) {
        render_selection_action_panel(top_h, foot_h, canvas_h);
    }

    // Optional thin progress line above footer
    if (cfg_.reader_status.show_all && cfg_.reader_status.progress_line) {
        int line_bottom = cfg_.reader_status.has_footer()
                              ? (cfg_.reader_status.font_size == 1 ? 46 : 38)
                              : 2;
        lv_obj_t* pl = ui::progress_bar(
            root_, reader_view_w() - 48, 5, cfg_.current_book_progress, aa_on ? 2 : 0,
            aa_on ? (dark ? lv_color_hex(0x3E3E3E) : lv_color_hex(0xDCDCDC)) : paper_col,
            aa_on ? (dark ? lv_color_hex(0x777777) : lv_color_hex(0x888888)) : rc_ink(dark));
        reader_prog_bar_ = pl;
        lv_obj_align(pl, LV_ALIGN_BOTTOM_MID, 0, -line_bottom - 2);
        lv_obj_set_style_bg_color(pl, rc_ink(dark), LV_PART_INDICATOR);
    }

    if (cfg_.reader_status.has_footer()) {
        int fh = (cfg_.reader_status.font_size == 1) ? 46 : 38;
        reader_foot_bar_ = render_reader_status_line(root_, cfg_.reader_status.footer, false, fh, true, reader_foot_zones_);
    }

    // Floating "← Back" pill after following an in-page link (e.g. HTML TOC / footnote jump)
    if (!reader_link_back_stack_.empty() && !reader_selection_active() && reader_modal_ == ReaderModal::None) {
        const int foot_offset = cfg_.reader_status.has_footer()
                                    ? ((cfg_.reader_status.font_size == 1) ? 58 : 50)
                                    : 16;
        lv_obj_t* back_pill = lv_button_create(root_);
        reader_back_pill_ = back_pill;
        lv_obj_set_size(back_pill, 132, 42);
        lv_obj_align(back_pill, LV_ALIGN_BOTTOM_LEFT, 18, -foot_offset);
        lv_obj_add_style(back_pill, &st_row_, 0);
        lv_obj_set_style_bg_color(back_pill, rc_paper(dark), 0);
        lv_obj_set_style_bg_opa(back_pill, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(back_pill, 2, 0);
        lv_obj_set_style_border_color(back_pill, rc_ink(dark), 0);
        lv_obj_set_style_radius(back_pill, 21, 0);
        lv_obj_set_style_pad_hor(back_pill, 12, 0);
        lv_obj_set_style_pad_ver(back_pill, 0, 0);
        lv_obj_set_ext_click_area(back_pill, 10);
        lv_obj_clear_flag(back_pill, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_flex_flow(back_pill, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(back_pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(back_pill, 6, 0);
        if (font_icon_xs_) r_icon(back_pill, icons::ICON_ARROW_LEFT, font_icon_xs_, rc_ink(dark));
        r_label(back_pill, "Back", f_xs(), rc_ink(dark));
        lv_obj_add_event_cb(back_pill, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->reader_link_go_back();
        }, LV_EVENT_CLICKED, this);
    }

    // Floating "Resume Reading" pill when visiting a book directly from Clippings/Highlights
    if (clipping_peek_active_ && !reader_selection_active() && reader_modal_ == ReaderModal::None) {
        const int foot_offset = cfg_.reader_status.has_footer()
                                    ? ((cfg_.reader_status.font_size == 1) ? 58 : 50)
                                    : 16;
        lv_obj_t* res_pill = lv_button_create(root_);
        reader_resume_pill_ = res_pill;
        lv_obj_set_size(res_pill, LV_SIZE_CONTENT, 44);
        lv_obj_align(res_pill, LV_ALIGN_BOTTOM_LEFT,
                     reader_link_back_stack_.empty() ? 18 : 160, -foot_offset);
        lv_obj_add_style(res_pill, &st_btn_solid_, 0);
        lv_obj_set_style_bg_color(res_pill, rc_ink(dark), 0);
        lv_obj_set_style_bg_opa(res_pill, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(res_pill, 2, 0);
        lv_obj_set_style_border_color(res_pill, rc_ink(dark), 0);
        lv_obj_set_style_radius(res_pill, 22, 0);
        lv_obj_set_style_pad_hor(res_pill, 16, 0);
        lv_obj_set_style_pad_ver(res_pill, 0, 0);
        lv_obj_set_ext_click_area(res_pill, 12);
        lv_obj_clear_flag(res_pill, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_flex_flow(res_pill, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(res_pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(res_pill, 7, 0);
        if (font_icon_xs_) r_icon(res_pill, icons::ICON_BOOK_OPEN, font_icon_xs_, rc_paper(dark));
        char rbuf[40];
        std::snprintf(rbuf, sizeof(rbuf), "Resume Reading · %u%%", clipping_resume_pct_);
        r_label(res_pill, rbuf, f_xs(), rc_paper(dark));
        lv_obj_add_event_cb(res_pill, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->resume_reading_from_clipping();
        }, LV_EVENT_CLICKED, this);
    }
}

}  // namespace avocado

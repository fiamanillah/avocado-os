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
#include "avocado/ui/theme/avocado_logo_img.h"

namespace fs = std::filesystem;

namespace avocado {

const std::vector<MediaEntry>& AvocadoApp::get_wallpapers() {
    if (!wallpapers_cache_valid_) {
        cached_wallpapers_ = paths_.list_wallpapers();
        wallpapers_cache_valid_ = true;
    }
    return cached_wallpapers_;
}

void AvocadoApp::queue_active_lockscreen_precache() {
    std::string target;
    if (cfg_.sleep_style == 0 && !cfg_.current_book_path.empty()) {
        target = cfg_.current_book_path;
    } else if (cfg_.sleep_style == 1) {
        if (!cfg_.selected_wallpaper.empty() && cfg_.selected_wallpaper != "__random__") {
            target = paths_.wallpapers_dir() + "/" + cfg_.selected_wallpaper;
        } else {
            const auto& ws = get_wallpapers();
            if (!ws.empty()) target = ws[0].full_path;
        }
    }
    if (target.empty() || cover_cache_.has_disk_cache(target, kDisplayWidth, kDisplayHeight) ||
        cover_cache_.is_known_missing(target)) {
        return;
    }
    for (const auto& j : precache_jobs_) {
        if (j.path == target && j.w == kDisplayWidth && j.h == kDisplayHeight) return;
    }
    precache_jobs_.push_front(PrecacheJob{target, kDisplayWidth, kDisplayHeight});
}

void AvocadoApp::render_sleep() {
    auto rtc = hal_.get_time();
    auto bat = hal_.get_battery();
    static const char* kMonths[] = {"", "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const char* mname = (rtc.month >= 1 && rtc.month <= 12) ? kMonths[rtc.month] : "Jan";
    char date_buf[48];
    std::snprintf(date_buf, sizeof(date_buf), "%s %u, %u", mname, rtc.day, rtc.year);

    bool has_bg_image = false;

    // Style 0: Current Book Cover (full-bleed dithered cover via CoverCache)
    if (cfg_.sleep_style == 0 && !cfg_.current_book_path.empty()) {
        if (const lv_image_dsc_t* cov =
                cover_cache_.get_cover(cfg_.current_book_path, kDisplayWidth, kDisplayHeight)) {
            lv_obj_t* bg = lv_image_create(root_);
            lv_image_set_src(bg, cov);
            lv_obj_center(bg);
            has_bg_image = true;
        }
    }
    // Style 1: Selected Wallpaper or Random Wallpaper (auto-selects first available if none chosen)
    if (cfg_.sleep_style == 1) {
        std::string wpath;
        if (cfg_.selected_wallpaper == "__random__") {
            const auto& ws = get_wallpapers();
            if (!ws.empty()) {
                size_t idx = (static_cast<size_t>(last_tick_ms_) ^ (static_cast<size_t>(rtc.second) * 2654435761u)) % ws.size();
                if (ws.size() > 1 && static_cast<int>(idx) == last_random_wallpaper_idx_) {
                    idx = (idx + 1) % ws.size();
                }
                last_random_wallpaper_idx_ = static_cast<int>(idx);
                wpath = ws[idx].full_path;
            }
        } else if (!cfg_.selected_wallpaper.empty()) {
            wpath = paths_.wallpapers_dir() + "/" + cfg_.selected_wallpaper;
        } else {
            const auto& ws = get_wallpapers();
            if (!ws.empty()) wpath = ws[0].full_path;
        }
        if (!wpath.empty()) {
            if (const lv_image_dsc_t* wp =
                    cover_cache_.get_cover(wpath, kDisplayWidth, kDisplayHeight)) {
                lv_obj_t* bg = lv_image_create(root_);
                lv_image_set_src(bg, wp);
                lv_obj_center(bg);
                has_bg_image = true;
            }
        }
    }

    if (!has_bg_image) {
        const auto stats = stats_store_.summarize(rtc, cfg_.daily_goal_min);
        const uint32_t daily_goal = std::max<uint16_t>(1, cfg_.daily_goal_min);
        const uint32_t daily_pct = std::min<uint32_t>(100, (stats.today_minutes * 100u) / daily_goal);
        if (cfg_.sleep_style == 2) {
            // Style 2: Reading Stats & Clock (minimalist 2-column metric card)
            lv_obj_t* logo = lv_image_create(root_);
            lv_image_set_src(logo, avocado_logo_dsc_ptr());
            lv_obj_align(logo, LV_ALIGN_TOP_MID, 0, 84);
            lv_obj_align(ui::label(root_, "AVOCADO OS", f_xs(), ui::muted()), LV_ALIGN_TOP_MID, 0, 230);

            lv_obj_t* card = lv_obj_create(root_);
            lv_obj_set_size(card, ui::kShellContentW, LV_SIZE_CONTENT);
            lv_obj_align(card, LV_ALIGN_CENTER, 0, 42);
            lv_obj_add_style(card, &st_row_, 0);
            lv_obj_set_style_border_width(card, 2, 0);
            lv_obj_set_style_border_color(card, ui::ink(), 0);
            lv_obj_set_style_radius(card, 18, 0);
            lv_obj_set_style_pad_all(card, 24, 0);
            lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(card, 14, 0);

            const int cw = ui::kShellContentW - 48;
            ui::label(card, format_clock().c_str(), f_count_big(), ui::ink());
            ui::label(card, date_buf, f_sm(), ui::muted());

            lv_obj_t* sep = lv_obj_create(card);
            lv_obj_set_size(sep, cw, 1);
            lv_obj_set_style_bg_color(sep, ui::rule(), 0);
            lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(sep, 0, 0);

            // Balanced 2-column metric split: Today + Goal Bar | Streak
            lv_obj_t* mrow = lv_obj_create(card);
            lv_obj_set_size(mrow, cw, LV_SIZE_CONTENT);
            lv_obj_add_style(mrow, &st_flat_, 0);
            lv_obj_set_style_bg_opa(mrow, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(mrow, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(mrow, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(mrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

            const int col_w = (cw - 24) / 2;
            lv_obj_t* col_l = lv_obj_create(mrow);
            lv_obj_set_size(col_l, col_w, LV_SIZE_CONTENT);
            lv_obj_add_style(col_l, &st_flat_, 0);
            lv_obj_set_style_bg_opa(col_l, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(col_l, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(col_l, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(col_l, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(col_l, 4, 0);
            ui::label(col_l, "TODAY", f_xs(), ui::muted());
            char tbuf[32];
            std::snprintf(tbuf, sizeof(tbuf), "%u / %um",
                          static_cast<unsigned>(stats.today_minutes), static_cast<unsigned>(daily_goal));
            ui::label(col_l, tbuf, f_md(), ui::ink());
            ui::progress_bar(col_l, col_w - 20, 6, static_cast<int>(daily_pct), 3,
                             lv_color_hex(0xE0E0E0), ui::ink());

            lv_obj_t* vsep = lv_obj_create(mrow);
            lv_obj_set_size(vsep, 1, 64);
            lv_obj_set_style_bg_color(vsep, ui::rule(), 0);
            lv_obj_set_style_bg_opa(vsep, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(vsep, 0, 0);

            lv_obj_t* col_r = lv_obj_create(mrow);
            lv_obj_set_size(col_r, col_w, LV_SIZE_CONTENT);
            lv_obj_add_style(col_r, &st_flat_, 0);
            lv_obj_set_style_bg_opa(col_r, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(col_r, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(col_r, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(col_r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(col_r, 4, 0);
            ui::label(col_r, "STREAK", f_xs(), ui::muted());
            char stkb[32];
            std::snprintf(stkb, sizeof(stkb), "%u %s",
                          static_cast<unsigned>(stats.current_streak),
                          stats.current_streak == 1 ? "day" : "days");
            ui::label(col_r, stkb, f_md(), ui::ink());
            char avg_b[32];
            std::snprintf(avg_b, sizeof(avg_b), "%um avg", static_cast<unsigned>(stats.avg_week_minutes));
            ui::label(col_r, avg_b, f_xs(), ui::muted());

            lv_obj_t* sep2 = lv_obj_create(card);
            lv_obj_set_size(sep2, cw, 1);
            lv_obj_set_style_bg_color(sep2, ui::rule(), 0);
            lv_obj_set_style_bg_opa(sep2, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(sep2, 0, 0);

            make_ui_text(card, cfg_.current_book_title.c_str(), f_md(), ui::ink(),
                         cw, 1, LV_TEXT_ALIGN_CENTER);

            size_t n_books = 0;
            {
                std::lock_guard<std::mutex> clk(companion_mu_);
                n_books = library_index_.entries().size();
            }
            char sbuf[96];
            std::snprintf(sbuf, sizeof(sbuf), "%u%% complete  ·  %zu books in library",
                          cfg_.current_book_progress, n_books);
            ui::label(card, sbuf, f_xs(), ui::muted());
        } else {
            // Style 3 (or fallback): Minimal Avocado + Serene Editorial Clock
            lv_obj_t* col = lv_obj_create(root_);
            lv_obj_set_size(col, ui::kShellContentW, LV_SIZE_CONTENT);
            lv_obj_align(col, LV_ALIGN_CENTER, 0, -28);
            lv_obj_add_style(col, &st_flat_, 0);
            lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(col, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(col, 14, 0);

            lv_obj_t* img = lv_image_create(col);
            lv_image_set_src(img, avocado_logo_dsc_ptr());
            ui::label(col, "avocado.", f_md(), ui::muted());

            lv_obj_t* clk_l = ui::label(col, format_clock().c_str(), f_count_big(), ui::ink());
            lv_obj_set_style_pad_top(clk_l, 12, 0);
            ui::label(col, date_buf, f_md(), ui::muted());

            lv_obj_t* rule = lv_obj_create(col);
            lv_obj_set_size(rule, 96, 2);
            lv_obj_set_style_bg_color(rule, ui::ink(), 0);
            lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(rule, 0, 0);

            if (!cfg_.current_book_title.empty()) {
                ui::label(col, "CURRENTLY READING", f_xs(), ui::muted());
                make_ui_text(col, cfg_.current_book_title.c_str(), f_md(), ui::ink(),
                             ui::kShellContentW - 40, 2, LV_TEXT_ALIGN_CENTER);

                ui::progress_bar(col, 180, 6, cfg_.current_book_progress, 3,
                                 lv_color_hex(0xE0E0E0), ui::ink());

                char pbuf[48];
                std::snprintf(pbuf, sizeof(pbuf), "%u%% complete", cfg_.current_book_progress);
                ui::label(col, pbuf, f_xs(), ui::muted());
            }
        }
    }

    // Compact Top Floating Capsule over Cover/Wallpaper (omitted on Power Off — no header bar)
    char short_date_buf[24];
    std::snprintf(short_date_buf, sizeof(short_date_buf), "%s %u", mname, rtc.day);
    const bool show_top_bar =
        has_bg_image && !sleep_is_poweroff_ && (cfg_.lock_show_clock || cfg_.lock_show_battery);
    if (show_top_bar) {
        lv_obj_t* top_pill = lv_obj_create(root_);
        lv_obj_set_size(top_pill, ui::kShellContentW, 54);
        lv_obj_align(top_pill, LV_ALIGN_TOP_MID, 0, 18);
        lv_obj_add_style(top_pill, &st_row_, 0);
        lv_obj_set_style_border_width(top_pill, 2, 0);
        lv_obj_set_style_border_color(top_pill, ui::ink(), 0);
        lv_obj_set_style_radius(top_pill, 27, 0);
        lv_obj_set_style_pad_hor(top_pill, 16, 0);
        lv_obj_set_style_pad_ver(top_pill, 0, 0);
        lv_obj_clear_flag(top_pill, LV_OBJ_FLAG_SCROLLABLE);

        if (cfg_.lock_show_clock) {
            lv_obj_t* lbox = lv_obj_create(top_pill);
            lv_obj_set_size(lbox, LV_SIZE_CONTENT, 38);
            lv_obj_align(lbox, LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_add_style(lbox, &st_flat_, 0);
            lv_obj_set_style_bg_opa(lbox, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(lbox, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(lbox, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(lbox, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(lbox, 8, 0);
            ui::label(lbox, format_clock().c_str(), f_sm(), ui::ink());
            ui::label(lbox, short_date_buf, f_xs(), ui::muted());
        }
        lv_obj_t* mid_logo = lv_image_create(top_pill);
        lv_image_set_src(mid_logo, avocado_mini_dsc_ptr());
        lv_obj_align(mid_logo, LV_ALIGN_CENTER, 0, 0);
        if (cfg_.lock_show_battery) {
            lv_obj_t* rbox = lv_obj_create(top_pill);
            lv_obj_set_size(rbox, LV_SIZE_CONTENT, 38);
            lv_obj_align(rbox, LV_ALIGN_RIGHT_MID, 0, 0);
            lv_obj_add_style(rbox, &st_flat_, 0);
            lv_obj_set_style_bg_opa(rbox, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(rbox, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(rbox, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(rbox, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(rbox, 5, 0);
            if (font_icon_xs_) {
                ui::icon(rbox, bat.charging ? icons::ICON_BATTERY_CHARGING : icons::ICON_BATTERY,
                          font_icon_xs_, ui::ink());
            }
            char bbuf[24];
            std::snprintf(bbuf, sizeof(bbuf), "%u%%", bat.percent);
            ui::label(rbox, bbuf, f_xs(), ui::ink());
        }
    } else if (!has_bg_image && !sleep_is_poweroff_ && cfg_.lock_show_battery) {
        char bbuf[40];
        if (bat.charging) std::snprintf(bbuf, sizeof(bbuf), "Charging · %u%%", bat.percent);
        else std::snprintf(bbuf, sizeof(bbuf), "Battery %u%%", bat.percent);
        lv_obj_align(ui::label(root_, bbuf, f_xs(), ui::muted()), LV_ALIGN_TOP_RIGHT, -32, 28);
    }

    // Compact Bottom Info Card over Cover/Wallpaper (suppressed on Power Off so only badge shows)
    const std::string owner_str = cfg_.formatted_owner_line();
    const bool show_bottom_card =
        has_bg_image && !sleep_is_poweroff_ &&
        ((cfg_.lock_show_progress && !cfg_.current_book_title.empty()) ||
         (cfg_.lock_show_owner && !owner_str.empty()) ||
         audio_player_.state().playing);
    if (show_bottom_card) {
        const int inner_w = ui::kShellContentW - 44;
        lv_obj_t* bcard = lv_obj_create(root_);
        lv_obj_set_size(bcard, ui::kShellContentW, LV_SIZE_CONTENT);
        lv_obj_align(bcard, LV_ALIGN_BOTTOM_MID, 0, -18);
        lv_obj_add_style(bcard, &st_row_, 0);
        lv_obj_set_style_bg_color(bcard, ui::paper(), 0);
        lv_obj_set_style_bg_opa(bcard, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(bcard, 2, 0);
        lv_obj_set_style_border_color(bcard, ui::ink(), 0);
        lv_obj_set_style_radius(bcard, 16, 0);
        lv_obj_set_style_pad_hor(bcard, 20, 0);
        lv_obj_set_style_pad_ver(bcard, 14, 0);
        lv_obj_clear_flag(bcard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(bcard, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(bcard, 8, 0);

        if (cfg_.lock_show_progress && !cfg_.current_book_title.empty()) {
            lv_obj_t* hdr = lv_obj_create(bcard);
            lv_obj_set_size(hdr, inner_w, 32);
            lv_obj_add_style(hdr, &st_flat_, 0);
            lv_obj_set_style_bg_opa(hdr, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_t* bt = make_ui_text(hdr, cfg_.current_book_title.c_str(), f_sm(), ui::ink(),
                                        inner_w - 68, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(bt, LV_ALIGN_LEFT_MID, 0, 0);
            char pbuf[16];
            std::snprintf(pbuf, sizeof(pbuf), "%u%%", cfg_.current_book_progress);
            lv_obj_align(ui::label(hdr, pbuf, f_sm(), ui::ink()), LV_ALIGN_RIGHT_MID, 0, 0);

            ui::progress_bar(bcard, inner_w, 8, cfg_.current_book_progress, 4,
                             lv_color_hex(0xDCDCDC), lv_color_hex(0x888888));
        }
        if (audio_player_.state().playing) {
            lv_obj_t* arow = lv_obj_create(bcard);
            lv_obj_set_size(arow, inner_w, 28);
            lv_obj_add_style(arow, &st_flat_, 0);
            lv_obj_set_style_bg_opa(arow, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(arow, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(arow, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(arow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(arow, 8, 0);
            if (font_icon_xs_) ui::icon(arow, icons::ICON_AUDIO_LINES, font_icon_xs_, ui::ink());
            make_ui_text(arow, audio_player_.state().book_name.c_str(), f_xs(), ui::ink(),
                         inner_w - 30, 1, LV_TEXT_ALIGN_LEFT);
        }
        if (cfg_.lock_show_owner && !owner_str.empty()) {
            lv_obj_t* ow = make_ui_text(bcard, owner_str.c_str(), f_xs(), ui::muted(),
                                        inner_w, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_set_style_min_height(ow, 24, 0);
        }
    } else if (!has_bg_image) {
        if (cfg_.lock_show_owner && !owner_str.empty()) {
            lv_obj_t* ow = make_ui_text(root_, owner_str.c_str(), f_sm(), ui::ink(),
                                        ui::kShellContentW, 1, LV_TEXT_ALIGN_CENTER);
            lv_obj_align(ow, LV_ALIGN_BOTTOM_MID, 0, -108);
        }
        if (audio_player_.state().playing) {
            std::string now_p = "Playing: " + audio_player_.state().book_name;
            lv_obj_t* np = make_ui_text(root_, now_p.c_str(), f_sm(), ui::ink(),
                                        ui::kShellContentW, 1, LV_TEXT_ALIGN_CENTER);
            lv_obj_align(np, LV_ALIGN_BOTTOM_MID, 0, -150);
        }
        if (!sleep_is_poweroff_) {
            lv_obj_align(ui::label(root_,
                                    sleep_is_preview_ ? "Tap anywhere to close preview" : "Press Power to wake",
                                    f_sm(), ui::muted()),
                         LV_ALIGN_BOTTOM_MID, 0, -54);
        }
    }

    if (sleep_is_poweroff_) {
        // High-contrast small pill badge with zero top header clutter
        lv_obj_t* pbadge = lv_obj_create(root_);
        lv_obj_set_size(pbadge, LV_SIZE_CONTENT, 44);
        lv_obj_align(pbadge, LV_ALIGN_BOTTOM_MID, 0, -32);
        lv_obj_add_style(pbadge, &st_btn_solid_, 0);
        lv_obj_set_style_radius(pbadge, 22, 0);
        lv_obj_set_style_border_width(pbadge, 2, 0);
        lv_obj_set_style_border_color(pbadge, ui::paper(), 0);
        lv_obj_set_style_outline_width(pbadge, 2, 0);
        lv_obj_set_style_outline_color(pbadge, ui::ink(), 0);
        lv_obj_set_style_pad_hor(pbadge, 20, 0);
        lv_obj_set_style_pad_ver(pbadge, 0, 0);
        lv_obj_clear_flag(pbadge, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(pbadge, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(pbadge, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(pbadge, 8, 0);
        if (font_icon_xs_) ui::icon(pbadge, icons::ICON_POWER, font_icon_xs_, ui::paper());
        ui::label(pbadge, "POWERED OFF  ·  Hold Power to turn on", f_xs(), ui::paper());
    }

    if (sleep_is_preview_) {
        lv_obj_t* tap = lv_obj_create(root_);
        lv_obj_set_size(tap, kDisplayWidth, kDisplayHeight);
        lv_obj_align(tap, LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_bg_opa(tap, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(tap, 0, 0);
        lv_obj_add_flag(tap, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(tap, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(tap, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->show_screen(ScreenId::LockScreenSettings, -1, false);
        }, LV_EVENT_CLICKED, this);
    }
}


}  // namespace avocado

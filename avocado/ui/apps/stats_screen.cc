#include "avocado/ui/apps/apps_internal.h"

namespace avocado {

void AvocadoApp::render_stats_app() {
    const auto today = hal_.get_time();
    const auto st = stats_store_.summarize(today, cfg_.daily_goal_min);
    cfg_.reading_minutes_today = st.today_minutes;

    auto fmt_hm = [](uint32_t mins) -> std::string {
        char b[32];
        if (mins >= 60u) std::snprintf(b, sizeof(b), "%uh %um",
                                       static_cast<unsigned>(mins / 60u), static_cast<unsigned>(mins % 60u));
        else std::snprintf(b, sizeof(b), "%um", static_cast<unsigned>(mins));
        return b;
    };

    char smeta[32];
    std::snprintf(smeta, sizeof(smeta), "%ud streak", static_cast<unsigned>(st.current_streak));
    build_title_bar(root_, "Reading Stats", smeta);

    // 2-Tab Switcher: Overview & Chart | Goals & Sync
    lv_obj_t* tabs = lv_obj_create(root_);
    lv_obj_set_size(tabs, kContentW, 50);
    lv_obj_align(tabs, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(tabs, &st_flat_, 0);
    lv_obj_clear_flag(tabs, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(tabs, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tabs, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto add_stab = [&](const char* ic, const char* lbl, int idx) {
        bool act = (stats_tab_ == idx);
        lv_obj_t* b = lv_button_create(tabs);
        lv_obj_set_size(b, (kContentW - 12) / 2, 46);
        lv_obj_add_style(b, act ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, ac_ink(), 0);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 8, 0);
        lv_color_t fg = act ? ac_paper() : ac_ink();
        if (font_icon_xs_) a_icon(b, ic, font_icon_xs_, fg);
        a_label(b, lbl, f_sm(), fg);
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(idx)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->stats_tab_ = static_cast<int>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            a->show_screen(ScreenId::Stats, -1, false);
        }, LV_EVENT_CLICKED, this);
    };
    add_stab(icons::ICON_FLAME, "Overview & Chart", 0);
    add_stab(icons::ICON_SLIDERS, "Goals & Sync", 1);

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 78);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop + 64);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 12, 0);

    // Count library books (Finished / Reading / Unread) in memory without opening any ZIPs or .pos files
    int lib_total = 0, lib_done = 0, lib_reading = 0;
    for (const auto& kv : library_index_.entries()) {
        ++lib_total;
        uint8_t pct = 0;
        uint64_t ts = 0;
        bool started = false;
        bool finished = false;
        if (progress_store_.get_summary(kv.first, pct, ts, nullptr, &started, &finished)) {
            if (finished || pct >= 98) ++lib_done;
            else if (pct > 0 || started) ++lib_reading;
        }
    }

    if (stats_tab_ == 0) {
        // 1. Today's Daily Goal Hero Card (132 px)
        const uint32_t daily_goal = std::max<uint16_t>(1, cfg_.daily_goal_min);
        const uint32_t daily_pct = std::min<uint32_t>(100, (st.today_minutes * 100u) / daily_goal);
        const bool goal_met = (st.today_minutes >= daily_goal);
        const uint32_t remain_m = goal_met ? 0u : (daily_goal - st.today_minutes);

        lv_obj_t* hero = lv_obj_create(body);
        lv_obj_set_size(hero, kContentW, 132);
        lv_obj_add_style(hero, &st_card_, 0);
        lv_obj_clear_flag(hero, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_hor(hero, 18, 0);
        lv_obj_set_style_pad_ver(hero, 14, 0);

        lv_obj_align(a_label(hero, "TODAY'S READING GOAL", f_xs(), ac_muted()), LV_ALIGN_TOP_LEFT, 0, 0);
        lv_obj_t* gpill = lv_obj_create(hero);
        lv_obj_set_size(gpill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_align(gpill, LV_ALIGN_TOP_RIGHT, 0, -2);
        lv_obj_clear_flag(gpill, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(gpill, goal_met ? ac_ink() : ac_paper(), 0);
        lv_obj_set_style_bg_opa(gpill, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(gpill, ac_ink(), 0);
        lv_obj_set_style_border_width(gpill, 2, 0);
        lv_obj_set_style_radius(gpill, 12, 0);
        lv_obj_set_style_pad_hor(gpill, 10, 0);
        lv_obj_set_style_pad_ver(gpill, 2, 0);
        char gtxt[32];
        if (goal_met) std::snprintf(gtxt, sizeof(gtxt), "Goal Met!");
        else std::snprintf(gtxt, sizeof(gtxt), "%u%% · %um left",
                           static_cast<unsigned>(daily_pct), static_cast<unsigned>(remain_m));
        a_label(gpill, gtxt, f_xs(), goal_met ? ac_paper() : ac_ink());

        char hnum[48];
        std::snprintf(hnum, sizeof(hnum), "%u / %u min",
                      static_cast<unsigned>(st.today_minutes), static_cast<unsigned>(daily_goal));
        lv_obj_align(a_label(hero, hnum, f_title(), ac_ink()), LV_ALIGN_LEFT_MID, 0, -2);

        char hsub[48];
        std::snprintf(hsub, sizeof(hsub), "%u pages today", static_cast<unsigned>(st.today_pages));
        lv_obj_align(a_label(hero, hsub, f_sm(), ac_muted()), LV_ALIGN_RIGHT_MID, 0, 4);

        lv_obj_t* hbar = lv_bar_create(hero);
        lv_obj_set_size(hbar, kContentW - 40, 12);
        lv_bar_set_range(hbar, 0, 100);
        lv_bar_set_value(hbar, static_cast<int32_t>(daily_pct), LV_ANIM_OFF);
        lv_obj_align(hbar, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_set_style_bg_color(hbar, lv_color_hex(0xDCDCDC), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(hbar, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(hbar, 1, LV_PART_MAIN);
        lv_obj_set_style_border_color(hbar, lv_color_hex(0x888888), LV_PART_MAIN);
        lv_obj_set_style_border_opa(hbar, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(hbar, ac_ink(), LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(hbar, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_style_radius(hbar, 6, LV_PART_MAIN);
        lv_obj_set_style_radius(hbar, 6, LV_PART_INDICATOR);

        // Compute 7-day goal-met count and best day
        uint32_t days_met = 0, best_day_m = 0;
        for (const auto& db : st.last_7_days) {
            if (db.met_goal) ++days_met;
            if (db.minutes > best_day_m) best_day_m = db.minutes;
        }
        const uint32_t ygoal = std::max<uint16_t>(1, cfg_.yearly_book_goal);
        const uint32_t ypct = std::min<uint32_t>(100, (st.books_finished_year * 100u) / ygoal);
        const uint32_t yrem = (st.books_finished_year >= ygoal) ? 0u : (ygoal - st.books_finished_year);

        // 2. 2x2 Key Metrics Grid (196 px)
        lv_obj_t* kgrid = lv_obj_create(body);
        lv_obj_set_size(kgrid, kContentW, 196);
        lv_obj_add_style(kgrid, &st_flat_, 0);
        lv_obj_clear_flag(kgrid, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(kgrid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(kgrid, 14, 0);
        lv_obj_set_style_pad_row(kgrid, 12, 0);

        const int kw = (kContentW - 14) / 2;  // 307 px
        auto add_kcard = [&](const char* ic, const char* lbl, const std::string& val, const std::string& sub) {
            lv_obj_t* c = lv_obj_create(kgrid);
            lv_obj_set_size(c, kw, 92);
            lv_obj_add_style(c, &st_row_, 0);
            lv_obj_set_style_border_color(c, ac_ink(), 0);
            lv_obj_set_style_radius(c, 12, 0);
            lv_obj_set_style_pad_hor(c, 14, 0);
            lv_obj_set_style_pad_ver(c, 8, 0);
            lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
            if (font_icon_xs_) lv_obj_align(a_icon(c, ic, font_icon_xs_, ac_ink()), LV_ALIGN_TOP_RIGHT, 0, 2);
            lv_obj_align(a_label(c, lbl, f_xs(), ac_muted()), LV_ALIGN_TOP_LEFT, 0, 0);
            lv_obj_align(a_label(c, val.c_str(), f_md(), ac_ink()), LV_ALIGN_LEFT_MID, 0, 2);
            lv_obj_align(a_label(c, sub.c_str(), f_xs(), ac_muted()), LV_ALIGN_BOTTOM_LEFT, 0, 0);
        };

        add_kcard(icons::ICON_FLAME, "CURRENT STREAK",
                  std::to_string(st.current_streak) + (st.current_streak == 1 ? " day" : " days"),
                  "Best: " + std::to_string(st.longest_streak) + " days");
        char yhdr[24];
        std::snprintf(yhdr, sizeof(yhdr), "%u BOOKS GOAL", today.year);
        add_kcard(icons::ICON_BOOK, yhdr,
                  std::to_string(st.books_finished_year) + " / " + std::to_string(ygoal),
                  std::to_string(ypct) + "% · " + std::to_string(yrem) + " to go");
        add_kcard(icons::ICON_CLOCK, "LAST 7 DAYS",
                  fmt_hm(st.week_minutes),
                  "Avg " + std::to_string(st.avg_week_minutes) + "m/d · " + std::to_string(days_met) + "/7 met");
        add_kcard(icons::ICON_BOOK_OPEN, "ALL-TIME READ",
                  fmt_hm(st.total_minutes),
                  std::to_string(st.total_pages) + " pages · " + std::to_string(st.active_days) + "d");

        // 3. 12-Week Monochrome Reading Heat-Map Card (256 px)
        lv_obj_t* hmap = lv_obj_create(body);
        lv_obj_set_size(hmap, kContentW, 256);
        lv_obj_add_style(hmap, &st_card_, 0);
        lv_obj_clear_flag(hmap, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(hmap, 14, 0);

        lv_obj_align(a_label(hmap, "12-WEEK HEAT-MAP", f_xs(), ac_muted()), LV_ALIGN_TOP_LEFT, 0, 0);

        // 4-tone monochrome legend top-right
        lv_obj_t* leg = lv_obj_create(hmap);
        lv_obj_set_size(leg, LV_SIZE_CONTENT, 20);
        lv_obj_align(leg, LV_ALIGN_TOP_RIGHT, 0, 0);
        lv_obj_add_style(leg, &st_flat_, 0);
        lv_obj_clear_flag(leg, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(leg, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(leg, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(leg, 5, 0);
        a_label(leg, "Less", f_xs(), ac_muted());
        static const uint32_t kHmBg[4] = {0xFFFFFF, 0xD0D0D0, 0x777777, 0x000000};
        static const uint32_t kHmBd[4] = {0xCCCCCC, 0x888888, 0x444444, 0x000000};
        for (int lv = 0; lv < 4; ++lv) {
            lv_obj_t* sw = lv_obj_create(leg);
            lv_obj_set_size(sw, 14, 14);
            lv_obj_clear_flag(sw, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_style_bg_color(sw, lv_color_hex(kHmBg[lv]), 0);
            lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(sw, lv_color_hex(kHmBd[lv]), 0);
            lv_obj_set_style_border_width(sw, 1, 0);
            lv_obj_set_style_radius(sw, 3, 0);
            lv_obj_set_style_pad_all(sw, 0, 0);
        }
        a_label(leg, "Goal", f_xs(), ac_muted());

        constexpr int kHmX0 = 46;
        constexpr int kHmY0 = 44;
        constexpr int kCellW = 40;
        constexpr int kCellH = 18;
        constexpr int kGapX = 6;
        constexpr int kGapY = 4;

        // Month labels row
        for (int w = 0; w < 12; ++w) {
            if (st.heatmap_months[static_cast<size_t>(w)].empty()) continue;
            lv_obj_t* ml = a_label(hmap, st.heatmap_months[static_cast<size_t>(w)].c_str(), f_xs(), ac_muted());
            lv_obj_set_pos(ml, kHmX0 + w * (kCellW + kGapX), 22);
        }
        // Weekday row labels (Mon / Wed / Fri)
        const int wd_rows[3] = {0, 2, 4};
        const char* wd_names[3] = {"Mon", "Wed", "Fri"};
        for (int k = 0; k < 3; ++k) {
            lv_obj_t* wl = a_label(hmap, wd_names[k], f_xs(), ac_muted());
            lv_obj_set_pos(wl, 0, kHmY0 + wd_rows[k] * (kCellH + kGapY) - 1);
        }
        // 12 x 7 grid cells
        for (int w = 0; w < 12; ++w) {
            for (int d = 0; d < 7; ++d) {
                const auto& cell = st.heatmap_12w[static_cast<size_t>(w * 7 + d)];
                if (cell.is_future) continue;
                uint8_t lv = std::min<uint8_t>(cell.level, 3);
                lv_obj_t* sq = lv_obj_create(hmap);
                lv_obj_set_size(sq, kCellW, kCellH);
                lv_obj_set_pos(sq, kHmX0 + w * (kCellW + kGapX), kHmY0 + d * (kCellH + kGapY));
                lv_obj_clear_flag(sq, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_set_style_bg_color(sq, lv_color_hex(kHmBg[lv]), 0);
                lv_obj_set_style_bg_opa(sq, LV_OPA_COVER, 0);
                lv_obj_set_style_border_color(sq, cell.is_today ? ac_ink() : lv_color_hex(kHmBd[lv]), 0);
                lv_obj_set_style_border_width(sq, cell.is_today ? 2 : 1, 0);
                lv_obj_set_style_radius(sq, 3, 0);
                lv_obj_set_style_pad_all(sq, 0, 0);
            }
        }
        char hmf[96];
        std::snprintf(hmf, sizeof(hmf), "Active: %u days  ·  Goal Met: %u  ·  Best Streak: %ud",
                      static_cast<unsigned>(st.heatmap_active_days),
                      static_cast<unsigned>(st.heatmap_goal_days),
                      static_cast<unsigned>(st.longest_streak));
        lv_obj_align(a_label(hmap, hmf, f_xs(), ac_muted()), LV_ALIGN_BOTTOM_MID, 0, 2);

        // 4. 7-Day Monochrome E-Ink Bar Chart Card (236 px)
        lv_obj_t* chart = lv_obj_create(body);
        lv_obj_set_size(chart, kContentW, 236);
        lv_obj_add_style(chart, &st_card_, 0);
        lv_obj_clear_flag(chart, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_hor(chart, 18, 0);
        lv_obj_set_style_pad_ver(chart, 12, 0);

        lv_obj_align(a_label(chart, "7-DAY READING ACTIVITY", f_xs(), ac_muted()), LV_ALIGN_TOP_LEFT, 0, 0);
        char glbl[40];
        std::snprintf(glbl, sizeof(glbl), "Goal %um · Solid = Met", static_cast<unsigned>(daily_goal));
        lv_obj_align(a_label(chart, glbl, f_xs(), ac_muted()), LV_ALIGN_TOP_RIGHT, 0, 0);

        uint32_t max_m = daily_goal;
        for (const auto& db : st.last_7_days) {
            if (db.minutes > max_m) max_m = db.minutes;
        }
        max_m = std::max<uint32_t>(10, max_m);

        constexpr int kPlotW = kContentW - 40;  // 588 px
        constexpr int kPlotTop = 26;
        constexpr int kBarMaxH = 100;
        constexpr int kBaselineY = kPlotTop + 22 + kBarMaxH;  // y=148 inside chart card

        // Horizontal Goal Reference Line
        int goal_y = kBaselineY - static_cast<int>((daily_goal * kBarMaxH) / max_m);
        lv_obj_t* gline = lv_obj_create(chart);
        lv_obj_set_size(gline, kPlotW, 2);
        lv_obj_set_pos(gline, 0, goal_y);
        lv_obj_set_style_bg_color(gline, ac_rule(), 0);
        lv_obj_set_style_bg_opa(gline, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(gline, 0, 0);

        // X-axis baseline
        lv_obj_t* axis = lv_obj_create(chart);
        lv_obj_set_size(axis, kPlotW, 2);
        lv_obj_set_pos(axis, 0, kBaselineY);
        lv_obj_set_style_bg_color(axis, ac_ink(), 0);
        lv_obj_set_style_bg_opa(axis, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(axis, 0, 0);

        const int col_w = kPlotW / 7;  // 84 px per day
        const int bar_w = 46;
        for (int i = 0; i < 7; ++i) {
            const auto& db = st.last_7_days[static_cast<size_t>(i)];
            int cx = i * col_w + col_w / 2;
            int bh = db.minutes > 0
                         ? std::max(8, static_cast<int>((db.minutes * kBarMaxH) / max_m))
                         : 4;
            int by = kBaselineY - bh;

            lv_obj_t* bar = lv_obj_create(chart);
            lv_obj_set_size(bar, bar_w, bh);
            lv_obj_set_pos(bar, cx - bar_w / 2, by);
            lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_style_bg_color(bar, db.met_goal ? ac_ink() : (db.minutes > 0 ? ac_paper() : ac_rule()), 0);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(bar, ac_ink(), 0);
            lv_obj_set_style_border_width(bar, db.minutes > 0 ? 2 : 0, 0);
            lv_obj_set_style_radius(bar, 5, 0);
            lv_obj_set_style_pad_all(bar, 0, 0);

            char mb[16];
            std::snprintf(mb, sizeof(mb), "%u", static_cast<unsigned>(db.minutes));
            lv_obj_t* ml = a_label(chart, mb, f_xs(), db.is_today ? ac_ink() : ac_muted());
            lv_obj_set_style_bg_color(ml, lv_color_hex(0xFFFFFF), 0);
            lv_obj_set_style_bg_opa(ml, LV_OPA_COVER, 0);
            lv_obj_set_style_pad_hor(ml, 4, 0);
            lv_obj_set_style_pad_ver(ml, 0, 0);
            lv_obj_set_pos(ml, cx - 16, by - 22);

            if (db.is_today) {
                lv_obj_t* td = lv_obj_create(chart);
                lv_obj_set_size(td, 56, 24);
                lv_obj_set_pos(td, cx - 28, kBaselineY + 6);
                lv_obj_clear_flag(td, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_set_style_bg_color(td, ac_ink(), 0);
                lv_obj_set_style_bg_opa(td, LV_OPA_COVER, 0);
                lv_obj_set_style_border_width(td, 0, 0);
                lv_obj_set_style_radius(td, 8, 0);
                lv_obj_set_style_pad_all(td, 0, 0);
                lv_obj_center(a_label(td, db.short_day.c_str(), f_xs(), ac_paper()));
            } else {
                lv_obj_t* dl = a_label(chart, db.short_day.c_str(), f_xs(), ac_muted());
                lv_obj_set_width(dl, col_w);
                lv_obj_set_style_text_align(dl, LV_TEXT_ALIGN_CENTER, 0);
                lv_obj_set_pos(dl, i * col_w, kBaselineY + 8);
            }
        }

        lv_obj_t* cdiv = lv_obj_create(chart);
        lv_obj_set_size(cdiv, kPlotW, 1);
        lv_obj_align(cdiv, LV_ALIGN_BOTTOM_MID, 0, -24);
        lv_obj_set_style_bg_color(cdiv, ac_rule(), 0);
        lv_obj_set_style_bg_opa(cdiv, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(cdiv, 0, 0);

        char cftr[96];
        std::snprintf(cftr, sizeof(cftr), "Best Day: %um  ·  Daily Avg: %um  ·  Days Met: %u / 7",
                      static_cast<unsigned>(best_day_m), static_cast<unsigned>(st.avg_week_minutes),
                      static_cast<unsigned>(days_met));
        lv_obj_align(a_label(chart, cftr, f_xs(), ac_muted()), LV_ALIGN_BOTTOM_MID, 0, 0);

        // 5. Footer Row: Library Breakdown + Reading Sync Status (104 px)
        lv_obj_t* frow = lv_obj_create(body);
        lv_obj_set_size(frow, kContentW, 104);
        lv_obj_add_style(frow, &st_flat_, 0);
        lv_obj_clear_flag(frow, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(frow, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(frow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t* lcard = lv_button_create(frow);
        lv_obj_set_size(lcard, kw, 102);
        lv_obj_add_style(lcard, &st_row_, 0);
        lv_obj_set_style_border_color(lcard, ac_ink(), 0);
        lv_obj_set_style_radius(lcard, 12, 0);
        lv_obj_set_style_pad_all(lcard, 12, 0);
        lv_obj_clear_flag(lcard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(a_label(lcard, "LIBRARY", f_xs(), ac_muted()), LV_ALIGN_TOP_LEFT, 0, 0);
        if (font_icon_xs_) lv_obj_align(a_icon(lcard, icons::ICON_LIBRARY, font_icon_xs_, ac_ink()), LV_ALIGN_TOP_RIGHT, 0, 0);
        char lval[40];
        std::snprintf(lval, sizeof(lval), "%d Books", lib_total);
        lv_obj_align(a_label(lcard, lval, f_md(), ac_ink()), LV_ALIGN_LEFT_MID, 0, 1);
        int lib_unread = std::max(0, lib_total - lib_done - lib_reading);
        char lsub[56];
        std::snprintf(lsub, sizeof(lsub), "%d done · %d reading · %d new", lib_done, lib_reading, lib_unread);
        lv_obj_align(a_label(lcard, lsub, f_xs(), ac_muted()), LV_ALIGN_BOTTOM_LEFT, 0, 0);
        lv_obj_add_event_cb(lcard, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->request_open_library();
        }, LV_EVENT_CLICKED, this);

        const bool light = is_power_saver();
        lv_obj_t* scard = lv_button_create(frow);
        lv_obj_set_size(scard, kw, 102);
        lv_obj_add_style(scard, &st_row_, 0);
        lv_obj_set_style_border_color(scard, light ? ac_rule() : ac_ink(), 0);
        lv_obj_set_style_radius(scard, 12, 0);
        lv_obj_set_style_pad_all(scard, 12, 0);
        lv_obj_clear_flag(scard, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_align(a_label(scard, "READING SYNC", f_xs(), ac_muted()), LV_ALIGN_TOP_LEFT, 0, 0);
        if (font_icon_xs_) lv_obj_align(a_icon(scard, icons::ICON_REFRESH, font_icon_xs_, light ? ac_muted() : ac_ink()), LV_ALIGN_TOP_RIGHT, 0, 0);
        const char* stitle = light ? "Light Mode" : (cfg_.kosync_enabled ? "Enabled" : "Offline");
        lv_obj_align(a_label(scard, stitle, f_md(), light ? ac_muted() : ac_ink()), LV_ALIGN_LEFT_MID, 0, 1);
        std::string ssub = light
                               ? "Paused to save battery"
                               : (!kosync_status_.empty()
                                      ? kosync_status_
                                      : (cfg_.kosync_user.empty() ? "Tap to configure" : ("@" + cfg_.kosync_user)));
        lv_obj_t* ssl = a_label(scard, ssub.c_str(), f_xs(), ac_muted());
        lv_label_set_long_mode(ssl, LV_LABEL_LONG_DOT);
        lv_obj_set_size(ssl, kw - 26, 20);
        lv_obj_align(ssl, LV_ALIGN_BOTTOM_LEFT, 0, 0);
        lv_obj_add_event_cb(scard, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_reading_sync();
        }, LV_EVENT_CLICKED, this);
    } else {
        // TAB 1: GOALS & SYNC MANAGEMENT (Daily Goal + Yearly Goal + Derived Pace + Sync)
        make_app_section_hdr(body, "READING GOALS", f_xs(), kContentW);

        auto add_goal_card = [&](const char* title, const std::string& val_str,
                                 const std::string& prog_str, uint32_t pct, uint8_t gid,
                                 const uint16_t presets[4], const char* unit_sfx) {
            lv_obj_t* gc = lv_obj_create(body);
            lv_obj_set_size(gc, kContentW, 182);
            lv_obj_add_style(gc, &st_card_, 0);
            lv_obj_clear_flag(gc, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_style_pad_all(gc, 18, 0);

            lv_obj_align(a_label(gc, title, f_md(), ac_ink()), LV_ALIGN_TOP_LEFT, 0, 0);
            lv_obj_align(a_label(gc, prog_str.c_str(), f_xs(), ac_muted()), LV_ALIGN_TOP_LEFT, 0, 34);

            // Right stepper: [-] Value [+]
            lv_obj_t* stp = lv_obj_create(gc);
            lv_obj_set_size(stp, 214, 46);
            lv_obj_align(stp, LV_ALIGN_TOP_RIGHT, 0, 2);
            lv_obj_add_style(stp, &st_flat_, 0);
            lv_obj_set_style_bg_opa(stp, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(stp, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(stp, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(stp, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

            auto mk_gb = [&](const char* ic, uint8_t dir) {
                lv_obj_t* b = lv_button_create(stp);
                lv_obj_set_size(b, 46, 44);
                lv_obj_add_style(b, &st_row_, 0);
                lv_obj_set_style_border_color(b, ac_ink(), 0);
                lv_obj_set_style_radius(b, 10, 0);
                lv_obj_set_style_pad_all(b, 0, 0);
                if (font_icon_xs_) lv_obj_center(a_icon(b, ic, font_icon_xs_, ac_ink()));
                uintptr_t pk = (static_cast<uintptr_t>(gid) << 16) | (static_cast<uintptr_t>(dir) << 8);
                lv_obj_set_user_data(b, reinterpret_cast<void*>(pk));
                lv_obj_add_event_cb(b, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    uintptr_t p = reinterpret_cast<uintptr_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                    uint8_t id = static_cast<uint8_t>((p >> 16) & 0xFF);
                    bool plus = ((p >> 8) & 0xFF) != 0;
                    if (id == 0) {
                        int v = a->cfg_.daily_goal_min + (plus ? 5 : -5);
                        a->cfg_.daily_goal_min = static_cast<uint16_t>(std::clamp(v, 5, 240));
                    } else {
                        int v = a->cfg_.yearly_book_goal + (plus ? 1 : -1);
                        a->cfg_.yearly_book_goal = static_cast<uint16_t>(std::clamp(v, 1, 365));
                    }
                    a->save_config();
                    a->show_screen(ScreenId::Stats, -1, false);
                }, LV_EVENT_CLICKED, this);
            };
            mk_gb(icons::ICON_MINUS, 0);
            a_label(stp, val_str.c_str(), f_md(), ac_ink());
            mk_gb(icons::ICON_PLUS, 1);

            // Thick progress bar
            lv_obj_t* bar = lv_bar_create(gc);
            lv_obj_set_size(bar, kContentW - 40, 10);
            lv_bar_set_range(bar, 0, 100);
            lv_bar_set_value(bar, static_cast<int32_t>(std::min<uint32_t>(100, pct)), LV_ANIM_OFF);
            lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 74);
            lv_obj_set_style_bg_color(bar, lv_color_hex(0xDCDCDC), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_border_width(bar, 1, LV_PART_MAIN);
            lv_obj_set_style_border_color(bar, lv_color_hex(0x888888), LV_PART_MAIN);
            lv_obj_set_style_border_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_bg_color(bar, ac_ink(), LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
            lv_obj_set_style_radius(bar, 5, LV_PART_MAIN);
            lv_obj_set_style_radius(bar, 5, LV_PART_INDICATOR);

            // 1-tap Quick Presets Row
            lv_obj_t* prow = lv_obj_create(gc);
            lv_obj_set_size(prow, kContentW - 40, 40);
            lv_obj_align(prow, LV_ALIGN_BOTTOM_MID, 0, 0);
            lv_obj_add_style(prow, &st_flat_, 0);
            lv_obj_set_style_bg_opa(prow, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(prow, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_flex_flow(prow, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(prow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

            const uint16_t cur_v = (gid == 0) ? cfg_.daily_goal_min : cfg_.yearly_book_goal;
            for (int pi = 0; pi < 4; ++pi) {
                uint16_t pv = presets[pi];
                bool act = (cur_v == pv);
                lv_obj_t* pb = lv_button_create(prow);
                lv_obj_set_size(pb, (kContentW - 70) / 4, 38);
                lv_obj_add_style(pb, act ? &st_btn_solid_ : &st_row_, 0);
                lv_obj_set_style_border_color(pb, ac_ink(), 0);
                lv_obj_set_style_radius(pb, 10, 0);
                lv_obj_set_style_pad_all(pb, 0, 0);
                std::string pl = std::to_string(pv) + unit_sfx;
                lv_obj_center(a_label(pb, pl.c_str(), f_xs(), act ? ac_paper() : ac_ink()));
                uintptr_t pk = (static_cast<uintptr_t>(gid) << 16) | (1u << 15) | pv;
                lv_obj_set_user_data(pb, reinterpret_cast<void*>(pk));
                lv_obj_add_event_cb(pb, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    uintptr_t p = reinterpret_cast<uintptr_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                    uint8_t id = static_cast<uint8_t>((p >> 16) & 0xFF);
                    uint16_t val = static_cast<uint16_t>(p & 0x7FFFu);
                    if (id == 0) a->cfg_.daily_goal_min = static_cast<uint16_t>(std::clamp<int>(val, 5, 240));
                    else a->cfg_.yearly_book_goal = static_cast<uint16_t>(std::clamp<int>(val, 1, 365));
                    a->save_config();
                    a->show_screen(ScreenId::Stats, -1, false);
                }, LV_EVENT_CLICKED, this);
            }
        };

        const uint32_t dpct = (st.today_minutes * 100u) / std::max<uint16_t>(1, cfg_.daily_goal_min);
        const uint32_t ypct = (st.books_finished_year * 100u) / std::max<uint16_t>(1, cfg_.yearly_book_goal);
        static constexpr uint16_t kDailyPresets[4] = {15, 30, 45, 60};
        static constexpr uint16_t kYearlyPresets[4] = {12, 24, 36, 52};

        add_goal_card("Daily Reading Goal", std::to_string(cfg_.daily_goal_min) + "m",
                      "Today: " + std::to_string(st.today_minutes) + " / " +
                          std::to_string(cfg_.daily_goal_min) + " min (" + std::to_string(std::min<uint32_t>(100, dpct)) + "%)",
                      dpct, 0, kDailyPresets, "m");
        char yprog[80];
        std::snprintf(yprog, sizeof(yprog), "%u: %u / %u books finished (%u%%)",
                      static_cast<unsigned>(today.year), static_cast<unsigned>(st.books_finished_year),
                      static_cast<unsigned>(cfg_.yearly_book_goal),
                      static_cast<unsigned>(std::min<uint32_t>(100, ypct)));
        add_goal_card("Yearly Books Goal", std::to_string(cfg_.yearly_book_goal),
                      yprog, ypct, 1, kYearlyPresets, " bks");

        // Derived Reading Pace Card (Monthly target auto-derived from Yearly goal!)
        lv_obj_t* pace = lv_obj_create(body);
        lv_obj_set_size(pace, kContentW, 108);
        lv_obj_add_style(pace, &st_row_, 0);
        lv_obj_set_style_border_color(pace, ac_ink(), 0);
        lv_obj_set_style_radius(pace, 12, 0);
        lv_obj_set_style_pad_all(pace, 16, 0);
        lv_obj_clear_flag(pace, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_align(a_label(pace, "PACE & PROJECTION", f_xs(), ac_muted()), LV_ALIGN_TOP_LEFT, 0, 0);
        char mpace[64];
        double books_per_mo = static_cast<double>(cfg_.yearly_book_goal) / 12.0;
        std::snprintf(mpace, sizeof(mpace), "Target pace: %.1f books / month", books_per_mo);
        lv_obj_align(a_label(pace, mpace, f_sm(), ac_ink()), LV_ALIGN_LEFT_MID, 0, 2);
        char yhrs[80];
        uint32_t proj_hrs = (st.avg_week_minutes * 365u) / 60u;
        std::snprintf(yhrs, sizeof(yhrs), "Current 7d avg (%um/day) -> ~%u hrs / year",
                      static_cast<unsigned>(st.avg_week_minutes), static_cast<unsigned>(proj_hrs));
        lv_obj_align(a_label(pace, yhrs, f_xs(), ac_muted()), LV_ALIGN_BOTTOM_LEFT, 0, 0);

        make_app_section_hdr(body, "SYNC & CLOUD STATUS", f_xs(), kContentW);

        const bool light = is_power_saver();
        lv_obj_t* syc = lv_obj_create(body);
        lv_obj_set_size(syc, kContentW, 232);
        lv_obj_add_style(syc, &st_card_, 0);
        lv_obj_clear_flag(syc, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(syc, 18, 0);
        lv_obj_set_flex_flow(syc, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(syc, 10, 0);

        std::string ko_line = light
                                  ? "KOReader Sync: Paused (Light Mode)"
                                  : (std::string("KOReader Sync: ") + (cfg_.kosync_enabled ? "ON" : "OFF") +
                                     (cfg_.kosync_user.empty() ? " (Not signed in)" : (" · @" + cfg_.kosync_user)));
        a_label(syc, ko_line.c_str(), f_sm(), ac_ink());
        std::string gd_line = std::string("Google Drive: ") +
                              (cfg_.gdrive_folder_id.empty() ? "Not linked" : ("Linked (" + cfg_.gdrive_folder_id + ")"));
        a_label(syc, gd_line.c_str(), f_xs(), ac_muted());
        std::string st_line = light
                                  ? "Switch to Full Mode to enable Wi-Fi & cloud sync."
                                  : (kosync_status_.empty() ? "Last sync: Ready (Wi-Fi stays OFF until synced)"
                                                            : ("Status: " + kosync_status_));
        a_label(syc, st_line.c_str(), f_xs(), ac_muted());

        lv_obj_t* sbtns = lv_obj_create(syc);
        lv_obj_set_size(sbtns, kContentW - 40, 56);
        lv_obj_add_style(sbtns, &st_flat_, 0);
        lv_obj_set_style_bg_opa(sbtns, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(sbtns, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(sbtns, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(sbtns, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t* bnow = lv_button_create(sbtns);
        lv_obj_set_size(bnow, (kContentW - 54) / 2, 50);
        lv_obj_add_style(bnow, &st_btn_solid_, 0);
        lv_obj_set_style_pad_ver(bnow, 0, 0);
        lv_obj_center(a_label(bnow, light ? "Switch to Full Mode" : "Sync Now", f_sm(), ac_paper()));
        lv_obj_add_event_cb(bnow, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (a->is_power_saver()) {
                a->set_power_mode(CpuPowerMode::Normal);
            } else {
                a->reader_run_kosync();
            }
            a->show_screen(ScreenId::Stats, -1, false);
        }, LV_EVENT_CLICKED, this);

        lv_obj_t* bcfg = lv_button_create(sbtns);
        lv_obj_set_size(bcfg, (kContentW - 54) / 2, 50);
        lv_obj_add_style(bcfg, &st_btn_, 0);
        lv_obj_set_style_pad_ver(bcfg, 0, 0);
        lv_obj_center(a_label(bcfg, "Sync Settings", f_sm(), ac_ink()));
        lv_obj_add_event_cb(bcfg, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_reading_sync();
        }, LV_EVENT_CLICKED, this);
    }
}


}  // namespace avocado

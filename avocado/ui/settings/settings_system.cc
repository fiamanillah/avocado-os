#include "avocado/ui/settings/settings_internal.h"
#include "avocado/core/avocado_util.h"

namespace avocado {

struct DateTimeUiRefs {
    AvocadoApp* app = nullptr;
    lv_obj_t* hero_clock = nullptr;
    lv_obj_t* hero_meta = nullptr;
    lv_obj_t* fmt_btn_24 = nullptr;
    lv_obj_t* fmt_lbl_24 = nullptr;
    lv_obj_t* fmt_btn_12 = nullptr;
    lv_obj_t* fmt_lbl_12 = nullptr;
    lv_obj_t* tz_val = nullptr;
    lv_obj_t* ntp_auto_btn = nullptr;
    lv_obj_t* ntp_auto_lbl = nullptr;
    lv_obj_t* sync_now_lbl = nullptr;
    lv_obj_t* field_vals[5] = {};  // 0=Hour, 1=Minute, 2=Day, 3=Month, 4=Year
    int last_year = -1;
    int last_month = -1;
    int last_day = -1;
    int last_hour = -1;
    int last_min = -1;
    int8_t last_tz = 127;
    int8_t last_24h = -1;
    int8_t last_auto = -1;
    std::string last_sync_txt;

    static void sync(DateTimeUiRefs* r);
    static void on_step(lv_event_t* e);
};

namespace {

const char* dt_tz_city(int8_t h) {
    switch (h) {
        case 6:  return "Dhaka";
        case 5:  return "Karachi";
        case 0:  return "UTC / London";
        case 8:  return "Beijing / SG";
        case 9:  return "Tokyo";
        case -5: return "New York";
        case -8: return "Los Angeles";
        case 1:  return "Paris / Berlin";
        case 4:  return "Dubai";
        default: return "";
    }
}

std::string dt_format_tz(int8_t h, bool include_city) {
    std::string s = "UTC" + std::string(h >= 0 ? "+" : "") + std::to_string(h);
    if (include_city) {
        const char* city = dt_tz_city(h);
        if (city[0] != '\0') s += std::string(" (") + city + ")";
    }
    return s;
}

int dt_days_in_month(int y, int m) {
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) return 30;
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0))) return 29;
    return kDays[m - 1];
}

void dt_set_pill(lv_obj_t* btn, lv_obj_t* lbl, bool active, const char* txt = nullptr) {
    if (!btn) return;
    lv_obj_set_style_bg_color(btn, active ? sc_ink() : sc_paper(), 0);
    lv_obj_set_style_border_color(btn, active ? sc_ink() : sc_rule(), 0);
    if (lbl) {
        if (txt) lv_label_set_text(lbl, txt);
        lv_obj_set_style_text_color(lbl, active ? sc_paper() : sc_ink(), 0);
    }
}

}  // namespace

void DateTimeUiRefs::sync(DateTimeUiRefs* r) {
    if (!r || !r->app) return;
    AvocadoApp* a = r->app;
    const auto now = a->hal_.get_time();
    const bool time_changed = (now.hour != r->last_hour || now.minute != r->last_min ||
                               a->cfg_.clock_24h != (r->last_24h == 1));
    const bool date_changed = (now.year != r->last_year || now.month != r->last_month || now.day != r->last_day);
    const bool tz_changed = (a->cfg_.timezone_offset_hours != r->last_tz);

    if (r->hero_clock && time_changed) {
        lv_label_set_text(r->hero_clock, a->format_clock().c_str());
    }
    if (r->hero_meta && (date_changed || tz_changed)) {
        char dbuf[64];
        std::snprintf(dbuf, sizeof(dbuf), "%04d-%02d-%02d  ·  %s",
                      now.year, now.month, now.day,
                      dt_format_tz(a->cfg_.timezone_offset_hours, true).c_str());
        lv_label_set_text(r->hero_meta, dbuf);
    }
    if (a->cfg_.clock_24h != (r->last_24h == 1)) {
        dt_set_pill(r->fmt_btn_24, r->fmt_lbl_24, a->cfg_.clock_24h);
        dt_set_pill(r->fmt_btn_12, r->fmt_lbl_12, !a->cfg_.clock_24h);
        r->last_24h = a->cfg_.clock_24h ? 1 : 0;
    }
    if (r->tz_val && tz_changed) {
        lv_label_set_text(r->tz_val, dt_format_tz(a->cfg_.timezone_offset_hours, true).c_str());
    }
    if (a->cfg_.ntp_auto_sync != (r->last_auto == 1)) {
        dt_set_pill(r->ntp_auto_btn, r->ntp_auto_lbl, a->cfg_.ntp_auto_sync,
                    a->cfg_.ntp_auto_sync ? "ON" : "OFF");
        r->last_auto = a->cfg_.ntp_auto_sync ? 1 : 0;
    }
    if (r->sync_now_lbl) {
        const std::string& st = a->ntp_status_;
        const std::string txt = st.empty() ? (a->hal_.wifi_enabled() ? "Sync Now" : "Wi-Fi Off") : st;
        if (txt != r->last_sync_txt) {
            lv_label_set_text(r->sync_now_lbl, txt.c_str());
            r->last_sync_txt = txt;
        }
    }
    char sb[16];
    if (r->field_vals[0] && now.hour != r->last_hour) {
        std::snprintf(sb, sizeof(sb), "%02d", now.hour);
        lv_label_set_text(r->field_vals[0], sb);
    }
    if (r->field_vals[1] && now.minute != r->last_min) {
        std::snprintf(sb, sizeof(sb), "%02d", now.minute);
        lv_label_set_text(r->field_vals[1], sb);
    }
    if (r->field_vals[2] && date_changed) {
        std::snprintf(sb, sizeof(sb), "%02d / %02d", now.day, dt_days_in_month(now.year, now.month));
        lv_label_set_text(r->field_vals[2], sb);
    }
    if (r->field_vals[3] && now.month != r->last_month) {
        std::snprintf(sb, sizeof(sb), "%02d", now.month);
        lv_label_set_text(r->field_vals[3], sb);
    }
    if (r->field_vals[4] && now.year != r->last_year) {
        std::snprintf(sb, sizeof(sb), "%04d", now.year);
        lv_label_set_text(r->field_vals[4], sb);
    }
    r->last_year = now.year;
    r->last_month = now.month;
    r->last_day = now.day;
    r->last_hour = now.hour;
    r->last_min = now.minute;
    r->last_tz = a->cfg_.timezone_offset_hours;
}

void DateTimeUiRefs::on_step(lv_event_t* e) {
    auto* r = static_cast<DateTimeUiRefs*>(lv_event_get_user_data(e));
    if (!r || !r->app) return;
    AvocadoApp* a = r->app;
    uintptr_t pk = reinterpret_cast<uintptr_t>(
        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
    const int fid = static_cast<int>(pk >> 1);
    const int delta = (pk & 1u) ? +1 : -1;

    if (fid == 0) {
        int next = std::clamp(static_cast<int>(a->cfg_.timezone_offset_hours) + delta, -12, 14);
        a->cfg_.timezone_offset_hours = static_cast<int8_t>(next);
        a->hal_.set_timezone_offset(a->cfg_.timezone_offset_hours);
        a->save_config();
    } else {
        auto t = a->hal_.get_time();
        if (fid == 1) {
            t.hour = (t.hour + delta + 24) % 24;
        } else if (fid == 2) {
            t.minute = (t.minute + delta + 60) % 60;
        } else if (fid == 3) {
            int maxd = dt_days_in_month(t.year, t.month);
            t.day = ((t.day - 1 + delta + maxd) % maxd) + 1;
        } else if (fid == 4) {
            t.month = ((t.month - 1 + delta + 12) % 12) + 1;
            t.day = std::min<int>(t.day, dt_days_in_month(t.year, t.month));
        } else if (fid == 5) {
            t.year = std::clamp<int>(t.year + delta, 2024, 2099);
            t.day = std::min<int>(t.day, dt_days_in_month(t.year, t.month));
        }
        a->hal_.set_time(t);
    }
    a->refresh_status_bar();
    DateTimeUiRefs::sync(r);
}

void AvocadoApp::sync_datetime_ui_if_open() {
    if (datetime_ui_refs_ && screen_ == ScreenId::SettingsDetail && settings_detail_ == 7) {
        DateTimeUiRefs::sync(datetime_ui_refs_);
    }
}

void AvocadoApp::render_datetime_settings() {
    build_title_bar(root_, "Date & Time", format_clock().c_str());

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 16);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 14, 0);

    auto* refs = new DateTimeUiRefs();
    refs->app = this;
    datetime_ui_refs_ = refs;
    lv_obj_add_event_cb(body, [](lv_event_t* e) {
        auto* r = static_cast<DateTimeUiRefs*>(lv_event_get_user_data(e));
        if (r && r->app && r->app->datetime_ui_refs_ == r) {
            r->app->datetime_ui_refs_ = nullptr;
        }
        delete r;
    }, LV_EVENT_DELETE, refs);

    auto make_step_btn = [&](lv_obj_t* parent, const char* lbl, int fid, int dir, int w, int h) {
        lv_obj_t* b = lv_button_create(parent);
        lv_obj_set_size(b, w, h);
        lv_obj_add_style(b, &st_btn_, 0);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_ext_click_area(b, 6);
        lv_obj_center(s_label(b, lbl, f_md(), sc_ink()));
        lv_obj_set_user_data(b, reinterpret_cast<void*>(
            static_cast<uintptr_t>((fid << 1) | (dir > 0 ? 1 : 0))));
        lv_obj_add_event_cb(b, DateTimeUiRefs::on_step, LV_EVENT_CLICKED, refs);
    };

    // 1. Live Clock Hero Card + inline 24h / 12h segmented toggle
    lv_obj_t* hero = lv_obj_create(body);
    lv_obj_set_size(hero, kContentW, 112);
    lv_obj_add_style(hero, &st_card_, 0);
    lv_obj_clear_flag(hero, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(hero, 20, 0);
    lv_obj_set_style_pad_ver(hero, 16, 0);

    if (font_icon_md_) {
        lv_obj_align(s_icon(hero, icons::ICON_CLOCK, font_icon_md_, sc_ink()), LV_ALIGN_TOP_LEFT, 0, 8);
    }
    const int clk_x = font_icon_md_ ? 38 : 0;
    refs->hero_clock = s_label(hero, "", f_count_big(), sc_ink());
    lv_obj_align(refs->hero_clock, LV_ALIGN_TOP_LEFT, clk_x, -4);

    refs->hero_meta = s_label(hero, "", f_xs(), sc_muted());
    lv_obj_align(refs->hero_meta, LV_ALIGN_BOTTOM_LEFT, clk_x, 0);

    lv_obj_t* fmt_box = lv_obj_create(hero);
    lv_obj_set_size(fmt_box, LV_SIZE_CONTENT, 44);
    lv_obj_align(fmt_box, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_style(fmt_box, &st_flat_, 0);
    lv_obj_set_style_bg_opa(fmt_box, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(fmt_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(fmt_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(fmt_box, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(fmt_box, 6, 0);

    auto make_fmt_pill = [&](const char* txt, bool want_24h, lv_obj_t*& out_lbl) {
        lv_obj_t* b = lv_button_create(fmt_box);
        lv_obj_set_size(b, 62, 42);
        lv_obj_add_style(b, &st_btn_, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        out_lbl = s_label(b, txt, f_xs(), sc_ink());
        lv_obj_center(out_lbl);
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(want_24h ? 1 : 0)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* r = static_cast<DateTimeUiRefs*>(lv_event_get_user_data(e));
            const bool want = (reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))) == 1u);
            if (r->app->cfg_.clock_24h != want) {
                r->app->cfg_.clock_24h = want;
                r->app->save_config();
                r->app->refresh_status_bar();
                DateTimeUiRefs::sync(r);
            }
        }, LV_EVENT_CLICKED, refs);
        return b;
    };
    refs->fmt_btn_24 = make_fmt_pill("24h", true, refs->fmt_lbl_24);
    refs->fmt_btn_12 = make_fmt_pill("12h", false, refs->fmt_lbl_12);

    // 2. Timezone & Wi-Fi NTP Card
    lv_obj_t* net_card = lv_obj_create(body);
    lv_obj_set_size(net_card, kContentW, LV_SIZE_CONTENT);
    lv_obj_add_style(net_card, &st_card_, 0);
    lv_obj_clear_flag(net_card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(net_card, 18, 0);
    lv_obj_set_flex_flow(net_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(net_card, 12, 0);

    const int inner_w = kContentW - 36;
    auto mk_net_row = [&]() {
        lv_obj_t* row = lv_obj_create(net_card);
        lv_obj_set_size(row, inner_w, 46);
        lv_obj_add_style(row, &st_flat_, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        return row;
    };

    lv_obj_t* tz_row = mk_net_row();
    s_label(tz_row, "Timezone", f_sm(), sc_ink());
    lv_obj_t* tz_grp = lv_obj_create(tz_row);
    lv_obj_set_size(tz_grp, 290, 44);
    lv_obj_add_style(tz_grp, &st_flat_, 0);
    lv_obj_set_style_bg_opa(tz_grp, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(tz_grp, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(tz_grp, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tz_grp, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(tz_grp, 8, 0);
    make_step_btn(tz_grp, "-", 0, -1, 44, 42);
    refs->tz_val = s_label(tz_grp, "", f_xs(), sc_ink());
    lv_obj_set_width(refs->tz_val, 182);
    lv_obj_set_style_text_align(refs->tz_val, LV_TEXT_ALIGN_CENTER, 0);
    make_step_btn(tz_grp, "+", 0, +1, 44, 42);

    lv_obj_t* rule = lv_obj_create(net_card);
    lv_obj_set_size(rule, inner_w, 1);
    lv_obj_set_style_bg_color(rule, sc_rule(), 0);
    lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(rule, 0, 0);

    lv_obj_t* ntp_row = mk_net_row();
    s_label(ntp_row, "Wi-Fi NTP Sync", f_sm(), sc_ink());
    lv_obj_t* ntp_grp = lv_obj_create(ntp_row);
    lv_obj_set_size(ntp_grp, LV_SIZE_CONTENT, 44);
    lv_obj_add_style(ntp_grp, &st_flat_, 0);
    lv_obj_set_style_bg_opa(ntp_grp, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(ntp_grp, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(ntp_grp, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ntp_grp, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(ntp_grp, 10, 0);

    refs->ntp_auto_btn = lv_button_create(ntp_grp);
    lv_obj_set_size(refs->ntp_auto_btn, 84, 42);
    lv_obj_add_style(refs->ntp_auto_btn, &st_btn_, 0);
    lv_obj_set_style_border_width(refs->ntp_auto_btn, 2, 0);
    lv_obj_set_style_radius(refs->ntp_auto_btn, 12, 0);
    lv_obj_set_style_pad_all(refs->ntp_auto_btn, 0, 0);
    refs->ntp_auto_lbl = s_label(refs->ntp_auto_btn, "", f_xs(), sc_ink());
    lv_obj_center(refs->ntp_auto_lbl);
    lv_obj_add_event_cb(refs->ntp_auto_btn, [](lv_event_t* e) {
        auto* r = static_cast<DateTimeUiRefs*>(lv_event_get_user_data(e));
        r->app->cfg_.ntp_auto_sync = !r->app->cfg_.ntp_auto_sync;
        r->app->hal_.set_ntp_auto_sync(r->app->cfg_.ntp_auto_sync);
        r->app->save_config();
        DateTimeUiRefs::sync(r);
    }, LV_EVENT_CLICKED, refs);

    lv_obj_t* sync_btn = lv_button_create(ntp_grp);
    lv_obj_set_size(sync_btn, 152, 42);
    lv_obj_add_style(sync_btn, &st_btn_, 0);
    lv_obj_set_style_border_width(sync_btn, 2, 0);
    lv_obj_set_style_border_color(sync_btn, sc_ink(), 0);
    lv_obj_set_style_radius(sync_btn, 12, 0);
    lv_obj_set_style_pad_all(sync_btn, 0, 0);
    refs->sync_now_lbl = s_label(sync_btn, "", f_xs(), sc_ink());
    lv_obj_center(refs->sync_now_lbl);
    lv_obj_add_event_cb(sync_btn, [](lv_event_t* e) {
        auto* r = static_cast<DateTimeUiRefs*>(lv_event_get_user_data(e));
        if (!r->app->hal_.wifi_enabled()) {
            r->app->ntp_status_ = "Connect Wi-Fi";
        } else {
            r->app->start_ntp_sync_async();
        }
        r->app->refresh_status_bar();
        DateTimeUiRefs::sync(r);
    }, LV_EVENT_CLICKED, refs);

    // 3. Manual Date & Time Card (2-col Time + 3-col Date grid, direct PCF8563 RTC updates)
    lv_obj_t* rtc_card = lv_obj_create(body);
    lv_obj_set_size(rtc_card, kContentW, LV_SIZE_CONTENT);
    lv_obj_add_style(rtc_card, &st_card_, 0);
    lv_obj_clear_flag(rtc_card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(rtc_card, 18, 0);
    lv_obj_set_flex_flow(rtc_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(rtc_card, 12, 0);

    lv_obj_t* rtc_hdr = lv_obj_create(rtc_card);
    lv_obj_set_size(rtc_hdr, inner_w, 24);
    lv_obj_add_style(rtc_hdr, &st_flat_, 0);
    lv_obj_set_style_bg_opa(rtc_hdr, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(rtc_hdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(s_label(rtc_hdr, "MANUAL CLOCK (RTC)", f_xs(), sc_muted()), LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(s_label(rtc_hdr, "Set Time & Date", f_xs(), sc_muted()), LV_ALIGN_RIGHT_MID, 0, 0);

    auto mk_grid_row = [&]() {
        lv_obj_t* row = lv_obj_create(rtc_card);
        lv_obj_set_size(row, inner_w, LV_SIZE_CONTENT);
        lv_obj_add_style(row, &st_flat_, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        return row;
    };

    auto mk_field_box = [&](lv_obj_t* parent, int w, const char* caption, int fid) {
        lv_obj_t* box = lv_obj_create(parent);
        lv_obj_set_size(box, w, 84);
        lv_obj_add_style(box, &st_flat_, 0);
        lv_obj_set_style_bg_color(box, sc_paper(), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(box, 1, 0);
        lv_obj_set_style_border_color(box, sc_rule(), 0);
        lv_obj_set_style_radius(box, 10, 0);
        lv_obj_set_style_pad_hor(box, 8, 0);
        lv_obj_set_style_pad_ver(box, 6, 0);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(box, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        s_label(box, caption, f_xs(), sc_muted());

        lv_obj_t* ctrl = lv_obj_create(box);
        lv_obj_set_size(ctrl, LV_PCT(100), 44);
        lv_obj_add_style(ctrl, &st_flat_, 0);
        lv_obj_set_style_bg_opa(ctrl, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(ctrl, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(ctrl, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(ctrl, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        make_step_btn(ctrl, "-", fid, -1, 42, 40);
        lv_obj_t* vl = s_label(ctrl, "", f_sm(), sc_ink());
        lv_obj_set_flex_grow(vl, 1);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_CENTER, 0);
        refs->field_vals[fid - 1] = vl;
        make_step_btn(ctrl, "+", fid, +1, 42, 40);
    };

    lv_obj_t* time_row = mk_grid_row();
    const int time_col_w = (inner_w - 14) / 2;  // 289 px each
    mk_field_box(time_row, time_col_w, "Hour (24h)", 1);
    mk_field_box(time_row, time_col_w, "Minute", 2);

    lv_obj_t* date_row = mk_grid_row();
    const int date_col_w = (inner_w - 28) / 3;  // 188 px each
    mk_field_box(date_row, date_col_w, "Day", 3);
    mk_field_box(date_row, date_col_w, "Month", 4);
    mk_field_box(date_row, date_col_w, "Year", 5);

    DateTimeUiRefs::sync(refs);
}

void AvocadoApp::render_power_settings() {
    hal_.invalidate_battery_cache();
    auto bat = hal_.get_battery();
    last_bat_poll_ms_ = last_tick_ms_;
    const bool light_mode = is_power_saver();
    char bmeta[24];
    std::snprintf(bmeta, sizeof(bmeta), "%u%%", bat.percent);
    build_title_bar(root_, "Power & Sleep", bmeta);

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 16);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 10, 0);

    // Battery Hero Card (compact fixed 92 px)
    lv_obj_t* card = lv_obj_create(body);
    lv_obj_set_size(card, kContentW, 92);
    lv_obj_add_style(card, &st_card_, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(card, 18, 0);
    lv_obj_set_style_pad_ver(card, 12, 0);
    char bbuf[112];
    if (bat.current_ma != 0) {
        std::snprintf(bbuf, sizeof(bbuf), "Battery · %u%% (%.2f V) · %+d mA%s",
                      bat.percent, static_cast<double>(bat.millivolts) / 1000.0,
                      static_cast<int>(bat.current_ma),
                      bat.charging ? " · Charging" : "");
    } else {
        std::snprintf(bbuf, sizeof(bbuf), "Battery · %u%% (%.2f V)%s",
                      bat.percent, static_cast<double>(bat.millivolts) / 1000.0,
                      bat.charging ? " · Charging" : "");
    }
    lv_obj_align(s_label(card, bbuf, f_md(), sc_ink()), LV_ALIGN_TOP_LEFT, 0, 0);
    struct HeroSync {
        static int cycle(const int* opts, size_t n, int cur) {
            for (size_t i = 0; i < n; ++i) {
                if (cur == opts[i]) return opts[(i + 1) % n];
            }
            return opts[0];
        }
        static std::string summary(const DeviceConfig& c, bool lm) {
            std::string st = (c.standby_timeout_sec == 0) ? "Never" : (std::to_string(c.standby_timeout_sec / 60) + " min");
            std::string po = (c.poweroff_timeout_min == 0)
                                 ? "Never"
                                 : (c.poweroff_timeout_min >= 60 ? (std::to_string(c.poweroff_timeout_min / 60) + " hr")
                                                                 : (std::to_string(c.poweroff_timeout_min) + " min"));
            return std::string(lm ? "Light Mode" : "Full Mode") + " · Sleep " + st + " · Off " + po +
                   " · " + std::to_string(c.charge_limit_ma) + " mA";
        }
        static void apply(AvocadoApp* a, lv_obj_t* any_child) {
            lv_obj_t* b = lv_obj_get_parent(any_child);
            lv_obj_t* hero = b ? lv_obj_get_child(b, 0) : nullptr;
            if (!hero) return;
            for (uint32_t i = 0; i < lv_obj_get_child_count(hero); ++i) {
                lv_obj_t* c = lv_obj_get_child(hero, i);
                if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(c)) == 0x48535542u) {
                    lv_label_set_text(c, summary(a->cfg_, a->is_power_saver()).c_str());
                    return;
                }
            }
        }
    };
    std::string stby_s = (cfg_.standby_timeout_sec == 0)
                             ? "Never"
                             : (std::to_string(cfg_.standby_timeout_sec / 60) + " min");
    std::string poff_s = (cfg_.poweroff_timeout_min == 0)
                             ? "Never"
                             : (cfg_.poweroff_timeout_min >= 60
                                    ? (std::to_string(cfg_.poweroff_timeout_min / 60) + " hr")
                                    : (std::to_string(cfg_.poweroff_timeout_min) + " min"));
    std::string pol = HeroSync::summary(cfg_, light_mode);
    lv_obj_t* hero_sub = s_label(card, pol.c_str(), f_xs(), sc_muted());
    lv_obj_set_user_data(hero_sub, reinterpret_cast<void*>(static_cast<uintptr_t>(0x48535542u)));
    lv_obj_align(hero_sub, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    // 2-Column Mode Picker: Light Mode (Power Saver) vs Full Mode (compact 126 px)
    lv_obj_t* mrow = lv_obj_create(body);
    lv_obj_set_size(mrow, kContentW, 126);
    lv_obj_add_style(mrow, &st_flat_, 0);
    lv_obj_clear_flag(mrow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(mrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto mk_mode_card = [&](const char* icon, const char* title, const char* badge, const char* desc,
                            bool active, CpuPowerMode mode) {
        lv_obj_t* mc = lv_button_create(mrow);
        lv_obj_set_size(mc, (kContentW - 14) / 2, 122);
        lv_obj_add_style(mc, active ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_color(mc, sc_ink(), 0);
        lv_obj_set_style_radius(mc, 12, 0);
        lv_obj_set_style_pad_all(mc, 14, 0);
        lv_obj_clear_flag(mc, LV_OBJ_FLAG_SCROLLABLE);
        lv_color_t fg = active ? sc_paper() : sc_ink();
        lv_color_t sub_fg = active ? lv_color_hex(0xDCDCDC) : sc_muted();

        if (font_icon_sm_) lv_obj_align(s_icon(mc, icon, font_icon_sm_, fg), LV_ALIGN_TOP_RIGHT, 0, 2);
        lv_obj_align(s_label(mc, title, f_md(), fg), LV_ALIGN_TOP_LEFT, 0, 0);
        lv_obj_align(s_label(mc, badge, f_xs(), sub_fg), LV_ALIGN_TOP_LEFT, 0, 28);
        lv_obj_t* dl = s_label(mc, desc, f_xs(), sub_fg);
        lv_label_set_long_mode(dl, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(dl, (kContentW - 14) / 2 - 30);
        lv_obj_align(dl, LV_ALIGN_BOTTOM_LEFT, 0, 0);

        lv_obj_set_user_data(mc, reinterpret_cast<void*>(static_cast<uintptr_t>(mode)));
        lv_obj_add_event_cb(mc, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            auto m = static_cast<CpuPowerMode>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            a->set_power_mode(m);
            a->show_screen(ScreenId::SettingsDetail, 8, false);
        }, LV_EVENT_CLICKED, this);
    };

    mk_mode_card(icons::ICON_LEAF, "Light Mode", "Power Saver",
                 "Radios off; full reading speed.",
                 light_mode, CpuPowerMode::PowerSaving);
    mk_mode_card(icons::ICON_ZAP, "Full Mode", "All Features",
                 "Wi-Fi, BT/BLE & sync enabled.",
                 !light_mode, CpuPowerMode::Normal);

    make_section_hdr(body, "SLEEP & POWER SCHEDULE", f_xs(), kContentW);

    auto mk_row_in = [&](lv_obj_t* parent, int w, const char* title, const char* val, lv_event_cb_t cb) {
        lv_obj_t* r = lv_button_create(parent);
        lv_obj_set_size(r, w, 52);
        lv_obj_add_style(r, &st_row_, 0);
        lv_obj_set_style_border_color(r, sc_ink(), 0);
        lv_obj_set_style_pad_hor(r, 16, 0);
        lv_obj_set_style_pad_ver(r, 0, 0);
        lv_obj_align(s_label(r, title, f_sm(), sc_ink()), LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_align(s_label(r, val, f_sm(), sc_muted()), LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, this);
        return r;
    };
    auto mk_row = [&](const char* title, const char* val, lv_event_cb_t cb) {
        return mk_row_in(body, kContentW, title, val, cb);
    };
    mk_row("Auto-Sleep (Standby)", stby_s.c_str(), [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        static constexpr int kOpts[] = {120, 300, 600, 900, 1800, 0};
        const uint16_t next = static_cast<uint16_t>(HeroSync::cycle(kOpts, 6, a->cfg_.standby_timeout_sec));
        a->cfg_.standby_timeout_sec = next;
        a->save_config();
        lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_target(e));
        std::string s = (next == 0) ? "Never" : (std::to_string(next / 60) + " min");
        if (lv_obj_t* rl = lv_obj_get_child(row, 1)) lv_label_set_text(rl, s.c_str());
        HeroSync::apply(a, row);
    });
    mk_row("Auto Power-Off (Deep Sleep)", poff_s.c_str(), [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        static constexpr int kOpts[] = {30, 60, 120, 240, 0};
        const uint16_t next = static_cast<uint16_t>(HeroSync::cycle(kOpts, 5, a->cfg_.poweroff_timeout_min));
        a->cfg_.poweroff_timeout_min = next;
        a->save_config();
        lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_target(e));
        std::string s = (next == 0) ? "Never"
                                    : (next >= 60 ? (std::to_string(next / 60) + " hr") : (std::to_string(next) + " min"));
        if (lv_obj_t* rl = lv_obj_get_child(row, 1)) lv_label_set_text(rl, s.c_str());
        HeroSync::apply(a, row);
    });
    std::string fl_to_s = !cfg_.fl_auto_off
                              ? "OFF"
                              : (cfg_.fl_timeout_sec == 0
                                     ? "At Auto-Sleep"
                                     : (std::to_string(cfg_.fl_timeout_sec / 60) + " min"));
    auto fl_cb = [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        static constexpr int kOpts[] = {0, 60, 120, 180, 300, 600, 900, -1};
        const bool was_row_visible = (a->cfg_.fl_auto_off && a->cfg_.fl_timeout_sec > 0);
        const int cur = a->cfg_.fl_auto_off ? static_cast<int>(a->cfg_.fl_timeout_sec) : -1;
        const int next = HeroSync::cycle(kOpts, 8, cur);
        if (next < 0) {
            a->cfg_.fl_auto_off = false;
        } else {
            a->cfg_.fl_auto_off = true;
            a->cfg_.fl_timeout_sec = static_cast<uint16_t>(next);
        }
        a->fl_idle_dimmed_ = false;
        a->save_config();
        const bool now_row_visible = (a->cfg_.fl_auto_off && a->cfg_.fl_timeout_sec > 0);
        if (now_row_visible != was_row_visible) {
            a->show_screen(ScreenId::SettingsDetail, 8, false);
        } else {
            lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_target(e));
            std::string s = !a->cfg_.fl_auto_off
                                ? "OFF"
                                : (a->cfg_.fl_timeout_sec == 0 ? "At Auto-Sleep"
                                                               : (std::to_string(a->cfg_.fl_timeout_sec / 60) + " min"));
            if (lv_obj_t* rl = lv_obj_get_child(row, 1)) lv_label_set_text(rl, s.c_str());
        }
    };
    if (cfg_.fl_auto_off && cfg_.fl_timeout_sec > 0) {
        // Pair Frontlight Auto-Off + While Reading side-by-side so height never grows beyond budget
        lv_obj_t* frow = lv_obj_create(body);
        lv_obj_set_size(frow, kContentW, 52);
        lv_obj_add_style(frow, &st_flat_, 0);
        lv_obj_clear_flag(frow, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(frow, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(frow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        const int half_w = (kContentW - 12) / 2;
        mk_row_in(frow, half_w, "Frontlight", fl_to_s.c_str(), fl_cb);
        mk_row_in(frow, half_w, "While Reading", cfg_.fl_keep_on_reading ? "Delay" : "Timer", [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->cfg_.fl_keep_on_reading = !a->cfg_.fl_keep_on_reading;
            a->fl_idle_dimmed_ = false;
            a->save_config();
            lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_target(e));
            if (lv_obj_t* rl = lv_obj_get_child(row, 1)) {
                lv_label_set_text(rl, a->cfg_.fl_keep_on_reading ? "Delay" : "Timer");
            }
        });
    } else {
        mk_row("Frontlight Auto-Off", fl_to_s.c_str(), fl_cb);
    }
    mk_row("Face-Down Auto-Sleep", cfg_.face_down_sleep ? "ON" : "OFF", [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->cfg_.face_down_sleep = !a->cfg_.face_down_sleep;
        a->face_down_since_ms_ = 0;
        a->sync_accel_power();
        a->save_config();
        lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_target(e));
        if (lv_obj_t* rl = lv_obj_get_child(row, 1)) {
            lv_label_set_text(rl, a->cfg_.face_down_sleep ? "ON" : "OFF");
        }
    });
    mk_row("USB Charge Current Limit", (std::to_string(cfg_.charge_limit_ma) + " mA").c_str(), [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->cfg_.charge_limit_ma = (a->cfg_.charge_limit_ma == 1000) ? 500 : 1000;
        a->hal_.set_charge_limit_ma(a->cfg_.charge_limit_ma);
        a->save_config();
        lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_target(e));
        if (lv_obj_t* rl = lv_obj_get_child(row, 1)) {
            lv_label_set_text(rl, (std::to_string(a->cfg_.charge_limit_ma) + " mA").c_str());
        }
        HeroSync::apply(a, row);
    });

    // Battery Health Card (fixed compact 84 px so it never pushes bottom actions down)
    {
        auto b = hal_.get_battery();
        lv_obj_t* hc = lv_obj_create(body);
        lv_obj_set_size(hc, kContentW, 84);
        lv_obj_add_style(hc, &st_card_, 0);
        lv_obj_set_style_pad_hor(hc, 18, 0);
        lv_obj_set_style_pad_ver(hc, 12, 0);
        lv_obj_clear_flag(hc, LV_OBJ_FLAG_SCROLLABLE);

        s_label(hc, "BATTERY HEALTH", f_xs(), sc_muted());
        const unsigned sw_cycles = (bat_sw_cycles_x100_ + 50u) / 100u;
        char hcyc[48];
        const unsigned cycles = (b.full_mah > 0 && b.design_mah > 0 && b.cycle_count > 0) ? b.cycle_count : sw_cycles;
        std::snprintf(hcyc, sizeof(hcyc), "Cycles: %u", cycles);
        lv_obj_align(s_label(hc, hcyc, f_xs(), sc_muted()), LV_ALIGN_TOP_RIGHT, 0, 0);

        char hmain[128];
        if (b.full_mah > 0 && b.design_mah > 0) {
            const uint8_t soh = b.soh_pct;
            const char* cond = (soh >= 90) ? "Excellent"
                             : (soh >= 80) ? "Good"
                             : (soh >= 70) ? "Fair" : "Low";
            std::snprintf(hmain, sizeof(hmain), "Condition: %s (%u%%) · %u / %u mAh",
                          cond, static_cast<unsigned>(soh), b.full_mah, b.design_mah);
        } else {
            std::snprintf(hmain, sizeof(hmain), "Condition: Healthy (%u%% charge)", static_cast<unsigned>(b.percent));
        }
        lv_obj_t* hl = s_label(hc, hmain, f_sm(), sc_ink());
        lv_obj_align(hl, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    }

    // Bottom Actions: Lock Screen Style + Enter Sleep Now (always visible inside 1044 px body)
    lv_obj_t* brow = lv_obj_create(body);
    lv_obj_set_size(brow, kContentW, 54);
    lv_obj_add_style(brow, &st_flat_, 0);
    lv_obj_clear_flag(brow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(brow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t* lsb = lv_button_create(brow);
    lv_obj_set_size(lsb, (kContentW - 14) / 2, 54);
    lv_obj_add_style(lsb, &st_btn_, 0);
    lv_obj_set_style_pad_ver(lsb, 0, 0);
    lv_obj_center(s_label(lsb, "Lock Screen Style", f_sm(), sc_ink()));
    lv_obj_add_event_cb(lsb, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_lockscreen_settings();
    }, LV_EVENT_CLICKED, this);

    lv_obj_t* slp = lv_button_create(brow);
    lv_obj_set_size(slp, (kContentW - 14) / 2, 54);
    lv_obj_add_style(slp, &st_btn_solid_, 0);
    lv_obj_set_style_pad_ver(slp, 0, 0);
    lv_obj_center(s_label(slp, "Sleep Now", f_sm(), sc_paper()));
    lv_obj_add_event_cb(slp, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->execute_key_action(KeyAction::SleepWake);
    }, LV_EVENT_CLICKED, this);
}

void AvocadoApp::render_about_settings() {
    auto ota = hal_.get_ota_info();
    std::string ver_tag = "v" + ota.running_version;
    build_title_bar(root_, "System & About", ver_tag.c_str());

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 20);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 14, 0);

    // 2-Column Hardware & Software Info Grid
    const int col_gap = 12;
    const int tile_w = (kContentW - col_gap) / 2;
    lv_obj_t* igrid = lv_obj_create(body);
    lv_obj_set_size(igrid, kContentW, LV_SIZE_CONTENT);
    lv_obj_add_style(igrid, &st_flat_, 0);
    lv_obj_clear_flag(igrid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(igrid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(igrid, col_gap, 0);
    lv_obj_set_style_pad_row(igrid, 10, 0);

    auto add_info_tile = [&](const char* hdr_txt, const std::string& v1, const std::string& v2) {
        lv_obj_t* tc = lv_obj_create(igrid);
        lv_obj_set_size(tc, tile_w, LV_SIZE_CONTENT);
        lv_obj_add_style(tc, &st_card_, 0);
        lv_obj_clear_flag(tc, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_hor(tc, 16, 0);
        lv_obj_set_style_pad_ver(tc, 14, 0);
        lv_obj_set_flex_flow(tc, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(tc, 4, 0);

        s_label(tc, hdr_txt, f_xs(), sc_muted());
        lv_obj_t* l1 = s_label(tc, v1.c_str(), f_sm(), sc_ink());
        lv_label_set_long_mode(l1, LV_LABEL_LONG_DOT);
        lv_obj_set_width(l1, tile_w - 32);
        lv_obj_t* l2 = s_label(tc, v2.c_str(), f_xs(), sc_muted());
        lv_label_set_long_mode(l2, LV_LABEL_LONG_DOT);
        lv_obj_set_width(l2, tile_w - 32);
    };

    const std::string owner_line = cfg_.formatted_owner_line();
    const std::string dict_line = dict_.is_open()
                                      ? (dict_.name() + " (" + std::to_string(dict_.word_count()) + ")")
                                      : "Offline Dict: Not loaded";
    const std::string log_line = diag_.has_crash_report() ? "crash_report.txt saved" : "avocado.log ready";

    add_info_tile("SYSTEM", "Avocado OS v" + ota.running_version, "Metalio E-Ink 4 Plus");
    add_info_tile("DISPLAY & INK", "4.7\" 684x1216 (297 PPI)", "Auto-Cut E-Ink Rail");
    add_info_tile("SENSORS & SCRIPTS", "RTC + Tilt Page-Turn", "EN · Bangla · Arabic");
    add_info_tile("STORAGE & SLOT", "SD: " + hal_.sd_root(),
                  "Slot: " + ota.running_partition + " (" + std::to_string(ota.max_ota_bytes / (1024u * 1024u)) + " MB)");
    add_info_tile("OWNER", owner_line.empty() ? "Not configured" : owner_line, "Settings -> Owner Info");
    add_info_tile("DICTIONARY & LOGS", dict_line, log_line);

    // Firmware Update (OTA) Card with 2-column action row
    lv_obj_t* ocard = lv_obj_create(body);
    lv_obj_set_size(ocard, kContentW, LV_SIZE_CONTENT);
    lv_obj_add_style(ocard, &st_row_, 0);
    lv_obj_set_style_border_color(ocard, sc_ink(), 0);
    lv_obj_set_style_radius(ocard, 14, 0);
    lv_obj_set_style_pad_all(ocard, 18, 0);
    lv_obj_clear_flag(ocard, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(ocard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(ocard, 10, 0);

    s_label(ocard, "FIRMWARE UPDATE (WEB OTA)", f_xs(), sc_muted());
    std::string slot_info = "Dual " + std::to_string(ota.max_ota_bytes / (1024u * 1024u)) +
                            " MB OTA (" + ota.running_partition + ") with auto-rollback";
    s_label(ocard, slot_info.c_str(), f_sm(), sc_ink());

    const int inner_w = kContentW - 36;
    const int btn_w = (inner_w - col_gap) / 2;
    lv_obj_t* btn_row = lv_obj_create(ocard);
    lv_obj_set_size(btn_row, inner_w, 52);
    lv_obj_add_style(btn_row, &st_flat_, 0);
    lv_obj_set_style_bg_opa(btn_row, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(btn_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btn_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t* obtn = lv_button_create(btn_row);
    lv_obj_set_size(obtn, btn_w, 50);
    lv_obj_add_style(obtn, &st_btn_solid_, 0);
    lv_obj_set_style_pad_ver(obtn, 0, 0);
    lv_obj_center(s_label(obtn, is_power_saver() ? "Web OTA (Full Mode)" : "Web App Update",
                          f_xs(), sc_paper()));
    lv_obj_add_event_cb(obtn, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (a->is_power_saver()) {
            a->set_power_mode(CpuPowerMode::Normal);
        }
        a->open_transfer_mode(2);  // Opens Same-Wi-Fi Phone Web Manager (Settings -> Firmware Update)
    }, LV_EVENT_CLICKED, this);

    lv_obj_t* gbtn = lv_button_create(btn_row);
    lv_obj_set_size(gbtn, btn_w, 50);
    lv_obj_add_style(gbtn, &st_btn_, 0);
    lv_obj_set_style_pad_ver(gbtn, 0, 0);
    const std::string glbl_s = ota_github_bin_url_.empty()
                                   ? "GitHub Wi-Fi Update"
                                   : ("Install " + ota_github_tag_);
    lv_obj_center(s_label(gbtn, glbl_s.c_str(), f_xs(), sc_ink()));
    lv_obj_add_event_cb(gbtn, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (a->is_power_saver()) a->set_power_mode(CpuPowerMode::Normal);
        const bool is_dl = !a->ota_github_bin_url_.empty();
        a->show_loading_screen(
            icons::ICON_DOWNLOAD,
            is_dl ? "Downloading Firmware…" : "Checking GitHub…",
            is_dl ? ("Fetching " + a->ota_github_tag_ + " over Wi-Fi") : "Querying latest release",
            [a, is_dl]() {
                bool turned_on = false;
                if (!a->ensure_wifi_connected_brief(turned_on)) {
                    a->ota_github_status_ = "Wi-Fi not connected.";
                    a->show_screen(ScreenId::SettingsDetail, 9, false);
                    return;
                }
                if (!is_dl) {
                    auto r = a->hal_.http_request(
                        "GET", "https://api.github.com/repos/fiamanillah/avocado-os/releases/latest",
                        {{"User-Agent: AvocadoOS"}, {"Accept: application/vnd.github+json"}}, "");
                    if (turned_on) a->hal_.set_wifi_enabled(false);
                    if (r.status_code >= 200 && r.status_code < 300) {
                        std::string tag;
                        json_extract_str(r.body, "tag_name", tag);
                        std::string ver = (!tag.empty() && tag[0] == 'v') ? tag.substr(1) : tag;
                        std::string dl_url;
                        size_t p = r.body.find("avocado-app-");
                        if (p != std::string::npos) {
                            // Inspect only the enclosing asset JSON object { ... } (supports any field ordering).
                            const size_t obj_b = r.body.rfind('{', p);
                            const size_t obj_e = r.body.find('}', p);
                            if (obj_b != std::string::npos && obj_e != std::string::npos && obj_e > obj_b) {
                                json_extract_str(r.body.substr(obj_b, obj_e - obj_b + 1), "browser_download_url", dl_url);
                            }
                        }
                        if (ver == a->hal_.get_ota_info().running_version) {
                            a->ota_github_status_ = "Already up to date (v" + ver + ").";
                        } else if (!tag.empty() && is_https_url(dl_url)) {
                            a->ota_github_tag_ = tag;
                            a->ota_github_bin_url_ = dl_url;
                            a->ota_github_status_ = "Found " + tag + " — tap again to download & flash.";
                        } else {
                            a->ota_github_status_ = "No OTA .bin asset in latest release.";
                        }
                    } else {
                        a->ota_github_status_ = "GitHub check failed (" + std::to_string(r.status_code) + ").";
                    }
                    a->show_screen(ScreenId::SettingsDetail, 9, false);
                } else {
                    const std::string tmp_bin = a->paths_.cache_dir() + "/github_ota.bin";
                    std::string err;
                    const bool dl_ok = a->hal_.http_download_file(a->ota_github_bin_url_, {{"User-Agent: AvocadoOS"}}, tmp_bin, &err);
                    if (turned_on) a->hal_.set_wifi_enabled(false);
                    if (dl_ok && a->hal_.ota_apply_file(tmp_bin, &err)) {
                        a->ota_github_status_ = "OTA staged! Rebooting…";
                        a->hal_.reboot();
                    } else {
                        std::error_code rem_ec;
                        fs::remove(tmp_bin, rem_ec);
                        a->ota_github_status_ = "OTA failed: " + (err.empty() ? "download/verify error" : err);
                        a->ota_github_bin_url_.clear();
                        a->show_screen(ScreenId::SettingsDetail, 9, false);
                    }
                }
            });
    }, LV_EVENT_CLICKED, this);

    if (!ota_github_status_.empty()) {
        lv_obj_t* slbl = s_label(ocard, ota_github_status_.c_str(), f_xs(), sc_muted());
        lv_label_set_long_mode(slbl, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(slbl, kContentW - 36);
    }
}


}  // namespace avocado

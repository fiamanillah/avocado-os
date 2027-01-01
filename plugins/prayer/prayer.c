#include "../../avocado/hal/avocado_plugin_api.h"
#include "bd_zilas.h"
#include "prayer_calc.h"
#include <stddef.h>
#include <stdint.h>

/* Pure icon glyphs — matching assets/icons/avocado_icons.ttf */
#define ICO_CHECK    "\xEE\x81\xAC" /* U+E06C check */
#define ICO_SUN      "\xEE\x85\xB8" /* U+E178 sun */
#define ICO_SUNRISE  "\xEE\x85\xB9" /* U+E179 sunrise */
#define ICO_SUNSET   "\xEE\x85\xBA" /* U+E17A sunset */
#define ICO_MOON     "\xEE\x84\x9E" /* U+E11E moon */
#define ICO_CALENDAR "\xEE\x8A\xB9" /* U+E2B9 calendar-days */
#define ICO_SETTINGS "\xEE\x85\x94" /* U+E154 settings */
#define ICO_CHEVRON  "\xEE\x81\xAF" /* U+E06F chevron-right */
#define ICO_CHEV_R   ICO_CHEVRON
#define ICO_CHEV_L   "\xEE\x81\xAE" /* U+E06E chevron-left */

enum {
    VIEW_MAIN = 0,
    VIEW_PICKER = 1,
    VIEW_OPTIONS = 2,
    VIEW_JAMAT = 3,
    VIEW_CALENDAR = 4,
};

enum {
    SRC_CALC = 0,
    SRC_SD_CSV = 1,
    SRC_ROOT_CSV = 2,
};

static const char* const kHijriMonths[12] = {
    "Muharram", "Safar", "Rabi I", "Rabi II", "Jumada I", "Jumada II",
    "Rajab", "Sha'ban", "Ramadan", "Shawwal", "Dhu al-Q", "Dhu al-H"
};
static const char* const kGregMonths[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};
static const char* const kFullMonths[12] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};
static const char* const kWeekDays[7] = {
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
};

static const avocado_plugin_api_t* api;
static int has_ext3;

/* Persisted user state */
static int zila_idx;
static int clock_mode; /* -1 = system default, 0 = 12h, 1 = 24h */
static int ifb_margin; /* 1 = IFB safety margin, 0 = raw Karachi 18/18 */
static int use_csv;    /* 1 = prefer SD card CSV if present, 0 = force built-in math */
static int done_date;  /* YYYYMMDD */
static int done_mask;  /* bits 0..4 -> Fajr, Dhuhr/Jumu'ah, Asr, Maghrib, Isha */
static int jamat_offs[6]; /* minutes after Adhan: Fajr, Dhuhr, Asr, Maghrib, Isha, Jumu'ah */

/* Runtime state */
static int view_mode;  /* VIEW_MAIN, VIEW_PICKER, VIEW_OPTIONS, VIEW_JAMAT, VIEW_CALENDAR */
static int picker_div;
static int view_y, view_m, view_d; /* Displayed schedule date on Main view */
static int cal_y, cal_m;           /* Visible month/year in Calendar view */
static int m_cache_y, m_cache_m, m_cache_zila, m_cache_ifb, m_cache_use_csv, m_cache_src;
static uint32_t m_valid_mask;
static int m_next_d1_fajr;
static int month_mins[31][6];
static int cache_y, cache_m, cache_d, cache_zila, cache_ifb, cache_use_csv;
static int today_mins[6];
static int tomorrow_fajr;
static int data_src;
static int last_next_slot;
static int last_next_is_jamat;
static int last_next_is_tom;
static int last_min_of_day;
static int last_is_fri;
static int dl_pending;
static int dl_zila;
static int jamat_dirty;
static char status_msg[72];

/* Live widget handles for flicker-free updates */
static void* hero_title_lbl;
static void* hero_cd_lbl;
static void* main_status_lbl;
static void* row_cbs[6];
static void* jamat_val_lbls[6];
static void* jamat_prev_lbls[6];

static size_t str_len(const char* s) {
    size_t n = 0;
    if (s) {
        while (s[n]) ++n;
    }
    return n;
}

static char* put_str(char* p, char* end, const char* s) {
    if (!s) return p;
    while (*s && p + 1 < end) *p++ = *s++;
    return p;
}

static void set_status(const char* s) {
    *put_str(status_msg, status_msg + sizeof(status_msg), s) = '\0';
}

static char* put_int(char* p, char* end, int v) {
    char tmp[16];
    int n = 0;
    unsigned u = (v < 0) ? (0u - (unsigned)v) : (unsigned)v;
    if (v < 0 && p + 1 < end) *p++ = '-';
    do {
        tmp[n++] = (char)('0' + (u % 10u));
        u /= 10u;
    } while (u && n < 16);
    while (n > 0 && p + 1 < end) *p++ = tmp[--n];
    return p;
}

static char* put_2d(char* p, char* end, int v) {
    if (p + 2 >= end) return p;
    *p++ = (char)('0' + ((v / 10) % 10));
    *p++ = (char)('0' + (v % 10));
    return p;
}

static char* put_coord_e4(char* p, char* end, int32_t v_e4) {
    int whole = (int)(v_e4 / 10000);
    int frac2 = (int)((v_e4 % 10000) / 100);
    if (frac2 < 0) frac2 = -frac2;
    p = put_int(p, end, whole);
    if (p + 1 < end) *p++ = '.';
    return put_2d(p, end, frac2);
}

static int effective_24h(void) {
    if (clock_mode == 0 || clock_mode == 1) return clock_mode;
    if (has_ext3 && api->get_clock_24h) return api->get_clock_24h(api->host) ? 1 : 0;
    return 0;
}

static void fmt_time_str(char* out, size_t cap, int mins, int use_24h) {
    while (mins < 0) mins += 1440;
    mins %= 1440;
    int hh = mins / 60;
    int mm = mins % 60;
    char* p = out;
    char* end = out + cap;
    if (use_24h) {
        p = put_2d(p, end, hh);
        if (p + 1 < end) *p++ = ':';
        p = put_2d(p, end, mm);
    } else {
        int h12 = hh % 12;
        if (h12 == 0) h12 = 12;
        p = put_int(p, end, h12);
        if (p + 1 < end) *p++ = ':';
        p = put_2d(p, end, mm);
        p = put_str(p, end, (hh >= 12) ? " PM" : " AM");
    }
    *p = '\0';
}

static void fmt_hero_sub(char* out, size_t cap, int rem_mins, int next_s,
                         int is_jamat, int is_tom, int is_fri, int use_24h) {
    if (rem_mins < 0) rem_mins = 0;
    int hrs = rem_mins / 60;
    int mins = rem_mins % 60;
    char* end = out + cap;
    char* p = put_str(out, end, (next_s == 1) ? "ends in " : "in ");
    if (hrs > 0) {
        p = put_int(p, end, hrs);
        p = put_str(p, end, "h ");
    }
    p = put_int(p, end, mins);
    p = put_str(p, end, "m");
    char alt[20];
    if (next_s == 1) {
        fmt_time_str(alt, sizeof(alt), today_mins[2], use_24h);
        p = put_str(p, end, "  \xC2\xB7  Dhuhr ");
        p = put_str(p, end, alt);
    } else if (is_jamat) {
        fmt_time_str(alt, sizeof(alt), pr_adhan_min(next_s, today_mins), use_24h);
        p = put_str(p, end, "  \xC2\xB7  Adhan ");
        p = put_str(p, end, alt);
    } else {
        int f = pr_slot_to_fard(next_s);
        if (f >= 0) {
            int jm = is_tom ? ((tomorrow_fajr + jamat_offs[0]) % 1440)
                            : pr_jamat_min_ex(next_s, today_mins, jamat_offs, is_fri);
            fmt_time_str(alt, sizeof(alt), jm, use_24h);
            p = put_str(p, end, "  \xC2\xB7  Jamat ");
            p = put_str(p, end, alt);
        }
    }
    *p = '\0';
}

/* Returns 1 when host returned a valid synced date (>= 2024), 0 otherwise. */
static int current_ymd_hms(int* y, int* m, int* d, int* hr, int* mi, int* se) {
    int yy = 2027, mo = 1, dy = 1, hh = 12, mm = 0, ss = 0;
    int rc_d = api->get_date ? api->get_date(api->host, &yy, &mo, &dy) : -1;
    if (has_ext3 && api->get_time) {
        if (api->get_time(api->host, &hh, &mm, &ss) != 0) {
            hh = 12; mm = 0; ss = 0;
        }
    }
    int date_ok = (rc_d == 0 && yy >= 2024 && mo >= 1 && mo <= 12 && dy >= 1 && dy <= 31) ? 1 : 0;
    if (mo < 1 || mo > 12) mo = 1;
    int dim = pr_days_in_month(yy, mo);
    if (dy < 1) dy = 1;
    if (dy > dim) dy = dim;
    if (hh < 0) hh = 0;
    if (hh > 23) hh = 23;
    if (mm < 0) mm = 0;
    if (mm > 59) mm = 59;
    if (ss < 0) ss = 0;
    if (ss > 59) ss = 59;
    if (y) *y = yy;
    if (m) *m = mo;
    if (d) *d = dy;
    if (hr) *hr = hh;
    if (mi) *mi = mm;
    if (se) *se = ss;
    return date_ok;
}

static void ensure_view_date(int ry, int rm, int rd) {
    if (view_y <= 0 || view_m < 1 || view_m > 12 || view_d < 1) {
        view_y = ry;
        view_m = rm;
        view_d = rd;
    }
    int dim = pr_days_in_month(view_y, view_m);
    if (view_d > dim) view_d = dim;
}

static void fmt_date_hijri(int y, int m, int d, char* out, size_t cap) {
    int dow = pr_day_of_week(y, m, d);
    int hy, hm, hd;
    gregorian_to_hijri(y, m, d, &hy, &hm, &hd);
    if (hm < 1 || hm > 12) hm = 1;
    char* end = out + cap;
    char* dp = put_str(out, end, kWeekDays[dow]);
    dp = put_str(dp, end, ", ");
    dp = put_int(dp, end, d);
    if (dp + 1 < end) *dp++ = ' ';
    dp = put_str(dp, end, kGregMonths[m - 1]);
    if (dp + 1 < end) *dp++ = ' ';
    dp = put_int(dp, end, y);
    dp = put_str(dp, end, "  \xC2\xB7  ");
    dp = put_int(dp, end, hd);
    if (dp + 1 < end) *dp++ = ' ';
    dp = put_str(dp, end, kHijriMonths[hm - 1]);
    if (dp + 1 < end) *dp++ = ' ';
    dp = put_int(dp, end, hy);
    *dp = '\0';
}

static void save_state(void) {
    char buf[144];
    char* p = put_str(buf, buf + sizeof(buf), "p1\t");
    p = put_int(p, buf + sizeof(buf), zila_idx);
    if (p + 1 < buf + sizeof(buf)) *p++ = '\t';
    p = put_int(p, buf + sizeof(buf), clock_mode);
    if (p + 1 < buf + sizeof(buf)) *p++ = '\t';
    p = put_int(p, buf + sizeof(buf), ifb_margin);
    if (p + 1 < buf + sizeof(buf)) *p++ = '\t';
    p = put_int(p, buf + sizeof(buf), done_date);
    if (p + 1 < buf + sizeof(buf)) *p++ = '\t';
    p = put_int(p, buf + sizeof(buf), done_mask);
    if (p + 1 < buf + sizeof(buf)) *p++ = '\t';
    p = put_int(p, buf + sizeof(buf), use_csv);
    for (int i = 0; i < 6; ++i) {
        if (p + 1 < buf + sizeof(buf)) *p++ = '\t';
        p = put_int(p, buf + sizeof(buf), jamat_offs[i]);
    }
    if (p + 1 < buf + sizeof(buf)) *p++ = '\n';
    *p = '\0';
    if (api->save_data(api->host, buf, (int)(p - buf)) < 0) {
        set_status("Could not save settings to SD card");
    }
}

static void load_state(int today_ymd, int date_ok) {
    char buf[160];
    int n = api->load_data(api->host, buf, (int)sizeof(buf));
    PrayerState st;
    int rolled = pr_parse_state_tsv(buf, n, today_ymd, date_ok, &st);
    zila_idx = st.zila_idx;
    clock_mode = st.clock_mode;
    ifb_margin = st.ifb_margin;
    use_csv = st.use_csv;
    done_date = st.done_date;
    done_mask = st.done_mask;
    for (int i = 0; i < 6; ++i) jamat_offs[i] = st.jamat_offs[i];
    if (rolled) save_state();
    picker_div = kBdZilas[zila_idx].div;
}

static void load_schedule(int y, int m, int d, int force) {
    if (!force && cache_y == y && cache_m == m && cache_d == d &&
        cache_zila == zila_idx && cache_ifb == ifb_margin && cache_use_csv == use_csv) {
        return;
    }
    const BdZila* z = &kBdZilas[zila_idx];
    const int dim = pr_days_in_month(y, m);
    if (d < 1) d = 1;
    if (d > dim) d = dim;

    int ny = y, nm = m, nd = d;
    pr_next_day_ymd(y, m, d, &ny, &nm, &nd);

    if (force || m_cache_y != y || m_cache_m != m || m_cache_zila != zila_idx ||
        m_cache_ifb != ifb_margin || m_cache_use_csv != use_csv) {
        m_cache_y = y;
        m_cache_m = m;
        m_cache_zila = zila_idx;
        m_cache_ifb = ifb_margin;
        m_cache_use_csv = use_csv;
        m_cache_src = SRC_CALC;
        m_valid_mask = 0;
        m_next_d1_fajr = -1;

        if (use_csv) {
            char zpath[64];
            char* zp = put_str(zpath, zpath + sizeof(zpath), "data/");
            zp = put_str(zp, zpath + sizeof(zpath), z->slug);
            zp = put_str(zp, zpath + sizeof(zpath), ".csv");
            *zp = '\0';

            const char* paths[3] = {zpath, "apps/prayer/prayer_bd.csv", "prayer_bd.csv"};
            const int srcs[3] = {SRC_SD_CSV, SRC_ROOT_CSV, SRC_ROOT_CSV};
            int next_mon = (m == 12) ? 1 : (m + 1);
            for (int i = 0; i < 3; ++i) {
                int nd1 = -1;
                uint32_t mask = lookup_sd_csv_month(api, paths[i], z->name, z->slug,
                                                    m, dim, next_mon, month_mins, &nd1);
                if (mask) {
                    m_cache_src = srcs[i];
                    m_valid_mask = mask;
                    m_next_d1_fajr = nd1;
                    break;
                }
            }
        }
        for (int dy = 1; dy <= dim; ++dy) {
            if (!(m_valid_mask & (1u << (dy - 1)))) {
                compute_hanafi_times(y, m, dy, z->lat_e4, z->lon_e4, 6.0, ifb_margin,
                                     month_mins[dy - 1]);
            }
        }
        if (m_next_d1_fajr < 0) {
            int tom[6];
            int nmy = (m == 12) ? (y + 1) : y;
            int nmm = (m == 12) ? 1 : (m + 1);
            compute_hanafi_times(nmy, nmm, 1, z->lat_e4, z->lon_e4, 6.0, ifb_margin, tom);
            m_next_d1_fajr = tom[0];
        }
    }

    cache_y = y;
    cache_m = m;
    cache_d = d;
    cache_zila = zila_idx;
    cache_ifb = ifb_margin;
    cache_use_csv = use_csv;

    for (int k = 0; k < 6; ++k) today_mins[k] = month_mins[d - 1][k];
    data_src = (m_valid_mask & (1u << (d - 1))) ? m_cache_src : SRC_CALC;
    tomorrow_fajr = (d < dim) ? month_mins[d][0] : m_next_d1_fajr;
}

static void render(void);

static void on_minute_tick(void* ctx);

static void flush_jamat_dirty(void) {
    if (!jamat_dirty) return;
    jamat_dirty = 0;
    save_state();
    if (!dl_pending && has_ext3 && api->set_tick_cb) {
        api->set_tick_cb(api->host, on_minute_tick, NULL, 60000);
    }
}

static void on_open_picker(void* ctx) {
    (void)ctx;
    flush_jamat_dirty();
    view_mode = VIEW_PICKER;
    picker_div = kBdZilas[zila_idx].div;
    status_msg[0] = '\0';
    render();
}

static void on_open_options(void* ctx) {
    (void)ctx;
    flush_jamat_dirty();
    view_mode = VIEW_OPTIONS;
    status_msg[0] = '\0';
    render();
}

static void on_back_main(void* ctx) {
    (void)ctx;
    flush_jamat_dirty();
    view_mode = VIEW_MAIN;
    status_msg[0] = '\0';
    render();
}

static void on_select_div(void* ctx) {
    int d = (int)(intptr_t)ctx;
    if (d >= 0 && d < 8) {
        picker_div = d;
        render();
    }
}

static void on_select_zila(void* ctx) {
    int zi = (int)(intptr_t)ctx;
    if (zi < 0 || zi >= 64) return;
    zila_idx = zi;
    view_mode = VIEW_MAIN;
    status_msg[0] = '\0';
    save_state();
    render();
}

static void on_open_jamat(void* ctx) {
    (void)ctx;
    view_mode = VIEW_JAMAT;
    status_msg[0] = '\0';
    render();
}

static void on_open_calendar(void* ctx) {
    (void)ctx;
    flush_jamat_dirty();
    int y, m, d, hr, mi, se;
    current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
    ensure_view_date(y, m, d);
    cal_y = view_y;
    cal_m = view_m;
    view_mode = VIEW_CALENDAR;
    status_msg[0] = '\0';
    render();
}

static void on_prev_day(void* ctx) {
    (void)ctx;
    int y, m, d, hr, mi, se;
    current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
    ensure_view_date(y, m, d);
    pr_prev_day_ymd(view_y, view_m, view_d, &view_y, &view_m, &view_d);
    status_msg[0] = '\0';
    render();
}

static void on_next_day(void* ctx) {
    (void)ctx;
    int y, m, d, hr, mi, se;
    current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
    ensure_view_date(y, m, d);
    pr_next_day_ymd(view_y, view_m, view_d, &view_y, &view_m, &view_d);
    status_msg[0] = '\0';
    render();
}

static void on_jump_today(void* ctx) {
    (void)ctx;
    int y, m, d, hr, mi, se;
    current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
    view_y = y;
    view_m = m;
    view_d = d;
    cal_y = y;
    cal_m = m;
    view_mode = VIEW_MAIN;
    status_msg[0] = '\0';
    render();
}

static void on_cal_shift(void* ctx) {
    int delta_m = (int)(intptr_t)ctx;
    int m0 = cal_y * 12 + (cal_m - 1) + delta_m;
    if (m0 < 1900 * 12) m0 = 1900 * 12;
    if (m0 > 2199 * 12 + 11) m0 = 2199 * 12 + 11;
    cal_y = m0 / 12;
    cal_m = (m0 % 12) + 1;
    render();
}

static void on_cal_pick_day(void* ctx) {
    int day = (int)(intptr_t)ctx;
    int dim = pr_days_in_month(cal_y, cal_m);
    if (day < 1 || day > dim) return;
    view_y = cal_y;
    view_m = cal_m;
    view_d = day;
    view_mode = VIEW_MAIN;
    status_msg[0] = '\0';
    render();
}

static void fmt_jamat_row_texts(int ji, char* pv, size_t pv_cap, char* vbuf, size_t v_cap) {
    static const int kJamatSlots[6] = {0, 2, 3, 4, 5, 2};
    int k = kJamatSlots[ji];
    int use_24h = effective_24h();
    char a_s[16], j_s[16];
    fmt_time_str(a_s, sizeof(a_s), today_mins[k], use_24h);
    fmt_time_str(j_s, sizeof(j_s), pr_jamat_min_ex(k, today_mins, jamat_offs, ji == 5), use_24h);
    char* pp = put_str(pv, pv + pv_cap, a_s);
    pp = put_str(pp, pv + pv_cap, " \xE2\x86\x92 ");
    pp = put_str(pp, pv + pv_cap, j_s);
    *pp = '\0';
    char* vp = put_str(vbuf, vbuf + v_cap, "+");
    vp = put_int(vp, vbuf + v_cap, jamat_offs[ji]);
    vp = put_str(vp, vbuf + v_cap, "m");
    *vp = '\0';
}

static void on_adj_jamat(void* ctx) {
    int code = (int)(intptr_t)ctx;
    int f = code >> 8;
    int delta = (int)(int8_t)(code & 0xFF);
    if (f < 0 || f >= 6) return;
    int nv = pr_clamp_jamat_offset(jamat_offs[f] + delta);
    if (nv == jamat_offs[f]) return;
    jamat_offs[f] = nv;
    status_msg[0] = '\0';
    jamat_dirty = 2;
    if (!dl_pending && has_ext3 && api->set_tick_cb) {
        api->set_tick_cb(api->host, on_minute_tick, NULL, 250);
    }
    if (view_mode == VIEW_JAMAT && jamat_val_lbls[f] && jamat_prev_lbls[f]) {
        char pv[36], vbuf[12];
        fmt_jamat_row_texts(f, pv, sizeof(pv), vbuf, sizeof(vbuf));
        api->set_text(jamat_prev_lbls[f], pv);
        api->set_text(jamat_val_lbls[f], vbuf);
        return;
    }
    save_state();
    jamat_dirty = 0;
    render();
}

static void on_reset_jamat(void* ctx) {
    (void)ctx;
    jamat_dirty = 0;
    if (!dl_pending && has_ext3 && api->set_tick_cb) {
        api->set_tick_cb(api->host, on_minute_tick, NULL, 60000);
    }
    pr_reset_jamat_defaults(jamat_offs);
    set_status("Reset Jamat offsets to defaults");
    save_state();
    render();
}

static void on_toggle_prayer(void* ctx) {
    int k = (int)(intptr_t)ctx;
    int f = pr_slot_to_fard(k);
    if (f < 0) return;

    int y, m, d, hr, mi, se;
    int date_ok = current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
    int ymd = y * 10000 + m * 100 + d;
    int rolled = (date_ok && ymd != done_date);
    if (rolled) {
        if (view_y * 10000 + view_m * 100 + view_d == done_date) {
            view_y = y; view_m = m; view_d = d;
        }
        done_date = ymd;
        done_mask = 0;
    }
    load_schedule(y, m, d, 0);

    int now_min = hr * 60 + mi;
    int is_fri = pr_is_friday(y, m, d);
    int was_checked = (done_mask & (1 << f)) != 0;
    if (!was_checked && !pr_can_mark_prayer(k, now_min, today_mins, date_ok && has_ext3)) {
        char msg[64];
        char* mp = put_str(msg, msg + sizeof(msg), pr_slot_name(k, is_fri));
        mp = put_str(mp, msg + sizeof(msg), " has not started yet");
        *mp = '\0';
        set_status(msg);
        if (!rolled && view_mode == VIEW_MAIN && main_status_lbl) {
            api->set_text(main_status_lbl, status_msg);
        } else {
            render();
        }
        return;
    }

    int had_status = (status_msg[0] != '\0');
    done_mask ^= (1 << f);
    status_msg[0] = '\0';
    save_state();

    int next_s = 0, rem = 0, is_jamat = 0, is_tom = 0;
    pr_compute_next_event_ex(now_min, today_mins, tomorrow_fajr, jamat_offs, done_mask, is_fri,
                             &next_s, &rem, &is_jamat, &is_tom);

    if (!rolled && view_mode == VIEW_MAIN && view_y == y && view_m == m && view_d == d &&
        row_cbs[f] && next_s == last_next_slot && is_jamat == last_next_is_jamat &&
        is_tom == last_next_is_tom && is_fri == last_is_fri &&
        status_msg[0] == '\0' && (!had_status || main_status_lbl)) {
        if (had_status && main_status_lbl) api->set_text(main_status_lbl, "");
        int checked = (done_mask & (1 << f)) != 0;
        api->set_text(row_cbs[f], checked ? ICO_CHECK : "");
        api->set_button_style(row_cbs[f], checked ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
        if (checked) api->set_font_size(row_cbs[f], AVOCADO_FONT_ICON);
        return;
    }
    render();
}

static void on_set_clock_mode(void* ctx) {
    int m = (int)(intptr_t)ctx;
    if (m < -1 || m > 1) return;
    clock_mode = m;
    status_msg[0] = '\0';
    save_state();
    render();
}

static void on_set_ifb(void* ctx) {
    ifb_margin = ((int)(intptr_t)ctx) ? 1 : 0;
    status_msg[0] = '\0';
    save_state();
    render();
}

static void on_set_use_csv(void* ctx) {
    use_csv = ((int)(intptr_t)ctx) ? 1 : 0;
    int y, m, d, hr, mi, se;
    current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
    ensure_view_date(y, m, d);
    load_schedule(view_y, view_m, view_d, 1);
    set_status(use_csv ? "Using SD card timetable when available" : "Switched to built-in calculation");
    save_state();
    render();
}

static void on_reset_checkmarks(void* ctx) {
    (void)ctx;
    done_mask = 0;
    set_status("Reset today's prayer checkmarks");
    save_state();
    render();
}

static void finish_fetch_csv(int rc) {
    int tz = (dl_zila >= 0 && dl_zila < 64) ? dl_zila : zila_idx;
    const BdZila* z = &kBdZilas[tz];
    if (rc == -2) {
        set_status("Enable Wi-Fi (Full Mode) to fetch CSV");
    } else if (rc < 0) {
        set_status("CSV download failed (offline or invalid)");
    } else {
        if (tz == zila_idx) {
            use_csv = 1;
            int y, m, d, hr, mi, se;
            current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
            ensure_view_date(y, m, d);
            load_schedule(view_y, view_m, view_d, 1);
            save_state();
        }
        if (tz != zila_idx || data_src == SRC_SD_CSV) {
            char* sp = put_str(status_msg, status_msg + sizeof(status_msg), "Saved ");
            sp = put_str(sp, status_msg + sizeof(status_msg), z->name);
            sp = put_str(sp, status_msg + sizeof(status_msg), " CSV to SD card");
            *sp = '\0';
        } else {
            set_status("Downloaded file had no matching rows");
        }
    }
    render();
}

static void on_minute_tick(void* ctx);

static void on_fetch_csv(void* ctx) {
    (void)ctx;
    if (!has_ext3 || !api->download_sd_file) {
        set_status("Update OS for Wi-Fi CSV download");
        render();
        return;
    }
    if (dl_pending) {
        set_status("Download in progress...");
        render();
        return;
    }
    dl_zila = zila_idx;
    const BdZila* z = &kBdZilas[dl_zila];
    char url[160];
    char* up = put_str(url, url + sizeof(url),
                       "https://raw.githubusercontent.com/fiamanillah/avocado-os/main/plugins/prayer/data/");
    up = put_str(up, url + sizeof(url), z->slug);
    up = put_str(up, url + sizeof(url), ".csv");
    *up = '\0';

    char rel[64];
    char* rp = put_str(rel, rel + sizeof(rel), "data/");
    rp = put_str(rp, rel + sizeof(rel), z->slug);
    rp = put_str(rp, rel + sizeof(rel), ".csv");
    *rp = '\0';

    int rc = api->download_sd_file(api->host, url, rel);
    if (rc == 0) {
        dl_pending = 1;
        set_status("Downloading timetable...");
        if (api->set_tick_cb) api->set_tick_cb(api->host, on_minute_tick, NULL, 250);
        render();
        return;
    }
    finish_fetch_csv(rc);
}

static void on_minute_tick(void* ctx) {
    (void)ctx;
    if (jamat_dirty > 0) {
        if (--jamat_dirty == 0) {
            save_state();
            if (!dl_pending && has_ext3 && api->set_tick_cb) {
                api->set_tick_cb(api->host, on_minute_tick, NULL, 60000);
            }
        }
        if (view_mode == VIEW_JAMAT && !dl_pending) return;
    }
    if (dl_pending && has_ext3 && api->download_sd_file) {
        int rc = api->download_sd_file(api->host, NULL, NULL);
        if (rc == 0) return;
        dl_pending = 0;
        if (api->set_tick_cb) api->set_tick_cb(api->host, on_minute_tick, NULL, 60000);
        if (rc != -4) {
            finish_fetch_csv(rc);
            return;
        }
    }
    if (view_mode != VIEW_MAIN) return;
    int y, m, d, hr, mi, se;
    int date_ok = current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
    int ymd = y * 10000 + m * 100 + d;
    if (date_ok && ymd != done_date) {
        if (view_y * 10000 + view_m * 100 + view_d == done_date) {
            view_y = y; view_m = m; view_d = d;
        }
        done_date = ymd;
        done_mask = 0;
        save_state();
        render();
        return;
    }
    ensure_view_date(y, m, d);
    if (view_y != y || view_m != m || view_d != d) return;
    int now_min = hr * 60 + mi;
    if (now_min == last_min_of_day) return;
    last_min_of_day = now_min;

    int is_fri = pr_is_friday(y, m, d);
    int next_s = 0, rem = 0, is_jamat = 0, is_tom = 0;
    pr_compute_next_event_ex(now_min, today_mins, tomorrow_fajr, jamat_offs, done_mask, is_fri,
                             &next_s, &rem, &is_jamat, &is_tom);
    if (next_s != last_next_slot || is_jamat != last_next_is_jamat ||
        is_tom != last_next_is_tom || is_fri != last_is_fri || !hero_cd_lbl) {
        render();
        return;
    }
    char cd[48];
    fmt_hero_sub(cd, sizeof(cd), rem, next_s, is_jamat, is_tom, is_fri, effective_24h());
    api->set_text(hero_cd_lbl, cd);
}

/* ---- Minimal UI helpers ------------------------------------------------ */

/* Thin horizontal rule used instead of boxed cards. */
static void hrule(int x, int y, int w) {
    void* l = api->label(api->root, x, y, w, 1, "");
    api->set_border(l, 0, 1);
}

#define RAD_SM 6
#define RAD_MD 10

/* Soft-cornered frame (e-ink friendly: crisp 2px line, gentle corners). */
static void card(int x, int y, int w, int h, int bw) {
    void* l = api->label(api->root, x, y, w, h, "");
    api->set_border(l, RAD_MD, bw);
}

/* Vertically & horizontally centered borderless icon cell. */
static void* vicon(int x, int y, int w, int h, const char* ico, int font) {
    void* b = api->button(api->root, x, y, w, h, ico, NULL, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(b, 0, 0);
    api->set_font_size(b, font);
    return b;
}

/* Vertically centered borderless text cell (inherits p_button LV_ALIGN_*_MID). */
static void* vtext(int x, int y, int w, int h, const char* txt, int font, int align) {
    void* b = api->button(api->root, x, y, w, h, txt, NULL, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(b, 0, 0);
    api->set_font_size(b, font);
    api->set_align(b, align);
    return b;
}

/* Small uppercase section caption. */
static void caption(int x, int y, int w, const char* txt) {
    void* l = api->label(api->root, x, y, w, 24, txt);
    api->set_font_size(l, AVOCADO_FONT_XS);
}

/* Borderless, text-only button (used for secondary actions). */
static void* flat_button(int x, int y, int w, int h, const char* txt,
                         void (*cb)(void*), void* ctx, int font, int align) {
    void* b = api->button(api->root, x, y, w, h, txt, cb, ctx, AVOCADO_BTN_NORMAL);
    api->set_border(b, RAD_SM, 0);
    api->set_font_size(b, font);
    api->set_align(b, align);
    return b;
}

/* Rounded pill used for segmented choices; selected = filled. */
static void* pill_button(int x, int y, int w, int h, const char* txt,
                         void (*cb)(void*), void* ctx, int selected, int font) {
    void* b = api->button(api->root, x, y, w, h, txt, cb, ctx,
                          selected ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
    api->set_border(b, RAD_SM, 2);
    api->set_font_size(b, font);
    return b;
}

/* Shared sub-screen header: flat back link + title + rule. Returns content top. */
static int sub_header(int w, int compact, const char* title, void (*back_cb)(void*)) {
    flat_button(0, compact ? 4 : 6, 112, compact ? 38 : 44, "< Back",
                back_cb, NULL, AVOCADO_FONT_SM, AVOCADO_ALIGN_LEFT);
    void* t = api->label(api->root, 0, compact ? 10 : 14, w, 32, title);
    api->set_align(t, AVOCADO_ALIGN_CENTER);
    api->set_font_size(t, AVOCADO_FONT_MD);
    void* r = api->label(api->root, 12, compact ? 48 : 58, w - 24, 2, "");
    api->set_border(r, 0, 1);
    return compact ? 60 : 74;
}

static void render_picker(int w, int h) {
    const int compact = (h < 700) ? 1 : 0;
    const int pad = 12;
    int cy = sub_header(w, compact, "Select Zila (64 Districts)", on_back_main);

    /* Division: 4x2 segmented buttons */
    caption(pad, cy, w - 2 * pad, "DIVISION");
    cy += compact ? 24 : 28;
    const int dgap = 8;
    const int dw = (w - 2 * pad - 3 * dgap) / 4;
    const int dh = compact ? 34 : 44;
    for (int di = 0; di < 8; ++di) {
        int col = di % 4;
        int row = di / 4;
        pill_button(pad + col * (dw + dgap), cy + row * (dh + dgap), dw, dh,
                    kBdDivisions[di], on_select_div, (void*)(intptr_t)di,
                    di == picker_div, AVOCADO_FONT_XS);
    }
    cy += 2 * dh + dgap + (compact ? 10 : 20);

    /* Districts: responsive grid sized to fit all districts on screen */
    caption(pad, cy, w - 2 * pad, "DISTRICT");
    cy += compact ? 24 : 28;
    int div_cnt = 0;
    for (int i = 0; i < 64; ++i) {
        if (kBdZilas[i].div == picker_div) ++div_cnt;
    }
    const int cols = (w > h && div_cnt > 8) ? 3 : 2;
    const int rows = (div_cnt + cols - 1) / cols;
    const int zgap = 10;
    const int zw = (w - 2 * pad - (cols - 1) * zgap) / cols;
    const int avail_h = h - 42 - cy;
    const int gap_y = compact ? 4 : 8;
    int rowstep = (rows > 0) ? (avail_h / rows) : 54;
    int zh = rowstep - gap_y;
    if (zh > (compact ? 42 : 54)) zh = compact ? 42 : 54;
    if (zh < 28) zh = 28;
    rowstep = zh + gap_y;

    int pos = 0;
    for (int i = 0; i < 64; ++i) {
        if (kBdZilas[i].div != picker_div) continue;
        int col = pos % cols;
        int row = pos / cols;
        int ry = cy + row * rowstep;
        if (ry + zh <= h - 38) {
            const int sel = (i == zila_idx);
            void* zb = api->button(api->root, pad + col * (zw + zgap), ry, zw, zh,
                                   kBdZilas[i].name, on_select_zila, (void*)(intptr_t)i,
                                   sel ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
            api->set_border(zb, RAD_SM, sel ? 2 : 0);
            const size_t nlen = str_len(kBdZilas[i].name);
            int fsz = (compact || zh < 40) ? AVOCADO_FONT_XS
                                           : (nlen >= 13 ? AVOCADO_FONT_SM : AVOCADO_FONT_MD);
            api->set_font_size(zb, fsz);
            api->set_align(zb, AVOCADO_ALIGN_LEFT);
        }
        ++pos;
    }
    for (int r = 1; r < rows; ++r) {
        int ly = cy + r * rowstep - gap_y / 2 - 1;
        if (ly < h - 40) hrule(pad + 12, ly, w - 2 * pad - 24);
    }

    const BdZila* cur = &kBdZilas[zila_idx];
    char foot[72];
    char* fp = put_str(foot, foot + sizeof(foot), "Current: ");
    fp = put_str(fp, foot + sizeof(foot), cur->name);
    fp = put_str(fp, foot + sizeof(foot), "  \xC2\xB7  ");
    fp = put_coord_e4(fp, foot + sizeof(foot), cur->lat_e4);
    fp = put_str(fp, foot + sizeof(foot), "N, ");
    fp = put_coord_e4(fp, foot + sizeof(foot), cur->lon_e4);
    fp = put_str(fp, foot + sizeof(foot), "E");
    *fp = '\0';
    void* fl = api->label(api->root, 8, h - 32, w - 16, 24, foot);
    api->set_align(fl, AVOCADO_ALIGN_CENTER);
    api->set_font_size(fl, AVOCADO_FONT_XS);
}

static void render_options(int w, int h) {
    const int compact = (h < 700) ? 1 : 0;
    const int pad = 12;
    const int gap = 8;
    const int bh = compact ? 36 : 46;
    const int cap_h = compact ? 22 : 28;
    const int sec_gap = compact ? 10 : 20;
    int cy = sub_header(w, compact, "Settings", on_back_main);

    /* Section 1: Location & Timetable */
    caption(pad, cy, w - 2 * pad, "LOCATION & TIMETABLE");
    cy += cap_h;
    const BdZila* z = &kBdZilas[zila_idx];
    char zl[64];
    char* zp = put_str(zl, zl + sizeof(zl), z->name);
    zp = put_str(zp, zl + sizeof(zl), ", ");
    zp = put_str(zp, zl + sizeof(zl), kBdDivisions[z->div]);
    zp = put_str(zp, zl + sizeof(zl), " Division");
    *zp = '\0';
    void* zb = api->button(api->root, pad, cy, w - 2 * pad, bh, zl, on_open_picker, NULL,
                           AVOCADO_BTN_NORMAL);
    api->set_border(zb, RAD_SM, 2);
    api->set_font_size(zb, AVOCADO_FONT_SM);
    api->set_align(zb, AVOCADO_ALIGN_LEFT);
    void* chev = api->label(api->root, w - pad - 44, cy + (bh - 30) / 2, 32, 30, ICO_CHEVRON);
    api->set_align(chev, AVOCADO_ALIGN_CENTER);
    api->set_font_size(chev, AVOCADO_FONT_ICON);
    cy += bh + (compact ? 6 : 10);

    const char* src_txt = (data_src == SRC_SD_CSV)
        ? "Source: Downloaded district CSV (SD card)"
        : (data_src == SRC_ROOT_CSV ? "Source: Custom prayer_bd.csv (SD card)"
                                    : "Source: Built-in solar calculation");
    void* src = api->label(api->root, pad, cy, w - 2 * pad, 24, src_txt);
    api->set_font_size(src, AVOCADO_FONT_XS);
    cy += compact ? 24 : 28;

    char dlbl[48];
    char* dp = put_str(dlbl, dlbl + sizeof(dlbl),
                       (data_src == SRC_SD_CSV) ? "Update " : "Download ");
    dp = put_str(dp, dlbl + sizeof(dlbl), z->name);
    dp = put_str(dp, dlbl + sizeof(dlbl), " timetable");
    *dp = '\0';
    const int bw2 = (w - 2 * pad - gap) / 2;
    if (data_src != SRC_CALC || !use_csv) {
        pill_button(pad, cy, bw2, bh, dlbl, on_fetch_csv, NULL, 0, AVOCADO_FONT_XS);
        if (data_src != SRC_CALC) {
            pill_button(pad + bw2 + gap, cy, bw2, bh, "Use built-in math",
                        on_set_use_csv, (void*)(intptr_t)0, 0, AVOCADO_FONT_XS);
        } else {
            pill_button(pad + bw2 + gap, cy, bw2, bh, "Use SD card CSV",
                        on_set_use_csv, (void*)(intptr_t)1, 0, AVOCADO_FONT_XS);
        }
    } else {
        pill_button(pad, cy, w - 2 * pad, bh, dlbl, on_fetch_csv, NULL, 0, AVOCADO_FONT_SM);
    }
    cy += bh + sec_gap;

    /* Section 2: Display & Calculation */
    caption(pad, cy, w - 2 * pad, "TIME FORMAT");
    cy += cap_h;
    const int bw3 = (w - 2 * pad - 2 * gap) / 3;
    const int sys24 = (has_ext3 && api->get_clock_24h) ? (api->get_clock_24h(api->host) ? 1 : 0) : 0;
    const int modes[3] = {-1, 0, 1};
    const char* mlabels[3] = {sys24 ? "Auto (24h)" : "Auto (12h)", "12-hour", "24-hour"};
    for (int i = 0; i < 3; ++i) {
        pill_button(pad + i * (bw3 + gap), cy, bw3, bh, mlabels[i], on_set_clock_mode,
                    (void*)(intptr_t)modes[i], clock_mode == modes[i], AVOCADO_FONT_XS);
    }
    cy += bh + (compact ? 8 : 14);

    caption(pad, cy, w - 2 * pad, "CALCULATION (HANAFI)");
    cy += cap_h;
    const int calc_active = (data_src == SRC_CALC);
    pill_button(pad, cy, bw2, bh, "With safety margin", on_set_ifb, (void*)(intptr_t)1,
                calc_active && ifb_margin, AVOCADO_FONT_XS);
    pill_button(pad + bw2 + gap, cy, bw2, bh, "Astronomical only", on_set_ifb, (void*)(intptr_t)0,
                calc_active && !ifb_margin, AVOCADO_FONT_XS);
    cy += bh + 4;
    const char* calc_hint = !calc_active
        ? "Overridden by SD card CSV (switch to built-in above to change)"
        : (ifb_margin ? "Islamic Foundation BD: +2 / +1 / +2 min added"
                      : "Raw sun position, 18\xC2\xB0 Fajr & Isha");
    void* hint = api->label(api->root, pad, cy, w - 2 * pad, 24, calc_hint);
    api->set_font_size(hint, AVOCADO_FONT_XS);
    cy += 24 + (compact ? 8 : 12);

    /* Jamat offsets button */
    char jline[72];
    char* jp = put_str(jline, jline + sizeof(jline), "Jamat offsets: +");
    for (int i = 0; i < 6; ++i) {
        if (i > 0) jp = put_str(jp, jline + sizeof(jline), "/");
        jp = put_int(jp, jline + sizeof(jline), jamat_offs[i]);
    }
    jp = put_str(jp, jline + sizeof(jline), "m (incl. Jumu'ah)");
    *jp = '\0';
    void* jb = api->button(api->root, pad, cy, w - 2 * pad, bh, jline, on_open_jamat, NULL,
                           AVOCADO_BTN_NORMAL);
    api->set_border(jb, RAD_SM, 2);
    api->set_font_size(jb, AVOCADO_FONT_XS);
    api->set_align(jb, AVOCADO_ALIGN_LEFT);
    void* jchev = api->label(api->root, w - pad - 44, cy + (bh - 30) / 2, 32, 30, ICO_CHEVRON);
    api->set_align(jchev, AVOCADO_ALIGN_CENTER);
    api->set_font_size(jchev, AVOCADO_FONT_ICON);
    cy += bh + sec_gap;

    /* Section 3: Today's Tracking */
    caption(pad, cy, w - 2 * pad, "TODAY'S CHECKMARKS");
    cy += cap_h;
    pill_button(pad, cy, w - 2 * pad, bh, "Clear today's checkmarks", on_reset_checkmarks, NULL, 0,
                AVOCADO_FONT_SM);

    if (status_msg[0]) {
        void* sl = api->label(api->root, 12, h - 32, w - 24, 24, status_msg);
        api->set_align(sl, AVOCADO_ALIGN_CENTER);
        api->set_font_size(sl, AVOCADO_FONT_XS);
    }
}

static void render_jamat(int w, int h) {
    const int compact = (h < 700) ? 1 : 0;
    const int pad = 12;
    const int bh = compact ? 36 : 44;
    int cy = sub_header(w, compact, "Jamat Offsets", on_open_options);

    int y, m, d, hr, mi, se;
    current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
    load_schedule(y, m, d, 0);

    caption(pad, cy, w - 2 * pad, "MINUTES ADDED AFTER ADHAN");
    cy += compact ? 22 : 28;

    static const char* const kJamatNames[6] = {
        "Fajr", "Dhuhr", "Asr", "Maghrib", "Isha", "Jumu'ah (Fri)"
    };
    const int rh = compact ? 50 : 70;
    const int gap = compact ? 6 : 8;
    const int step_w = (w >= 500) ? 50 : 40;
    const int val_w = (w >= 500) ? 68 : 54;
    const int ctrl_w = step_w * 4 + val_w + 16;

    for (int ji = 0; ji < 6; ++ji) {
        int ry = cy + ji * (rh + gap);
        card(pad, ry, w - 2 * pad, rh, 2);

        const int left_x = pad + 12;
        const int left_w = w - 2 * pad - ctrl_w - 24;
        void* nl = api->label(api->root, left_x, ry + (compact ? 4 : 8), left_w, 26, kJamatNames[ji]);
        api->set_font_size(nl, (compact || ji == 1 || ji == 5) ? AVOCADO_FONT_SM : AVOCADO_FONT_MD);

        char pv[36], vbuf[12];
        fmt_jamat_row_texts(ji, pv, sizeof(pv), vbuf, sizeof(vbuf));
        void* pl = api->label(api->root, left_x, ry + (compact ? 26 : 38), left_w, 22, pv);
        api->set_font_size(pl, AVOCADO_FONT_XS);
        jamat_prev_lbls[ji] = pl;

        int bx = w - pad - 10 - ctrl_w;
        int by = ry + (rh - bh) / 2;
        const int deltas[4] = {-5, -1, 1, 5};
        const char* dlbls[4] = {"-5", "-1", "+1", "+5"};
        for (int b = 0; b < 2; ++b) {
            int code = (ji << 8) | (deltas[b] & 0xFF);
            pill_button(bx, by, step_w, bh, dlbls[b], on_adj_jamat, (void*)(intptr_t)code,
                        0, AVOCADO_FONT_XS);
            bx += step_w + 4;
        }
        void* vl = api->label(api->root, bx, ry + (rh - 26) / 2, val_w, 26, vbuf);
        api->set_align(vl, AVOCADO_ALIGN_CENTER);
        api->set_font_size(vl, AVOCADO_FONT_SM);
        jamat_val_lbls[ji] = vl;
        bx += val_w + 4;
        for (int b = 2; b < 4; ++b) {
            int code = (ji << 8) | (deltas[b] & 0xFF);
            pill_button(bx, by, step_w, bh, dlbls[b], on_adj_jamat, (void*)(intptr_t)code,
                        0, AVOCADO_FONT_XS);
            bx += step_w + 4;
        }
    }

    int rst_y = cy + 6 * (rh + gap) + (compact ? 2 : 10);
    if (rst_y + bh <= h - 34) {
        pill_button(pad, rst_y, w - 2 * pad, bh, "Reset defaults (20/30/15/5/30/60m)",
                    on_reset_jamat, NULL, 0, AVOCADO_FONT_XS);
    }
    if (status_msg[0]) {
        void* sl = api->label(api->root, 12, h - 32, w - 24, 24, status_msg);
        api->set_align(sl, AVOCADO_ALIGN_CENTER);
        api->set_font_size(sl, AVOCADO_FONT_XS);
    }
}

static void render_calendar(int w, int h) {
    const int compact = (h < 700) ? 1 : 0;
    const int pad = 12;
    const int top_bar_h = compact ? 46 : 56;
    flat_button(0, 4, 112, top_bar_h - 6, "< Back",
                on_back_main, NULL, AVOCADO_FONT_SM, AVOCADO_ALIGN_LEFT);
    vtext(112, 4, w - 224, top_bar_h - 6, "Calendar", AVOCADO_FONT_MD, AVOCADO_ALIGN_CENTER);
    pill_button(w - pad - 82, (top_bar_h - (compact ? 32 : 36)) / 2, 82, compact ? 32 : 36,
                "Today", on_jump_today, NULL, 0, AVOCADO_FONT_XS);
    hrule(pad, top_bar_h, w - 2 * pad);
    int cy = top_bar_h + (compact ? 8 : 14);

    int rtc_y, rtc_m, rtc_d, hr, mi, se;
    int date_ok = current_ymd_hms(&rtc_y, &rtc_m, &rtc_d, &hr, &mi, &se);
    ensure_view_date(rtc_y, rtc_m, rtc_d);
    if (cal_y <= 0 || cal_m < 1 || cal_m > 12) {
        cal_y = view_y;
        cal_m = view_m;
    }

    /* Month / Year navigation bar */
    const int nav_h = compact ? 38 : 46;
    const int nb_w = compact ? 44 : 50;
    const int gap = 6;
    pill_button(pad, cy, nb_w, nav_h, "-1Y", on_cal_shift, (void*)(intptr_t)-12, 0, AVOCADO_FONT_XS);
    pill_button(pad + nb_w + gap, cy, nb_w, nav_h, ICO_CHEV_L, on_cal_shift, (void*)(intptr_t)-1, 0, AVOCADO_FONT_ICON);
    pill_button(w - pad - 2 * nb_w - gap, cy, nb_w, nav_h, ICO_CHEV_R, on_cal_shift, (void*)(intptr_t)1, 0, AVOCADO_FONT_ICON);
    pill_button(w - pad - nb_w, cy, nb_w, nav_h, "+1Y", on_cal_shift, (void*)(intptr_t)12, 0, AVOCADO_FONT_XS);

    char mtitle[36];
    char* mp = put_str(mtitle, mtitle + sizeof(mtitle), kFullMonths[cal_m - 1]);
    mp = put_str(mp, mtitle + sizeof(mtitle), " ");
    mp = put_int(mp, mtitle + sizeof(mtitle), cal_y);
    *mp = '\0';
    const int tx = pad + 2 * (nb_w + gap);
    const int tw = w - 2 * pad - 4 * (nb_w + gap);
    vtext(tx, cy, tw, nav_h, mtitle, compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD, AVOCADO_ALIGN_CENTER);
    cy += nav_h + (compact ? 4 : 8);

    /* Hijri month span for visible Gregorian month */
    const int dim = pr_days_in_month(cal_y, cal_m);
    int hy1, hm1, hd1, hy2, hm2, hd2;
    gregorian_to_hijri(cal_y, cal_m, 1, &hy1, &hm1, &hd1);
    gregorian_to_hijri(cal_y, cal_m, dim, &hy2, &hm2, &hd2);
    if (hm1 < 1 || hm1 > 12) hm1 = 1;
    if (hm2 < 1 || hm2 > 12) hm2 = 1;
    char hline[48];
    char* hp = put_str(hline, hline + sizeof(hline), kHijriMonths[hm1 - 1]);
    if (hm2 != hm1) {
        hp = put_str(hp, hline + sizeof(hline), " \xE2\x80\x93 ");
        hp = put_str(hp, hline + sizeof(hline), kHijriMonths[hm2 - 1]);
    }
    hp = put_str(hp, hline + sizeof(hline), " ");
    hp = put_int(hp, hline + sizeof(hline), hy2);
    *hp = '\0';
    vtext(pad, cy, w - 2 * pad, 24, hline, AVOCADO_FONT_XS, AVOCADO_ALIGN_CENTER);
    cy += compact ? 26 : 34;

    /* 7-column calendar card */
    const int sum_h = compact ? 72 : 112;
    const int foot_gap = compact ? 8 : 14;
    const int grid_h_avail = h - cy - sum_h - foot_gap - 14;
    const int wh = compact ? 28 : 36;
    int cell_h = (grid_h_avail - wh - 16) / 6;
    if (cell_h < 32) cell_h = 32;
    if (cell_h > (compact ? 38 : 68)) cell_h = compact ? 38 : 68;
    const int box_h = wh + cell_h * 6 + 12;
    card(pad, cy, w - 2 * pad, box_h, 2);

    const int inner_x = pad + 8;
    const int inner_w = w - 2 * pad - 16;
    const int cgap = 4;
    const int cell_w = (inner_w - 6 * cgap) / 7;
    const int grid_x0 = inner_x + (inner_w - (7 * cell_w + 6 * cgap)) / 2;

    for (int c = 0; c < 7; ++c) {
        vtext(grid_x0 + c * (cell_w + cgap), cy + 5, cell_w, wh - 6,
              kWeekDays[c], AVOCADO_FONT_XS, AVOCADO_ALIGN_CENTER);
    }
    hrule(pad + 2, cy + wh, w - 2 * pad - 4);

    const int first_dow = pr_day_of_week(cal_y, cal_m, 1);
    const int cells_y0 = cy + wh + 5;
    for (int day = 1; day <= dim; ++day) {
        const int idx = first_dow + (day - 1);
        const int row = idx / 7;
        const int col = idx % 7;
        const int cx = grid_x0 + col * (cell_w + cgap);
        const int rcy = cells_y0 + row * cell_h + 2;
        const int is_sel = (cal_y == view_y && cal_m == view_m && day == view_d);
        const int is_tod = (date_ok && cal_y == rtc_y && cal_m == rtc_m && day == rtc_d);
        char dbuf[8];
        *put_int(dbuf, dbuf + sizeof(dbuf), day) = '\0';
        void* db = api->button(api->root, cx, rcy, cell_w, cell_h - 4, dbuf,
                               on_cal_pick_day, (void*)(intptr_t)day,
                               is_sel ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
        api->set_border(db, RAD_SM, (is_sel || is_tod) ? 2 : 0);
        api->set_font_size(db, compact ? AVOCADO_FONT_XS : AVOCADO_FONT_SM);
    }

    /* Selected date quick summary footer (clean 2x2 grid — never truncates) */
    const int sum_y = cy + box_h + foot_gap;
    card(pad, sum_y, w - 2 * pad, sum_h, 2);
    load_schedule(view_y, view_m, view_d, 0);
    int use_24h = effective_24h();
    char dline[64], sr_t[16], ss_t[16], fh_t[16], mg_t[16];
    char b1[32], b2[32], b3[32], b4[32];
    fmt_date_hijri(view_y, view_m, view_d, dline, sizeof(dline));
    const int sunset_min = pr_sunset_min(today_mins, data_src != SRC_CALC || ifb_margin);
    fmt_time_str(sr_t, sizeof(sr_t), today_mins[1], use_24h);
    fmt_time_str(ss_t, sizeof(ss_t), sunset_min, use_24h);
    fmt_time_str(fh_t, sizeof(fh_t), today_mins[0], use_24h);
    fmt_time_str(mg_t, sizeof(mg_t), today_mins[4], use_24h);

    char* p = put_str(b1, b1 + sizeof(b1), "Sunrise  "); *put_str(p, b1 + sizeof(b1), sr_t) = '\0';
    p = put_str(b2, b2 + sizeof(b2), "Sunset  "); *put_str(p, b2 + sizeof(b2), ss_t) = '\0';
    p = put_str(b3, b3 + sizeof(b3), "Sehri  "); *put_str(p, b3 + sizeof(b3), fh_t) = '\0';
    p = put_str(b4, b4 + sizeof(b4), "Iftar  "); *put_str(p, b4 + sizeof(b4), mg_t) = '\0';

    const int hdr_rh = compact ? 22 : 34;
    const int sub_rh = compact ? 20 : 28;
    const int col_half = (w - 2 * pad - 28) / 2;
    vtext(pad + 10, sum_y + 4, w - 2 * pad - 20, hdr_rh, dline, AVOCADO_FONT_XS, AVOCADO_ALIGN_CENTER);
    hrule(pad + 14, sum_y + 4 + hdr_rh, w - 2 * pad - 28);
    const int sr1_y = sum_y + (compact ? 28 : 44);
    const int sr2_y = sr1_y + sub_rh;
    vtext(pad + 10, sr1_y, col_half, sub_rh, b1, AVOCADO_FONT_XS, AVOCADO_ALIGN_LEFT);
    vtext(w - pad - 10 - col_half, sr1_y, col_half, sub_rh, b2, AVOCADO_FONT_XS, AVOCADO_ALIGN_RIGHT);
    vtext(pad + 10, sr2_y, col_half, sub_rh, b3, AVOCADO_FONT_XS, AVOCADO_ALIGN_LEFT);
    vtext(w - pad - 10 - col_half, sr2_y, col_half, sub_rh, b4, AVOCADO_FONT_XS, AVOCADO_ALIGN_RIGHT);
}

static void render(void) {
    api->clear(api->root);
    hero_title_lbl = NULL;
    hero_cd_lbl = NULL;
    main_status_lbl = NULL;
    for (int i = 0; i < 6; ++i) {
        row_cbs[i] = NULL;
        jamat_val_lbls[i] = NULL;
        jamat_prev_lbls[i] = NULL;
    }

    const int w = api->width;
    const int h = api->height;
    if (view_mode == VIEW_PICKER) {
        render_picker(w, h);
        return;
    }
    if (view_mode == VIEW_OPTIONS) {
        render_options(w, h);
        return;
    }
    if (view_mode == VIEW_JAMAT) {
        render_jamat(w, h);
        return;
    }
    if (view_mode == VIEW_CALENDAR) {
        render_calendar(w, h);
        return;
    }

    int rtc_y, rtc_m, rtc_d, hr, mi, se;
    int date_ok = current_ymd_hms(&rtc_y, &rtc_m, &rtc_d, &hr, &mi, &se);
    int ymd = rtc_y * 10000 + rtc_m * 100 + rtc_d;
    if (date_ok && ymd != done_date) {
        if (view_y * 10000 + view_m * 100 + view_d == done_date) {
            view_y = rtc_y;
            view_m = rtc_m;
            view_d = rtc_d;
        }
        done_date = ymd;
        done_mask = 0;
        save_state();
    }
    ensure_view_date(rtc_y, rtc_m, rtc_d);
    const int is_today = (view_y == rtc_y && view_m == rtc_m && view_d == rtc_d);
    load_schedule(view_y, view_m, view_d, 0);

    int use_24h = effective_24h();
    int now_min = hr * 60 + mi;
    last_min_of_day = now_min;
    int dow = pr_day_of_week(view_y, view_m, view_d);
    int is_fri = (dow == 5) ? 1 : 0;
    last_is_fri = is_fri;
    int next_s = 0, rem = 0, is_jamat = 0, is_tom = 0;
    if (is_today) {
        pr_compute_next_event_ex(now_min, today_mins, tomorrow_fajr, jamat_offs, done_mask, is_fri,
                                 &next_s, &rem, &is_jamat, &is_tom);
    }
    last_next_slot = next_s;
    last_next_is_jamat = is_jamat;
    last_next_is_tom = is_tom;

    const BdZila* z = &kBdZilas[zila_idx];
    const int compact = (h < 700) ? 1 : 0;
    const int pad = 12;

    /* 1. Two-tier Header:
       Row 1: District name (left) + Calendar & Settings buttons (right)
       Row 2: Full-width Date Nav [<] Date/Hijri [>] [Today] */
    const int row1_y = compact ? 4 : 6;
    const int act_sz = compact ? 36 : 44;
    const int act_gap = compact ? 6 : 8;
    const int act_tot = act_sz * 2 + act_gap;
    const int left_w = w - 2 * pad - act_tot - 8;

    void* zb = api->button(api->root, 0, row1_y, left_w, act_sz, z->name,
                           on_open_picker, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(zb, RAD_SM, 0);
    api->set_font_size(zb, compact ? AVOCADO_FONT_MD : AVOCADO_FONT_LG);
    api->set_align(zb, AVOCADO_ALIGN_LEFT);

    void* cb_cal = api->button(api->root, w - pad - act_tot, row1_y, act_sz, act_sz, ICO_CALENDAR,
                               on_open_calendar, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(cb_cal, RAD_SM, 2);
    api->set_font_size(cb_cal, AVOCADO_FONT_ICON);

    void* gb = api->button(api->root, w - pad - act_sz, row1_y, act_sz, act_sz, ICO_SETTINGS,
                           on_open_options, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(gb, RAD_SM, 2);
    api->set_font_size(gb, AVOCADO_FONT_ICON);

    const int drow_y = row1_y + act_sz + (compact ? 4 : 8);
    const int drow_h = compact ? 30 : 34;
    const int arrow_w = compact ? 32 : 36;
    const int tod_w = is_today ? 0 : (compact ? 68 : 76);
    const int tod_gap = is_today ? 0 : 6;
    const int date_x = pad + arrow_w + 4;
    const int date_w = w - 2 * pad - (arrow_w * 2 + 8) - tod_w - tod_gap;

    void* pb = api->button(api->root, pad, drow_y, arrow_w, drow_h, ICO_CHEV_L,
                           on_prev_day, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(pb, RAD_SM, 1);
    api->set_font_size(pb, AVOCADO_FONT_ICON);

    char dline[64];
    fmt_date_hijri(view_y, view_m, view_d, dline, sizeof(dline));
    void* dlbl = api->button(api->root, date_x, drow_y, date_w, drow_h, dline,
                             on_open_calendar, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(dlbl, RAD_SM, 0);
    api->set_font_size(dlbl, AVOCADO_FONT_XS);

    void* nxb = api->button(api->root, date_x + date_w + 4, drow_y, arrow_w, drow_h, ICO_CHEV_R,
                            on_next_day, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(nxb, RAD_SM, 1);
    api->set_font_size(nxb, AVOCADO_FONT_ICON);

    if (!is_today) {
        pill_button(w - pad - tod_w, drow_y, tod_w, drow_h,
                    "Today", on_jump_today, NULL, 1, AVOCADO_FONT_XS);
    }

    const int top_h = drow_y + drow_h + (compact ? 2 : 4);

    /* 2. Hero Info Card: Next Prayer + time on top; Sehri & Iftar aligned below right time (no icons) */
    const int hero_y = top_h + (compact ? 4 : 6);
    const int hero_h = compact ? 98 : 124;
    card(pad, hero_y, w - 2 * pad, hero_h, 2);
    const int ix = pad + 18;
    const int rx_edge = w - pad - 18;
    const int sr_box_w = compact ? 148 : 164;
    const int sr_x = rx_edge - sr_box_w;

    const int title_h = compact ? 36 : 48;
    const int title_y = hero_y + (compact ? 6 : 10);
    const int r1_y = title_y + title_h + (compact ? 2 : 4);
    const int row_h_s = compact ? 22 : 24;
    const int r2_y = r1_y + row_h_s;

    char sr_t[16], ss_t[16], fh_t[16], mg_t[16];
    const int sunset_min = pr_sunset_min(today_mins, data_src != SRC_CALC || ifb_margin);
    const int sehri_min = (is_today && is_tom) ? tomorrow_fajr : today_mins[0];
    fmt_time_str(sr_t, sizeof(sr_t), today_mins[1], use_24h);
    fmt_time_str(ss_t, sizeof(ss_t), sunset_min, use_24h);
    fmt_time_str(fh_t, sizeof(fh_t), sehri_min, use_24h);
    fmt_time_str(mg_t, sizeof(mg_t), today_mins[4], use_24h);

    if (is_today) {
        const char* sname = pr_slot_name(next_s, is_fri);
        char tname[32];
        if (is_jamat) {
            char* tp = put_str(tname, tname + sizeof(tname), sname);
            tp = put_str(tp, tname + sizeof(tname), " Jamat");
            *tp = '\0';
        } else {
            *put_str(tname, tname + sizeof(tname), sname) = '\0';
        }
        hero_title_lbl = vtext(ix - 12, title_y, (sr_x - 4) - (ix - 12), title_h, tname,
                               compact ? AVOCADO_FONT_LG : AVOCADO_FONT_XL, AVOCADO_ALIGN_LEFT);

        int hero_min = is_tom ? tomorrow_fajr
                              : (is_jamat ? pr_jamat_min_ex(next_s, today_mins, jamat_offs, is_fri)
                                          : pr_adhan_min(next_s, today_mins));
        char nt_str[20];
        fmt_time_str(nt_str, sizeof(nt_str), hero_min, use_24h);
        vtext(sr_x - 24, title_y, sr_box_w + 36, title_h, nt_str,
              compact ? AVOCADO_FONT_LG : AVOCADO_FONT_XL, AVOCADO_ALIGN_RIGHT);

        char cd_str[56];
        if (has_ext3) {
            fmt_hero_sub(cd_str, sizeof(cd_str), rem, next_s, is_jamat, is_tom, is_fri, use_24h);
        } else {
            *put_str(cd_str, cd_str + sizeof(cd_str), "Live clock needs newer OS") = '\0';
        }
        hero_cd_lbl = vtext(ix - 12, r1_y, (sr_x - 4) - (ix - 12), row_h_s * 2, cd_str,
                            compact ? AVOCADO_FONT_XS : AVOCADO_FONT_SM, AVOCADO_ALIGN_LEFT);
    } else {
        int hy, hm, hd;
        gregorian_to_hijri(view_y, view_m, view_d, &hy, &hm, &hd);
        if (hm < 1 || hm > 12) hm = 1;
        char sel_t[36], sel_sub[40];
        char* sp = put_str(sel_t, sel_t + sizeof(sel_t), kWeekDays[dow]);
        sp = put_str(sp, sel_t + sizeof(sel_t), ", ");
        sp = put_int(sp, sel_t + sizeof(sel_t), view_d);
        sp = put_str(sp, sel_t + sizeof(sel_t), " ");
        sp = put_str(sp, sel_t + sizeof(sel_t), kGregMonths[view_m - 1]);
        *sp = '\0';

        char* hp = put_int(sel_sub, sel_sub + sizeof(sel_sub), hd);
        hp = put_str(hp, sel_sub + sizeof(sel_sub), " ");
        hp = put_str(hp, sel_sub + sizeof(sel_sub), kHijriMonths[hm - 1]);
        hp = put_str(hp, sel_sub + sizeof(sel_sub), " ");
        hp = put_int(hp, sel_sub + sizeof(sel_sub), hy);
        *hp = '\0';

        vtext(ix - 12, title_y, (sr_x - 4) - (ix - 12), title_h, sel_t,
              compact ? AVOCADO_FONT_LG : AVOCADO_FONT_XL, AVOCADO_ALIGN_LEFT);
        vtext(sr_x - 24, title_y, sr_box_w + 36, title_h, is_fri ? "Jumu'ah" : "Schedule",
              compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD, AVOCADO_ALIGN_RIGHT);
        vtext(ix - 12, r1_y, (sr_x - 4) - (ix - 12), row_h_s * 2, sel_sub,
              compact ? AVOCADO_FONT_XS : AVOCADO_FONT_SM, AVOCADO_ALIGN_LEFT);
    }

    /* Sehri & Iftar aligned cleanly directly below the top-right hero time (no icons) */
    vtext(sr_x - 12, r1_y, 76, row_h_s, "Sehri", AVOCADO_FONT_XS, AVOCADO_ALIGN_LEFT);
    vtext(rx_edge - 96, r1_y, 108, row_h_s, fh_t, AVOCADO_FONT_XS, AVOCADO_ALIGN_RIGHT);

    vtext(sr_x - 12, r2_y, 76, row_h_s, "Iftar", AVOCADO_FONT_XS, AVOCADO_ALIGN_LEFT);
    vtext(rx_edge - 96, r2_y, 108, row_h_s, mg_t, AVOCADO_FONT_XS, AVOCADO_ALIGN_RIGHT);

    /* 3. Dedicated Solar Bar: Sunrise | Sunset with crisp subsetted sunrise/sunset icons */
    const int fast_y = hero_y + hero_h + (compact ? 6 : 10);
    const int fast_h = compact ? 42 : 54;
    const int f_iy = fast_y + 4;
    const int f_ih = fast_h - 8;
    const int sun_sz = compact ? 30 : 34;
    card(pad, fast_y, w - 2 * pad, fast_h, 2);
    void* fdiv = api->label(api->root, w / 2, fast_y + 8, 1, fast_h - 16, "");
    api->set_border(fdiv, 0, 1);

    vicon(pad + 14, fast_y + (fast_h - sun_sz) / 2, sun_sz, sun_sz, ICO_SUNRISE, AVOCADO_FONT_ICON);
    vtext(pad + 14 + sun_sz - 6, f_iy, 110, f_ih, "Sunrise",
          compact ? AVOCADO_FONT_XS : AVOCADO_FONT_SM, AVOCADO_ALIGN_LEFT);
    vtext((w / 2) - 134, f_iy, 130, f_ih, sr_t,
          compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD, AVOCADO_ALIGN_RIGHT);

    vicon((w / 2) + 14, fast_y + (fast_h - sun_sz) / 2, sun_sz, sun_sz, ICO_SUNSET, AVOCADO_FONT_ICON);
    vtext((w / 2) + 14 + sun_sz - 6, f_iy, 110, f_ih, "Sunset",
          compact ? AVOCADO_FONT_XS : AVOCADO_FONT_SM, AVOCADO_ALIGN_LEFT);
    vtext(rx_edge - 118, f_iy, 130, f_ih, ss_t,
          compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD, AVOCADO_ALIGN_RIGHT);

    /* 4. Timetable Card: PRAYER / ADHAN / JAMAT header + 5 rows (or 6 incl. Jumu'ah on Friday) */
    const int col_w = (w >= 500) ? 136 : 108;
    const int jamat_x = w - pad - 14 - col_w;
    const int adhan_x = jamat_x - 8 - col_w;
    const int tbl_y = fast_y + fast_h + (compact ? 6 : 10);
    const int th_h = compact ? 28 : 38;
    const int foot_h = compact ? 26 : 34;

    static const int kWeekSlots[5] = {0, 2, 3, 4, 5};
    static const int kFriSlots[6] = {0, 2, 6, 3, 4, 5};
    const int* slots = is_fri ? kFriSlots : kWeekSlots;
    const int n_rows = is_fri ? 6 : 5;

    int rh = (h - tbl_y - foot_h - th_h - 6) / n_rows;
    if (rh < 42) rh = 42;
    if (rh > 120) rh = 120;
    const int tbl_h = th_h + rh * n_rows + 4;
    card(pad, tbl_y, w - 2 * pad, tbl_h, 2);

    vtext(pad + 6, tbl_y + 4, adhan_x - pad - 10, th_h - 7, "PRAYER", AVOCADO_FONT_XS, AVOCADO_ALIGN_LEFT);
    vtext(adhan_x, tbl_y + 4, col_w, th_h - 7, "ADHAN", AVOCADO_FONT_XS, AVOCADO_ALIGN_CENTER);
    vtext(jamat_x - 2, tbl_y + 4, col_w, th_h - 7, "JAMAT", AVOCADO_FONT_XS, AVOCADO_ALIGN_CENTER);
    void* th_rule = api->label(api->root, pad + 2, tbl_y + 2 + th_h - 1, w - 2 * pad - 4, 2, "");
    api->set_border(th_rule, 0, 1);

    for (int row_i = 0; row_i < n_rows; ++row_i) {
        const int k = slots[row_i];
        const int ry = tbl_y + 2 + th_h + row_i * rh;
        const int is_next = is_today && ((!is_tom && k == next_s) || (is_tom && k == 0));
        const int fard = pr_slot_to_fard(k);
        const int checked = is_today && ((done_mask & (1 << fard)) != 0);
        const int can_mark = is_today && pr_can_mark_prayer(k, now_min, today_mins, date_ok && has_ext3);
        int inner_h = rh - (compact ? 6 : 16);
        if (!compact && inner_h > 64) inner_h = 64;
        const int iy = ry + (rh - inner_h) / 2;

        if (row_i > 0) hrule(pad + 2, ry, w - 2 * pad - 4);

        const int cb_x = pad + 16;
        int cb_sz = compact ? 28 : 34;
        if (cb_sz > inner_h) cb_sz = inner_h;
        int name_x = pad + 4;
        if (is_today) {
            if (k != 6) {
                const int cb_y = ry + (rh - cb_sz) / 2;
                const char* cb_txt = checked ? ICO_CHECK : (can_mark ? "" : "\xC2\xB7");
                void* cb = api->button(api->root, cb_x, cb_y, cb_sz, cb_sz, cb_txt,
                                       on_toggle_prayer, (void*)(intptr_t)k,
                                       checked ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
                api->set_border(cb, RAD_SM, (can_mark || checked) ? 2 : 1);
                if (checked) api->set_font_size(cb, AVOCADO_FONT_ICON);
                row_cbs[fard] = cb;
            } else {
                vtext(cb_x - 10, iy, cb_sz + 20, inner_h, "\xE2\x80\xA2",
                      compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD, AVOCADO_ALIGN_CENTER);
            }
            name_x = cb_x + cb_sz + 4;
        }
        const int name_w = adhan_x - name_x - 4;
        void (*row_cb)(void*) = is_today ? on_toggle_prayer : NULL;
        void* nb = api->button(api->root, name_x, iy, name_w, inner_h,
                               pr_slot_name(k, is_fri), row_cb, (void*)(intptr_t)k, AVOCADO_BTN_NORMAL);
        api->set_border(nb, RAD_SM, 0);
        api->set_font_size(nb, compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD);
        api->set_align(nb, AVOCADO_ALIGN_LEFT);

        char abuf[20];
        fmt_time_str(abuf, sizeof(abuf), pr_adhan_min(k, today_mins), use_24h);
        const int adhan_active = is_next && !is_jamat;
        void* ab = api->button(api->root, adhan_x, iy, col_w, inner_h, abuf,
                               row_cb, (void*)(intptr_t)k,
                               adhan_active ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
        api->set_border(ab, RAD_SM, 0);
        api->set_font_size(ab, compact ? AVOCADO_FONT_XS : AVOCADO_FONT_MD);

        char jbuf[20];
        fmt_time_str(jbuf, sizeof(jbuf), pr_jamat_min_ex(k, today_mins, jamat_offs, is_fri), use_24h);
        const int jamat_active = is_next && is_jamat;
        void* jb = api->button(api->root, jamat_x, iy, col_w, inner_h, jbuf,
                               row_cb, (void*)(intptr_t)k,
                               jamat_active ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
        api->set_border(jb, RAD_SM, 0);
        api->set_font_size(jb, compact ? AVOCADO_FONT_XS : AVOCADO_FONT_MD);
    }

    main_status_lbl = api->label(api->root, 8, h - (compact ? 24 : 30), w - 16, 22, status_msg);
    api->set_align(main_status_lbl, AVOCADO_ALIGN_CENTER);
    api->set_font_size(main_status_lbl, AVOCADO_FONT_XS);
}

int app_main(int argc, char** argv) {
    if (argc != 1 || !argv || !argv[0]) return -1;
    api = (const avocado_plugin_api_t*)argv[0];
    if (api->abi_version != AVOCADO_PLUGIN_ABI_VERSION ||
        api->ext_magic != AVOCADO_PLUGIN_EXT_MAGIC ||
        !api->label || !api->button || !api->set_text || !api->set_align ||
        !api->set_font_size || !api->set_border || !api->clear ||
        !api->load_data || !api->save_data || !api->get_date || !api->set_button_style) {
        return -1;
    }
    has_ext3 = (api->ext3_magic == AVOCADO_PLUGIN_EXT3_MAGIC) ? 1 : 0;
    view_mode = VIEW_MAIN;
    view_y = 0; view_m = 0; view_d = 0;
    cal_y = 0; cal_m = 0;
    m_cache_y = -1; m_cache_m = -1;
    cache_y = -1;
    dl_pending = 0;
    dl_zila = 0;
    jamat_dirty = 0;
    status_msg[0] = '\0';

    int y, m, d, hr, mi, se;
    int date_ok = current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
    load_state(y * 10000 + m * 100 + d, date_ok);
    render();

    if (has_ext3 && api->set_tick_cb) {
        api->set_tick_cb(api->host, on_minute_tick, NULL, 60000);
    }
    return 0;
}

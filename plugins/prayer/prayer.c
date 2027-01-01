#include "../../avocado/hal/avocado_plugin_api.h"
#include "bd_zilas.h"
#include "prayer_calc.h"
#include <stddef.h>
#include <stdint.h>

/* Pure icon glyphs rendered ONLY inside icon-font widgets (avocado_icons.ttf) */
#define ICO_CHECK   "\xEE\x81\xAC" /* U+E06C check */
#define ICO_SUN     "\xEE\x85\xb8" /* U+E178 sun */
#define ICO_SETTINGS "\xEE\x85\x94" /* U+E154 settings */
#define ICO_CHEVRON "\xEE\x81\xAF" /* U+E06F chevron-right */

enum {
    VIEW_MAIN = 0,
    VIEW_PICKER = 1,
    VIEW_OPTIONS = 2,
    VIEW_JAMAT = 3,
};

enum {
    SRC_CALC = 0,
    SRC_SD_CSV = 1,
    SRC_ROOT_CSV = 2,
};

static const char* const kSlotNames[6] = {
    "Fajr", "Sunrise", "Dhuhr", "Asr", "Maghrib", "Isha"
};
static const char* const kHijriMonths[12] = {
    "Muharram", "Safar", "Rabi I", "Rabi II", "Jumada I", "Jumada II",
    "Rajab", "Sha'ban", "Ramadan", "Shawwal", "Dhu al-Q", "Dhu al-H"
};
static const char* const kGregMonths[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};

static const avocado_plugin_api_t* api;
static int has_ext3;

/* Persisted user state */
static int zila_idx;
static int clock_mode; /* -1 = system default, 0 = 12h, 1 = 24h */
static int ifb_margin; /* 1 = IFB safety margin, 0 = raw Karachi 18/18 */
static int use_csv;    /* 1 = prefer SD card CSV if present, 0 = force built-in math */
static int done_date;  /* YYYYMMDD */
static int done_mask;  /* bits 0..4 -> Fajr, Dhuhr, Asr, Maghrib, Isha */
static int jamat_offs[5]; /* minutes after Adhan for Fajr, Dhuhr, Asr, Maghrib, Isha */

/* Runtime state */
static int view_mode;  /* VIEW_MAIN, VIEW_PICKER, VIEW_OPTIONS, VIEW_JAMAT */
static int picker_div;
static int cache_y, cache_m, cache_d, cache_zila, cache_ifb, cache_use_csv;
static int today_mins[6];
static int tomorrow_fajr;
static int data_src;
static int last_next_slot;
static int last_next_is_jamat;
static int last_next_is_tom;
static int last_min_of_day;
static int dl_pending;
static int dl_zila;
static int jamat_dirty;
static char status_msg[72];

/* Live widget handles for flicker-free updates */
static void* hero_hdr_lbl;
static void* hero_title_lbl;
static void* hero_cd_lbl;
static void* hero_cnt_lbl;
static void* main_status_lbl;
static void* row_cbs[6];
static void* jamat_val_lbls[5];
static void* jamat_prev_lbls[5];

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
    unsigned u = (v < 0) ? (unsigned)(-v) : (unsigned)v;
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
                         int is_jamat, int is_tom, int use_24h) {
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
    if (next_s != 1) {
        char alt[20];
        if (is_jamat) {
            fmt_time_str(alt, sizeof(alt), today_mins[next_s], use_24h);
            p = put_str(p, end, "  \xC2\xB7  Adhan ");
            p = put_str(p, end, alt);
        } else {
            int f = pr_slot_to_fard(next_s);
            if (f >= 0) {
                int jm = is_tom ? ((tomorrow_fajr + jamat_offs[0]) % 1440)
                                : pr_jamat_min(next_s, today_mins, jamat_offs);
                fmt_time_str(alt, sizeof(alt), jm, use_24h);
                p = put_str(p, end, "  \xC2\xB7  Jamat ");
                p = put_str(p, end, alt);
            }
        }
    }
    *p = '\0';
}

static void fmt_prayed_count(char* out, size_t cap) {
    int cnt = 0;
    for (int i = 0; i < 5; ++i) {
        if (done_mask & (1 << i)) ++cnt;
    }
    char* p = put_int(out, out + cap, cnt);
    p = put_str(p, out + cap, " / 5 Prayed");
    *p = '\0';
}

static int days_in_month(int y, int m) {
    static const int kMd[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) return 30;
    int leap = ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0)) ? 1 : 0;
    return kMd[m - 1] + ((m == 2) ? leap : 0);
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
    int dim = days_in_month(yy, mo);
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

static void next_day_ymd(int y, int m, int d, int* ny, int* nm, int* nd) {
    int dim = days_in_month(y, m);
    if (d < dim) {
        *ny = y; *nm = m; *nd = d + 1;
    } else if (m < 12) {
        *ny = y; *nm = m + 1; *nd = 1;
    } else {
        *ny = y + 1; *nm = 1; *nd = 1;
    }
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
    for (int i = 0; i < 5; ++i) {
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
    for (int i = 0; i < 5; ++i) jamat_offs[i] = st.jamat_offs[i];
    if (rolled) save_state();
    picker_div = kBdZilas[zila_idx].div;
}

static void load_schedule(int y, int m, int d, int force) {
    if (!force && cache_y == y && cache_m == m && cache_d == d &&
        cache_zila == zila_idx && cache_ifb == ifb_margin && cache_use_csv == use_csv) {
        return;
    }
    cache_y = y;
    cache_m = m;
    cache_d = d;
    cache_zila = zila_idx;
    cache_ifb = ifb_margin;
    cache_use_csv = use_csv;

    const BdZila* z = &kBdZilas[zila_idx];
    int ny = y, nm = m, nd = d;
    next_day_ymd(y, m, d, &ny, &nm, &nd);

    if (use_csv) {
        char zpath[64];
        char* zp = put_str(zpath, zpath + sizeof(zpath), "data/");
        zp = put_str(zp, zpath + sizeof(zpath), z->slug);
        zp = put_str(zp, zpath + sizeof(zpath), ".csv");
        *zp = '\0';

        const char* paths[3] = {zpath, "apps/prayer/prayer_bd.csv", "prayer_bd.csv"};
        const int srcs[3] = {SRC_SD_CSV, SRC_ROOT_CSV, SRC_ROOT_CSV};
        for (int i = 0; i < 3; ++i) {
            int tom[6];
            int mask = lookup_sd_csv_pair(api, paths[i], z->name, z->slug,
                                          m, d, today_mins, nm, nd, tom);
            if (mask & 1) {
                data_src = srcs[i];
                if (mask & 2) {
                    tomorrow_fajr = tom[0];
                } else {
                    compute_hanafi_times(ny, nm, nd, z->lat_e4, z->lon_e4, 6.0, ifb_margin, tom);
                    tomorrow_fajr = tom[0];
                }
                return;
            }
        }
    }

    data_src = SRC_CALC;
    compute_hanafi_times(y, m, d, z->lat_e4, z->lon_e4, 6.0, ifb_margin, today_mins);
    int tom[6];
    compute_hanafi_times(ny, nm, nd, z->lat_e4, z->lon_e4, 6.0, ifb_margin, tom);
    tomorrow_fajr = tom[0];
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

static void fmt_jamat_row_texts(int f, char* pv, size_t pv_cap, char* vbuf, size_t v_cap) {
    static const int kFardSlots[5] = {0, 2, 3, 4, 5};
    int k = kFardSlots[f];
    int use_24h = effective_24h();
    char a_s[16], j_s[16];
    fmt_time_str(a_s, sizeof(a_s), today_mins[k], use_24h);
    fmt_time_str(j_s, sizeof(j_s), pr_jamat_min(k, today_mins, jamat_offs), use_24h);
    char* pp = put_str(pv, pv + pv_cap, a_s);
    pp = put_str(pp, pv + pv_cap, " \xE2\x86\x92 ");
    pp = put_str(pp, pv + pv_cap, j_s);
    *pp = '\0';
    char* vp = put_str(vbuf, vbuf + v_cap, "+");
    vp = put_int(vp, vbuf + v_cap, jamat_offs[f]);
    vp = put_str(vp, vbuf + v_cap, "m");
    *vp = '\0';
}

static void on_adj_jamat(void* ctx) {
    int code = (int)(intptr_t)ctx;
    int f = code >> 8;
    int delta = (int)(int8_t)(code & 0xFF);
    if (f < 0 || f >= 5) return;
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
        done_date = ymd;
        done_mask = 0;
    }
    load_schedule(y, m, d, 0);

    int now_min = hr * 60 + mi;
    int was_checked = (done_mask & (1 << f)) != 0;
    if (!was_checked && !pr_can_mark_prayer(k, now_min, today_mins, has_ext3)) {
        char msg[64];
        char* mp = put_str(msg, msg + sizeof(msg), kSlotNames[k]);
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
    pr_compute_next_event(now_min, today_mins, tomorrow_fajr, jamat_offs, done_mask,
                          &next_s, &rem, &is_jamat, &is_tom);

    if (!rolled && view_mode == VIEW_MAIN && row_cbs[k] && hero_cnt_lbl &&
        next_s == last_next_slot && is_jamat == last_next_is_jamat && is_tom == last_next_is_tom &&
        (!had_status || main_status_lbl)) {
        if (had_status && main_status_lbl) api->set_text(main_status_lbl, "");
        int checked = (done_mask & (1 << f)) != 0;
        api->set_text(row_cbs[k], checked ? ICO_CHECK : "");
        api->set_button_style(row_cbs[k], checked ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
        if (checked) api->set_font_size(row_cbs[k], AVOCADO_FONT_ICON);

        char cnt[24];
        fmt_prayed_count(cnt, sizeof(cnt));
        api->set_text(hero_cnt_lbl, cnt);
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
    load_schedule(y, m, d, 1);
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
            load_schedule(y, m, d, 1);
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
        done_date = ymd;
        done_mask = 0;
        save_state();
        render();
        return;
    }
    int now_min = hr * 60 + mi;
    if (now_min == last_min_of_day) return;
    last_min_of_day = now_min;

    int next_s = 0, rem = 0, is_jamat = 0, is_tom = 0;
    pr_compute_next_event(now_min, today_mins, tomorrow_fajr, jamat_offs, done_mask,
                          &next_s, &rem, &is_jamat, &is_tom);
    if (next_s != last_next_slot || is_jamat != last_next_is_jamat ||
        is_tom != last_next_is_tom || !hero_cd_lbl) {
        render();
        return;
    }
    char cd[48];
    fmt_hero_sub(cd, sizeof(cd), rem, next_s, is_jamat, is_tom, effective_24h());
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
    char jline[64];
    char* jp = put_str(jline, jline + sizeof(jline), "Jamat offsets: +");
    for (int i = 0; i < 5; ++i) {
        if (i > 0) jp = put_str(jp, jline + sizeof(jline), "/");
        jp = put_int(jp, jline + sizeof(jline), jamat_offs[i]);
    }
    jp = put_str(jp, jline + sizeof(jline), " min");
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
    char tline[40];
    char* tp = put_str(tline, tline + sizeof(tline), "TODAY  \xC2\xB7  ");
    fmt_prayed_count(tp, (size_t)(tline + sizeof(tline) - tp));
    caption(pad, cy, w - 2 * pad, tline);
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
    const int bh = compact ? 38 : 46;
    int cy = sub_header(w, compact, "Jamat Offsets", on_open_options);

    int y, m, d, hr, mi, se;
    current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
    load_schedule(y, m, d, 0);

    caption(pad, cy, w - 2 * pad, "MINUTES ADDED AFTER ADHAN");
    cy += compact ? 24 : 30;

    static const int kFardSlots[5] = {0, 2, 3, 4, 5};
    const int rh = compact ? 54 : 74;
    const int gap = compact ? 6 : 10;
    const int step_w = (w >= 500) ? 52 : 42;
    const int val_w = (w >= 500) ? 68 : 54;
    const int ctrl_w = step_w * 4 + val_w + 16;

    for (int f = 0; f < 5; ++f) {
        int k = kFardSlots[f];
        int ry = cy + f * (rh + gap);
        card(pad, ry, w - 2 * pad, rh, 2);

        const int left_x = pad + 12;
        const int left_w = w - 2 * pad - ctrl_w - 24;
        void* nl = api->label(api->root, left_x, ry + (compact ? 6 : 10), left_w, 28, kSlotNames[k]);
        api->set_font_size(nl, compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD);

        char pv[36], vbuf[12];
        fmt_jamat_row_texts(f, pv, sizeof(pv), vbuf, sizeof(vbuf));
        void* pl = api->label(api->root, left_x, ry + (compact ? 28 : 40), left_w, 22, pv);
        api->set_font_size(pl, AVOCADO_FONT_XS);
        jamat_prev_lbls[f] = pl;

        int bx = w - pad - 10 - ctrl_w;
        int by = ry + (rh - bh) / 2;
        const int deltas[4] = {-5, -1, 1, 5};
        const char* dlbls[4] = {"-5", "-1", "+1", "+5"};
        for (int b = 0; b < 2; ++b) {
            int code = (f << 8) | (deltas[b] & 0xFF);
            pill_button(bx, by, step_w, bh, dlbls[b], on_adj_jamat, (void*)(intptr_t)code,
                        0, AVOCADO_FONT_XS);
            bx += step_w + 4;
        }
        void* vl = api->label(api->root, bx, ry + (rh - 26) / 2, val_w, 26, vbuf);
        api->set_align(vl, AVOCADO_ALIGN_CENTER);
        api->set_font_size(vl, AVOCADO_FONT_SM);
        jamat_val_lbls[f] = vl;
        bx += val_w + 4;
        for (int b = 2; b < 4; ++b) {
            int code = (f << 8) | (deltas[b] & 0xFF);
            pill_button(bx, by, step_w, bh, dlbls[b], on_adj_jamat, (void*)(intptr_t)code,
                        0, AVOCADO_FONT_XS);
            bx += step_w + 4;
        }
    }

    int rst_y = cy + 5 * (rh + gap) + (compact ? 4 : 12);
    if (rst_y + bh <= h - 36) {
        pill_button(pad, rst_y, w - 2 * pad, bh, "Reset defaults (20 / 30 / 15 / 5 / 30m)",
                    on_reset_jamat, NULL, 0, AVOCADO_FONT_XS);
    }
    if (status_msg[0]) {
        void* sl = api->label(api->root, 12, h - 32, w - 24, 24, status_msg);
        api->set_align(sl, AVOCADO_ALIGN_CENTER);
        api->set_font_size(sl, AVOCADO_FONT_XS);
    }
}

static void render(void) {
    api->clear(api->root);
    hero_hdr_lbl = NULL;
    hero_title_lbl = NULL;
    hero_cd_lbl = NULL;
    hero_cnt_lbl = NULL;
    main_status_lbl = NULL;
    for (int i = 0; i < 6; ++i) {
        row_cbs[i] = NULL;
    }
    for (int i = 0; i < 5; ++i) {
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

    int y, m, d, hr, mi, se;
    int date_ok = current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
    int ymd = y * 10000 + m * 100 + d;
    if (date_ok && ymd != done_date) {
        done_date = ymd;
        done_mask = 0;
        save_state();
    }
    load_schedule(y, m, d, 0);

    int use_24h = effective_24h();
    int now_min = hr * 60 + mi;
    last_min_of_day = now_min;
    int next_s = 0, rem = 0, is_jamat = 0, is_tom = 0;
    pr_compute_next_event(now_min, today_mins, tomorrow_fajr, jamat_offs, done_mask,
                          &next_s, &rem, &is_jamat, &is_tom);
    last_next_slot = next_s;
    last_next_is_jamat = is_jamat;
    last_next_is_tom = is_tom;

    const BdZila* z = &kBdZilas[zila_idx];
    const int compact = (h < 700) ? 1 : 0;
    const int pad = 12;

    /* 1. Header: district (tap to change) + full date beneath; settings icon on the right */
    const int top_h = compact ? 58 : 72;
    const int gear = compact ? 42 : 50;
    void* zb = api->button(api->root, 0, 0, w - gear - 2 * pad, compact ? 34 : 40, z->name,
                           on_open_picker, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(zb, RAD_SM, 0);
    api->set_font_size(zb, compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD);
    api->set_align(zb, AVOCADO_ALIGN_LEFT);

    int hy, hm, hd;
    gregorian_to_hijri(y, m, d, &hy, &hm, &hd);
    if (hm < 1 || hm > 12) hm = 1;
    char dline[72];
    char* dp = put_int(dline, dline + sizeof(dline), d);
    if (dp + 1 < dline + sizeof(dline)) *dp++ = ' ';
    dp = put_str(dp, dline + sizeof(dline), kGregMonths[m - 1]);
    if (dp + 1 < dline + sizeof(dline)) *dp++ = ' ';
    dp = put_int(dp, dline + sizeof(dline), y);
    dp = put_str(dp, dline + sizeof(dline), "   \xC2\xB7   ");
    dp = put_int(dp, dline + sizeof(dline), hd);
    if (dp + 1 < dline + sizeof(dline)) *dp++ = ' ';
    dp = put_str(dp, dline + sizeof(dline), kHijriMonths[hm - 1]);
    if (dp + 1 < dline + sizeof(dline)) *dp++ = ' ';
    dp = put_int(dp, dline + sizeof(dline), hy);
    *dp = '\0';
    void* dlbl = api->label(api->root, pad, compact ? 34 : 42, w - gear - 3 * pad, 24, dline);
    api->set_font_size(dlbl, AVOCADO_FONT_XS);

    void* gb = api->button(api->root, w - pad - gear, (top_h - gear) / 2, gear, gear, ICO_SETTINGS,
                           on_open_options, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(gb, RAD_SM, 2);
    api->set_font_size(gb, AVOCADO_FONT_ICON);

    /* 2. Hero card: next event (Adhan or active-waqt Jamat) + countdown + counter */
    const int hero_y = top_h + (compact ? 4 : 8);
    const int hero_h = compact ? 104 : 150;
    card(pad, hero_y, w - 2 * pad, hero_h, 2);
    const int ix = pad + 16;
    const int iw = w - 2 * pad - 32;
    const char* hhdr = !has_ext3 ? "OFFLINE SCHEDULE (UPDATE OS FOR LIVE RTC)"
                       : (is_jamat ? "WAQT ACTIVE  \xC2\xB7  JAMAT NEXT"
                                   : (next_s == 1 ? "FAJR WINDOW ENDS AT SUNRISE"
                                                  : (is_tom ? "NEXT PRAYER  \xC2\xB7  TOMORROW" : "NEXT PRAYER")));
    hero_hdr_lbl = api->label(api->root, ix, hero_y + (compact ? 8 : 14), iw - 150, 24, hhdr);
    api->set_font_size(hero_hdr_lbl, AVOCADO_FONT_XS);

    char cnt_str[24];
    fmt_prayed_count(cnt_str, sizeof(cnt_str));
    hero_cnt_lbl = api->label(api->root, ix + iw - 150, hero_y + (compact ? 8 : 14), 150, 24, cnt_str);
    api->set_align(hero_cnt_lbl, AVOCADO_ALIGN_RIGHT);
    api->set_font_size(hero_cnt_lbl, AVOCADO_FONT_XS);

    const int title_h = compact ? 40 : 56;
    const int title_y = hero_y + (compact ? 32 : 44);
    char tname[32];
    if (is_jamat) {
        char* tp = put_str(tname, tname + sizeof(tname), kSlotNames[next_s]);
        tp = put_str(tp, tname + sizeof(tname), " Jamat");
        *tp = '\0';
    } else {
        *put_str(tname, tname + sizeof(tname), kSlotNames[next_s]) = '\0';
    }
    hero_title_lbl = api->label(api->root, ix, title_y, (iw * 6) / 10, title_h, tname);
    api->set_font_size(hero_title_lbl, compact ? AVOCADO_FONT_LG : AVOCADO_FONT_XL);

    int hero_min = is_tom ? tomorrow_fajr
                          : (is_jamat ? pr_jamat_min(next_s, today_mins, jamat_offs)
                                      : today_mins[next_s]);
    char nt_str[20];
    fmt_time_str(nt_str, sizeof(nt_str), hero_min, use_24h);
    void* ht = api->label(api->root, ix + (iw * 6) / 10, title_y, (iw * 4) / 10, title_h, nt_str);
    api->set_align(ht, AVOCADO_ALIGN_RIGHT);
    api->set_font_size(ht, compact ? AVOCADO_FONT_LG : AVOCADO_FONT_XL);

    char cd_str[48];
    if (has_ext3) {
        fmt_hero_sub(cd_str, sizeof(cd_str), rem, next_s, is_jamat, is_tom, use_24h);
    } else {
        *put_str(cd_str, cd_str + sizeof(cd_str), "Live clock needs newer OS") = '\0';
    }
    hero_cd_lbl = api->label(api->root, ix, title_y + title_h, iw, 30, cd_str);
    api->set_font_size(hero_cd_lbl, compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD);

    /* 3. Timetable: column headers (PRAYER / ADHAN / JAMAT) + framed 6-row schedule */
    const int col_w = (w >= 500) ? 132 : 106;
    const int jamat_x = w - pad - 10 - col_w;
    const int adhan_x = jamat_x - 8 - col_w;
    const int hdr_y = hero_y + hero_h + (compact ? 4 : 10);
    const int hdr_h = 22;
    void* ch_p = api->label(api->root, pad + 14, hdr_y, 120, hdr_h, "PRAYER");
    api->set_font_size(ch_p, AVOCADO_FONT_XS);
    void* ch_a = api->label(api->root, adhan_x, hdr_y, col_w, hdr_h, "ADHAN");
    api->set_align(ch_a, AVOCADO_ALIGN_CENTER);
    api->set_font_size(ch_a, AVOCADO_FONT_XS);
    void* ch_j = api->label(api->root, jamat_x, hdr_y, col_w, hdr_h, "JAMAT");
    api->set_align(ch_j, AVOCADO_ALIGN_CENTER);
    api->set_font_size(ch_j, AVOCADO_FONT_XS);

    const int foot_h = 36;
    const int tbl_y = hdr_y + hdr_h + 4;
    int rh = (h - tbl_y - foot_h - 4) / 6;
    if (rh < 40) rh = 40;
    if (rh > 120) rh = 120;
    const int tbl_h = rh * 6 + 4;
    card(pad, tbl_y, w - 2 * pad, tbl_h, 2);

    for (int k = 0; k < 6; ++k) {
        const int ry = tbl_y + 2 + k * rh;
        const int is_next = (!is_tom && k == next_s) || (is_tom && k == 0);
        const int fard = pr_slot_to_fard(k);
        const int checked = (fard >= 0) && ((done_mask & (1 << fard)) != 0);
        const int can_mark = pr_can_mark_prayer(k, now_min, today_mins, has_ext3);
        const int inner_h = rh - (compact ? 8 : 16);
        const int iy = ry + (rh - inner_h) / 2;

        if (k > 0) hrule(pad + 2, ry, w - 2 * pad - 4);

        int cb_sz = compact ? 28 : 36;
        if (cb_sz > inner_h) cb_sz = inner_h;
        const int cb_x = pad + 12;
        const int cb_y = ry + (rh - cb_sz) / 2;
        if (fard >= 0) {
            const char* cb_txt = checked ? ICO_CHECK : (can_mark ? "" : "\xC2\xB7");
            void* cb = api->button(api->root, cb_x, cb_y, cb_sz, cb_sz,
                                   cb_txt,
                                   on_toggle_prayer, (void*)(intptr_t)k,
                                   checked ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
            api->set_border(cb, RAD_SM, (can_mark || checked) ? 2 : 1);
            if (checked) api->set_font_size(cb, AVOCADO_FONT_ICON);
            row_cbs[k] = cb;
        } else {
            void* sun_l = api->label(api->root, cb_x, ry + (rh - 32) / 2, cb_sz, 32, ICO_SUN);
            api->set_align(sun_l, AVOCADO_ALIGN_CENTER);
            api->set_font_size(sun_l, AVOCADO_FONT_ICON);
        }

        const int name_x = cb_x + cb_sz + 4;
        const int name_w = adhan_x - name_x - 4;
        if (fard >= 0) {
            void* nb = api->button(api->root, name_x, iy, name_w, inner_h,
                                   kSlotNames[k], on_toggle_prayer, (void*)(intptr_t)k, AVOCADO_BTN_NORMAL);
            api->set_border(nb, RAD_SM, 0);
            api->set_font_size(nb, compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD);
            api->set_align(nb, AVOCADO_ALIGN_LEFT);
        } else {
            void* nl = api->label(api->root, name_x + 12, ry + (rh - 24) / 2, name_w - 12, 24,
                                  "Sunrise");
            api->set_font_size(nl, AVOCADO_FONT_SM);
        }

        char abuf[20];
        fmt_time_str(abuf, sizeof(abuf), today_mins[k], use_24h);
        const int adhan_active = is_next && !is_jamat;
        void* ab = api->button(api->root, adhan_x, iy, col_w, inner_h, abuf,
                               on_toggle_prayer, (void*)(intptr_t)k,
                               adhan_active ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
        api->set_border(ab, RAD_SM, 0);
        api->set_font_size(ab, compact ? AVOCADO_FONT_XS : AVOCADO_FONT_MD);

        if (fard >= 0) {
            char jbuf[20];
            fmt_time_str(jbuf, sizeof(jbuf), pr_jamat_min(k, today_mins, jamat_offs), use_24h);
            const int jamat_active = is_next && is_jamat;
            void* jb = api->button(api->root, jamat_x, iy, col_w, inner_h, jbuf,
                                   on_toggle_prayer, (void*)(intptr_t)k,
                                   jamat_active ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
            api->set_border(jb, RAD_SM, 0);
            api->set_font_size(jb, compact ? AVOCADO_FONT_XS : AVOCADO_FONT_MD);
        } else {
            void* jl = api->label(api->root, jamat_x, ry + (rh - 24) / 2, col_w, 24, "\xE2\x80\x94");
            api->set_align(jl, AVOCADO_ALIGN_CENTER);
            api->set_font_size(jl, AVOCADO_FONT_XS);
        }
    }

    main_status_lbl = api->label(api->root, 8, h - 30, w - 16, 24, status_msg);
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

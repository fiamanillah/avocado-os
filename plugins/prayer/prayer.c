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

/* Runtime state */
static int view_mode;  /* VIEW_MAIN, VIEW_PICKER, VIEW_OPTIONS */
static int picker_div;
static int cache_y, cache_m, cache_d, cache_zila, cache_ifb, cache_use_csv;
static int today_mins[6];
static int tomorrow_fajr;
static int data_src;
static int last_next_slot;
static int last_min_of_day;
static int dl_pending;
static char status_msg[72];

/* Live widget handles for flicker-free updates */
static void* hero_hdr_lbl;
static void* hero_title_lbl;
static void* hero_cd_lbl;
static void* hero_cnt_lbl;
static void* row_cbs[6];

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

static int parse_int_field(const char** pp, const char* end, int* out) {
    const char* p = *pp;
    if (p >= end) return 0;
    int sign = 1;
    if (*p == '-') {
        sign = -1;
        ++p;
    }
    int v = 0, d = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        if (v < 100000000) v = v * 10 + (*p - '0');
        ++p;
        ++d;
    }
    if (d == 0) return 0;
    if (p < end && (*p == '\t' || *p == '\n' || *p == '\r')) ++p;
    *pp = p;
    *out = v * sign;
    return 1;
}

static int slot_to_fard(int k) {
    if (k == 0) return 0;
    if (k >= 2 && k <= 5) return k - 1;
    return -1;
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

static void fmt_countdown_str(char* out, size_t cap, int rem_mins) {
    if (rem_mins < 0) rem_mins = 0;
    int hrs = rem_mins / 60;
    int mins = rem_mins % 60;
    char* p = put_str(out, out + cap, (last_next_slot == 1) ? "ends in " : "in ");
    if (hrs > 0) {
        p = put_int(p, out + cap, hrs);
        p = put_str(p, out + cap, "h ");
    }
    p = put_int(p, out + cap, mins);
    p = put_str(p, out + cap, "m");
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
    char buf[112];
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
    if (p + 1 < buf + sizeof(buf)) *p++ = '\n';
    *p = '\0';
    if (api->save_data(api->host, buf, (int)(p - buf)) < 0) {
        set_status("Could not save settings to SD card");
    }
}

static void load_state(int today_ymd, int date_ok) {
    zila_idx = 0;
    clock_mode = -1;
    ifb_margin = 1;
    use_csv = 1;
    done_date = today_ymd;
    done_mask = 0;

    char buf[128];
    int n = api->load_data(api->host, buf, (int)sizeof(buf));
    if (n >= 4 && buf[0] == 'p' && buf[1] == '1' && buf[2] == '\t') {
        const char* p = buf + 3;
        const char* end = buf + n;
        int z = 0, cm = -1, ifb = 1, dd = today_ymd, dm = 0, uc = 1;
        if (parse_int_field(&p, end, &z) && z >= 0 && z < 64) zila_idx = z;
        if (parse_int_field(&p, end, &cm) && cm >= -1 && cm <= 1) clock_mode = cm;
        if (parse_int_field(&p, end, &ifb)) ifb_margin = ifb ? 1 : 0;
        if (parse_int_field(&p, end, &dd)) done_date = dd;
        if (parse_int_field(&p, end, &dm)) done_mask = dm & 0x1F;
        if (parse_int_field(&p, end, &uc)) use_csv = uc ? 1 : 0;
    }
    if (date_ok && done_date != today_ymd) {
        done_date = today_ymd;
        done_mask = 0;
        save_state();
    }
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

static void compute_next_slot(int now_min, int* out_slot, int* out_rem, int* out_is_tom) {
    for (int k = 0; k < 6; ++k) {
        if (now_min < today_mins[k]) {
            *out_slot = k;
            *out_rem = today_mins[k] - now_min;
            *out_is_tom = 0;
            return;
        }
    }
    *out_slot = 0;
    *out_rem = (1440 - now_min) + tomorrow_fajr;
    *out_is_tom = 1;
}

static void render(void);

static void on_open_picker(void* ctx) {
    (void)ctx;
    view_mode = VIEW_PICKER;
    picker_div = kBdZilas[zila_idx].div;
    status_msg[0] = '\0';
    render();
}

static void on_open_options(void* ctx) {
    (void)ctx;
    view_mode = VIEW_OPTIONS;
    status_msg[0] = '\0';
    render();
}

static void on_back_main(void* ctx) {
    (void)ctx;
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

static void on_toggle_prayer(void* ctx) {
    int k = (int)(intptr_t)ctx;
    int f = slot_to_fard(k);
    if (f < 0) return;

    int y, m, d, hr, mi, se;
    int date_ok = current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
    int ymd = y * 10000 + m * 100 + d;
    int rolled = (date_ok && ymd != done_date);
    if (rolled) {
        done_date = ymd;
        done_mask = 0;
    }

    done_mask ^= (1 << f);
    status_msg[0] = '\0';
    save_state();

    if (!rolled && view_mode == VIEW_MAIN && row_cbs[k] && hero_cnt_lbl && !status_msg[0]) {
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
    const BdZila* z = &kBdZilas[zila_idx];
    if (rc == -2) {
        set_status("Enable Wi-Fi (Full Mode) to fetch CSV");
    } else if (rc < 0) {
        set_status("CSV download failed (offline or invalid)");
    } else {
        use_csv = 1;
        int y, m, d, hr, mi, se;
        current_ymd_hms(&y, &m, &d, &hr, &mi, &se);
        load_schedule(y, m, d, 1);
        if (data_src == SRC_SD_CSV) {
            char* sp = put_str(status_msg, status_msg + sizeof(status_msg), "Saved ");
            sp = put_str(sp, status_msg + sizeof(status_msg), z->name);
            sp = put_str(sp, status_msg + sizeof(status_msg), " CSV to SD card");
            *sp = '\0';
        } else {
            set_status("Downloaded file had no matching rows");
        }
        save_state();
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
    const BdZila* z = &kBdZilas[zila_idx];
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

    int next_s = 0, rem = 0, is_tom = 0;
    compute_next_slot(now_min, &next_s, &rem, &is_tom);
    if (next_s != last_next_slot || !hero_cd_lbl) {
        render();
        return;
    }
    char cd[32];
    fmt_countdown_str(cd, sizeof(cd), rem);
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
static int sub_header(int w, int compact, const char* title) {
    flat_button(0, compact ? 4 : 6, 112, compact ? 38 : 44, "< Back",
                on_back_main, NULL, AVOCADO_FONT_SM, AVOCADO_ALIGN_LEFT);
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
    int cy = sub_header(w, compact, "Select Zila (64 Districts)");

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
    int cy = sub_header(w, compact, "Settings");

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
    cy += 24 + sec_gap;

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
static void render(void) {
    api->clear(api->root);
    hero_hdr_lbl = NULL;
    hero_title_lbl = NULL;
    hero_cd_lbl = NULL;
    hero_cnt_lbl = NULL;
    for (int i = 0; i < 6; ++i) {
        row_cbs[i] = NULL;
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
    int next_s = 0, rem = 0, is_tom = 0;
    compute_next_slot(now_min, &next_s, &rem, &is_tom);
    last_next_slot = next_s;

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
    /* 2. Hero card: soft-cornered frame, strong type for the next prayer */
    const int hero_y = top_h + (compact ? 4 : 8);
    const int hero_h = compact ? 104 : 150;
    card(pad, hero_y, w - 2 * pad, hero_h, 2);
    const int ix = pad + 16;
    const int iw = w - 2 * pad - 32;
    const char* hhdr = !has_ext3 ? "OFFLINE SCHEDULE (UPDATE OS FOR LIVE RTC)"
                       : (next_s == 1 ? "FAJR WINDOW ENDS AT SUNRISE"
                                      : (is_tom ? "NEXT PRAYER  \xC2\xB7  TOMORROW" : "NEXT PRAYER"));
    hero_hdr_lbl = api->label(api->root, ix, hero_y + (compact ? 8 : 14), iw - 150, 24, hhdr);
    api->set_font_size(hero_hdr_lbl, AVOCADO_FONT_XS);

    char cnt_str[24];
    fmt_prayed_count(cnt_str, sizeof(cnt_str));
    hero_cnt_lbl = api->label(api->root, ix + iw - 150, hero_y + (compact ? 8 : 14), 150, 24, cnt_str);
    api->set_align(hero_cnt_lbl, AVOCADO_ALIGN_RIGHT);
    api->set_font_size(hero_cnt_lbl, AVOCADO_FONT_XS);

    const int title_h = compact ? 40 : 56;
    const int title_y = hero_y + (compact ? 32 : 44);
    hero_title_lbl = api->label(api->root, ix, title_y, iw / 2, title_h, kSlotNames[next_s]);
    api->set_font_size(hero_title_lbl, compact ? AVOCADO_FONT_LG : AVOCADO_FONT_XL);

    int hero_min = is_tom ? tomorrow_fajr : today_mins[next_s];
    char nt_str[20];
    fmt_time_str(nt_str, sizeof(nt_str), hero_min, use_24h);
    void* ht = api->label(api->root, ix + iw / 2, title_y, iw / 2, title_h, nt_str);
    api->set_align(ht, AVOCADO_ALIGN_RIGHT);
    api->set_font_size(ht, compact ? AVOCADO_FONT_LG : AVOCADO_FONT_XL);

    char cd_str[32];
    if (has_ext3) {
        fmt_countdown_str(cd_str, sizeof(cd_str), rem);
    } else {
        *put_str(cd_str, cd_str + sizeof(cd_str), "Live clock needs newer OS") = '\0';
    }
    hero_cd_lbl = api->label(api->root, ix, title_y + title_h, iw, 30, cd_str);
    api->set_font_size(hero_cd_lbl, compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD);

    /* 3. Timetable: one framed table, ruled rows, square-ish checkboxes */
    const int foot_h = status_msg[0] ? 36 : 12;
    const int tbl_y = hero_y + hero_h + (compact ? 6 : 12);
    int rh = (h - tbl_y - foot_h - 4) / 6;
    if (rh < 40) rh = 40;
    if (rh > 124) rh = 124;
    const int tbl_h = rh * 6 + 4;
    card(pad, tbl_y, w - 2 * pad, tbl_h, 2);

    for (int k = 0; k < 6; ++k) {
        const int ry = tbl_y + 2 + k * rh;
        const int is_next = (!is_tom && k == next_s) || (is_tom && k == 0);
        const int fard = slot_to_fard(k);
        const int checked = (fard >= 0) && ((done_mask & (1 << fard)) != 0);
        const int inner_h = rh - (compact ? 8 : 16);
        const int iy = ry + (rh - inner_h) / 2;

        if (k > 0) hrule(pad + 2, ry, w - 2 * pad - 4);

        int cb_sz = compact ? 30 : 40;
        if (cb_sz > inner_h) cb_sz = inner_h;
        const int cb_x = pad + 14;
        const int cb_y = ry + (rh - cb_sz) / 2;
        if (fard >= 0) {
            void* cb = api->button(api->root, cb_x, cb_y, cb_sz, cb_sz,
                                   checked ? ICO_CHECK : "",
                                   on_toggle_prayer, (void*)(intptr_t)k,
                                   checked ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
            api->set_border(cb, RAD_SM, 2);
            if (checked) api->set_font_size(cb, AVOCADO_FONT_ICON);
            row_cbs[k] = cb;
        } else {
            void* sun_l = api->label(api->root, cb_x, ry + (rh - 32) / 2, cb_sz, 32, ICO_SUN);
            api->set_align(sun_l, AVOCADO_ALIGN_CENTER);
            api->set_font_size(sun_l, AVOCADO_FONT_ICON);
        }

        const int time_w = (w >= 500) ? 160 : 130;
        const int time_x = w - pad - 12 - time_w;
        const int name_x = cb_x + cb_sz + 4;
        const int name_w = time_x - name_x - 6;

        if (fard >= 0) {
            void* nb = api->button(api->root, name_x, iy, name_w, inner_h,
                                   kSlotNames[k], on_toggle_prayer, (void*)(intptr_t)k, AVOCADO_BTN_NORMAL);
            api->set_border(nb, RAD_SM, 0);
            api->set_font_size(nb, compact ? AVOCADO_FONT_SM : AVOCADO_FONT_LG);
            api->set_align(nb, AVOCADO_ALIGN_LEFT);
        } else {
            void* nl = api->label(api->root, name_x + 12, ry + (rh - 28) / 2, name_w - 12, 28,
                                  "Sunrise  \xC2\xB7  Fajr ends");
            api->set_font_size(nl, AVOCADO_FONT_SM);
        }

        char tbuf[20];
        fmt_time_str(tbuf, sizeof(tbuf), today_mins[k], use_24h);
        void* tb = api->button(api->root, time_x, iy, time_w, inner_h, tbuf,
                               on_toggle_prayer, (void*)(intptr_t)k,
                               is_next ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
        api->set_border(tb, RAD_SM, 0);
        if (fard >= 0) {
            api->set_font_size(tb, compact ? AVOCADO_FONT_SM : AVOCADO_FONT_LG);
        } else {
            api->set_font_size(tb, compact ? AVOCADO_FONT_XS : AVOCADO_FONT_MD);
        }
        if (!is_next) api->set_align(tb, AVOCADO_ALIGN_RIGHT);
    }

    if (status_msg[0]) {
        void* sl = api->label(api->root, 8, h - 30, w - 16, 24, status_msg);
        api->set_align(sl, AVOCADO_ALIGN_CENTER);
        api->set_font_size(sl, AVOCADO_FONT_XS);
    }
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

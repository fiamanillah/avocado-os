#pragma once
#include "avocado_plugin_api.h"
#include <stddef.h>
#include <stdint.h>

/*
 * Self-contained pure-C Hanafi prayer calculator (Karachi 18/18 deg, Asr 2x shadow)
 * + Kuwaiti tabular Hijri date + 2 KB streaming SD CSV matcher (zero libm/malloc).
 */

#define PR_PI      3.14159265f
#define PR_HALF_PI 1.57079633f
#define PR_TWO_PI  6.28318531f
#define PR_D2R     0.01745329f
#define PR_R2D     57.2957795f

static inline float pr_abs(float x) { return (x < 0.0f) ? -x : x; }

static inline float pr_clamp(float x, float lo, float hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

static inline double pr_fix_deg(double d) {
    double r = d - ((double)(int)(d / 360.0)) * 360.0;
    if (r < 0.0) r += 360.0;
    return r;
}

static inline float pr_sqrt(float x) {
    if (x <= 0.0f) return 0.0f;
    float scale = 1.0f;
    while (x < 0.25f) { x *= 4.0f; scale *= 0.5f; }
    while (x >= 4.0f) { x *= 0.25f; scale *= 2.0f; }
    float g = 0.5f * (x + 1.0f);
    for (int i = 0; i < 5; ++i) {
        g = 0.5f * (g + x / g);
    }
    return g * scale;
}

static inline float pr_sin_rad(float r) {
    float k = (float)(int)(r / PR_TWO_PI + (r >= 0.0f ? 0.5f : -0.5f));
    float x = r - k * PR_TWO_PI;
    int neg = 0;
    if (x < 0.0f) {
        x = -x;
        neg = 1;
    }
    if (x > PR_HALF_PI) x = PR_PI - x;
    float x2 = x * x;
    float s = x * (1.0f - (x2 / 6.0f) * (1.0f - (x2 / 20.0f) *
              (1.0f - (x2 / 42.0f) * (1.0f - (x2 / 72.0f) * (1.0f - x2 / 110.0f)))));
    return neg ? -s : s;
}

static inline float pr_cos_rad(float r) { return pr_sin_rad(r + PR_HALF_PI); }
static inline float pr_sin_deg(float d) { return pr_sin_rad(d * PR_D2R); }
static inline float pr_cos_deg(float d) { return pr_cos_rad(d * PR_D2R); }

static inline float pr_tan_rad(float r) {
    float c = pr_cos_rad(r);
    if (pr_abs(c) < 1e-6f) return (c >= 0.0f) ? 1e6f : -1e6f;
    return pr_sin_rad(r) / c;
}

static inline float pr_atan_small(float u) {
    float u2 = u * u;
    float term = u;
    float sum = u;
    for (int k = 1; k <= 7; ++k) {
        term = -term * u2;
        sum += term / (float)(2 * k + 1);
    }
    return sum;
}

static inline float pr_atan_unit_pos(float x) {
    if (x > 1.0f) return PR_HALF_PI - pr_atan_unit_pos(1.0f / x);
    if (x > 0.41421356f) {
        return (PR_PI * 0.25f) + pr_atan_small((x - 1.0f) / (x + 1.0f));
    }
    return pr_atan_small(x);
}

static inline float pr_atan(float x) {
    return (x < 0.0f) ? -pr_atan_unit_pos(-x) : pr_atan_unit_pos(x);
}

static inline float pr_atan2(float y, float x) {
    if (x > 0.0f) return pr_atan(y / x);
    if (x < 0.0f) return pr_atan(y / x) + ((y >= 0.0f) ? PR_PI : -PR_PI);
    if (y > 0.0f) return PR_HALF_PI;
    if (y < 0.0f) return -PR_HALF_PI;
    return 0.0f;
}

static inline float pr_asin(float x) {
    x = pr_clamp(x, -1.0f, 1.0f);
    return pr_atan2(x, pr_sqrt(1.0f - x * x));
}

static inline float pr_acos(float x) { return PR_HALF_PI - pr_asin(x); }

static inline double pr_gregorian_jd(int y, int m, int d) {
    if (m <= 2) {
        y -= 1;
        m += 12;
    }
    int a = y / 100;
    int b = 2 - a + (a / 4);
    int yterm = (int)(365.25 * (double)(y + 4716));
    int mterm = (int)(30.6001 * (double)(m + 1));
    return (double)(yterm + mterm + d + b) - 1524.5;
}

static inline int pr_round_min(float hr) {
    int m = (int)(hr * 60.0f + (hr >= 0.0f ? 0.5f : -0.5f));
    while (m < 0) m += 1440;
    while (m >= 1440) m -= 1440;
    return m;
}

/*
 * Computes [0]=Fajr, [1]=Sunrise, [2]=Dhuhr, [3]=Asr(Hanafi), [4]=Maghrib, [5]=Isha
 * in minutes since local midnight for UTC+tz_hours (Bangladesh = 6.0).
 * Day epoch offset keeps double range; solar trig uses single-precision HW float (rv32imafc).
 */
static inline void compute_hanafi_times(int year, int month, int day,
                                 int32_t lat_e4, int32_t lon_e4,
                                 double tz_hours, int ifb_margins,
                                 int out_mins[6]) {
    float lat = (float)lat_e4 / 10000.0f;
    float lon = (float)lon_e4 / 10000.0f;
    double jd = pr_gregorian_jd(year, month, day) + 0.5 - tz_hours / 24.0;
    double n = jd - 2451545.0;

    float g = (float)pr_fix_deg(357.529 + 0.98560028 * n);
    float q = (float)pr_fix_deg(280.459 + 0.98564736 * n);
    float L = (float)pr_fix_deg((double)q + 1.915 * (double)pr_sin_deg(g) + 0.020 * (double)pr_sin_deg(2.0f * g));
    float e = 23.439f - 0.00000036f * (float)n;

    float ra_deg = (float)pr_fix_deg((double)(pr_atan2(pr_cos_deg(e) * pr_sin_deg(L), pr_cos_deg(L)) * PR_R2D));
    float ra_hr = ra_deg / 15.0f;
    float eqt = (q / 15.0f) - ra_hr;
    while (eqt > 12.0f) eqt -= 24.0f;
    while (eqt < -12.0f) eqt += 24.0f;

    float decl = pr_asin(pr_sin_deg(e) * pr_sin_deg(L));
    float dhuhr = 12.0f + (float)tz_hours - (lon / 15.0f) - eqt;

    float slat = pr_sin_deg(lat);
    float clat = pr_cos_deg(lat);
    float sdecl = pr_sin_rad(decl);
    float cdecl = pr_cos_rad(decl);
    float denom = clat * cdecl;
    if (pr_abs(denom) < 1e-6f) denom = 1e-6f;

    /* sin(18 deg) = 0.309017f, sin(0.833 deg) = 0.0145381f; Karachi uses 18 deg for Fajr and Isha. */
    float t_fajr = pr_acos(pr_clamp((-0.3090170f - slat * sdecl) / denom, -1.0f, 1.0f)) * PR_R2D / 15.0f;
    float t_sun  = pr_acos(pr_clamp((-0.0145381f - slat * sdecl) / denom, -1.0f, 1.0f)) * PR_R2D / 15.0f;
    float t_isha = t_fajr;

    float v_asr = 2.0f + pr_tan_rad(pr_abs(lat * PR_D2R - decl));
    float sin_asr = 1.0f / pr_sqrt(1.0f + v_asr * v_asr);
    float t_asr = pr_acos(pr_clamp((sin_asr - slat * sdecl) / denom, -1.0f, 1.0f)) * PR_R2D / 15.0f;

    out_mins[0] = pr_round_min(dhuhr - t_fajr);
    out_mins[1] = pr_round_min(dhuhr - t_sun);
    out_mins[2] = pr_round_min(dhuhr);
    out_mins[3] = pr_round_min(dhuhr + t_asr);
    out_mins[4] = pr_round_min(dhuhr + t_sun);
    out_mins[5] = pr_round_min(dhuhr + t_isha);

    if (ifb_margins) {
        /* Standard IFB precautionary safety buffer (+2m Fajr, +1m Dhuhr, +2m Maghrib) */
        out_mins[0] = (out_mins[0] + 2) % 1440;
        out_mins[2] = (out_mins[2] + 1) % 1440;
        out_mins[4] = (out_mins[4] + 2) % 1440;
    }
}

static inline int pr_days_in_month(int y, int m) {
    static const int kMd[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) return 30;
    int leap = ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0)) ? 1 : 0;
    return kMd[m - 1] + ((m == 2) ? leap : 0);
}

static inline void pr_next_day_ymd(int y, int m, int d, int* ny, int* nm, int* nd) {
    int dim = pr_days_in_month(y, m);
    if (d < dim) {
        *ny = y; *nm = m; *nd = d + 1;
    } else if (m < 12) {
        *ny = y; *nm = m + 1; *nd = 1;
    } else {
        *ny = y + 1; *nm = 1; *nd = 1;
    }
}

static inline void pr_prev_day_ymd(int y, int m, int d, int* py, int* pm, int* pd) {
    if (d > 1) {
        *py = y; *pm = m; *pd = d - 1;
    } else if (m > 1) {
        *py = y; *pm = m - 1; *pd = pr_days_in_month(y, m - 1);
    } else {
        int ny = (y > 1900) ? (y - 1) : 1900;
        *py = ny; *pm = 12; *pd = 31;
    }
}

static inline int pr_sunset_min(const int mins[6], int has_ifb_margin) {
    if (!mins) return 0;
    return has_ifb_margin ? ((mins[4] + 1438) % 1440) : mins[4];
}

static inline int pr_day_of_week(int y, int m, int d) {
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 1 || m > 12) return 0;
    if (m < 3) --y;
    int dow = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
    if (dow < 0) dow += 7;
    return dow; /* 0=Sun .. 5=Fri .. 6=Sat */
}

static inline int pr_is_friday(int y, int m, int d) {
    return pr_day_of_week(y, m, d) == 5;
}

static inline const char* pr_slot_name(int k, int is_friday) {
    static const char* const kNames[7] = {
        "Fajr", "Sunrise", "Dhuhr", "Asr", "Maghrib", "Isha", "Jumu'ah"
    };
    (void)is_friday;
    if (k < 0 || k >= 7) return "";
    return kNames[k];
}

static inline int pr_slot_to_fard(int k) {
    if (k == 0) return 0;
    if (k == 2 || k == 6) return 1;
    if (k >= 3 && k <= 5) return k - 1;
    return -1;
}

static inline int pr_slot_to_jamat_idx(int k, int is_friday) {
    (void)is_friday;
    if (k == 6) return 5;
    return pr_slot_to_fard(k);
}

static inline int pr_adhan_min(int k, const int adhan_mins[6]) {
    if (!adhan_mins) return 0;
    if (k == 6) return adhan_mins[2];
    return (k >= 0 && k < 6) ? adhan_mins[k] : 0;
}

static inline int pr_default_jamat_offset(int idx) {
    static const int kDef[6] = {20, 30, 15, 5, 30, 60};
    return (idx >= 0 && idx < 6) ? kDef[idx] : 0;
}

static inline int pr_clamp_jamat_offset(int off) {
    if (off < 0) return 0;
    if (off > 120) return 120;
    return off;
}

static inline int pr_jamat_min_ex(int k, const int adhan_mins[6], const int jamat_offs[6], int is_friday) {
    int ji = pr_slot_to_jamat_idx(k, is_friday);
    if (ji < 0) return -1;
    int off = jamat_offs ? pr_clamp_jamat_offset(jamat_offs[ji]) : pr_default_jamat_offset(ji);
    return (pr_adhan_min(k, adhan_mins) + off) % 1440;
}

/* Future prayers (before Adhan start) cannot be marked completed. */
static inline int pr_can_mark_prayer(int k, int now_min, const int today_mins[6], int has_rtc) {
    if (pr_slot_to_fard(k) < 0) return 0;
    if (has_rtc && now_min < pr_adhan_min(k, today_mins)) return 0;
    return 1;
}

/*
 * Computes the next upcoming prayer event (Adhan, Fajr-end Sunrise, or active-waqt Jamat).
 * Dhuhr stays slot 2 every day; on Fridays, Jumu'ah is tracked alongside Dhuhr as slot 6
 * (whichever valid Jamat arrives next wins; Jumu'ah takes priority on equal offset).
 */
static inline void pr_compute_next_event_ex(int now_min, const int today_mins[6],
                                            int tomorrow_fajr, const int jamat_offs[6],
                                            int done_mask, int is_friday,
                                            int* out_slot, int* out_rem,
                                            int* out_is_jamat, int* out_is_tom) {
    for (int k = 0; k < 6; ++k) {
        if (k == 1 && (done_mask & 1)) continue;
        if (now_min < today_mins[k]) {
            *out_slot = k;
            *out_rem = today_mins[k] - now_min;
            *out_is_jamat = 0;
            *out_is_tom = 0;
            return;
        }
        int f = pr_slot_to_fard(k);
        int ji = pr_slot_to_jamat_idx(k, is_friday);
        if (f >= 0 && ji >= 0 && ((done_mask & (1 << f)) == 0)) {
            int off = jamat_offs ? pr_clamp_jamat_offset(jamat_offs[ji]) : pr_default_jamat_offset(ji);
            int jm_raw = today_mins[k] + off;
            int waqt_end = (k < 5) ? today_mins[k + 1] : 1440;
            int d_ok = (off > 0 && now_min < jm_raw && (k == 5 || (now_min < waqt_end && jm_raw < waqt_end)));
            if (k == 2 && is_friday) {
                int joff = jamat_offs ? pr_clamp_jamat_offset(jamat_offs[5]) : pr_default_jamat_offset(5);
                int jraw = today_mins[2] + joff;
                int j_ok = (joff > 0 && now_min < jraw && now_min < waqt_end && jraw < waqt_end);
                if (j_ok && (!d_ok || jraw <= jm_raw)) {
                    *out_slot = 6;
                    *out_rem = jraw - now_min;
                    *out_is_jamat = 1;
                    *out_is_tom = 0;
                    return;
                }
            }
            if (d_ok) {
                *out_slot = k;
                *out_rem = jm_raw - now_min;
                *out_is_jamat = 1;
                *out_is_tom = 0;
                return;
            }
        }
    }
    *out_slot = 0;
    *out_rem = (1440 - now_min) + tomorrow_fajr;
    *out_is_jamat = 0;
    *out_is_tom = 1;
}

typedef struct {
    int zila_idx;
    int clock_mode;
    int ifb_margin;
    int done_date;
    int done_mask;
    int use_csv;
    int jamat_offs[6];
} PrayerState;

static inline int pr_parse_int_field(const char** pp, const char* end, int* out) {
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

static inline void pr_reset_jamat_defaults(int jamat_offs[6]) {
    for (int i = 0; i < 6; ++i) jamat_offs[i] = pr_default_jamat_offset(i);
}

/* Parses "p1\t..." into st. Returns 1 when date_ok && stored date differs from today_ymd. */
static inline int pr_parse_state_tsv(const char* buf, int n, int today_ymd, int date_ok, PrayerState* st) {
    st->zila_idx = 0;
    st->clock_mode = -1;
    st->ifb_margin = 1;
    st->done_date = today_ymd;
    st->done_mask = 0;
    st->use_csv = 1;
    pr_reset_jamat_defaults(st->jamat_offs);

    if (buf && n >= 4 && buf[0] == 'p' && buf[1] == '1' && buf[2] == '\t') {
        const char* p = buf + 3;
        const char* end = buf + n;
        int z = 0, cm = -1, ifb = 1, dd = today_ymd, dm = 0, uc = 1;
        if (pr_parse_int_field(&p, end, &z) && z >= 0 && z < 64) st->zila_idx = z;
        if (pr_parse_int_field(&p, end, &cm) && cm >= -1 && cm <= 1) st->clock_mode = cm;
        if (pr_parse_int_field(&p, end, &ifb)) st->ifb_margin = ifb ? 1 : 0;
        if (pr_parse_int_field(&p, end, &dd)) st->done_date = dd;
        if (pr_parse_int_field(&p, end, &dm)) st->done_mask = dm & 0x1F;
        if (pr_parse_int_field(&p, end, &uc)) st->use_csv = uc ? 1 : 0;
        for (int i = 0; i < 6; ++i) {
            int jv = 0;
            if (pr_parse_int_field(&p, end, &jv)) st->jamat_offs[i] = pr_clamp_jamat_offset(jv);
        }
    }
    if (date_ok && st->done_date != today_ymd) {
        st->done_date = today_ymd;
        st->done_mask = 0;
        return 1;
    }
    return 0;
}

/* Tabular Kuwaiti Hijri approximation from Gregorian date. */
static inline void gregorian_to_hijri(int y, int m, int d, int* hy, int* hm, int* hd) {
    int jd = (int)(pr_gregorian_jd(y, m, d) + 0.5);
    int l = jd - 1948440 + 10632;
    int n = (l - 1) / 10631;
    l = l - 10631 * n + 354;
    int j = ((10985 - l) / 5316) * ((50 * l) / 17719) + (l / 5670) * ((43 * l) / 15238);
    l = l - ((30 - j) / 15) * ((17719 * j) / 50) - (j / 16) * ((15238 * j) / 43) + 29;
    int mon = (24 * l) / 709;
    int day = l - (709 * mon) / 24;
    int yr = 30 * n + j - 30;
    if (hy) *hy = yr;
    if (hm) *hm = mon;
    if (hd) *hd = day;
}

static inline char pr_tolower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static inline int pr_ci_eq(const char* a, size_t alen, const char* b) {
    size_t i = 0;
    for (; i < alen && b[i]; ++i) {
        if (pr_tolower(a[i]) != pr_tolower(b[i])) return 0;
    }
    return i == alen && b[i] == '\0';
}

static inline int parse_hhmm(const char* s, size_t len, int* out_min) {
    if (!s || len < 4) return 0;
    size_t p = 0;
    while (p < len && s[p] == ' ') ++p;
    while (len > p && s[len - 1] == ' ') --len;
    int hh = 0, mm = 0, d = 0;
    while (p < len && s[p] >= '0' && s[p] <= '9') {
        if (hh < 100) hh = hh * 10 + (s[p] - '0');
        ++p;
        ++d;
    }
    if (d == 0 || p >= len || s[p] != ':') return 0;
    ++p;
    d = 0;
    while (p < len && s[p] >= '0' && s[p] <= '9') {
        if (mm < 100) mm = mm * 10 + (s[p] - '0');
        ++p;
        ++d;
    }
    if (d == 0 || mm < 0 || mm > 59) return 0;

    while (p < len && s[p] == ' ') ++p;
    if (p == len) {
        if (hh < 0 || hh > 23) return 0;
    } else if (p + 2 == len && pr_tolower(s[p + 1]) == 'm') {
        char ap = pr_tolower(s[p]);
        if (hh < 1 || hh > 12 || (ap != 'a' && ap != 'p')) return 0;
        if (ap == 'a') {
            if (hh == 12) hh = 0;
        } else {
            if (hh != 12) hh += 12;
        }
    } else {
        return 0;
    }
    *out_min = hh * 60 + mm;
    return 1;
}

static inline void fmt_mmdd(int month, int day, char out[6]) {
    out[0] = (char)('0' + (month / 10));
    out[1] = (char)('0' + (month % 10));
    out[2] = '-';
    out[3] = (char)('0' + (day / 10));
    out[4] = (char)('0' + (day % 10));
    out[5] = '\0';
}

/* Split comma-separated fields up to max_cols, trimming spaces and surrounding quotes. */
static inline int pr_split_csv_cols(const char* line, size_t len, int max_cols,
                                    const char** cols, size_t* clens) {
    int nc = 0;
    size_t start = 0;
    for (size_t i = 0; i <= len && nc < max_cols; ++i) {
        if (i == len || line[i] == ',') {
            size_t s = start;
            size_t e = i;
            while (s < e && (line[s] == ' ' || line[s] == '\t')) ++s;
            while (e > s && (line[e - 1] == ' ' || line[e - 1] == '\r' || line[e - 1] == '\t')) --e;
            if (e >= s + 2 && line[s] == '"' && line[e - 1] == '"') {
                ++s;
                --e;
            }
            cols[nc] = line + s;
            clens[nc] = e - s;
            ++nc;
            start = i + 1;
        }
    }
    return nc;
}

static inline int pr_extract_mmdd(const char* dp, size_t dl, int* out_m, int* out_d) {
    if (dl >= 10 && dp[4] == '-' && dp[7] == '-') {
        dp += 5;
        dl -= 5;
    }
    if (dl != 5 || dp[2] != '-') return 0;
    if (dp[0] < '0' || dp[0] > '9' || dp[1] < '0' || dp[1] > '9' ||
        dp[3] < '0' || dp[3] > '9' || dp[4] < '0' || dp[4] > '9') {
        return 0;
    }
    int mo = (dp[0] - '0') * 10 + (dp[1] - '0');
    int dy = (dp[3] - '0') * 10 + (dp[4] - '0');
    if (mo < 1 || mo > 12 || dy < 1 || dy > 31) return 0;
    if (out_m) *out_m = mo;
    if (out_d) *out_d = dy;
    return 1;
}

/*
 * Parse single row: "zila,MM-DD,HH:MM,HH:MM,HH:MM,HH:MM,HH:MM,HH:MM"
 * (also accepts YYYY-MM-DD in column 2, quoted cells, and 12h AM/PM).
 * Matches against two dates (today and tomorrow) in one pass: returns bitmask
 * (bit 0 = date 1 matched, bit 1 = date 2 matched).
 */
static inline int match_csv_line_pair(const char* line, size_t len, const char* zila_name,
                               const char* zila_slug, const char expect1[6],
                               const char expect2[6], int out1[6], int out2[6]) {
    const char* cols[8];
    size_t clens[8];
    int nc = pr_split_csv_cols(line, len, 8, cols, clens);
    if (nc < 8) return 0;
    if (!(pr_ci_eq(cols[0], clens[0], zila_name) || pr_ci_eq(cols[0], clens[0], zila_slug))) return 0;

    const char* dp = cols[1];
    size_t dl = clens[1];
    if (dl >= 10 && dp[4] == '-' && dp[7] == '-') {
        dp += 5;
        dl -= 5;
    }
    int mask = 0;
    if (pr_ci_eq(dp, dl, expect1)) mask |= 1;
    if (pr_ci_eq(dp, dl, expect2)) mask |= 2;
    if (!mask) return 0;

    int parsed[6];
    for (int k = 0; k < 6; ++k) {
        if (!parse_hhmm(cols[2 + k], clens[2 + k], &parsed[k])) return 0;
        if (k > 0 && parsed[k] <= parsed[k - 1]) return 0;
    }
    if (mask & 1) {
        for (int k = 0; k < 6; ++k) out1[k] = parsed[k];
    }
    if (mask & 2) {
        for (int k = 0; k < 6; ++k) out2[k] = parsed[k];
    }
    return mask;
}

typedef int (*pr_chunk_read_fn)(void* ctx, int off, char* buf, int cap);

static inline int pr_parse_row_zila_mmdd(const char* line, size_t len, const char* zila_name,
                                         const char* zila_slug, char out_mmdd[6]) {
    const char* cols[2];
    size_t clens[2];
    if (pr_split_csv_cols(line, len, 2, cols, clens) < 2) return 0;
    if (!(pr_ci_eq(cols[0], clens[0], zila_name) || pr_ci_eq(cols[0], clens[0], zila_slug))) return 0;
    int mo = 0, dy = 0;
    if (!pr_extract_mmdd(cols[1], clens[1], &mo, &dy)) return 0;
    fmt_mmdd(mo, dy, out_mmdd);
    return 1;
}

static inline int pr_cmp_mmdd(const char* a, const char* b) {
    for (int i = 0; i < 5; ++i) {
        if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i];
    }
    return 0;
}

/* Safe sorted-CSV fast-seek starting from month >= 2. */
static inline void pr_try_seek_csv(pr_chunk_read_fn read_fn, void* ctx,
                                   const char* zila_name, const char* zila_slug,
                                   int m1, int d1, const char expect1[6],
                                   int* io_off, size_t* io_carry_len, int* io_tried_seek) {
    if (*io_tried_seek || m1 < 2) return;
    *io_tried_seek = 1;
    int est = ((m1 - 1) * 28 + (d1 - 1)) * 44;
    if (est <= *io_off) return;
    char probe[256];
    int pg = read_fn(ctx, est, probe, (int)sizeof(probe));
    if (pg <= 0) return;
    int nl = 0;
    while (nl < pg && probe[nl] != '\n') ++nl;
    if (nl + 1 >= pg) return;
    int nl2 = nl + 1;
    while (nl2 < pg && probe[nl2] != '\n') ++nl2;
    char mmdd[6];
    if (pr_parse_row_zila_mmdd(probe + nl + 1, (size_t)(nl2 - (nl + 1)), zila_name, zila_slug, mmdd) &&
        pr_cmp_mmdd(mmdd, expect1) <= 0) {
        *io_off = est + nl + 1;
        *io_carry_len = 0;
    }
}

typedef int (*pr_csv_line_fn)(const char* line, size_t len, void* udata, int* out_primary_found);

/* Shared streaming CSV scanner (~2.6 KB stack, unified across pair + month lookups). */
static inline void pr_scan_csv_lines(pr_chunk_read_fn read_fn, void* ctx,
                                     const char* zila_name, const char* zila_slug,
                                     int seek_m, int seek_d,
                                     pr_csv_line_fn on_line, void* udata) {
    char expect1[6];
    fmt_mmdd(seek_m, seek_d, expect1);
    char chunk[2049];
    char carry[256];
    size_t carry_len = 0;
    int off = 0;
    int tried_seek = 0;
    int primary_found = 0;
    for (;;) {
        int got = read_fn(ctx, off, chunk, (int)sizeof(chunk));
        if (got <= 0) break;
        off += got;
        int pos = 0;
        for (int i = 0; i < got; ++i) {
            if (chunk[i] == '\n') {
                size_t seg = (size_t)(i - pos);
                if (carry_len + seg < sizeof(carry)) {
                    for (size_t j = 0; j < seg; ++j) carry[carry_len++] = chunk[pos + (int)j];
                    if (on_line(carry, carry_len, udata, &primary_found)) return;
                }
                carry_len = 0;
                pos = i + 1;
            }
        }
        int rem = got - pos;
        if (rem > 0) {
            if (carry_len + (size_t)rem >= sizeof(carry)) {
                carry_len = 0;
            } else {
                for (int j = 0; j < rem; ++j) carry[carry_len++] = chunk[pos + j];
            }
        }
        if (!primary_found && got == (int)sizeof(chunk) - 1) {
            pr_try_seek_csv(read_fn, ctx, zila_name, zila_slug, seek_m, seek_d, expect1,
                            &off, &carry_len, &tried_seek);
        }
    }
    if (carry_len > 0) {
        (void)on_line(carry, carry_len, udata, &primary_found);
    }
}

typedef struct {
    const char* zila_name;
    const char* zila_slug;
    char expect1[6];
    char expect2[6];
    int* out1;
    int* out2;
    int found;
} PrScanPairCtx;

static inline int pr_on_pair_line(const char* line, size_t len, void* udata, int* out_primary_found) {
    PrScanPairCtx* s = (PrScanPairCtx*)udata;
    s->found |= match_csv_line_pair(line, len, s->zila_name, s->zila_slug,
                                    s->expect1, s->expect2, s->out1, s->out2);
    if (s->found & 1) *out_primary_found = 1;
    return s->found == 3;
}

static inline int pr_scan_csv_stream(pr_chunk_read_fn read_fn, void* ctx,
                                     const char* zila_name, const char* zila_slug,
                                     int m1, int d1, int out1[6],
                                     int m2, int d2, int out2[6]) {
    if (!read_fn) return 0;
    PrScanPairCtx st;
    st.zila_name = zila_name;
    st.zila_slug = zila_slug;
    fmt_mmdd(m1, d1, st.expect1);
    fmt_mmdd(m2, d2, st.expect2);
    st.out1 = out1;
    st.out2 = out2;
    st.found = 0;
    pr_scan_csv_lines(read_fn, ctx, zila_name, zila_slug, m1, d1, pr_on_pair_line, &st);
    return st.found;
}

static inline void pr_store_month_row(const char* line, size_t len,
                                      const char* zila_name, const char* zila_slug,
                                      int target_m, int dim, int next_m,
                                      int month_mins[31][6], uint32_t* io_mask,
                                      int* out_next_d1_fajr) {
    const char* cols[8];
    size_t clens[8];
    if (pr_split_csv_cols(line, len, 8, cols, clens) < 8) return;
    if (!(pr_ci_eq(cols[0], clens[0], zila_name) || pr_ci_eq(cols[0], clens[0], zila_slug))) return;
    int mo = 0, dy = 0;
    if (!pr_extract_mmdd(cols[1], clens[1], &mo, &dy)) return;
    int want_cur = (mo == target_m && dy >= 1 && dy <= dim);
    int want_nxt = (out_next_d1_fajr && mo == next_m && dy == 1);
    if (!want_cur && !want_nxt) return;

    int parsed[6];
    for (int k = 0; k < 6; ++k) {
        if (!parse_hhmm(cols[2 + k], clens[2 + k], &parsed[k])) return;
        if (k > 0 && parsed[k] <= parsed[k - 1]) return;
    }
    if (want_cur) {
        for (int k = 0; k < 6; ++k) month_mins[dy - 1][k] = parsed[k];
        *io_mask |= (1u << (dy - 1));
    }
    if (want_nxt) *out_next_d1_fajr = parsed[0];
}

typedef struct {
    const char* zila_name;
    const char* zila_slug;
    int target_m;
    int dim;
    int next_m;
    int (*month_mins)[6];
    uint32_t valid_mask;
    uint32_t full_mask;
    int* out_next_d1_fajr;
} PrScanMonthCtx;

static inline int pr_on_month_line(const char* line, size_t len, void* udata, int* out_primary_found) {
    PrScanMonthCtx* s = (PrScanMonthCtx*)udata;
    pr_store_month_row(line, len, s->zila_name, s->zila_slug,
                       s->target_m, s->dim, s->next_m,
                       s->month_mins, &s->valid_mask, s->out_next_d1_fajr);
    if (s->valid_mask != 0) *out_primary_found = 1;
    return s->valid_mask == s->full_mask && (!s->out_next_d1_fajr || *s->out_next_d1_fajr >= 0);
}

/* Single-pass month loader: populates month_mins[0..dim-1] + optional next_m day-1 Fajr. */
static inline uint32_t pr_scan_csv_month(pr_chunk_read_fn read_fn, void* ctx,
                                         const char* zila_name, const char* zila_slug,
                                         int target_m, int dim, int next_m,
                                         int month_mins[31][6], int* out_next_d1_fajr) {
    if (!read_fn || dim < 28 || dim > 31) return 0;
    if (out_next_d1_fajr) *out_next_d1_fajr = -1;
    PrScanMonthCtx st;
    st.zila_name = zila_name;
    st.zila_slug = zila_slug;
    st.target_m = target_m;
    st.dim = dim;
    st.next_m = next_m;
    st.month_mins = month_mins;
    st.valid_mask = 0;
    st.full_mask = (dim == 31) ? 0x7FFFFFFFu : ((1u << dim) - 1u);
    st.out_next_d1_fajr = out_next_d1_fajr;
    pr_scan_csv_lines(read_fn, ctx, zila_name, zila_slug, target_m, 1, pr_on_month_line, &st);
    return st.valid_mask;
}

typedef struct {
    const avocado_plugin_api_t* api;
    const char* rel_sd_path;
} PrSdReadCtx;

static inline int pr_plugin_read_chunk(void* vctx, int off, char* buf, int cap) {
    const PrSdReadCtx* c = (const PrSdReadCtx*)vctx;
    return c->api->read_sd_file(c->api->host, c->rel_sd_path, off, buf, cap);
}

static inline int lookup_sd_csv_pair(const avocado_plugin_api_t* api, const char* rel_sd_path,
                                     const char* zila_name, const char* zila_slug,
                                     int m1, int d1, int out1[6],
                                     int m2, int d2, int out2[6]) {
    if (!api || api->ext3_magic != AVOCADO_PLUGIN_EXT3_MAGIC || !api->read_sd_file) return 0;
    PrSdReadCtx ctx;
    ctx.api = api;
    ctx.rel_sd_path = rel_sd_path;
    return pr_scan_csv_stream(pr_plugin_read_chunk, &ctx, zila_name, zila_slug,
                              m1, d1, out1, m2, d2, out2);
}

static inline uint32_t lookup_sd_csv_month(const avocado_plugin_api_t* api, const char* rel_sd_path,
                                           const char* zila_name, const char* zila_slug,
                                           int target_m, int dim, int next_m,
                                           int month_mins[31][6], int* out_next_d1_fajr) {
    if (!api || api->ext3_magic != AVOCADO_PLUGIN_EXT3_MAGIC || !api->read_sd_file) return 0;
    PrSdReadCtx ctx;
    ctx.api = api;
    ctx.rel_sd_path = rel_sd_path;
    return pr_scan_csv_month(pr_plugin_read_chunk, &ctx, zila_name, zila_slug,
                             target_m, dim, next_m, month_mins, out_next_d1_fajr);
}

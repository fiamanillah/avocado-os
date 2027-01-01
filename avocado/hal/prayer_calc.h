#pragma once
#include "avocado_plugin_api.h"
#include <stddef.h>
#include <stdint.h>

/*
 * Self-contained pure-C Hanafi prayer calculator (Karachi 18/18 deg, Asr 2x shadow)
 * + Kuwaiti tabular Hijri date + 2 KB streaming SD CSV matcher (zero libm/malloc).
 */

#define PR_PI      3.14159265358979323846
#define PR_HALF_PI 1.57079632679489661923
#define PR_TWO_PI  6.28318530717958647692
#define PR_D2R     0.01745329251994329577
#define PR_R2D     57.2957795130823208768

static inline double pr_abs(double x) { return (x < 0.0) ? -x : x; }

static inline double pr_clamp(double x, double lo, double hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

static inline double pr_fix_deg(double d) {
    double r = d - ((double)(int)(d / 360.0)) * 360.0;
    if (r < 0.0) r += 360.0;
    return r;
}

static inline double pr_sqrt(double x) {
    if (x <= 0.0) return 0.0;
    double g = (x > 1.0) ? (x * 0.5) : 0.75;
    for (int i = 0; i < 12; ++i) {
        g = 0.5 * (g + x / g);
    }
    return g;
}

static inline double pr_sin_rad(double r) {
    double k = (double)(int)(r / PR_TWO_PI + (r >= 0.0 ? 0.5 : -0.5));
    double x = r - k * PR_TWO_PI;
    int neg = 0;
    if (x < 0.0) {
        x = -x;
        neg = 1;
    }
    if (x > PR_HALF_PI) x = PR_PI - x;
    double x2 = x * x;
    double s = x * (1.0 - (x2 / 6.0) * (1.0 - (x2 / 20.0) *
               (1.0 - (x2 / 42.0) * (1.0 - (x2 / 72.0) * (1.0 - x2 / 110.0)))));
    return neg ? -s : s;
}

static inline double pr_cos_rad(double r) { return pr_sin_rad(r + PR_HALF_PI); }
static inline double pr_sin_deg(double d) { return pr_sin_rad(d * PR_D2R); }
static inline double pr_cos_deg(double d) { return pr_cos_rad(d * PR_D2R); }

static inline double pr_tan_rad(double r) {
    double c = pr_cos_rad(r);
    if (pr_abs(c) < 1e-12) return (c >= 0.0) ? 1e12 : -1e12;
    return pr_sin_rad(r) / c;
}

static inline double pr_atan_small(double u) {
    double u2 = u * u;
    double term = u;
    double sum = u;
    for (int k = 1; k <= 9; ++k) {
        term = -term * u2;
        sum += term / (double)(2 * k + 1);
    }
    return sum;
}

static inline double pr_atan_unit_pos(double x) {
    if (x > 1.0) return PR_HALF_PI - pr_atan_unit_pos(1.0 / x);
    if (x > 0.41421356237309505) {
        return (PR_PI * 0.25) + pr_atan_small((x - 1.0) / (x + 1.0));
    }
    return pr_atan_small(x);
}

static inline double pr_atan(double x) {
    return (x < 0.0) ? -pr_atan_unit_pos(-x) : pr_atan_unit_pos(x);
}

static inline double pr_atan2(double y, double x) {
    if (x > 0.0) return pr_atan(y / x);
    if (x < 0.0) return pr_atan(y / x) + ((y >= 0.0) ? PR_PI : -PR_PI);
    if (y > 0.0) return PR_HALF_PI;
    if (y < 0.0) return -PR_HALF_PI;
    return 0.0;
}

static inline double pr_asin(double x) {
    x = pr_clamp(x, -1.0, 1.0);
    return pr_atan2(x, pr_sqrt(1.0 - x * x));
}

static inline double pr_acos(double x) { return PR_HALF_PI - pr_asin(x); }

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

static inline int pr_round_min(double hr) {
    int m = (int)(hr * 60.0 + (hr >= 0.0 ? 0.5 : -0.5));
    while (m < 0) m += 1440;
    while (m >= 1440) m -= 1440;
    return m;
}

/*
 * Computes [0]=Fajr, [1]=Sunrise, [2]=Dhuhr, [3]=Asr(Hanafi), [4]=Maghrib, [5]=Isha
 * in minutes since local midnight for UTC+tz_hours (Bangladesh = 6.0).
 */
static inline void compute_hanafi_times(int year, int month, int day,
                                 int32_t lat_e4, int32_t lon_e4,
                                 double tz_hours, int ifb_margins,
                                 int out_mins[6]) {
    double lat = (double)lat_e4 / 10000.0;
    double lon = (double)lon_e4 / 10000.0;
    double jd = pr_gregorian_jd(year, month, day) + 0.5 - tz_hours / 24.0;
    double n = jd - 2451545.0;

    double g = pr_fix_deg(357.529 + 0.98560028 * n);
    double q = pr_fix_deg(280.459 + 0.98564736 * n);
    double L = pr_fix_deg(q + 1.915 * pr_sin_deg(g) + 0.020 * pr_sin_deg(2.0 * g));
    double e = 23.439 - 0.00000036 * n;

    double ra_deg = pr_atan2(pr_cos_deg(e) * pr_sin_deg(L), pr_cos_deg(L)) * PR_R2D;
    ra_deg = pr_fix_deg(ra_deg);
    double ra_hr = ra_deg / 15.0;
    double eqt = (q / 15.0) - ra_hr;
    while (eqt > 12.0) eqt -= 24.0;
    while (eqt < -12.0) eqt += 24.0;

    double decl = pr_asin(pr_sin_deg(e) * pr_sin_deg(L));
    double dhuhr = 12.0 + tz_hours - (lon / 15.0) - eqt;

    double slat = pr_sin_deg(lat);
    double clat = pr_cos_deg(lat);
    double sdecl = pr_sin_rad(decl);
    double cdecl = pr_cos_rad(decl);
    double denom = clat * cdecl;
    if (pr_abs(denom) < 1e-12) denom = 1e-12;

    /* sin(18 deg) = 0.3090169943749474, sin(0.833 deg) = 0.01453808050249695; Karachi uses 18 deg for both Fajr and Isha. */
    double t_fajr = pr_acos(pr_clamp((-0.3090169943749474 - slat * sdecl) / denom, -1.0, 1.0)) * PR_R2D / 15.0;
    double t_sun  = pr_acos(pr_clamp((-0.01453808050249695 - slat * sdecl) / denom, -1.0, 1.0)) * PR_R2D / 15.0;
    double t_isha = t_fajr;

    double asr_alt = pr_atan(1.0 / (2.0 + pr_tan_rad(pr_abs(lat * PR_D2R - decl))));
    double t_asr = pr_acos(pr_clamp((pr_sin_rad(asr_alt) - slat * sdecl) / denom, -1.0, 1.0)) * PR_R2D / 15.0;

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

static inline int pr_slot_to_fard(int k) {
    if (k == 0) return 0;
    if (k >= 2 && k <= 5) return k - 1;
    return -1;
}

static inline int pr_default_jamat_offset(int fard) {
    static const int kDef[5] = {20, 30, 15, 5, 30};
    return (fard >= 0 && fard < 5) ? kDef[fard] : 0;
}

static inline int pr_clamp_jamat_offset(int off) {
    if (off < 0) return 0;
    if (off > 90) return 90;
    return off;
}

static inline int pr_jamat_min(int k, const int adhan_mins[6], const int jamat_offs[5]) {
    int f = pr_slot_to_fard(k);
    if (f < 0) return -1;
    int off = jamat_offs ? pr_clamp_jamat_offset(jamat_offs[f]) : pr_default_jamat_offset(f);
    return (adhan_mins[k] + off) % 1440;
}

/* Future prayers (before Adhan start) cannot be marked completed. */
static inline int pr_can_mark_prayer(int k, int now_min, const int today_mins[6], int has_rtc) {
    if (pr_slot_to_fard(k) < 0) return 0;
    if (has_rtc && now_min < today_mins[k]) return 0;
    return 1;
}

/*
 * Computes the next upcoming prayer event (Adhan, Sunrise, or active-waqt Jamat).
 * Between Adhan and Jamat (while prayer is not marked done), targets Jamat.
 */
static inline void pr_compute_next_event(int now_min, const int today_mins[6],
                                         int tomorrow_fajr, const int jamat_offs[5],
                                         int done_mask, int* out_slot, int* out_rem,
                                         int* out_is_jamat, int* out_is_tom) {
    for (int k = 0; k < 6; ++k) {
        if (now_min < today_mins[k]) {
            *out_slot = k;
            *out_rem = today_mins[k] - now_min;
            *out_is_jamat = 0;
            *out_is_tom = 0;
            return;
        }
        int f = pr_slot_to_fard(k);
        if (f >= 0 && ((done_mask & (1 << f)) == 0)) {
            int off = jamat_offs ? pr_clamp_jamat_offset(jamat_offs[f]) : pr_default_jamat_offset(f);
            int jm_raw = today_mins[k] + off;
            int waqt_end = (k < 5) ? today_mins[k + 1] : 1440;
            if (off > 0 && now_min < jm_raw && (k == 5 || (now_min < waqt_end && jm_raw < waqt_end))) {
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
    int jamat_offs[5];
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

static inline void pr_reset_jamat_defaults(int jamat_offs[5]) {
    for (int i = 0; i < 5; ++i) jamat_offs[i] = pr_default_jamat_offset(i);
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
        for (int i = 0; i < 5; ++i) {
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
    int nc = 0;
    size_t start = 0;
    for (size_t i = 0; i <= len && nc < 8; ++i) {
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
    if (nc < 8) return 0;
    if (!(pr_ci_eq(cols[0], clens[0], zila_name) || pr_ci_eq(cols[0], clens[0], zila_slug))) return 0;

    /* Date match: MM-DD or suffix -MM-DD from YYYY-MM-DD */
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
    }
    if (mask & 1) {
        for (int k = 0; k < 6; ++k) out1[k] = parsed[k];
    }
    if (mask & 2) {
        for (int k = 0; k < 6; ++k) out2[k] = parsed[k];
    }
    return mask;
}

/*
 * Re-entrant 2 KB stack-buffered CSV stream matcher shared by plugin and Home screen.
 * Finds both (m1,d1) and (m2,d2) in one pass; returns bitmask (1 = today, 2 = tomorrow).
 */
typedef int (*pr_chunk_read_fn)(void* ctx, int off, char* buf, int cap);

static inline int pr_parse_row_zila_mmdd(const char* line, size_t len, const char* zila_name,
                                         const char* zila_slug, char out_mmdd[6]) {
    const char* cols[2];
    size_t clens[2];
    int nc = 0;
    size_t start = 0;
    for (size_t i = 0; i <= len && nc < 2; ++i) {
        if (i == len || line[i] == ',') {
            size_t s = start;
            size_t e = i;
            while (s < e && (line[s] == ' ' || line[s] == '\t')) ++s;
            while (e > s && (line[e - 1] == ' ' || line[e - 1] == '\r' || line[e - 1] == '\t')) --e;
            if (e >= s + 2 && line[s] == '"' && line[e - 1] == '"') { ++s; --e; }
            cols[nc] = line + s;
            clens[nc] = e - s;
            ++nc;
            start = i + 1;
        }
    }
    if (nc < 2) return 0;
    if (!(pr_ci_eq(cols[0], clens[0], zila_name) || pr_ci_eq(cols[0], clens[0], zila_slug))) return 0;
    const char* dp = cols[1];
    size_t dl = clens[1];
    if (dl >= 10 && dp[4] == '-' && dp[7] == '-') { dp += 5; dl -= 5; }
    if (dl != 5 || dp[2] != '-') return 0;
    for (int i = 0; i < 5; ++i) out_mmdd[i] = dp[i];
    out_mmdd[5] = '\0';
    return 1;
}

static inline int pr_cmp_mmdd(const char* a, const char* b) {
    for (int i = 0; i < 5; ++i) {
        if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i];
    }
    return 0;
}

static inline int pr_scan_csv_stream(pr_chunk_read_fn read_fn, void* ctx,
                                     const char* zila_name, const char* zila_slug,
                                     int m1, int d1, int out1[6],
                                     int m2, int d2, int out2[6]) {
    if (!read_fn) return 0;
    char expect1[6], expect2[6];
    fmt_mmdd(m1, d1, expect1);
    fmt_mmdd(m2, d2, expect2);

    char chunk[2049];
    char carry[256];
    size_t carry_len = 0;
    int off = 0;
    int found = 0;
    int tried_seek = 0;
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
                    found |= match_csv_line_pair(carry, carry_len, zila_name, zila_slug,
                                                 expect1, expect2, out1, out2);
                    if (found == 3) return found;
                }
                carry_len = 0;
                pos = i + 1;
            }
        }
        int rem = got - pos;
        if (rem > 0) {
            if (carry_len + (size_t)rem >= sizeof(carry)) {
                carry_len = 0; /* oversized malformed line: discard */
            } else {
                for (int j = 0; j < rem; ++j) carry[carry_len++] = chunk[pos + j];
            }
        }
        /* Sorted single-district fast-path: skip ahead on months >= 3 instead of scanning Jan..target linearly. */
        if (!tried_seek && !(found & 1) && got == (int)sizeof(chunk) - 1 && m1 >= 3) {
            tried_seek = 1;
            int est = ((m1 - 1) * 28 + (d1 - 1)) * 44;
            if (est > off) {
                char probe[256];
                int pg = read_fn(ctx, est, probe, (int)sizeof(probe));
                if (pg > 0) {
                    int nl = 0;
                    while (nl < pg && probe[nl] != '\n') ++nl;
                    if (nl + 1 < pg) {
                        int nl2 = nl + 1;
                        while (nl2 < pg && probe[nl2] != '\n') ++nl2;
                        char mmdd[6];
                        if (pr_parse_row_zila_mmdd(probe + nl + 1, (size_t)(nl2 - (nl + 1)),
                                                   zila_name, zila_slug, mmdd) &&
                            pr_cmp_mmdd(mmdd, expect1) <= 0) {
                            off = est + nl + 1;
                            carry_len = 0;
                        }
                    }
                }
            }
        }
    }
    if (carry_len > 0) {
        found |= match_csv_line_pair(carry, carry_len, zila_name, zila_slug,
                                     expect1, expect2, out1, out2);
    }
    return found;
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

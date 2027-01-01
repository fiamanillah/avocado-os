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

    double t_fajr = pr_acos(pr_clamp((-pr_sin_deg(18.0) - slat * sdecl) / denom, -1.0, 1.0)) * PR_R2D / 15.0;
    double t_sun  = pr_acos(pr_clamp((-pr_sin_deg(0.833) - slat * sdecl) / denom, -1.0, 1.0)) * PR_R2D / 15.0;
    double t_isha = pr_acos(pr_clamp((-pr_sin_deg(18.0) - slat * sdecl) / denom, -1.0, 1.0)) * PR_R2D / 15.0;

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
 * Zero-heap single-pass streaming SD CSV lookup using an 8 KB chunk buffer.
 * Finds both (m1,d1) and (m2,d2) in one scan; returns bitmask (1 = today, 2 = tomorrow).
 */
static inline int lookup_sd_csv_pair(const avocado_plugin_api_t* api, const char* rel_sd_path,
                              const char* zila_name, const char* zila_slug,
                              int m1, int d1, int out1[6],
                              int m2, int d2, int out2[6]) {
    if (!api || api->ext3_magic != AVOCADO_PLUGIN_EXT3_MAGIC || !api->read_sd_file) return 0;
    char expect1[6], expect2[6];
    fmt_mmdd(m1, d1, expect1);
    fmt_mmdd(m2, d2, expect2);

    static char chunk[8193];
    static char carry[256];
    size_t carry_len = 0;
    int off = 0;
    int found = 0;
    for (;;) {
        int got = api->read_sd_file(api->host, rel_sd_path, off, chunk, (int)sizeof(chunk));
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
    }
    if (carry_len > 0) {
        found |= match_csv_line_pair(carry, carry_len, zila_name, zila_slug,
                                     expect1, expect2, out1, out2);
    }
    return found;
}

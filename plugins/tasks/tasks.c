#include "../../avocado/hal/avocado_plugin_api.h"
#include "../common/plugin_ui.h"
#include <stddef.h>
#include <stdint.h>

#define MAX_TASKS 120
#define MAX_TITLE 56
#define MAX_DAY_HISTORY 60
#define MAX_PAGE_ROWS 8
#define IO_BUF_CAP 14336

#define BULLET_UTF8 "\xE2\x80\xA2" /* U+2022 bullet */
#define DONE_MARK   "ok"         /* ASCII mark guaranteed in every fontpack */

enum {
    VIEW_MAIN = 0,
    VIEW_CALENDAR = 1,
    VIEW_TASK_MENU = 2,
    VIEW_OPTIONS = 3,
};

enum {
    SCOPE_DAY = 0,
    SCOPE_INBOX = 1,
    SCOPE_ALL = 2,
};

enum {
    FILTER_ALL = 0,
    FILTER_OPEN = 1,
    FILTER_DONE = 2,
};

enum {
    REPEAT_NONE = 0,
    REPEAT_DAILY = 1,
    REPEAT_WEEKDAYS = 2,
    REPEAT_WEEKLY = 3,
};

typedef struct {
    int32_t ymd;    /* 0 = Inbox (undated), or YYYYMMDD */
    uint8_t done;   /* 0 | 1 */
    uint8_t prio;   /* 1=Low, 2=Medium, 3=Urgent */
    uint8_t repeat; /* REPEAT_* */
    char title[MAX_TITLE];
} TaskItem;

typedef struct {
    int32_t ymd;
    uint16_t done;
    uint16_t total;
} DayHistory;

static const char* const kWeekSun[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
static const char* const kWeekMon[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
static const char* const kShortMonths[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};
static const char* const kFullMonths[12] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};
static const char* const kPrioLabels[3] = {
    BULLET_UTF8 " Low",
    BULLET_UTF8 BULLET_UTF8 " Medium",
    BULLET_UTF8 BULLET_UTF8 BULLET_UTF8 " Urgent"
};

static const avocado_plugin_api_t* api;

/* Task & daily history storage */
static TaskItem tasks[MAX_TASKS];
static int task_count;
static DayHistory history[MAX_DAY_HISTORY];
static int hist_count;

/* Persisted user settings & stats */
static int opt_start_view;    /* 0=Today, 1=Inbox, 2=All, 3=Calendar */
static int opt_rollover;      /* 0=Keep on day, 1=Move missed open tasks to Today */
static int opt_week_mon;      /* 0=Sun, 1=Mon */
static int opt_hide_done;     /* 0=Show at bottom, 1=Hide in Day view */
static int opt_default_prio;  /* 1=Low, 2=Medium, 3=Urgent */
static int total_done_ever;

/* Runtime navigation state */
static int view_mode;
static int scope_mode;
static int filter_mode;
static int page;
static int today_ymd;
static int view_ymd;
static int cal_y;
static int cal_m;
static int menu_task_idx;
static int cal_pick_task_idx;
static char status_msg[72];

/* Shared static serialization buffer keeps I/O off the RISC-V stack */
static char task_io_buf[IO_BUF_CAP];

static void render(void);

/* ---- Compact Formatting & Parsing Helpers ------------------------------ */

static char* put_dots(char* p, char* end, int level) {
    int n = (level < 1) ? 1 : (level > 3 ? 3 : level);
    for (int i = 0; i < n; ++i) p = pui_put_str(p, end, BULLET_UTF8);
    return p;
}

static int parse_int_span(const char* p, int len, int* ok) {
    int sign = 1;
    int i = 0;
    int val = 0;
    int digits = 0;
    if (len > 0 && p[0] == '-') {
        sign = -1;
        i = 1;
    }
    while (i < len && p[i] >= '0' && p[i] <= '9') {
        val = val * 10 + (p[i] - '0');
        digits = 1;
        ++i;
    }
    if (ok) *ok = (digits && i == len) ? 1 : 0;
    return val * sign;
}

static void trim_title(char* dst, size_t cap, const char* src) {
    if (!src) {
        if (cap) dst[0] = '\0';
        return;
    }
    while (*src == ' ' || *src == '\t') ++src;
    size_t n = 0;
    while (n + 1 < cap && src[n]) {
        unsigned char c = (unsigned char)src[n];
        dst[n++] = (c == '\t' || c == '\n' || c == '\r' || c < 0x20) ? ' ' : (char)c;
    }
    while (n > 0 && dst[n - 1] == ' ') --n;
    dst[n] = '\0';
}

static int clamp_prio(int p) { return (p < 1) ? 1 : (p > 3 ? 3 : p); }
static int clamp_repeat(int r) { return (r < 0 || r > 3) ? 0 : r; }

/* ---- Pure Integer Gregorian Calendar Math ------------------------------ */

static int is_leap_year(int y) {
    return (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)) ? 1 : 0;
}

static int days_in_month(int y, int m) {
    static const int kDim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) return 30;
    return kDim[m - 1] + ((m == 2 && is_leap_year(y)) ? 1 : 0);
}

static int ymd_pack(int y, int m, int d) { return y * 10000 + m * 100 + d; }

static int is_valid_ymd(int ymd) {
    int y = ymd / 10000;
    int m = (ymd / 100) % 100;
    int d = ymd % 100;
    if (y < 1970 || y > 2199 || m < 1 || m > 12) return 0;
    return (d >= 1 && d <= days_in_month(y, m)) ? 1 : 0;
}

static void ymd_unpack(int ymd, int* y, int* m, int* d) {
    if (!is_valid_ymd(ymd)) ymd = 20270101;
    if (y) *y = ymd / 10000;
    if (m) *m = (ymd / 100) % 100;
    if (d) *d = ymd % 100;
}

static int ymd_to_serial(int y, int m, int d) {
    y -= (m <= 2);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void serial_to_ymd(int z, int* y, int* m, int* d) {
    z += 719468;
    const int era = (z >= 0 ? z : z - 146096) / 146097;
    const int doe = z - era * 146097;
    const int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int yr = yoe + era * 400;
    const int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int mp = (5 * doy + 2) / 153;
    const int dy = doy - (153 * mp + 2) / 5 + 1;
    const int mo = mp + (mp < 10 ? 3 : -9);
    yr += (mo <= 2);
    if (y) *y = yr;
    if (m) *m = mo;
    if (d) *d = dy;
}

static int day_of_week(int y, int m, int d) {
    int w = (ymd_to_serial(y, m, d) + 4) % 7;
    if (w < 0) w += 7;
    return w;
}

static int add_days_ymd(int ymd, int delta) {
    int y, m, d;
    ymd_unpack(ymd, &y, &m, &d);
    serial_to_ymd(ymd_to_serial(y, m, d) + delta, &y, &m, &d);
    return ymd_pack(y, m, d);
}

static void shift_month(int* y, int* m, int delta_months) {
    int total = (*y) * 12 + (*m - 1) + delta_months;
    if (total < 1970 * 12) total = 1970 * 12;
    if (total > 2199 * 12 + 11) total = 2199 * 12 + 11;
    *y = total / 12;
    *m = (total % 12) + 1;
}

static int read_today_ymd(void) {
    int y = 0, m = 0, d = 0;
    if (api && api->get_date && api->get_date(api->host, &y, &m, &d) == 0) {
        int packed = ymd_pack(y, m, d);
        if (is_valid_ymd(packed)) return packed;
    }
    return 20270101;
}

static void format_date_long(int ymd, char* out, size_t cap) {
    int y, m, d;
    ymd_unpack(ymd, &y, &m, &d);
    int dow = day_of_week(y, m, d);
    char* end = out + cap;
    char* p = pui_put_str(out, end, kWeekSun[dow]);
    p = pui_put_str(p, end, ", ");
    p = pui_put_int(p, end, d);
    p = pui_put_str(p, end, " ");
    p = pui_put_str(p, end, kShortMonths[m - 1]);
    p = pui_put_str(p, end, " ");
    p = pui_put_int(p, end, y);
    *p = '\0';
}

static void format_date_short(int ymd, char* out, size_t cap) {
    if (ymd <= 0) { pui_str_copy(out, cap, "Inbox"); return; }
    if (ymd == today_ymd) { pui_str_copy(out, cap, "Today"); return; }
    if (ymd == add_days_ymd(today_ymd, 1)) { pui_str_copy(out, cap, "Tomorrow"); return; }
    int y, m, d;
    ymd_unpack(ymd, &y, &m, &d);
    char* end = out + cap;
    char* p = pui_put_int(out, end, d);
    p = pui_put_str(p, end, " ");
    p = pui_put_str(p, end, kShortMonths[m - 1]);
    *p = '\0';
}

/* ---- Daily History & Streak Tracking ----------------------------------- */

static int find_history_idx(int ymd) {
    for (int i = 0; i < hist_count; ++i) {
        if (history[i].ymd == ymd) return i;
    }
    return -1;
}

static void record_history_delta(int ymd, int d_done, int d_total) {
    if (ymd <= 0 || !is_valid_ymd(ymd)) return;
    int hi = find_history_idx(ymd);
    if (hi < 0) {
        if (d_done <= 0 && d_total <= 0) return;
        if (hist_count >= MAX_DAY_HISTORY) {
            if (ymd < history[0].ymd) return;
            for (int i = 0; i + 1 < hist_count; ++i) history[i] = history[i + 1];
            --hist_count;
        }
        hi = hist_count;
        while (hi > 0 && history[hi - 1].ymd > ymd) {
            history[hi] = history[hi - 1];
            --hi;
        }
        history[hi].ymd = ymd;
        history[hi].done = 0;
        history[hi].total = 0;
        ++hist_count;
    }
    int nd = (int)history[hi].done + d_done;
    int nt = (int)history[hi].total + d_total;
    if (nd < 0) nd = 0;
    if (nt < 0) nt = 0;
    if (nd > nt) nt = nd;
    history[hi].done = (uint16_t)nd;
    history[hi].total = (uint16_t)nt;
}

static void reconcile_missing_history(void) {
    for (int i = 0; i < task_count; ++i) {
        int ymd = tasks[i].ymd;
        if (ymd <= 0 || find_history_idx(ymd) >= 0) continue;
        int done_c = 0, tot_c = 0;
        for (int j = 0; j < task_count; ++j) {
            if (tasks[j].ymd == ymd) {
                ++tot_c;
                if (tasks[j].done) ++done_c;
            }
        }
        record_history_delta(ymd, done_c, tot_c);
    }
}

static int is_day_completed_hist(int ymd) {
    int hi = find_history_idx(ymd);
    return (hi >= 0 && history[hi].total > 0 && history[hi].done >= history[hi].total) ? 1 : 0;
}

static int compute_streak(int cur_ymd) {
    int streak = is_day_completed_hist(cur_ymd) ? 1 : 0;
    int check_ymd = add_days_ymd(cur_ymd, -1);
    for (int step = 0; step < MAX_DAY_HISTORY; ++step) {
        if (!is_day_completed_hist(check_ymd)) break;
        ++streak;
        check_ymd = add_days_ymd(check_ymd, -1);
    }
    return streak;
}

/* ---- Bounded TSV Persistence (<= 14 KB) -------------------------------- */

static void save_all(void) {
    char* p = task_io_buf;
    char* end = task_io_buf + sizeof(task_io_buf);

    p = pui_put_str(p, end, "S\t");
    p = pui_put_int(p, end, opt_start_view); p = pui_put_ch(p, end, '\t');
    p = pui_put_int(p, end, opt_rollover);   p = pui_put_ch(p, end, '\t');
    p = pui_put_int(p, end, opt_week_mon);   p = pui_put_ch(p, end, '\t');
    p = pui_put_int(p, end, opt_hide_done);  p = pui_put_ch(p, end, '\t');
    p = pui_put_int(p, end, opt_default_prio); p = pui_put_ch(p, end, '\t');
    p = pui_put_int(p, end, total_done_ever);
    p = pui_put_ch(p, end, '\n');

    /* Reserve room so no task line truncates mid-title and trailing H\t history always fits */
    for (int i = 0; i < task_count; ++i) {
        if (p + 96 >= end) break;
        p = pui_put_str(p, end, "T\t");
        p = pui_put_ch(p, end, tasks[i].done ? '1' : '0'); p = pui_put_ch(p, end, '\t');
        p = pui_put_int(p, end, (int)tasks[i].ymd);       p = pui_put_ch(p, end, '\t');
        p = pui_put_int(p, end, (int)tasks[i].prio);      p = pui_put_ch(p, end, '\t');
        p = pui_put_int(p, end, (int)tasks[i].repeat);    p = pui_put_ch(p, end, '\t');
        p = pui_put_str(p, end, tasks[i].title);
        p = pui_put_ch(p, end, '\n');
    }

    for (int i = 0; i < hist_count; ++i) {
        if (history[i].total == 0 && history[i].done == 0) continue;
        if (p + 28 >= end) break;
        p = pui_put_str(p, end, "H\t");
        p = pui_put_int(p, end, (int)history[i].ymd);   p = pui_put_ch(p, end, '\t');
        p = pui_put_int(p, end, (int)history[i].done);  p = pui_put_ch(p, end, '\t');
        p = pui_put_int(p, end, (int)history[i].total);
        p = pui_put_ch(p, end, '\n');
    }

    *p = '\0';
    api->save_data(api->host, task_io_buf, (int)(p - task_io_buf));
}

static void split_fields(const char* line, int len, const char** ptrs, int* lens, int max_f, int* out_n) {
    int n = 0;
    int start = 0;
    for (int i = 0; i <= len; ++i) {
        if (i == len || line[i] == '\t') {
            if (n < max_f) {
                ptrs[n] = line + start;
                lens[n] = i - start;
                ++n;
            }
            if (n == max_f - 1 && i < len) {
                ptrs[n] = line + i + 1;
                lens[n] = len - (i + 1);
                ++n;
                break;
            }
            start = i + 1;
        }
    }
    *out_n = n;
}

static int next_repeat_ymd(int old_ymd, int rep, int cur_ymd) {
    if (rep == REPEAT_DAILY) return cur_ymd;
    if (rep == REPEAT_WEEKDAYS) {
        int next_ymd = cur_ymd;
        for (int g = 0; g < 7; ++g) {
            int y, m, d;
            ymd_unpack(next_ymd, &y, &m, &d);
            int dow = day_of_week(y, m, d);
            if (dow != 0 && dow != 6) return next_ymd;
            next_ymd = add_days_ymd(next_ymd, 1);
        }
        return cur_ymd;
    }
    int oy, om, od, cy, cm, cd;
    ymd_unpack(old_ymd, &oy, &om, &od);
    ymd_unpack(cur_ymd, &cy, &cm, &cd);
    const int os = ymd_to_serial(oy, om, od);
    const int cs = ymd_to_serial(cy, cm, cd);
    if (os >= cs) return old_ymd;
    const int weeks = (cs - os + 6) / 7;
    int ry, rm, rd;
    serial_to_ymd(os + weeks * 7, &ry, &rm, &rd);
    return ymd_pack(ry, rm, rd);
}

static int run_day_rollover(int cur_ymd) {
    int dirty = 0;
    for (int i = 0; i < task_count; ++i) {
        TaskItem* t = &tasks[i];
        if (t->ymd <= 0 || t->ymd >= cur_ymd) continue;

        if (t->repeat != REPEAT_NONE) {
            /* Recurring tasks always advance across midnight (whether completed or missed). */
            t->ymd = next_repeat_ymd((int)t->ymd, (int)t->repeat, cur_ymd);
            t->done = 0;
            record_history_delta((int)t->ymd, 0, +1);
            dirty = 1;
        } else if (opt_rollover && !t->done) {
            const int old_ymd = (int)t->ymd;
            record_history_delta(old_ymd, 0, -1);
            t->ymd = cur_ymd;
            record_history_delta(cur_ymd, 0, +1);
            dirty = 1;
        }
    }
    return dirty;
}

static void load_all(void) {
    int n = api->load_data(api->host, task_io_buf, (int)sizeof(task_io_buf));
    task_count = 0;
    hist_count = 0;
    opt_start_view = 0;
    opt_rollover = 1;
    opt_week_mon = 0;
    opt_hide_done = 0;
    opt_default_prio = 1;
    total_done_ever = 0;
    status_msg[0] = '\0';

    if (n <= 0) {
        /* Seed sample items in RAM without wearing SD on a first-time peek. */
        task_count = 3;
        tasks[0].ymd = today_ymd; tasks[0].done = 0; tasks[0].prio = 2; tasks[0].repeat = REPEAT_NONE;
        pui_str_copy(tasks[0].title, MAX_TITLE, "Tap + to add a task for Today");

        tasks[1].ymd = today_ymd; tasks[1].done = 1; tasks[1].prio = 1; tasks[1].repeat = REPEAT_NONE;
        pui_str_copy(tasks[1].title, MAX_TITLE, "Tap checkbox to track daily progress");

        tasks[2].ymd = 0; tasks[2].done = 0; tasks[2].prio = 1; tasks[2].repeat = REPEAT_NONE;
        pui_str_copy(tasks[2].title, MAX_TITLE, "Keep undated ideas in Inbox");

        total_done_ever = 0;
        reconcile_missing_history();
        return;
    }

    const char* p = task_io_buf;
    const char* end = task_io_buf + n;
    while (p < end) {
        const char* nl = p;
        while (nl < end && *nl != '\n') ++nl;
        int line_len = (int)(nl - p);
        if (line_len > 0 && p[line_len - 1] == '\r') --line_len;

        if (line_len >= 3 && p[0] == 'S' && p[1] == '\t') {
            const char* f[8]; int fl[8]; int fn = 0;
            split_fields(p, line_len, f, fl, 8, &fn);
            int ok = 0;
            if (fn >= 2) { int v = parse_int_span(f[1], fl[1], &ok); if (ok && v >= 0 && v <= 3) opt_start_view = v; }
            if (fn >= 3) { int v = parse_int_span(f[2], fl[2], &ok); if (ok) opt_rollover = v ? 1 : 0; }
            if (fn >= 4) { int v = parse_int_span(f[3], fl[3], &ok); if (ok) opt_week_mon = v ? 1 : 0; }
            if (fn >= 5) { int v = parse_int_span(f[4], fl[4], &ok); if (ok) opt_hide_done = v ? 1 : 0; }
            if (fn >= 6) { int v = parse_int_span(f[5], fl[5], &ok); if (ok) opt_default_prio = clamp_prio(v); }
            if (fn >= 7) { int v = parse_int_span(f[6], fl[6], &ok); if (ok && v >= 0) total_done_ever = v; }
        } else if (line_len >= 10 && p[0] == 'T' && p[1] == '\t' && task_count < MAX_TASKS) {
            const char* f[6]; int fl[6]; int fn = 0;
            split_fields(p, line_len, f, fl, 6, &fn);
            if (fn == 6) {
                int ok1 = 0, ok2 = 0, ok3 = 0, ok4 = 0;
                int dval = parse_int_span(f[1], fl[1], &ok1);
                int ymd = parse_int_span(f[2], fl[2], &ok2);
                int prio = parse_int_span(f[3], fl[3], &ok3);
                int rep = parse_int_span(f[4], fl[4], &ok4);
                if (ok1 && ok2 && (ymd == 0 || is_valid_ymd(ymd)) && fl[5] > 0) {
                    TaskItem* t = &tasks[task_count];
                    t->done = dval ? 1 : 0;
                    t->ymd = ymd;
                    t->prio = (uint8_t)(ok3 ? clamp_prio(prio) : 1);
                    t->repeat = (uint8_t)(ok4 ? clamp_repeat(rep) : REPEAT_NONE);
                    size_t ti = 0;
                    for (int k = 0; k < fl[5] && ti + 1 < MAX_TITLE; ++k) {
                        unsigned char ch = (unsigned char)f[5][k];
                        if (ch >= 0x20 && ch != '\t') t->title[ti++] = (char)ch;
                    }
                    t->title[ti] = '\0';
                    if (ti > 0) ++task_count;
                }
            }
        } else if (line_len >= 10 && p[0] == 'H' && p[1] == '\t') {
            const char* f[4]; int fl[4]; int fn = 0;
            split_fields(p, line_len, f, fl, 4, &fn);
            if (fn == 4) {
                int ok1 = 0, ok2 = 0, ok3 = 0;
                int ymd = parse_int_span(f[1], fl[1], &ok1);
                int dc = parse_int_span(f[2], fl[2], &ok2);
                int tc = parse_int_span(f[3], fl[3], &ok3);
                if (ok1 && ok2 && ok3 && is_valid_ymd(ymd) && tc > 0) {
                    record_history_delta(ymd, dc, tc);
                }
            }
        } else if (line_len >= 3 && (p[0] == '0' || p[0] == '1') && p[1] == '\t' && task_count < MAX_TASKS) {
            int title_off = (line_len >= 5 && (p[2] == '0' || p[2] == '1') && p[3] == '\t') ? 4 : 2;
            uint8_t done_val = (p[title_off - 2] == '1') ? 1 : 0;
            if (title_off < line_len) {
                TaskItem* t = &tasks[task_count];
                t->done = done_val;
                t->ymd = 0;
                t->prio = 1;
                t->repeat = REPEAT_NONE;
                size_t ti = 0;
                for (int k = title_off; k < line_len && ti + 1 < MAX_TITLE; ++k) {
                    unsigned char ch = (unsigned char)p[k];
                    if (ch >= 0x20 && ch != '\t') t->title[ti++] = (char)ch;
                }
                t->title[ti] = '\0';
                if (ti > 0) ++task_count;
            }
        }
        p = (nl < end) ? (nl + 1) : end;
    }

    reconcile_missing_history();
    if (run_day_rollover(today_ymd)) save_all();
}

/* ---- Counts & Label Formatting ----------------------------------------- */

static int task_in_scope(const TaskItem* t, int sc) {
    if (sc == SCOPE_DAY) return (t->ymd == view_ymd) ? 1 : 0;
    if (sc == SCOPE_INBOX) return (t->ymd == 0) ? 1 : 0;
    return 1;
}

static void scope_counts(int sc, int* out_open, int* out_done) {
    int oc = 0, dc = 0;
    for (int i = 0; i < task_count; ++i) {
        if (!task_in_scope(&tasks[i], sc)) continue;
        if (tasks[i].done) ++dc;
        else ++oc;
    }
    if (out_open) *out_open = oc;
    if (out_done) *out_done = dc;
}

static void format_summary_text(char* out, size_t cap, int sc, int open_c, int done_c) {
    char* end = out + cap;
    char* p = out;
    if (sc == SCOPE_DAY) {
        int tot = open_c + done_c;
        if (tot == 0 && is_day_completed_hist(view_ymd)) {
            int hi = find_history_idx(view_ymd);
            p = pui_put_int(p, end, (int)history[hi].done);
            p = pui_put_str(p, end, " / ");
            p = pui_put_int(p, end, (int)history[hi].total);
            p = pui_put_str(p, end, " done (100%)");
        } else if (tot == 0) {
            p = pui_put_str(p, end, "0 tasks today");
        } else {
            int pct = (done_c * 100) / tot;
            p = pui_put_int(p, end, done_c);
            p = pui_put_str(p, end, " / ");
            p = pui_put_int(p, end, tot);
            p = pui_put_str(p, end, " done (");
            p = pui_put_int(p, end, pct);
            p = pui_put_str(p, end, "%)");
        }
    } else {
        p = pui_put_int(p, end, open_c);
        p = pui_put_str(p, end, " open  " BULLET_UTF8 "  ");
        p = pui_put_int(p, end, done_c);
        p = pui_put_str(p, end, " done");
    }
    *p = '\0';
}

static void format_scope_tab(char* out, size_t cap, int sc, int count) {
    const char* name = (sc == SCOPE_DAY) ? ((view_ymd == today_ymd) ? "Today" : "Day")
                                         : (sc == SCOPE_INBOX ? "Inbox" : "All");
    char* end = out + cap;
    char* p = pui_put_str(out, end, name);
    p = pui_put_str(p, end, " (");
    p = pui_put_int(p, end, count);
    p = pui_put_str(p, end, ")");
    *p = '\0';
}

/* ---- Callbacks --------------------------------------------------------- */

static void on_toggle_task(void* ctx) {
    int idx = (int)(intptr_t)ctx;
    if (idx < 0 || idx >= task_count) return;
    uint8_t next_done = tasks[idx].done ? 0 : 1;
    tasks[idx].done = next_done;
    if (next_done) ++total_done_ever;
    else if (total_done_ever > 0) --total_done_ever;

    if (tasks[idx].ymd > 0) record_history_delta(tasks[idx].ymd, next_done ? +1 : -1, 0);
    status_msg[0] = '\0';
    save_all();
    render();
}

static void on_add_submitted(void* ctx, const char* text) {
    (void)ctx;
    if (task_count >= MAX_TASKS) {
        pui_str_copy(status_msg, sizeof(status_msg), "Task limit (120) reached. Clear Done first.");
        render();
        return;
    }
    char clean[MAX_TITLE];
    trim_title(clean, MAX_TITLE, text);
    if (!clean[0]) return;

    for (int i = task_count; i > 0; --i) tasks[i] = tasks[i - 1];
    tasks[0].done = 0;
    tasks[0].ymd = (scope_mode == SCOPE_INBOX) ? 0 : view_ymd;
    tasks[0].prio = (uint8_t)opt_default_prio;
    tasks[0].repeat = REPEAT_NONE;
    pui_str_copy(tasks[0].title, MAX_TITLE, clean);
    ++task_count;

    if (tasks[0].ymd > 0) record_history_delta(tasks[0].ymd, 0, +1);
    if (filter_mode == FILTER_DONE) filter_mode = FILTER_ALL;
    status_msg[0] = '\0';
    page = 0;
    save_all();
    render();
}

static void on_open_add(void* ctx) {
    (void)ctx;
    if (task_count >= MAX_TASKS) {
        pui_str_copy(status_msg, sizeof(status_msg), "Task limit (120) reached. Clear Done first.");
        render();
        return;
    }
    status_msg[0] = '\0';
    const char* title = (scope_mode == SCOPE_INBOX) ? "New Inbox Task" : "New Task";
    api->prompt_text(api->host, title, "What needs to get done?", "",
                     MAX_TITLE - 1, on_add_submitted, NULL);
}

static void on_clear_done(void* ctx) {
    (void)ctx;
    int all_scopes = (view_mode == VIEW_OPTIONS || scope_mode == SCOPE_ALL);
    int w = 0;
    for (int i = 0; i < task_count; ++i) {
        int remove = tasks[i].done && (all_scopes || task_in_scope(&tasks[i], scope_mode));
        if (!remove) tasks[w++] = tasks[i];
    }
    if (w != task_count) {
        task_count = w;
        status_msg[0] = (view_mode == VIEW_OPTIONS) ? 'C' : '\0';
        if (view_mode == VIEW_OPTIONS) pui_str_copy(status_msg, sizeof(status_msg), "Cleared done tasks.");
        save_all();
        render();
    } else if (view_mode == VIEW_OPTIONS) {
        pui_str_copy(status_msg, sizeof(status_msg), "No done tasks to clear.");
        render();
    }
}

static void on_move_inbox_today(void* ctx) {
    (void)ctx;
    int moved = 0;
    for (int i = 0; i < task_count; ++i) {
        if (tasks[i].ymd == 0 && !tasks[i].done) {
            tasks[i].ymd = today_ymd;
            record_history_delta(today_ymd, 0, +1);
            ++moved;
        }
    }
    if (moved > 0) {
        view_ymd = today_ymd;
        scope_mode = SCOPE_DAY;
        page = 0;
        status_msg[0] = '\0';
        save_all();
        render();
    }
}

static void on_set_scope(void* ctx) {
    int sc = (int)(intptr_t)ctx;
    if (sc < 0 || sc > 2) return;
    scope_mode = sc;
    page = 0;
    status_msg[0] = '\0';
    render();
}

static void on_cycle_filter(void* ctx) {
    (void)ctx;
    filter_mode = (filter_mode + 1) % 3;
    page = 0;
    render();
}

static void on_page_delta(void* ctx) {
    page += (int)(intptr_t)ctx;
    if (page < 0) page = 0;
    render();
}

static void on_shift_day(void* ctx) {
    view_ymd = add_days_ymd(view_ymd, (int)(intptr_t)ctx);
    scope_mode = SCOPE_DAY;
    page = 0;
    status_msg[0] = '\0';
    render();
}

static void on_jump_today(void* ctx) {
    (void)ctx;
    int new_today = read_today_ymd();
    if (new_today != today_ymd) {
        today_ymd = new_today;
        if (run_day_rollover(today_ymd)) save_all();
    }
    view_ymd = today_ymd;
    ymd_unpack(today_ymd, &cal_y, &cal_m, NULL);
    scope_mode = SCOPE_DAY;
    page = 0;
    status_msg[0] = '\0';
    cal_pick_task_idx = -1;
    view_mode = VIEW_MAIN;
    render();
}

static void on_open_calendar(void* ctx) {
    (void)ctx;
    cal_pick_task_idx = -1;
    ymd_unpack(view_ymd, &cal_y, &cal_m, NULL);
    view_mode = VIEW_CALENDAR;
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
    cal_pick_task_idx = -1;
    view_mode = VIEW_MAIN;
    status_msg[0] = '\0';
    render();
}

static void on_open_task_menu(void* ctx) {
    int idx = (int)(intptr_t)ctx;
    if (idx < 0 || idx >= task_count) return;
    cal_pick_task_idx = -1;
    menu_task_idx = idx;
    view_mode = VIEW_TASK_MENU;
    status_msg[0] = '\0';
    render();
}

static void on_cal_shift(void* ctx) {
    shift_month(&cal_y, &cal_m, (int)(intptr_t)ctx);
    render();
}

static void assign_task_ymd(int idx, int new_ymd) {
    if (idx < 0 || idx >= task_count) return;
    int old_ymd = tasks[idx].ymd;
    if (old_ymd == new_ymd) return;
    if (old_ymd > 0) record_history_delta(old_ymd, tasks[idx].done ? -1 : 0, -1);
    tasks[idx].ymd = new_ymd;
    if (new_ymd > 0) record_history_delta(new_ymd, tasks[idx].done ? +1 : 0, +1);
    save_all();
}

static void on_cal_pick_day(void* ctx) {
    int day = (int)(intptr_t)ctx;
    if (day < 1 || day > days_in_month(cal_y, cal_m)) return;
    int picked = ymd_pack(cal_y, cal_m, day);
    if (cal_pick_task_idx >= 0 && cal_pick_task_idx < task_count) {
        assign_task_ymd(cal_pick_task_idx, picked);
        cal_pick_task_idx = -1;
        view_ymd = picked;
        scope_mode = SCOPE_DAY;
        page = 0;
        view_mode = VIEW_MAIN;
        render();
        return;
    }
    view_ymd = picked;
    render();
}

static void on_cal_open_selected_day(void* ctx) {
    (void)ctx;
    scope_mode = SCOPE_DAY;
    page = 0;
    view_mode = VIEW_MAIN;
    render();
}

/* ---- Task Menu ("•••") & Settings Callbacks ---------------------------- */

static void on_menu_edit_done(void* ctx, const char* text) {
    int idx = (int)(intptr_t)ctx;
    if (idx < 0 || idx >= task_count) return;
    char clean[MAX_TITLE];
    trim_title(clean, MAX_TITLE, text);
    if (!clean[0]) return;
    pui_str_copy(tasks[idx].title, MAX_TITLE, clean);
    save_all();
    render();
}

static void on_menu_edit(void* ctx) {
    (void)ctx;
    if (menu_task_idx < 0 || menu_task_idx >= task_count) return;
    api->prompt_text(api->host, "Edit Task", "Update task...", tasks[menu_task_idx].title,
                     MAX_TITLE - 1, on_menu_edit_done, (void*)(intptr_t)menu_task_idx);
}

static void on_menu_set_prio(void* ctx) {
    if (menu_task_idx < 0 || menu_task_idx >= task_count) return;
    tasks[menu_task_idx].prio = (uint8_t)clamp_prio((int)(intptr_t)ctx);
    save_all();
    render();
}

static void on_menu_set_repeat(void* ctx) {
    if (menu_task_idx < 0 || menu_task_idx >= task_count) return;
    tasks[menu_task_idx].repeat = (uint8_t)clamp_repeat((int)(intptr_t)ctx);
    if (tasks[menu_task_idx].repeat != REPEAT_NONE && tasks[menu_task_idx].ymd == 0) {
        assign_task_ymd(menu_task_idx, today_ymd);
    } else {
        save_all();
    }
    render();
}

static void on_menu_schedule_quick(void* ctx) {
    int mode = (int)(intptr_t)ctx;
    if (menu_task_idx < 0 || menu_task_idx >= task_count) return;
    if (mode == 3) {
        cal_pick_task_idx = menu_task_idx;
        int base = (tasks[menu_task_idx].ymd > 0) ? tasks[menu_task_idx].ymd : today_ymd;
        ymd_unpack(base, &cal_y, &cal_m, NULL);
        view_mode = VIEW_CALENDAR;
        render();
        return;
    }
    int target = (mode == 0) ? today_ymd : (mode == 1 ? add_days_ymd(today_ymd, 1) : 0);
    assign_task_ymd(menu_task_idx, target);
    render();
}

static void on_menu_delete(void* ctx) {
    (void)ctx;
    int idx = menu_task_idx;
    if (idx < 0 || idx >= task_count) return;
    if (tasks[idx].ymd > 0) record_history_delta(tasks[idx].ymd, tasks[idx].done ? -1 : 0, -1);
    for (int i = idx; i + 1 < task_count; ++i) tasks[i] = tasks[i + 1];
    --task_count;
    menu_task_idx = -1;
    view_mode = VIEW_MAIN;
    save_all();
    render();
}

static void on_opt_start(void* ctx) { int v = (int)(intptr_t)ctx; if (v >= 0 && v <= 3) { opt_start_view = v; save_all(); render(); } }
static void on_opt_week(void* ctx) { opt_week_mon = ((int)(intptr_t)ctx) ? 1 : 0; save_all(); render(); }
static void on_opt_rollover(void* ctx) { opt_rollover = ((int)(intptr_t)ctx) ? 1 : 0; save_all(); render(); }
static void on_opt_hide_done(void* ctx) { opt_hide_done = ((int)(intptr_t)ctx) ? 1 : 0; save_all(); render(); }
static void on_opt_def_prio(void* ctx) { opt_default_prio = clamp_prio((int)(intptr_t)ctx); save_all(); render(); }

/* ---- Screen Renderers -------------------------------------------------- */

static void render_calendar(int w, int h) {
    const int compact = (h < 700) ? 1 : 0;
    const int pad = 12;
    const int picking = (cal_pick_task_idx >= 0 && cal_pick_task_idx < task_count) ? 1 : 0;

    int cy = pui_sub_header(api, w, compact, picking ? "Pick Task Date" : "Calendar",
                            picking ? on_open_task_menu : on_back_main,
                            picking ? (void*)(intptr_t)cal_pick_task_idx : NULL,
                            "Today", on_jump_today, NULL);

    if (cal_y <= 0 || cal_m < 1 || cal_m > 12) ymd_unpack(view_ymd, &cal_y, &cal_m, NULL);

    const int nav_h = compact ? 34 : 44;
    const int nb_w = compact ? 42 : 48;
    const int gap = 6;
    pui_pill_button(api, pad, cy, nb_w, nav_h, "-1Y", on_cal_shift, (void*)(intptr_t)-12, 0, AVOCADO_FONT_XS);
    pui_pill_button(api, pad + nb_w + gap, cy, nb_w, nav_h, PUI_ICO_CHEV_L, on_cal_shift, (void*)(intptr_t)-1, 0, AVOCADO_FONT_ICON);
    pui_pill_button(api, w - pad - 2 * nb_w - gap, cy, nb_w, nav_h, PUI_ICO_CHEV_R, on_cal_shift, (void*)(intptr_t)1, 0, AVOCADO_FONT_ICON);
    pui_pill_button(api, w - pad - nb_w, cy, nb_w, nav_h, "+1Y", on_cal_shift, (void*)(intptr_t)12, 0, AVOCADO_FONT_XS);

    char mtitle[36];
    char* mp = pui_put_str(mtitle, mtitle + sizeof(mtitle), kFullMonths[cal_m - 1]);
    mp = pui_put_str(mp, mtitle + sizeof(mtitle), " ");
    mp = pui_put_int(mp, mtitle + sizeof(mtitle), cal_y);
    *mp = '\0';
    const int tx = pad + 2 * (nb_w + gap);
    pui_vtext(api, tx, cy, w - 2 * tx, nav_h, mtitle, compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD, AVOCADO_ALIGN_CENTER);
    cy += nav_h + (compact ? 4 : 6);

    char leg[72];
    char* lp = pui_put_str(leg, leg + sizeof(leg), BULLET_UTF8 " Open   " BULLET_UTF8 BULLET_UTF8 BULLET_UTF8 " Urgent   " DONE_MARK " Done   Streak: ");
    lp = pui_put_int(lp, leg + sizeof(leg), compute_streak(today_ymd));
    lp = pui_put_str(lp, leg + sizeof(leg), "d");
    *lp = '\0';
    pui_vtext(api, pad, cy, w - 2 * pad, 22, leg, AVOCADO_FONT_XS, AVOCADO_ALIGN_CENTER);
    cy += compact ? 22 : 28;

    const int sum_h = compact ? 54 : 88;
    const int foot_gap = compact ? 6 : 12;
    const int avail_h = h - cy - sum_h - foot_gap - 10;
    const int wh = compact ? 24 : 32;
    int cell_h = (avail_h - wh - 12) / 6;
    if (cell_h < 32) cell_h = 32;
    if (cell_h > (compact ? 42 : 76)) cell_h = compact ? 42 : 76;
    const int box_h = wh + cell_h * 6 + 10;
    pui_card(api, pad, cy, w - 2 * pad, box_h, 2);

    const int inner_w = w - 2 * pad - 16;
    const int cgap = 4;
    const int cell_w = (inner_w - 6 * cgap) / 7;
    const int grid_x0 = pad + 8 + (inner_w - (7 * cell_w + 6 * cgap)) / 2;

    const char* const* wnames = opt_week_mon ? kWeekMon : kWeekSun;
    for (int c = 0; c < 7; ++c) {
        pui_vtext(api, grid_x0 + c * (cell_w + cgap), cy + 4, cell_w, wh - 6, wnames[c], AVOCADO_FONT_XS, AVOCADO_ALIGN_CENTER);
    }
    pui_hrule(api, pad + 2, cy + wh, w - 2 * pad - 4);

    const int dim = days_in_month(cal_y, cal_m);
    const int first_dow_sun = day_of_week(cal_y, cal_m, 1);
    const int first_col = opt_week_mon ? ((first_dow_sun + 6) % 7) : first_dow_sun;
    const int cells_y0 = cy + wh + 4;

    int cal_open[32] = {0}, cal_done[32] = {0}, cal_max_p[32] = {0};
    int cal_hist_idx[32];
    for (int d = 0; d < 32; ++d) cal_hist_idx[d] = -1;
    const int ym_prefix = cal_y * 10000 + cal_m * 100;
    for (int ti = 0; ti < task_count; ++ti) {
        const int ty = (int)tasks[ti].ymd;
        if (ty > ym_prefix && ty <= ym_prefix + dim) {
            const int dd = ty - ym_prefix;
            if (tasks[ti].done) {
                ++cal_done[dd];
            } else {
                ++cal_open[dd];
                if ((int)tasks[ti].prio > cal_max_p[dd]) cal_max_p[dd] = (int)tasks[ti].prio;
            }
        }
    }
    for (int hi = 0; hi < hist_count; ++hi) {
        const int hy = (int)history[hi].ymd;
        if (hy > ym_prefix && hy <= ym_prefix + dim) {
            cal_hist_idx[hy - ym_prefix] = hi;
        }
    }

    int sel_open = 0, sel_done = 0, sel_max_p = 0;
    for (int day = 1; day <= dim; ++day) {
        const int slot = first_col + (day - 1);
        const int cx = grid_x0 + (slot % 7) * (cell_w + cgap);
        const int rcy = cells_y0 + (slot / 7) * cell_h + 2;
        const int d_ymd = ym_prefix + day;
        const int is_sel = (d_ymd == view_ymd);
        const int is_tod = (d_ymd == today_ymd);

        const int oc = cal_open[day];
        const int dc = cal_done[day];
        const int max_p = cal_max_p[day];
        const int hi = cal_hist_idx[day];
        const int all_done = (oc == 0) && (dc > 0 || (hi >= 0 && history[hi].total > 0 && history[hi].done >= history[hi].total));
        if (is_sel) {
            sel_open = oc;
            sel_done = (hi >= 0 && (int)history[hi].done > dc) ? (int)history[hi].done : dc;
            sel_max_p = (oc >= 3) ? 3 : max_p;
        }

        char dbuf[20];
        char* dp = pui_put_int(dbuf, dbuf + sizeof(dbuf), day);
        if (oc > 0) {
            dp = pui_put_str(dp, dbuf + sizeof(dbuf), "\n");
            dp = put_dots(dp, dbuf + sizeof(dbuf), (oc >= 3 || max_p == 3) ? 3 : (oc == 2 || max_p == 2 ? 2 : 1));
        } else if (all_done) {
            dp = pui_put_str(dp, dbuf + sizeof(dbuf), "\n" DONE_MARK);
        }
        *dp = '\0';

        void* db = api->button(api->root, cx, rcy, cell_w, cell_h - 4, dbuf,
                               on_cal_pick_day, (void*)(intptr_t)day,
                               is_sel ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
        api->set_border(db, PUI_RAD_SM, (is_sel || is_tod) ? 2 : 0);
        api->set_font_size(db, AVOCADO_FONT_XS);
    }

    const int sum_y = cy + box_h + foot_gap;
    pui_dotted_card(api, pad, sum_y, w - 2 * pad, sum_h);
    char dline[40];
    format_date_long(view_ymd, dline, sizeof(dline));
    char stat[64];
    char* sp = pui_put_str(stat, stat + sizeof(stat), "Open: ");
    sp = pui_put_int(sp, stat + sizeof(stat), sel_open);
    sp = pui_put_str(sp, stat + sizeof(stat), "  " BULLET_UTF8 "  Done: ");
    sp = pui_put_int(sp, stat + sizeof(stat), sel_done);
    if (sel_open > 0 && sel_max_p > 0) {
        sp = pui_put_str(sp, stat + sizeof(stat), "  " BULLET_UTF8 "  ");
        sp = pui_put_str(sp, stat + sizeof(stat), kPrioLabels[clamp_prio(sel_max_p) - 1]);
    }
    *sp = '\0';

    if (picking) {
        pui_vtext(api, pad + 12, sum_y + 4, w - 2 * pad - 24, sum_h - 8,
                  "Tap a date above to assign this task", AVOCADO_FONT_SM, AVOCADO_ALIGN_CENTER);
    } else {
        const int btn_w = compact ? 104 : 118;
        const int btn_h = compact ? 34 : 42;
        const int txt_w = w - 2 * pad - btn_w - 30;
        pui_vtext(api, pad + 12, sum_y + (compact ? 4 : 12), txt_w, compact ? 22 : 30, dline,
                  compact ? AVOCADO_FONT_XS : AVOCADO_FONT_SM, AVOCADO_ALIGN_LEFT);
        pui_vtext(api, pad + 12, sum_y + (compact ? 26 : 46), txt_w, compact ? 20 : 28, stat,
                  AVOCADO_FONT_XS, AVOCADO_ALIGN_LEFT);
        pui_pill_button(api, w - pad - btn_w - 10, sum_y + (sum_h - btn_h) / 2, btn_w, btn_h,
                        "Open Day", on_cal_open_selected_day, NULL, 1, AVOCADO_FONT_XS);
    }
}

static void render_task_menu(int w, int h) {
    if (menu_task_idx < 0 || menu_task_idx >= task_count) {
        view_mode = VIEW_MAIN;
        render();
        return;
    }
    const TaskItem* t = &tasks[menu_task_idx];
    const int compact = (h < 700) ? 1 : 0;
    const int pad = 12;
    const int gap = 8;
    const int bh = compact ? 34 : 44;
    const int cap_h = compact ? 20 : 26;
    const int sec_gap = compact ? 8 : 16;
    int cy = pui_sub_header(api, w, compact, "Task Options", on_back_main, NULL, NULL, NULL, NULL);

    /* Task Title preview + icon Edit button */
    const int tcard_h = compact ? 48 : 64;
    const int edit_w = compact ? 46 : 52;
    pui_dotted_card(api, pad, cy, w - 2 * pad, tcard_h);
    pui_vtext(api, pad + 10, cy + 4, w - 2 * pad - edit_w - 24, tcard_h - 8, t->title,
              compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD, AVOCADO_ALIGN_LEFT);
    void* eb = api->button(api->root, w - pad - edit_w - 8, cy + (tcard_h - (compact ? 34 : 44)) / 2,
                           edit_w, compact ? 34 : 44, PUI_ICO_EDIT, on_menu_edit, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(eb, PUI_RAD_SM, 2);
    api->set_font_size(eb, AVOCADO_FONT_ICON);
    cy += tcard_h + sec_gap;

    pui_caption(api, pad, cy, w - 2 * pad, "PRIORITY");
    cy += cap_h;
    const int bw3 = (w - 2 * pad - 2 * gap) / 3;
    for (int i = 0; i < 3; ++i) {
        pui_pill_button(api, pad + i * (bw3 + gap), cy, bw3, bh, kPrioLabels[i], on_menu_set_prio,
                        (void*)(intptr_t)(i + 1), t->prio == (uint8_t)(i + 1), AVOCADO_FONT_XS);
    }
    cy += bh + sec_gap;

    pui_caption(api, pad, cy, w - 2 * pad, "SCHEDULE DATE");
    cy += cap_h;
    const int bw4 = (w - 2 * pad - 3 * gap) / 4;
    const int tom_ymd = add_days_ymd(today_ymd, 1);
    const int is_custom = (t->ymd > 0 && t->ymd != today_ymd && t->ymd != tom_ymd);
    pui_pill_button(api, pad, cy, bw4, bh, "Today", on_menu_schedule_quick, (void*)(intptr_t)0, t->ymd == today_ymd, AVOCADO_FONT_XS);
    pui_pill_button(api, pad + bw4 + gap, cy, bw4, bh, "Tomorrow", on_menu_schedule_quick, (void*)(intptr_t)1, t->ymd == tom_ymd, AVOCADO_FONT_XS);
    pui_pill_button(api, pad + 2 * (bw4 + gap), cy, bw4, bh, "Pick Date", on_menu_schedule_quick, (void*)(intptr_t)3, is_custom, AVOCADO_FONT_XS);
    pui_pill_button(api, pad + 3 * (bw4 + gap), cy, bw4, bh, "Inbox", on_menu_schedule_quick, (void*)(intptr_t)2, t->ymd == 0, AVOCADO_FONT_XS);
    cy += bh + sec_gap;

    pui_caption(api, pad, cy, w - 2 * pad, "REPEAT");
    cy += cap_h;
    static const char* const kRepLbls[4] = {"Once", "Daily", "Wkdays", "Weekly"};
    for (int i = 0; i < 4; ++i) {
        pui_pill_button(api, pad + i * (bw4 + gap), cy, bw4, bh, kRepLbls[i], on_menu_set_repeat,
                        (void*)(intptr_t)i, t->repeat == (uint8_t)i, AVOCADO_FONT_XS);
    }
    cy += bh + sec_gap + (compact ? 2 : 8);

    const int dh = compact ? 38 : 48;
    void* db = api->button(api->root, pad, cy, w - 2 * pad, dh, "Delete Task", on_menu_delete, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(db, PUI_RAD_SM, 2);
    api->set_font_size(db, AVOCADO_FONT_SM);
    pui_vicon(api, pad + 14, cy + (dh - 28) / 2, 28, 28, PUI_ICO_TRASH, AVOCADO_FONT_ICON);
}

static void render_options(int w, int h) {
    const int compact = (h < 700) ? 1 : 0;
    const int pad = 12;
    const int gap = 8;
    const int bh = compact ? 34 : 44;
    const int cap_h = compact ? 20 : 24;
    const int sec_gap = compact ? 6 : 14;
    int cy = pui_sub_header(api, w, compact, "Task Settings", on_back_main, NULL, NULL, NULL, NULL);

    const int bw4 = (w - 2 * pad - 3 * gap) / 4;
    const int bw3 = (w - 2 * pad - 2 * gap) / 3;
    const int bw2 = (w - 2 * pad - gap) / 2;

    pui_caption(api, pad, cy, w - 2 * pad, "START SCREEN");
    cy += cap_h;
    static const char* const kStartLbls[4] = {"Today", "Inbox", "All", "Calendar"};
    for (int i = 0; i < 4; ++i) {
        pui_pill_button(api, pad + i * (bw4 + gap), cy, bw4, bh, kStartLbls[i], on_opt_start,
                        (void*)(intptr_t)i, opt_start_view == i, AVOCADO_FONT_XS);
    }
    cy += bh + sec_gap;

    pui_caption(api, pad, cy, w - 2 * pad, "UNFINISHED YESTERDAY TASKS");
    cy += cap_h;
    pui_pill_button(api, pad, cy, bw2, bh, "Auto-Move to Today", on_opt_rollover, (void*)(intptr_t)1, opt_rollover == 1, AVOCADO_FONT_XS);
    pui_pill_button(api, pad + bw2 + gap, cy, bw2, bh, "Keep on Day", on_opt_rollover, (void*)(intptr_t)0, opt_rollover == 0, AVOCADO_FONT_XS);
    cy += bh + sec_gap;

    pui_caption(api, pad, cy, w - 2 * pad, "WEEK STARTS ON");
    cy += cap_h;
    pui_pill_button(api, pad, cy, bw2, bh, "Sunday", on_opt_week, (void*)(intptr_t)0, opt_week_mon == 0, AVOCADO_FONT_XS);
    pui_pill_button(api, pad + bw2 + gap, cy, bw2, bh, "Monday", on_opt_week, (void*)(intptr_t)1, opt_week_mon == 1, AVOCADO_FONT_XS);
    cy += bh + sec_gap;

    pui_caption(api, pad, cy, w - 2 * pad, "COMPLETED IN DAY VIEW");
    cy += cap_h;
    pui_pill_button(api, pad, cy, bw2, bh, "Show at Bottom", on_opt_hide_done, (void*)(intptr_t)0, opt_hide_done == 0, AVOCADO_FONT_XS);
    pui_pill_button(api, pad + bw2 + gap, cy, bw2, bh, "Hide Done", on_opt_hide_done, (void*)(intptr_t)1, opt_hide_done == 1, AVOCADO_FONT_XS);
    cy += bh + sec_gap;

    pui_caption(api, pad, cy, w - 2 * pad, "DEFAULT PRIORITY");
    cy += cap_h;
    for (int i = 0; i < 3; ++i) {
        pui_pill_button(api, pad + i * (bw3 + gap), cy, bw3, bh, kPrioLabels[i], on_opt_def_prio,
                        (void*)(intptr_t)(i + 1), opt_default_prio == (i + 1), AVOCADO_FONT_XS);
    }
    cy += bh + sec_gap;

    char stats[72];
    char* sp = pui_put_str(stats, stats + sizeof(stats), "Streak: ");
    sp = pui_put_int(sp, stats + sizeof(stats), compute_streak(today_ymd));
    sp = pui_put_str(sp, stats + sizeof(stats), "d  " BULLET_UTF8 "  Total done: ");
    sp = pui_put_int(sp, stats + sizeof(stats), total_done_ever);
    sp = pui_put_str(sp, stats + sizeof(stats), "  " BULLET_UTF8 "  Saved: ");
    sp = pui_put_int(sp, stats + sizeof(stats), task_count);
    sp = pui_put_str(sp, stats + sizeof(stats), "/120");
    *sp = '\0';
    pui_vtext(api, pad, cy, w - 2 * pad, 24, stats, AVOCADO_FONT_XS, AVOCADO_ALIGN_CENTER);
    cy += 26;

    if (cy + bh <= h - 24) {
        pui_pill_button(api, pad, cy, w - 2 * pad, bh, "Clear All Done Tasks", on_clear_done, NULL, 0, AVOCADO_FONT_SM);
        pui_vicon(api, pad + 14, cy + (bh - 26) / 2, 26, 26, PUI_ICO_TRASH, AVOCADO_FONT_ICON);
    }
    if (status_msg[0]) {
        void* sl = api->label(api->root, 12, h - 26, w - 24, 22, status_msg);
        api->set_align(sl, AVOCADO_ALIGN_CENTER);
        api->set_font_size(sl, AVOCADO_FONT_XS);
    }
}

static void render_main(int w, int h) {
    const int compact = (h < 700) ? 1 : 0;
    const int pad = 12;

    /* 1. Top Bar: Daily Tasks + crisp icon controls ([+] [Calendar] [Settings]) */
    const int row1_y = compact ? 4 : 6;
    const int act_sz = compact ? 36 : 44;
    const int act_gap = 6;
    const int right_tot = act_sz * 3 + act_gap * 2;
    pui_vtext(api, pad, row1_y, w - 2 * pad - right_tot - 8, act_sz, "Daily Tasks",
              compact ? AVOCADO_FONT_MD : AVOCADO_FONT_LG, AVOCADO_ALIGN_LEFT);

    void* ab = api->button(api->root, w - pad - right_tot, row1_y, act_sz, act_sz,
                           PUI_ICO_PLUS, on_open_add, NULL, AVOCADO_BTN_SOLID);
    api->set_border(ab, PUI_RAD_SM, 2);
    api->set_font_size(ab, AVOCADO_FONT_ICON_LG);

    void* cb_cal = api->button(api->root, w - pad - act_sz * 2 - act_gap, row1_y, act_sz, act_sz,
                               PUI_ICO_CALENDAR, on_open_calendar, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(cb_cal, PUI_RAD_SM, 2);
    api->set_font_size(cb_cal, AVOCADO_FONT_ICON);

    void* cb_set = api->button(api->root, w - pad - act_sz, row1_y, act_sz, act_sz,
                               PUI_ICO_SETTINGS, on_open_options, NULL, AVOCADO_BTN_NORMAL);
    api->set_border(cb_set, PUI_RAD_SM, 2);
    api->set_font_size(cb_set, AVOCADO_FONT_ICON);

    /* 2. Row 2: Date Navigator (Day) or Inbox/All quick bar */
    const int drow_y = row1_y + act_sz + (compact ? 4 : 8);
    const int drow_h = compact ? 30 : 34;
    int inbox_open = 0, inbox_done = 0;
    scope_counts(SCOPE_INBOX, &inbox_open, &inbox_done);

    if (scope_mode == SCOPE_DAY) {
        const int is_today = (view_ymd == today_ymd) ? 1 : 0;
        const int arrow_w = compact ? 32 : 36;
        const int tod_w = is_today ? 0 : (compact ? 64 : 72);
        const int tod_gap = is_today ? 0 : 6;
        const int date_x = pad + arrow_w + 4;
        const int date_w = w - 2 * pad - (arrow_w * 2 + 8) - tod_w - tod_gap;

        void* pb = api->button(api->root, pad, drow_y, arrow_w, drow_h, PUI_ICO_CHEV_L,
                               on_shift_day, (void*)(intptr_t)-1, AVOCADO_BTN_NORMAL);
        api->set_border(pb, PUI_RAD_SM, 1);
        api->set_font_size(pb, AVOCADO_FONT_ICON);

        char dline[40];
        format_date_long(view_ymd, dline, sizeof(dline));
        void* dl = api->button(api->root, date_x, drow_y, date_w, drow_h, dline,
                               on_open_calendar, NULL, AVOCADO_BTN_TRANSP);
        api->set_border(dl, 0, 0);
        api->set_font_size(dl, compact ? AVOCADO_FONT_XS : AVOCADO_FONT_SM);

        void* nxb = api->button(api->root, date_x + date_w + 4, drow_y, arrow_w, drow_h, PUI_ICO_CHEV_R,
                                on_shift_day, (void*)(intptr_t)+1, AVOCADO_BTN_NORMAL);
        api->set_border(nxb, PUI_RAD_SM, 1);
        api->set_font_size(nxb, AVOCADO_FONT_ICON);

        if (!is_today) {
            pui_pill_button(api, w - pad - tod_w, drow_y, tod_w, drow_h, "Today",
                            on_jump_today, NULL, 1, AVOCADO_FONT_XS);
        }
    } else if (scope_mode == SCOPE_INBOX) {
        const int mv_w = (inbox_open > 0) ? 156 : 0;
        pui_vtext(api, pad, drow_y, w - 2 * pad - mv_w - 6, drow_h,
                  "Undated tasks", AVOCADO_FONT_XS, AVOCADO_ALIGN_LEFT);
        if (inbox_open > 0) {
            pui_pill_button(api, w - pad - mv_w, drow_y, mv_w, drow_h, "Move Open -> Today",
                            on_move_inbox_today, NULL, 0, AVOCADO_FONT_XS);
        }
    } else {
        pui_vtext(api, pad, drow_y, w - 2 * pad, drow_h,
                  "All scheduled & inbox tasks", AVOCADO_FONT_XS, AVOCADO_ALIGN_LEFT);
    }

    /* 3. Compact Reorganized Summary Strip + Combined Scope/Filter Row (saves 80px vertically) */
    int sc_open = 0, sc_done = 0;
    scope_counts(scope_mode, &sc_open, &sc_done);

    const int sum_y = drow_y + drow_h + (compact ? 4 : 6);
    const int sum_h = compact ? 30 : 34;
    const int clr_w = (sc_done > 0) ? (compact ? 34 : 38) : 0;
    const int clr_gap = (clr_w > 0) ? 6 : 0;
    const int streak_txt_w = 46;
    const int flame_sz = 22;

    char sum_txt[48];
    format_summary_text(sum_txt, sizeof(sum_txt), scope_mode, sc_open, sc_done);
    pui_vtext(api, pad, sum_y, w - 2 * pad - clr_w - clr_gap - streak_txt_w - flame_sz - 8, sum_h,
              sum_txt, compact ? AVOCADO_FONT_XS : AVOCADO_FONT_SM, AVOCADO_ALIGN_LEFT);

    const int flame_x = w - pad - clr_w - clr_gap - streak_txt_w - flame_sz;
    pui_vicon(api, flame_x, sum_y + (sum_h - flame_sz) / 2, flame_sz, flame_sz, PUI_ICO_FLAME, AVOCADO_FONT_ICON);

    char stxt[16];
    char* sp = pui_put_int(stxt, stxt + sizeof(stxt), compute_streak(today_ymd));
    sp = pui_put_str(sp, stxt + sizeof(stxt), "d");
    *sp = '\0';
    pui_vtext(api, flame_x + flame_sz, sum_y, streak_txt_w, sum_h, stxt, AVOCADO_FONT_XS, AVOCADO_ALIGN_LEFT);

    if (clr_w > 0) {
        void* clrb = api->button(api->root, w - pad - clr_w, sum_y + 1, clr_w, sum_h - 2,
                                 PUI_ICO_TRASH, on_clear_done, NULL, AVOCADO_BTN_NORMAL);
        api->set_border(clrb, PUI_RAD_SM, 2);
        api->set_font_size(clrb, AVOCADO_FONT_ICON);
    }

    /* 4. Single Unified Bar: Today | Inbox | All + Cycling Filter Pill */
    const int tab_y = sum_y + sum_h + (compact ? 4 : 6);
    const int tab_h = compact ? 34 : 38;
    const int flt_w = compact ? 92 : 104;
    const int tab_gap = 6;
    const int tabs_area = w - 2 * pad - flt_w - 8;
    const int tab_w = (tabs_area - 2 * tab_gap) / 3;

    for (int sc = 0; sc < 3; ++sc) {
        int oc = 0, dc = 0;
        scope_counts(sc, &oc, &dc);
        char tl[28];
        format_scope_tab(tl, sizeof(tl), sc, oc + dc);
        pui_pill_button(api, pad + sc * (tab_w + tab_gap), tab_y, tab_w, tab_h, tl,
                        on_set_scope, (void*)(intptr_t)sc, scope_mode == sc, AVOCADO_FONT_XS);
    }

    static const char* const kFltLabels[3] = {"Filter: All", "Open only", "Done only"};
    pui_pill_button(api, w - pad - flt_w, tab_y, flt_w, tab_h, kFltLabels[filter_mode],
                    on_cycle_filter, NULL, filter_mode != FILTER_ALL, AVOCADO_FONT_XS);

    int list_top = tab_y + tab_h + (compact ? 6 : 8);
    if (status_msg[0]) {
        void* sl = api->label(api->root, pad, list_top, w - 2 * pad, 24, status_msg);
        api->set_align(sl, AVOCADO_ALIGN_CENTER);
        api->set_font_size(sl, AVOCADO_FONT_XS);
        list_top += 28;
    }

    /* 5. Build Sorted Visible List (Open first, Done at bottom) */
    int filtered[MAX_TASKS];
    int done_indices[MAX_TASKS];
    int fcount = 0, dcount = 0;
    const int hide_done_here = (scope_mode == SCOPE_DAY && opt_hide_done && filter_mode == FILTER_ALL);
    for (int i = 0; i < task_count; ++i) {
        if (!task_in_scope(&tasks[i], scope_mode)) continue;
        if (filter_mode == FILTER_OPEN && tasks[i].done) continue;
        if (filter_mode == FILTER_DONE && !tasks[i].done) continue;
        if (hide_done_here && tasks[i].done) continue;
        if (filter_mode == FILTER_ALL) {
            if (tasks[i].done) done_indices[dcount++] = i;
            else filtered[fcount++] = i;
        } else {
            filtered[fcount++] = i;
        }
    }
    for (int i = 0; i < dcount; ++i) filtered[fcount++] = done_indices[i];

    const int row_h = compact ? 62 : 84;
    const int row_gap = compact ? 6 : 10;
    const int foot_res = compact ? 42 : 52;
    const int avail_h = h - list_top - foot_res;
    int per_page = (avail_h + row_gap) / (row_h + row_gap);
    if (per_page < 2) per_page = 2;
    if (per_page > MAX_PAGE_ROWS) per_page = MAX_PAGE_ROWS;

    int total_pages = (fcount + per_page - 1) / per_page;
    if (total_pages < 1) total_pages = 1;
    if (page >= total_pages) page = total_pages - 1;
    if (page < 0) page = 0;

    if (fcount == 0) {
        const int ecard_h = compact ? 130 : 170;
        pui_dotted_card(api, pad, list_top + 4, w - 2 * pad, ecard_h);
        pui_vicon(api, pad, list_top + (compact ? 22 : 34), w - 2 * pad, 44, PUI_ICO_PLUS, AVOCADO_FONT_ICON_LG);
        const char* empty_txt = (filter_mode == FILTER_DONE)
            ? "No completed tasks in this view."
            : (scope_mode == SCOPE_DAY ? "Clear day! Tap + to add a task." : "No tasks here. Tap + to add.");
        pui_vtext(api, pad + 16, list_top + (compact ? 74 : 96),
                  w - 2 * pad - 32, 36, empty_txt, compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD, AVOCADO_ALIGN_CENTER);
    } else {
        int start = page * per_page;
        int end = start + per_page;
        if (end > fcount) end = fcount;

        const int cb_sz = compact ? 44 : 54;
        const int menu_w = compact ? 46 : 54;
        const int title_x = pad + 10 + cb_sz + 8;
        const int title_w = w - pad - menu_w - 14 - title_x;

        for (int idx = start; idx < end; ++idx) {
            const int ti = filtered[idx];
            const int ry = list_top + (idx - start) * (row_h + row_gap);
            pui_dotted_card(api, pad, ry, w - 2 * pad, row_h);

            const int btn_y = ry + (row_h - cb_sz) / 2;
            void* cb = api->button(api->root, pad + 10, btn_y, cb_sz, cb_sz,
                                   tasks[ti].done ? PUI_ICO_CHECK : "",
                                   on_toggle_task, (void*)(intptr_t)ti,
                                   tasks[ti].done ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
            api->set_border(cb, PUI_RAD_SM, 2);
            if (tasks[ti].done) api->set_font_size(cb, AVOCADO_FONT_ICON_LG);

            /* Transparent title button inherits subtle dotted card fill cleanly */
            const int th = compact ? 30 : 42;
            void* tb = api->button(api->root, title_x, ry + (compact ? 4 : 8), title_w, th,
                                   tasks[ti].title, on_toggle_task, (void*)(intptr_t)ti, AVOCADO_BTN_TRANSP);
            api->set_border(tb, 0, 0);
            api->set_font_size(tb, compact ? AVOCADO_FONT_SM : AVOCADO_FONT_MD);
            api->set_align(tb, AVOCADO_ALIGN_LEFT);

            /* Priority (Low / Medium / Urgent) + Repeat & Date subtitle */
            char meta[48];
            char* mp = pui_put_str(meta, meta + sizeof(meta), kPrioLabels[clamp_prio(tasks[ti].prio) - 1]);
            if (tasks[ti].repeat != REPEAT_NONE) {
                static const char* const kRepNames[4] = {"", "Daily", "Wkdays", "Weekly"};
                mp = pui_put_str(mp, meta + sizeof(meta), "  " BULLET_UTF8 "  ");
                mp = pui_put_str(mp, meta + sizeof(meta), kRepNames[clamp_repeat(tasks[ti].repeat)]);
            }
            if (scope_mode == SCOPE_ALL) {
                char dtag[16];
                format_date_short(tasks[ti].ymd, dtag, sizeof(dtag));
                mp = pui_put_str(mp, meta + sizeof(meta), "  " BULLET_UTF8 "  ");
                mp = pui_put_str(mp, meta + sizeof(meta), dtag);
            }
            *mp = '\0';
            void* ml = api->label(api->root, title_x + 12, ry + (compact ? 35 : 52),
                                  title_w - 14, compact ? 20 : 24, meta);
            api->set_font_size(ml, AVOCADO_FONT_XS);

            void* mb = api->button(api->root, w - pad - menu_w - 10, btn_y, menu_w, cb_sz,
                                   BULLET_UTF8 BULLET_UTF8 BULLET_UTF8,
                                   on_open_task_menu, (void*)(intptr_t)ti, AVOCADO_BTN_NORMAL);
            api->set_border(mb, PUI_RAD_SM, 2);
            api->set_font_size(mb, AVOCADO_FONT_XS);
        }
    }

    if (total_pages > 1) {
        const int ny = h - (compact ? 40 : 50);
        const int nh = compact ? 34 : 42;
        if (page > 0) {
            pui_pill_button(api, pad, ny, 114, nh, "< Prev", on_page_delta, (void*)(intptr_t)(-1), 0, AVOCADO_FONT_XS);
        }
        char ptxt[28];
        char* pp = pui_put_str(ptxt, ptxt + sizeof(ptxt), "Page ");
        pp = pui_put_int(pp, ptxt + sizeof(ptxt), page + 1);
        pp = pui_put_str(pp, ptxt + sizeof(ptxt), " / ");
        pp = pui_put_int(pp, ptxt + sizeof(ptxt), total_pages);
        *pp = '\0';
        pui_vtext(api, 132, ny, w - 264, nh, ptxt, AVOCADO_FONT_XS, AVOCADO_ALIGN_CENTER);
        if (page + 1 < total_pages) {
            pui_pill_button(api, w - pad - 114, ny, 114, nh, "Next >", on_page_delta, (void*)(intptr_t)(+1), 0, AVOCADO_FONT_XS);
        }
    } else if (fcount > 0) {
        pui_vtext(api, 16, h - (compact ? 26 : 30), w - 32, 22,
                  "Tap task to check  " BULLET_UTF8 "  Tap " BULLET_UTF8 BULLET_UTF8 BULLET_UTF8 " for priority/date/repeat",
                  AVOCADO_FONT_XS, AVOCADO_ALIGN_CENTER);
    }
}

static void render(void) {
    api->clear(api->root);
    const int w = api->width;
    const int h = api->height;
    if (view_mode == VIEW_CALENDAR) render_calendar(w, h);
    else if (view_mode == VIEW_TASK_MENU) render_task_menu(w, h);
    else if (view_mode == VIEW_OPTIONS) render_options(w, h);
    else render_main(w, h);
}

int app_main(int argc, char** argv) {
    if (argc != 1 || !argv || !argv[0]) return -1;
    api = (const avocado_plugin_api_t*)argv[0];
    if (api->abi_version != AVOCADO_PLUGIN_ABI_VERSION ||
        api->ext_magic != AVOCADO_PLUGIN_EXT_MAGIC ||
        !api->label || !api->button || !api->set_text || !api->set_align ||
        !api->set_font_size || !api->set_border || !api->clear ||
        !api->load_data || !api->save_data || !api->prompt_text || !api->set_button_style) {
        return -1;
    }

    today_ymd = read_today_ymd();
    view_ymd = today_ymd;
    ymd_unpack(today_ymd, &cal_y, &cal_m, NULL);
    menu_task_idx = -1;
    cal_pick_task_idx = -1;
    filter_mode = FILTER_ALL;
    page = 0;

    load_all();

    if (opt_start_view == 1) { scope_mode = SCOPE_INBOX; view_mode = VIEW_MAIN; }
    else if (opt_start_view == 2) { scope_mode = SCOPE_ALL; view_mode = VIEW_MAIN; }
    else if (opt_start_view == 3) { scope_mode = SCOPE_DAY; view_mode = VIEW_CALENDAR; }
    else { scope_mode = SCOPE_DAY; view_mode = VIEW_MAIN; }

    render();
    return 0;
}

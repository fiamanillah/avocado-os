#include "../../avocado/hal/avocado_plugin_api.h"
#include <stddef.h>
#include <stdint.h>

#define MAX_TASKS 32
#define MAX_TITLE 44
#define PER_PAGE  6

typedef struct {
    uint8_t daily;
    uint8_t done;
    char title[MAX_TITLE];
} TaskItem;

static const avocado_plugin_api_t* api;
static TaskItem tasks[MAX_TASKS];
static int task_count;
static int saved_ymd;
static int today_ymd;
static int filter_mode; /* 0=All, 1=Daily, 2=One-time */
static int page;
static int screen_mode; /* 0=List, 1=Add */

static char draft[MAX_TITLE];
static int draft_len;
static uint8_t draft_daily = 1;
static uint8_t draft_upper = 1;
static void* draft_lbl;

static void str_copy(char* dst, size_t cap, const char* src) {
    size_t i = 0;
    if (!dst || cap == 0) return;
    if (src) {
        while (i + 1 < cap && src[i]) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

static size_t str_len(const char* s) {
    size_t n = 0;
    if (!s) return 0;
    while (s[n]) ++n;
    return n;
}

static char* put_str(char* p, char* end, const char* s) {
    if (!s) return p;
    while (*s && p + 1 < end) *p++ = *s++;
    return p;
}

static char* put_int(char* p, char* end, int v) {
    char tmp[16];
    int n = 0;
    unsigned u;
    if (v < 0) {
        if (p + 1 < end) *p++ = '-';
        u = (unsigned)(-v);
    } else {
        u = (unsigned)v;
    }
    do {
        tmp[n++] = (char)('0' + (u % 10u));
        u /= 10u;
    } while (u && n < 16);
    while (n > 0 && p + 1 < end) *p++ = tmp[--n];
    return p;
}

static void render(void);

static void save_all(void) {
    char buf[4096];
    char* p = buf;
    char* end = buf + sizeof(buf);
    p = put_str(p, end, "DATE\t");
    p = put_int(p, end, saved_ymd > 0 ? saved_ymd : today_ymd);
    if (p + 1 < end) *p++ = '\n';
    for (int i = 0; i < task_count; ++i) {
        if (p + 4 >= end) break;
        *p++ = tasks[i].daily ? '1' : '0';
        *p++ = '\t';
        *p++ = tasks[i].done ? '1' : '0';
        *p++ = '\t';
        p = put_str(p, end, tasks[i].title);
        if (p + 1 < end) *p++ = '\n';
    }
    *p = '\0';
    api->save_data(api->host, buf, (int)(p - buf));
}

static int parse_int(const char* s, const char** next_out) {
    int v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        ++s;
    }
    if (next_out) *next_out = s;
    return v;
}

static void load_all(void) {
    char buf[4096];
    int n = api->load_data(api->host, buf, (int)sizeof(buf));
    task_count = 0;
    saved_ymd = 0;
    if (n <= 0) {
        task_count = 3;
        tasks[0].daily = 1; tasks[0].done = 0; str_copy(tasks[0].title, MAX_TITLE, "Read 20 pages");
        tasks[1].daily = 1; tasks[1].done = 0; str_copy(tasks[1].title, MAX_TITLE, "Review flashcards");
        tasks[2].daily = 0; tasks[2].done = 0; str_copy(tasks[2].title, MAX_TITLE, "Plan today");
        saved_ymd = today_ymd;
        save_all();
        return;
    }
    const char* p = buf;
    const char* end = buf + n;
    while (p < end) {
        const char* nl = p;
        while (nl < end && *nl != '\n') ++nl;
        int line_len = (int)(nl - p);
        if (line_len > 0 && p[line_len - 1] == '\r') --line_len;
        if (line_len >= 5 && p[0] == 'D' && p[1] == 'A' && p[2] == 'T' && p[3] == 'E' && p[4] == '\t') {
            saved_ymd = parse_int(p + 5, NULL);
        } else if (line_len >= 5 && p[1] == '\t' && p[3] == '\t' && task_count < MAX_TASKS) {
            TaskItem* t = &tasks[task_count];
            t->daily = (p[0] == '1') ? 1 : 0;
            t->done = (p[2] == '1') ? 1 : 0;
            size_t ti = 0;
            for (int k = 4; k < line_len && ti + 1 < MAX_TITLE; ++k) {
                char ch = p[k];
                if (ch >= 0x20 && ch != '\t') t->title[ti++] = ch;
            }
            t->title[ti] = '\0';
            if (ti > 0) ++task_count;
        }
        p = nl + 1;
    }
    if (today_ymd > 0 && saved_ymd != today_ymd) {
        for (int i = 0; i < task_count; ++i) {
            if (tasks[i].daily) tasks[i].done = 0;
        }
        saved_ymd = today_ymd;
        save_all();
    }
}

static int task_matches_filter(const TaskItem* t) {
    if (filter_mode == 1) return t->daily != 0;
    if (filter_mode == 2) return t->daily == 0;
    return 1;
}

static void on_toggle_task(void* ctx) {
    int idx = (int)(intptr_t)ctx;
    if (idx < 0 || idx >= task_count) return;
    tasks[idx].done = tasks[idx].done ? 0 : 1;
    save_all();
    render();
}

static void on_delete_task(void* ctx) {
    int idx = (int)(intptr_t)ctx;
    if (idx < 0 || idx >= task_count) return;
    for (int i = idx; i + 1 < task_count; ++i) tasks[i] = tasks[i + 1];
    --task_count;
    save_all();
    render();
}

static void on_set_filter(void* ctx) {
    int fm = (int)(intptr_t)ctx;
    if (fm < 0 || fm > 2) return;
    filter_mode = fm;
    page = 0;
    render();
}

static void on_page_delta(void* ctx) {
    int d = (int)(intptr_t)ctx;
    page += d;
    if (page < 0) page = 0;
    render();
}

static void on_clear_done(void* ctx) {
    (void)ctx;
    int removed_once = 0;
    int w = 0;
    for (int i = 0; i < task_count; ++i) {
        if (!tasks[i].daily && tasks[i].done) {
            removed_once = 1;
            continue;
        }
        tasks[w++] = tasks[i];
    }
    task_count = w;
    if (!removed_once) {
        for (int i = 0; i < task_count; ++i) {
            if (tasks[i].daily) tasks[i].done = 0;
        }
    }
    save_all();
    render();
}

static void on_open_add(void* ctx) {
    (void)ctx;
    draft_len = 0;
    draft[0] = '\0';
    draft_daily = 1;
    draft_upper = 1;
    screen_mode = 1;
    render();
}

static void update_draft_label(void) {
    if (!draft_lbl) return;
    char out[MAX_TITLE + 8];
    char* p = out;
    char* end = out + sizeof(out);
    if (draft_len == 0) {
        p = put_str(p, end, "Type task title...");
    } else {
        p = put_str(p, end, draft);
        p = put_str(p, end, "_");
    }
    *p = '\0';
    api->set_text(draft_lbl, out);
}

static void on_key_char(void* ctx) {
    char ch = (char)(uintptr_t)ctx;
    if (ch == '\b') {
        if (draft_len > 0) {
            draft[--draft_len] = '\0';
            if (draft_len == 0 && !draft_upper) {
                draft_upper = 1;
                render();
                return;
            }
        }
    } else if (draft_len + 1 < MAX_TITLE) {
        if (ch >= 'a' && ch <= 'z' && draft_upper) ch = (char)(ch - 'a' + 'A');
        draft[draft_len++] = ch;
        draft[draft_len] = '\0';
        if (draft_upper) {
            draft_upper = 0;
            render();
            return;
        }
    }
    update_draft_label();
}

static void on_preset(void* ctx) {
    const char* s = (const char*)ctx;
    str_copy(draft, MAX_TITLE, s);
    draft_len = (int)str_len(draft);
    draft_upper = 0;
    update_draft_label();
}

static void on_toggle_shift(void* ctx) {
    (void)ctx;
    draft_upper = draft_upper ? 0 : 1;
    render();
}

static void on_toggle_daily_type(void* ctx) {
    (void)ctx;
    draft_daily = draft_daily ? 0 : 1;
    render();
}

static void on_cancel_add(void* ctx) {
    (void)ctx;
    screen_mode = 0;
    render();
}

static void on_save_task(void* ctx) {
    (void)ctx;
    while (draft_len > 0 && draft[draft_len - 1] == ' ') draft[--draft_len] = '\0';
    if (draft_len == 0 || task_count >= MAX_TASKS) {
        screen_mode = 0;
        render();
        return;
    }
    TaskItem* t = &tasks[task_count++];
    t->daily = draft_daily;
    t->done = 0;
    str_copy(t->title, MAX_TITLE, draft);
    filter_mode = 0;
    page = (task_count - 1) / PER_PAGE;
    screen_mode = 0;
    save_all();
    render();
}

static void render_list(void) {
    const int w = api->width;
    const int h = api->height;

    int done_cnt = 0, daily_cnt = 0, once_cnt = 0;
    int filtered[MAX_TASKS];
    int fcount = 0;
    for (int i = 0; i < task_count; ++i) {
        if (tasks[i].done) ++done_cnt;
        if (tasks[i].daily) ++daily_cnt;
        else ++once_cnt;
        if (task_matches_filter(&tasks[i])) filtered[fcount++] = i;
    }

    char hdr[64];
    char* hp = hdr;
    char* hend = hdr + sizeof(hdr);
    hp = put_int(hp, hend, done_cnt);
    hp = put_str(hp, hend, "/");
    hp = put_int(hp, hend, task_count);
    hp = put_str(hp, hend, " done");
    if (today_ymd > 0) {
        hp = put_str(hp, hend, " \xE2\x80\xA2 ");
        hp = put_int(hp, hend, today_ymd / 10000);
        hp = put_str(hp, hend, "-");
        int mo = (today_ymd / 100) % 100;
        int da = today_ymd % 100;
        if (mo < 10) hp = put_str(hp, hend, "0");
        hp = put_int(hp, hend, mo);
        hp = put_str(hp, hend, "-");
        if (da < 10) hp = put_str(hp, hend, "0");
        hp = put_int(hp, hend, da);
    }
    *hp = '\0';

    void* sum_l = api->label(api->root, 8, 18, w - 248, 36, hdr);
    api->set_font_size(sum_l, AVOCADO_FONT_SM);

    void* add_b = api->button(api->root, w - 226, 10, 114, 48, "+ New",
                              on_open_add, NULL, AVOCADO_BTN_SOLID);
    api->set_font_size(add_b, AVOCADO_FONT_SM);
    void* clr_b = api->button(api->root, w - 104, 10, 96, 48, "Clear",
                              on_clear_done, NULL, AVOCADO_BTN_NORMAL);
    api->set_font_size(clr_b, AVOCADO_FONT_SM);

    const int tab_gap = 10;
    const int tab_w = (w - 16 - 2 * tab_gap) / 3;
    const int counts[3] = {task_count, daily_cnt, once_cnt};
    const char* tnames[3] = {"All", "Daily", "One-off"};
    for (int ti = 0; ti < 3; ++ti) {
        char tl[32];
        char* tp = put_str(tl, tl + sizeof(tl), tnames[ti]);
        tp = put_str(tp, tl + sizeof(tl), " (");
        tp = put_int(tp, tl + sizeof(tl), counts[ti]);
        tp = put_str(tp, tl + sizeof(tl), ")");
        *tp = '\0';
        api->button(api->root, 8 + ti * (tab_w + tab_gap), 72, tab_w, 46, tl,
                    on_set_filter, (void*)(intptr_t)ti,
                    (filter_mode == ti) ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
    }

    int total_pages = (fcount + PER_PAGE - 1) / PER_PAGE;
    if (total_pages < 1) total_pages = 1;
    if (page >= total_pages) page = total_pages - 1;
    if (page < 0) page = 0;

    if (fcount == 0) {
        void* card = api->label(api->root, 8, 134, w - 16, 150, "");
        api->set_border(card, 14, 2);
        void* el = api->label(api->root, 24, 192, w - 48, 40,
                              "No tasks yet. Tap + New to add a task.");
        api->set_align(el, AVOCADO_ALIGN_CENTER);
        api->set_font_size(el, AVOCADO_FONT_SM);
    } else {
        int start = page * PER_PAGE;
        int end = start + PER_PAGE;
        if (end > fcount) end = fcount;
        const int row_h = 112;
        const int row_gap = 10;
        for (int idx = start; idx < end; ++idx) {
            int ti = filtered[idx];
            int ry = 132 + (idx - start) * (row_h + row_gap);
            void* card = api->label(api->root, 8, ry, w - 16, row_h, "");
            api->set_border(card, 14, 2);

            char row_txt[96];
            char* rp = row_txt;
            char* rend = row_txt + sizeof(row_txt);
            rp = put_str(rp, rend, tasks[ti].done ? "[x]  " : "[  ]  ");
            rp = put_str(rp, rend, tasks[ti].title);
            rp = put_str(rp, rend, tasks[ti].daily ? "  \xE2\x80\xA2 Daily" : "  \xE2\x80\xA2 Once");
            *rp = '\0';

            api->button(api->root, 18, ry + 11, w - 122, row_h - 22, row_txt,
                        on_toggle_task, (void*)(intptr_t)ti,
                        tasks[ti].done ? AVOCADO_BTN_BOLD : AVOCADO_BTN_NORMAL);
            api->button(api->root, w - 96, ry + 11, 78, row_h - 22, "Del",
                        on_delete_task, (void*)(intptr_t)ti, AVOCADO_BTN_NORMAL);
        }
    }

    if (total_pages > 1) {
        int ny = h - 98;
        if (page > 0) {
            api->button(api->root, 8, ny, 124, 46, "< Prev",
                        on_page_delta, (void*)(intptr_t)(-1), AVOCADO_BTN_NORMAL);
        }
        char ptxt[32];
        char* pp = put_str(ptxt, ptxt + sizeof(ptxt), "Page ");
        pp = put_int(pp, ptxt + sizeof(ptxt), page + 1);
        pp = put_str(pp, ptxt + sizeof(ptxt), " / ");
        pp = put_int(pp, ptxt + sizeof(ptxt), total_pages);
        *pp = '\0';
        void* pl = api->label(api->root, 140, ny + 10, w - 280, 32, ptxt);
        api->set_align(pl, AVOCADO_ALIGN_CENTER);
        api->set_font_size(pl, AVOCADO_FONT_XS);
        if (page + 1 < total_pages) {
            api->button(api->root, w - 132, ny, 124, 46, "Next >",
                        on_page_delta, (void*)(intptr_t)(+1), AVOCADO_BTN_NORMAL);
        }
    }

    void* tip = api->label(api->root, 8, h - 36, w - 16, 28,
                           "Tap task to check off \xE2\x80\xA2 Daily tasks auto-reset daily");
    api->set_align(tip, AVOCADO_ALIGN_CENTER);
    api->set_font_size(tip, AVOCADO_FONT_XS);
}

static void render_add(void) {
    const int w = api->width;
    void* hdr = api->label(api->root, 10, 14, w - 140, 36, "Add New Task");
    api->set_font_size(hdr, AVOCADO_FONT_MD);
    api->button(api->root, w - 124, 8, 116, 46, "Cancel",
                on_cancel_add, NULL, AVOCADO_BTN_NORMAL);

    void* box = api->label(api->root, 8, 66, w - 16, 76, "");
    api->set_border(box, 14, 2);
    draft_lbl = api->label(api->root, 24, 86, w - 48, 40, "");
    api->set_font_size(draft_lbl, AVOCADO_FONT_MD);
    update_draft_label();

    static const char* const presets[4] = {"Read 20 pages", "Exercise", "Review notes", "Drink water"};
    const int pgap = 8;
    const int pw = (w - 16 - 3 * pgap) / 4;
    for (int i = 0; i < 4; ++i) {
        api->button(api->root, 8 + i * (pw + pgap), 154, pw, 46, presets[i],
                    on_preset, (void*)presets[i], AVOCADO_BTN_NORMAL);
    }

    const int bw = (w - 28) / 2;
    api->button(api->root, 8, 214, bw, 54,
                draft_daily ? "Repeat: Daily" : "Type: One-time",
                on_toggle_daily_type, NULL,
                draft_daily ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
    api->button(api->root, 20 + bw, 214, w - 28 - bw, 54,
                "Save Task", on_save_task, NULL, AVOCADO_BTN_SOLID);

    static const char r0[] = "qwertyuiop";
    static const char r1[] = "asdfghjkl";
    static const char r2[] = "zxcvbnm";
    static const char r3[] = "1234567890";
    const int kgap = 6;
    const int kh = 70;
    const int kw10 = (w - 16 - 9 * kgap) / 10;

    for (int i = 0; i < 10; ++i) {
        char c = draft_upper ? (char)(r0[i] - 'a' + 'A') : r0[i];
        char txt[2] = {c, '\0'};
        api->button(api->root, 8 + i * (kw10 + kgap), 286, kw10, kh, txt,
                    on_key_char, (void*)(uintptr_t)r0[i], AVOCADO_BTN_NORMAL);
    }
    const int x1_off = 8 + (w - 16 - (9 * kw10 + 8 * kgap)) / 2;
    for (int i = 0; i < 9; ++i) {
        char c = draft_upper ? (char)(r1[i] - 'a' + 'A') : r1[i];
        char txt[2] = {c, '\0'};
        api->button(api->root, x1_off + i * (kw10 + kgap), 286 + kh + kgap, kw10, kh, txt,
                    on_key_char, (void*)(uintptr_t)r1[i], AVOCADO_BTN_NORMAL);
    }
    const int y2 = 286 + 2 * (kh + kgap);
    const int sh_w = kw10 + 18;
    api->button(api->root, 8, y2, sh_w, kh, "Aa",
                on_toggle_shift, NULL, draft_upper ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
    const int r2_x0 = 8 + sh_w + kgap;
    for (int i = 0; i < 7; ++i) {
        char c = draft_upper ? (char)(r2[i] - 'a' + 'A') : r2[i];
        char txt[2] = {c, '\0'};
        api->button(api->root, r2_x0 + i * (kw10 + kgap), y2, kw10, kh, txt,
                    on_key_char, (void*)(uintptr_t)r2[i], AVOCADO_BTN_NORMAL);
    }
    const int del_x = r2_x0 + 7 * (kw10 + kgap);
    api->button(api->root, del_x, y2, w - 8 - del_x, kh, "Del",
                on_key_char, (void*)(uintptr_t)'\b', AVOCADO_BTN_BOLD);

    const int y3 = 286 + 3 * (kh + kgap);
    for (int i = 0; i < 10; ++i) {
        char txt[2] = {r3[i], '\0'};
        api->button(api->root, 8 + i * (kw10 + kgap), y3, kw10, kh, txt,
                    on_key_char, (void*)(uintptr_t)r3[i], AVOCADO_BTN_NORMAL);
    }

    const int y4 = 286 + 4 * (kh + kgap);
    const int sym_w = 78;
    const int save_w = 136;
    const int sp_w = w - 16 - 2 * sym_w - save_w - 3 * kgap;
    api->button(api->root, 8, y4, sym_w, kh, "-",
                on_key_char, (void*)(uintptr_t)'-', AVOCADO_BTN_NORMAL);
    api->button(api->root, 8 + sym_w + kgap, y4, sym_w, kh, ":",
                on_key_char, (void*)(uintptr_t)':', AVOCADO_BTN_NORMAL);
    api->button(api->root, 8 + 2 * (sym_w + kgap), y4, sp_w, kh, "Space",
                on_key_char, (void*)(uintptr_t)' ', AVOCADO_BTN_NORMAL);
    api->button(api->root, w - 8 - save_w, y4, save_w, kh, "Done",
                on_save_task, NULL, AVOCADO_BTN_SOLID);
}

static void render(void) {
    draft_lbl = NULL;
    api->clear(api->root);
    if (screen_mode == 1) render_add();
    else render_list();
}

int app_main(int argc, char** argv) {
    if (argc != 1 || !argv || !argv[0]) return -1;
    api = (const avocado_plugin_api_t*)argv[0];
    if (api->abi_version != AVOCADO_PLUGIN_ABI_VERSION ||
        api->ext_magic != AVOCADO_PLUGIN_EXT_MAGIC ||
        !api->label || !api->button || !api->set_text ||
        !api->clear || !api->load_data || !api->save_data || !api->get_date) {
        return -1;
    }
    int y = 2026, m = 1, d = 1;
    api->get_date(api->host, &y, &m, &d);
    today_ymd = y * 10000 + m * 100 + d;
    filter_mode = 0;
    page = 0;
    screen_mode = 0;
    load_all();
    render();
    return 0;
}

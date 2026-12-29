#include "../../avocado/hal/avocado_plugin_api.h"
#include <stddef.h>
#include <stdint.h>

#define MAX_TASKS 40
#define MAX_TITLE 64
#define PER_PAGE  7

/* Lucide codepoints from avocado_icons.ttf (must match avocado_icons.h) */
#define ICO_CHECK "\xEE\x81\xAC" /* U+E06C check */
#define ICO_TRASH "\xEE\x86\x8E" /* U+E18E trash-2 */
#define ICO_EDIT  "\xEE\x83\xB4" /* U+E0F4 highlighter / edit pen */
#define ICO_PLUS  "\xEE\x84\xBD" /* U+E13D plus */

typedef struct {
    uint8_t done;
    char title[MAX_TITLE];
} TaskItem;

static const avocado_plugin_api_t* api;
static TaskItem tasks[MAX_TASKS];
static int task_count;
static int filter_mode; /* 0=All, 1=Open, 2=Done */
static int page;
static void* sum_lbl;
static void* clr_btn;
static void* tab_btns[3];
static void* row_cbs[PER_PAGE];
static int row_tis[PER_PAGE];
static int row_slots;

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

static char* put_str(char* p, char* end, const char* s) {
    if (!s) return p;
    while (*s && p + 1 < end) *p++ = *s++;
    return p;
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

static void render(void);

static void save_all(void) {
    char buf[4096];
    char* p = buf;
    char* end = buf + sizeof(buf);
    for (int i = task_count - 1; i >= 0; --i) {
        if (p + 3 >= end) break;
        *p++ = tasks[i].done ? '1' : '0';
        *p++ = '\t';
        p = put_str(p, end, tasks[i].title);
        if (p + 1 < end) *p++ = '\n';
    }
    *p = '\0';
    api->save_data(api->host, buf, (int)(p - buf));
}

static void load_all(void) {
    char buf[4096];
    int n = api->load_data(api->host, buf, (int)sizeof(buf));
    task_count = 0;
    if (n <= 0) {
        task_count = 2;
        tasks[0].done = 1; str_copy(tasks[0].title, MAX_TITLE, "Tap checkbox to toggle done");
        tasks[1].done = 0; str_copy(tasks[1].title, MAX_TITLE, "Tap + New to add a task");
        save_all();
        return;
    }
    const char* p = buf;
    const char* end = buf + n;
    while (p < end && task_count < MAX_TASKS) {
        const char* nl = p;
        while (nl < end && *nl != '\n') ++nl;
        int line_len = (int)(nl - p);
        if (line_len > 0 && p[line_len - 1] == '\r') --line_len;
        /* Support simple "<done>\t<title>" (and ignore any legacy DATE header) */
        int title_off = -1;
        uint8_t done_val = 0;
        if (line_len >= 3 && (p[0] == '0' || p[0] == '1') && p[1] == '\t') {
            done_val = (p[0] == '1') ? 1 : 0;
            title_off = (line_len >= 5 && (p[2] == '0' || p[2] == '1') && p[3] == '\t') ? 4 : 2;
            if (title_off == 4) done_val = (p[2] == '1') ? 1 : 0;
        }
        if (title_off >= 0 && title_off < line_len) {
            TaskItem* t = &tasks[task_count];
            t->done = done_val;
            size_t ti = 0;
            for (int k = title_off; k < line_len && ti + 1 < MAX_TITLE; ++k) {
                char ch = p[k];
                if (ch >= 0x20 && ch != '\t') t->title[ti++] = ch;
            }
            t->title[ti] = '\0';
            if (ti > 0) ++task_count;
        }
        p = nl + 1;
    }
    for (int i = 0; i < task_count / 2; ++i) {
        TaskItem tmp = tasks[i];
        tasks[i] = tasks[task_count - 1 - i];
        tasks[task_count - 1 - i] = tmp;
    }
}

static void format_summary(char* out, size_t cap, int open_cnt, int done_cnt) {
    char* hp = put_int(out, out + cap, open_cnt);
    hp = put_str(hp, out + cap, " open  \xE2\x80\xA2  ");
    hp = put_int(hp, out + cap, done_cnt);
    hp = put_str(hp, out + cap, " done");
    *hp = '\0';
}

static void format_tab(char* out, size_t cap, int ti, int count) {
    static const char* const tnames[3] = {"All", "Open", "Done"};
    char* tp = put_str(out, out + cap, tnames[ti]);
    tp = put_str(tp, out + cap, " (");
    tp = put_int(tp, out + cap, count);
    tp = put_str(tp, out + cap, ")");
    *tp = '\0';
}

static int matches_filter(const TaskItem* t) {
    if (filter_mode == 1) return t->done == 0;
    if (filter_mode == 2) return t->done != 0;
    return 1;
}

static void trim_title(char* dst, size_t cap, const char* src) {
    if (!src) {
        if (cap) dst[0] = '\0';
        return;
    }
    while (*src == ' ' || *src == '\t') ++src;
    size_t n = 0;
    while (n + 1 < cap && src[n]) {
        char c = src[n];
        dst[n++] = (c == '\t' || c == '\n' || c == '\r') ? ' ' : c;
    }
    while (n > 0 && dst[n - 1] == ' ') --n;
    dst[n] = '\0';
}

static void on_toggle_task(void* ctx) {
    int idx = (int)(intptr_t)ctx;
    if (idx < 0 || idx >= task_count) return;
    const int had_clr = (clr_btn != NULL);
    tasks[idx].done = tasks[idx].done ? 0 : 1;
    save_all();

    int open_cnt = 0;
    int done_cnt = 0;
    for (int i = 0; i < task_count; ++i) {
        if (tasks[i].done) ++done_cnt;
        else ++open_cnt;
    }
    if (filter_mode == 0 && (had_clr == (done_cnt > 0)) && sum_lbl) {
        for (int s = 0; s < row_slots; ++s) {
            if (row_tis[s] == idx && row_cbs[s]) {
                char hdr[48];
                format_summary(hdr, sizeof(hdr), open_cnt, done_cnt);
                api->set_text(sum_lbl, hdr);
                const int counts[3] = {task_count, open_cnt, done_cnt};
                for (int ti = 0; ti < 3; ++ti) {
                    if (tab_btns[ti]) {
                        char tl[28];
                        format_tab(tl, sizeof(tl), ti, counts[ti]);
                        api->set_text(tab_btns[ti], tl);
                    }
                }
                const int d = tasks[idx].done != 0;
                api->set_text(row_cbs[s], d ? ICO_CHECK : "");
                api->set_button_style(row_cbs[s], d ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
                if (d) api->set_font_size(row_cbs[s], AVOCADO_FONT_ICON);
                return;
            }
        }
    }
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

static void on_add_submitted(void* ctx, const char* text) {
    (void)ctx;
    if (task_count >= MAX_TASKS) return;
    char clean[MAX_TITLE];
    trim_title(clean, MAX_TITLE, text);
    if (!clean[0]) return;
    tasks[task_count].done = 0;
    str_copy(tasks[task_count].title, MAX_TITLE, clean);
    ++task_count;
    filter_mode = (filter_mode == 2) ? 0 : filter_mode;
    page = 0;
    save_all();
    render();
}

static void on_edit_submitted(void* ctx, const char* text) {
    int idx = (int)(intptr_t)ctx;
    if (idx < 0 || idx >= task_count) return;
    char clean[MAX_TITLE];
    trim_title(clean, MAX_TITLE, text);
    if (!clean[0]) return;
    str_copy(tasks[idx].title, MAX_TITLE, clean);
    save_all();
    render();
}

static void on_open_add(void* ctx) {
    (void)ctx;
    if (task_count >= MAX_TASKS) return;
    api->prompt_text(api->host, "New Task", "What needs to get done?", "",
                     MAX_TITLE - 1, on_add_submitted, NULL);
}

static void on_open_edit(void* ctx) {
    int idx = (int)(intptr_t)ctx;
    if (idx < 0 || idx >= task_count) return;
    api->prompt_text(api->host, "Edit Task", "Update task...", tasks[idx].title,
                     MAX_TITLE - 1, on_edit_submitted, ctx);
}

static void on_clear_done(void* ctx) {
    (void)ctx;
    int w = 0;
    for (int i = 0; i < task_count; ++i) {
        if (!tasks[i].done) tasks[w++] = tasks[i];
    }
    if (w != task_count) {
        task_count = w;
        save_all();
        render();
    }
}

static void on_set_filter(void* ctx) {
    int fm = (int)(intptr_t)ctx;
    if (fm < 0 || fm > 2) return;
    filter_mode = fm;
    page = 0;
    render();
}

static void on_page_delta(void* ctx) {
    page += (int)(intptr_t)ctx;
    if (page < 0) page = 0;
    render();
}

static void render(void) {
    api->clear(api->root);
    sum_lbl = NULL;
    clr_btn = NULL;
    for (int i = 0; i < 3; ++i) tab_btns[i] = NULL;
    row_slots = 0;
    const int w = api->width;
    const int h = api->height;

    int done_cnt = 0;
    int open_cnt = 0;
    int filtered[MAX_TASKS];
    int fcount = 0;
    for (int i = task_count - 1; i >= 0; --i) {
        if (tasks[i].done) ++done_cnt;
        else ++open_cnt;
        if (matches_filter(&tasks[i])) filtered[fcount++] = i;
    }

    char hdr[48];
    format_summary(hdr, sizeof(hdr), open_cnt, done_cnt);
    sum_lbl = api->label(api->root, 8, 18, w - 290, 34, hdr);
    api->set_font_size(sum_lbl, AVOCADO_FONT_SM);

    if (done_cnt > 0) {
        clr_btn = api->button(api->root, w - 278, 8, 126, 48, "Clear Done",
                              on_clear_done, NULL, AVOCADO_BTN_NORMAL);
        api->set_font_size(clr_btn, AVOCADO_FONT_XS);
    }
    void* add_b = api->button(api->root, w - 144, 8, 136, 48, "+ New Task",
                              on_open_add, NULL, AVOCADO_BTN_SOLID);
    api->set_font_size(add_b, AVOCADO_FONT_SM);

    const int tab_gap = 10;
    const int tab_w = (w - 16 - 2 * tab_gap) / 3;
    const int counts[3] = {task_count, open_cnt, done_cnt};
    for (int ti = 0; ti < 3; ++ti) {
        char tl[28];
        format_tab(tl, sizeof(tl), ti, counts[ti]);
        tab_btns[ti] = api->button(api->root, 8 + ti * (tab_w + tab_gap), 70, tab_w, 46, tl,
                                   on_set_filter, (void*)(intptr_t)ti,
                                   (filter_mode == ti) ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
        api->set_font_size(tab_btns[ti], AVOCADO_FONT_SM);
    }

    int total_pages = (fcount + PER_PAGE - 1) / PER_PAGE;
    if (total_pages < 1) total_pages = 1;
    if (page >= total_pages) page = total_pages - 1;
    if (page < 0) page = 0;

    if (fcount == 0) {
        void* card = api->label(api->root, 8, 136, w - 16, 170, "");
        api->set_border(card, 14, 2);
        void* ico = api->label(api->root, 8, 168, w - 16, 40, ICO_PLUS);
        api->set_align(ico, AVOCADO_ALIGN_CENTER);
        api->set_font_size(ico, AVOCADO_FONT_ICON);
        void* el = api->label(api->root, 24, 224, w - 48, 36,
                              filter_mode == 2 ? "No completed tasks yet." : "No tasks yet. Tap + New Task.");
        api->set_align(el, AVOCADO_ALIGN_CENTER);
        api->set_font_size(el, AVOCADO_FONT_SM);
    } else {
        int start = page * PER_PAGE;
        int end = start + PER_PAGE;
        if (end > fcount) end = fcount;
        const int row_h = 108;
        const int row_gap = 12;
        for (int idx = start; idx < end; ++idx) {
            const int ti = filtered[idx];
            const int ry = 132 + (idx - start) * (row_h + row_gap);
            void* card = api->label(api->root, 8, ry, w - 16, row_h, "");
            api->set_border(card, 14, 2);

            /* 1. Visual Checkbox (solid black + white check icon when done; crisp hollow box when open) */
            void* cb = api->button(api->root, 22, ry + 27, 54, 54,
                                   tasks[ti].done ? ICO_CHECK : "",
                                   on_toggle_task, (void*)(intptr_t)ti,
                                   tasks[ti].done ? AVOCADO_BTN_SOLID : AVOCADO_BTN_NORMAL);
            if (tasks[ti].done) api->set_font_size(cb, AVOCADO_FONT_ICON);
            if (row_slots < PER_PAGE) {
                row_cbs[row_slots] = cb;
                row_tis[row_slots] = ti;
                ++row_slots;
            }

            /* 2. Left-aligned clickable Task Title (tapping toggles done too) */
            const int title_w = w - 216;
            void* tb = api->button(api->root, 86, ry + 14, title_w, row_h - 28,
                                   tasks[ti].title, on_toggle_task, (void*)(intptr_t)ti,
                                   AVOCADO_BTN_NORMAL);
            api->set_border(tb, 8, 0);
            api->set_font_size(tb, AVOCADO_FONT_SM);
            api->set_align(tb, AVOCADO_ALIGN_LEFT);

            /* 3. Edit & Delete icon actions on the right */
            void* eb = api->button(api->root, w - 124, ry + 27, 50, 54, ICO_EDIT,
                                   on_open_edit, (void*)(intptr_t)ti, AVOCADO_BTN_NORMAL);
            api->set_font_size(eb, AVOCADO_FONT_ICON);

            void* db = api->button(api->root, w - 68, ry + 27, 50, 54, ICO_TRASH,
                                   on_delete_task, (void*)(intptr_t)ti, AVOCADO_BTN_NORMAL);
            api->set_font_size(db, AVOCADO_FONT_ICON);
        }
    }

    if (total_pages > 1) {
        const int ny = h - 76;
        if (page > 0) {
            void* pb = api->button(api->root, 8, ny, 128, 46, "< Prev",
                                   on_page_delta, (void*)(intptr_t)(-1), AVOCADO_BTN_NORMAL);
            api->set_font_size(pb, AVOCADO_FONT_SM);
        }
        char ptxt[28];
        char* pp = put_str(ptxt, ptxt + sizeof(ptxt), "Page ");
        pp = put_int(pp, ptxt + sizeof(ptxt), page + 1);
        pp = put_str(pp, ptxt + sizeof(ptxt), " / ");
        pp = put_int(pp, ptxt + sizeof(ptxt), total_pages);
        *pp = '\0';
        void* pl = api->label(api->root, 144, ny + 10, w - 288, 32, ptxt);
        api->set_align(pl, AVOCADO_ALIGN_CENTER);
        api->set_font_size(pl, AVOCADO_FONT_XS);
        if (page + 1 < total_pages) {
            void* nb = api->button(api->root, w - 136, ny, 128, 46, "Next >",
                                   on_page_delta, (void*)(intptr_t)(+1), AVOCADO_BTN_NORMAL);
            api->set_font_size(nb, AVOCADO_FONT_SM);
        }
    }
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
    filter_mode = 0;
    page = 0;
    load_all();
    render();
    return 0;
}

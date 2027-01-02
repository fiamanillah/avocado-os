#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "avocado/hal/avocado_plugin_api.h"
#include "plugins/calculator/calculator_engine.h"
#include "tests/test_common.h"

namespace {

struct MockWidget {
    int id = 0;
    bool is_button = false;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    std::string text;
    int align = AVOCADO_ALIGN_LEFT;
    int font_size = AVOCADO_FONT_SM;
    int radius = 0;
    int border_w = 0;
    int btn_style = AVOCADO_BTN_NORMAL;
    void (*on_click)(void*) = nullptr;
    void* ctx = nullptr;
};

struct MockHost {
    std::vector<MockWidget> widgets;
    int next_id = 1;
    std::string storage;
    int save_calls = 0;
    int read_calls = 0;
    bool fail_save = false;
    bool prompt_opened = false;
    std::string prompt_title;
    void (*prompt_cb)(void*, const char*) = nullptr;
    void* prompt_ctx = nullptr;
    int rtc_year = 2027, rtc_month = 1, rtc_day = 1;
    int rtc_hour = 14, rtc_min = 5, rtc_sec = 0;
    int clock_24h = 0;
    bool wifi_on = true;
    int async_dl_polls = 0;
    std::map<std::string, std::string> sd_files;
    std::string last_dl_url;
    void (*tick_cb)(void*) = nullptr;
    void* tick_ctx = nullptr;
    avocado_plugin_api_t api{};

    static MockHost* from(void* root_or_host) {
        return static_cast<MockHost*>(root_or_host);
    }

    MockWidget* find_by_id(void* ptr) {
        int id = static_cast<int>(reinterpret_cast<intptr_t>(ptr));
        for (auto& w : widgets) {
            if (w.id == id) return &w;
        }
        return nullptr;
    }

    static void* s_label(void* parent, int x, int y, int w, int h, const char* text) {
        auto* mh = from(parent);
        MockWidget mw;
        mw.id = mh->next_id++;
        mw.is_button = false;
        mw.x = x; mw.y = y; mw.w = w; mw.h = h;
        mw.text = text ? text : "";
        mh->widgets.push_back(mw);
        return reinterpret_cast<void*>(static_cast<intptr_t>(mw.id));
    }

    static void* s_button(void* parent, int x, int y, int w, int h, const char* text,
                          void (*on_click)(void*), void* ctx, int style) {
        auto* mh = from(parent);
        MockWidget mw;
        mw.id = mh->next_id++;
        mw.is_button = true;
        mw.x = x; mw.y = y; mw.w = w; mw.h = h;
        mw.text = text ? text : "";
        mw.btn_style = style;
        mw.on_click = on_click;
        mw.ctx = ctx;
        mh->widgets.push_back(mw);
        return reinterpret_cast<void*>(static_cast<intptr_t>(mw.id));
    }

    static void s_set_text(void* w, const char* text) {
        if (!active_host || !w) return;
        if (auto* mw = active_host->find_by_id(w)) mw->text = text ? text : "";
    }

    static void s_set_align(void* w, int align) {
        if (!active_host || !w) return;
        if (auto* mw = active_host->find_by_id(w)) mw->align = align;
    }

    static void s_set_font_size(void* w, int sz) {
        if (!active_host || !w) return;
        if (auto* mw = active_host->find_by_id(w)) mw->font_size = sz;
    }

    static void s_set_border(void* w, int r, int bw) {
        if (!active_host || !w) return;
        if (auto* mw = active_host->find_by_id(w)) {
            mw->radius = r;
            mw->border_w = bw;
        }
    }

    static void s_clear(void* root) {
        auto* mh = from(root);
        if (mh) mh->widgets.clear();
    }

    static int s_load_data(void* host, char* buf, int cap) {
        auto* mh = from(host);
        if (!mh || !buf || cap <= 0) return 0;
        int n = static_cast<int>(std::min<size_t>(mh->storage.size(), static_cast<size_t>(cap - 1)));
        if (n > 0) std::memcpy(buf, mh->storage.data(), static_cast<size_t>(n));
        buf[n] = '\0';
        return n;
    }

    static int s_save_data(void* host, const char* data, int len) {
        auto* mh = from(host);
        if (!mh || mh->fail_save) return -1;
        mh->storage.assign(data ? data : "", (len > 0) ? static_cast<size_t>(len) : 0);
        ++mh->save_calls;
        return len;
    }

    static void s_prompt_text(void* host, const char* title, const char*, const char*,
                              int, void (*cb)(void*, const char*), void* ctx) {
        auto* mh = from(host);
        if (!mh) return;
        mh->prompt_opened = true;
        mh->prompt_title = title ? title : "";
        mh->prompt_cb = cb;
        mh->prompt_ctx = ctx;
    }

    static void s_set_button_style(void* w, int st) {
        if (!active_host || !w) return;
        if (auto* mw = active_host->find_by_id(w)) mw->btn_style = st;
    }

    static int s_get_date(void* host, int* y, int* m, int* d) {
        auto* mh = from(host);
        if (!mh) return -1;
        if (y) *y = mh->rtc_year;
        if (m) *m = mh->rtc_month;
        if (d) *d = mh->rtc_day;
        return 0;
    }

    static int s_get_time(void* host, int* h, int* m, int* s) {
        auto* mh = from(host);
        if (!mh) return -1;
        if (h) *h = mh->rtc_hour;
        if (m) *m = mh->rtc_min;
        if (s) *s = mh->rtc_sec;
        return 0;
    }

    static void s_set_tick_cb(void* host, void (*cb)(void*), void* ctx, int) {
        auto* mh = from(host);
        if (!mh) return;
        mh->tick_cb = cb;
        mh->tick_ctx = ctx;
    }

    static int s_read_sd_file(void* host, const char* rel, int off, char* buf, int cap) {
        auto* mh = from(host);
        if (!mh || !rel || !buf || cap <= 1 || off < 0) return -1;
        ++mh->read_calls;
        auto it = mh->sd_files.find(rel);
        if (it == mh->sd_files.end()) return -1;
        const std::string& content = it->second;
        if (static_cast<size_t>(off) >= content.size()) return 0;
        const int n = static_cast<int>(std::min<size_t>(content.size() - static_cast<size_t>(off),
                                                        static_cast<size_t>(cap - 1)));
        std::memcpy(buf, content.data() + off, static_cast<size_t>(n));
        buf[n] = '\0';
        return n;
    }

    static int s_download_sd_file(void* host, const char* url, const char* rel) {
        auto* mh = from(host);
        if (!mh) return -1;
        if (!url && !rel) {
            if (mh->async_dl_polls > 0) {
                --mh->async_dl_polls;
                if (mh->async_dl_polls > 0) return 0;
                return 93;
            }
            return -4;
        }
        if (!url || !rel) return -1;
        mh->last_dl_url = url;
        if (!mh->wifi_on) return -2;
        std::string mock_csv = "zila,date,fajr,sunrise,dhuhr,asr,maghrib,isha\n"
                               "Dhaka,01-01,05:21,06:40,12:04,15:46,17:25,18:44\n";
        mh->sd_files[rel] = mock_csv;
        if (mh->async_dl_polls > 0) return 0;
        return static_cast<int>(mock_csv.size());
    }

    static int s_get_clock_24h(void* host) {
        auto* mh = from(host);
        return mh ? mh->clock_24h : 0;
    }

    void init(int w, int h) {
        active_host = this;
        widgets.clear();
        fail_save = false;
        prompt_opened = false;
        prompt_cb = nullptr;
        prompt_ctx = nullptr;
        api = {};
        api.abi_version = AVOCADO_PLUGIN_ABI_VERSION;
        api.width = w;
        api.height = h;
        api.root = this;
        api.label = s_label;
        api.button = s_button;
        api.set_text = s_set_text;
        api.set_align = s_set_align;
        api.set_font_size = s_set_font_size;
        api.set_border = s_set_border;
        api.ext_magic = AVOCADO_PLUGIN_EXT_MAGIC;
        api.clear = s_clear;
        api.host = this;
        api.load_data = s_load_data;
        api.save_data = s_save_data;
        api.get_date = s_get_date;
        api.prompt_text = s_prompt_text;
        api.set_button_style = s_set_button_style;
        api.get_time = s_get_time;
        api.set_tick_cb = s_set_tick_cb;
        api.read_sd_file = s_read_sd_file;
        api.download_sd_file = s_download_sd_file;
        api.get_clock_24h = s_get_clock_24h;
        api.ext3_magic = AVOCADO_PLUGIN_EXT3_MAGIC;
        tick_cb = nullptr;
        tick_ctx = nullptr;
    }

    bool click_button_text(const std::string& label, int occurrence = 0) {
        int seen = 0;
        for (size_t i = 0; i < widgets.size(); ++i) {
            if (widgets[i].is_button && widgets[i].text == label) {
                if (seen == occurrence) {
                    auto cb = widgets[i].on_click;
                    auto* ctx = widgets[i].ctx;
                    if (cb) cb(ctx);
                    return true;
                }
                ++seen;
            }
        }
        return false;
    }

    bool click_button_contains(const std::string& needle) {
        for (size_t i = 0; i < widgets.size(); ++i) {
            if (widgets[i].is_button && widgets[i].text.find(needle) != std::string::npos) {
                auto cb = widgets[i].on_click;
                auto* ctx = widgets[i].ctx;
                if (cb) cb(ctx);
                return true;
            }
        }
        return false;
    }

    bool has_text(const std::string& needle) const {
        for (const auto& w : widgets) {
            if (w.text.find(needle) != std::string::npos) return true;
        }
        return false;
    }

    static inline MockHost* active_host = nullptr;
};

namespace plugin_calc {
#define app_main calc_app_main
#include "plugins/calculator/calculator.c"
#undef app_main
}  // namespace plugin_calc

namespace plugin_tasks {
#define app_main tasks_app_main
#include "plugins/tasks/tasks.c"
#undef app_main
}  // namespace plugin_tasks

namespace plugin_prayer {
#define app_main prayer_app_main
#include "plugins/prayer/prayer.c"
#undef app_main
}  // namespace plugin_prayer

}  // namespace

static void test_calculator_plugin_layout_and_math() {
    MockHost host;
    host.init(584, 920);
    char* argv_ptr[1] = {reinterpret_cast<char*>(&host.api)};
    TEST_CHECK(plugin_calc::calc_app_main(1, argv_ptr) == 0);

    // 3 display labels + 20 keypad buttons + 1 footer hint = 24 widgets
    TEST_CHECK(host.widgets.size() == 24);
    TEST_CHECK(host.widgets[1].font_size == AVOCADO_FONT_MD);  // expression_label
    TEST_CHECK(host.widgets[2].font_size == AVOCADO_FONT_XL);  // result_label

    int xl_keys = 0;
    int icon_back_keys = 0;
    for (const auto& w : host.widgets) {
        if (!w.is_button) continue;
        if (w.font_size == AVOCADO_FONT_XL) ++xl_keys;
        if (w.text == "\xEE\x82\xAE" && w.font_size == AVOCADO_FONT_ICON_LG) ++icon_back_keys;
    }
    TEST_CHECK(xl_keys == 19);
    TEST_CHECK(icon_back_keys == 1);
    TEST_CHECK(host.widgets.back().font_size == AVOCADO_FONT_SM);  // footer message

    // Exercise live input + backspace + arithmetic + divide-by-zero
    TEST_CHECK(host.click_button_text("1"));
    TEST_CHECK(host.click_button_text("2"));
    TEST_CHECK(host.click_button_text("9"));
    TEST_CHECK(host.click_button_text("\xEE\x82\xAE"));  // backspace -> "12"
    TEST_CHECK(host.widgets[2].text == "12");
    TEST_CHECK(host.click_button_text("+"));
    TEST_CHECK(host.click_button_text("3"));
    TEST_CHECK(host.click_button_text("="));
    TEST_CHECK(host.widgets[2].text == "15");
    TEST_CHECK(host.click_button_text("÷"));
    TEST_CHECK(host.click_button_text("0"));
    TEST_CHECK(host.click_button_text("="));
    TEST_CHECK(host.widgets[2].text == "Error");

    // Landscape screen falls back smoothly to LG / ICON when button height < 84px
    host.init(800, 500);
    argv_ptr[0] = reinterpret_cast<char*>(&host.api);
    TEST_CHECK(plugin_calc::calc_app_main(1, argv_ptr) == 0);
    bool saw_lg_btn = false;
    bool saw_sm_icon_back = false;
    for (const auto& w : host.widgets) {
        if (!w.is_button) continue;
        if (w.font_size == AVOCADO_FONT_LG) saw_lg_btn = true;
        if (w.text == "\xEE\x82\xAE" && w.font_size == AVOCADO_FONT_ICON) saw_sm_icon_back = true;
    }
    TEST_CHECK(saw_lg_btn && saw_sm_icon_back);

    // Binary exponent formatting & negate overflow guard
    char fmt[32]{};
    AppFormatNumber(1e75, fmt);
    TEST_CHECK(std::string(fmt) == "1e+75");
    AppFormatNumber(-1e-50, fmt);
    TEST_CHECK(std::string(fmt) == "-1e-50");
    Calculator c{};
    CalcReset(&c);
    std::memset(c.input, '9', 31);
    c.input[31] = '\0';
    CalcInput(&c, 'N');
    TEST_CHECK(c.input[0] == '9' && std::strlen(c.input) == 31);
}

static void test_tasks_plugin_sorting_icons_and_limit() {
    MockHost host;
    host.rtc_year = 2027;
    host.rtc_month = 1;
    host.rtc_day = 2;
    host.init(584, 920);
    char* argv_ptr[1] = {reinterpret_cast<char*>(&host.api)};

    // 0. First launch on empty SD seeds demo items in RAM without writing SD card until mutated
    host.storage.clear();
    host.save_calls = 0;
    TEST_CHECK(plugin_tasks::tasks_app_main(1, argv_ptr) == 0);
    TEST_CHECK(host.save_calls == 0);
    TEST_CHECK(host.has_text("Daily Tasks"));
    TEST_CHECK(host.has_text("1 / 2 done (50%)"));

    // Task rows render with subtle dotted card styling (AVOCADO_BTN_DOTTED)
    bool has_dotted_card = false;
    for (const auto& w : host.widgets) {
        if (w.is_button && w.btn_style == AVOCADO_BTN_DOTTED) has_dotted_card = true;
    }
    TEST_CHECK(has_dotted_card);

    // 1. Legacy v1.x "<done>\t<title>" lines migrate safely into Inbox with zero data loss
    host.init(584, 920);
    host.rtc_year = 2027; host.rtc_month = 1; host.rtc_day = 2;
    host.storage = "0\tOpen task newer\n1\tCompleted earlier\n";
    TEST_CHECK(plugin_tasks::tasks_app_main(1, argv_ptr) == 0);
    TEST_CHECK(host.tick_cb == nullptr); // Zero idle wakeups
    TEST_CHECK(host.has_text("Sat, 2 Jan 2027"));
    TEST_CHECK(host.has_text("Inbox (2)"));
    TEST_CHECK(host.has_text("Today (0)"));
    TEST_CHECK(host.has_text("All (2)"));

    // Switch to Inbox tab: Open task renders before Done task
    TEST_CHECK(host.click_button_text("Inbox (2)"));
    int open_y = -1;
    int done_y = -1;
    bool has_lg_icon = false;
    for (const auto& w : host.widgets) {
        if (w.is_button && w.font_size == AVOCADO_FONT_ICON_LG) has_lg_icon = true;
        if (w.is_button && w.text == "Open task newer") open_y = w.y;
        if (w.is_button && w.text == "Completed earlier") done_y = w.y;
    }
    TEST_CHECK(has_lg_icon);
    TEST_CHECK(open_y >= 0 && done_y > open_y);

    // Move open Inbox tasks -> Today & add a new Today task via + icon button
    TEST_CHECK(host.click_button_text("Move Open -> Today"));
    TEST_CHECK(host.has_text("Today (1)"));
    TEST_CHECK(host.click_button_text("\xEE\x84\xBD")); // plus icon
    TEST_CHECK(host.prompt_opened && host.prompt_cb != nullptr);
    host.prompt_cb(host.prompt_ctx, "Buy E-Ink Stylus");
    TEST_CHECK(host.has_text("Today (2)"));
    TEST_CHECK(host.has_text("0 / 2 done (0%)"));

    // Toggling an open task re-sorts it immediately into the Done group below open tasks
    TEST_CHECK(host.click_button_text("Open task newer"));
    TEST_CHECK(host.has_text("\xEE\x86\x8E")); // trash icon clear-done appears
    TEST_CHECK(host.has_text("1 / 2 done (50%)"));
    int open2_y = -1, done2_y = -1;
    for (const auto& w : host.widgets) {
        if (w.is_button && w.text == "Buy E-Ink Stylus") open2_y = w.y;
        if (w.is_button && w.text == "Open task newer") done2_y = w.y;
    }
    TEST_CHECK(open2_y >= 0 && done2_y > open2_y);

    // Filter pill cycles Filter: All -> Open only -> Done only
    TEST_CHECK(host.click_button_text("Filter: All"));
    TEST_CHECK(host.has_text("Open only"));
    TEST_CHECK(host.has_text("Buy E-Ink Stylus"));
    TEST_CHECK(host.click_button_text("Buy E-Ink Stylus"));
    TEST_CHECK(!host.has_text("Buy E-Ink Stylus"));
    TEST_CHECK(host.has_text("2 / 2 done (100%)"));

    // Streak and Calendar "ok" mark survive trash-icon Clear Done
    TEST_CHECK(host.click_button_text("Open only")); // -> Done only
    TEST_CHECK(host.click_button_text("Done only")); // -> Filter: All
    TEST_CHECK(host.click_button_text("\xEE\x86\x8E")); // trash icon clears Done
    TEST_CHECK(host.has_text("2 / 2 done (100%)"));
    TEST_CHECK(host.has_text("1d"));

    // 2. Per-task "..." Options view: Low/Medium/Urgent Priority, Repeat, Schedule Date
    TEST_CHECK(host.click_button_text("\xEE\x84\xBD"));
    host.prompt_cb(host.prompt_ctx, "Morning review");
    TEST_CHECK(host.click_button_text("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2"));
    TEST_CHECK(host.has_text("Task Options"));
    TEST_CHECK(host.has_text("PRIORITY"));
    TEST_CHECK(host.click_button_text("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2 Urgent"));
    TEST_CHECK(host.click_button_text("Daily"));
    TEST_CHECK(host.click_button_text("Tomorrow"));
    TEST_CHECK(host.click_button_text("\xEE\x81\x88")); // arrow-left back icon
    TEST_CHECK(host.click_button_text("All (2)"));
    TEST_CHECK(host.has_text("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2 Urgent"));
    TEST_CHECK(host.has_text("Daily"));
    TEST_CHECK(host.has_text("Tomorrow"));

    // 3. Calendar view: shows "ok" on Jan 2 and dots "•" on Jan 3, does not save on browse
    const int saves_before_cal = host.save_calls;
    TEST_CHECK(host.click_button_text("\xEE\x8A\xB9"));
    TEST_CHECK(host.save_calls == saves_before_cal);
    TEST_CHECK(host.has_text("January 2027"));
    TEST_CHECK(host.has_text("2\nok"));
    TEST_CHECK(host.has_text("3\n\xE2\x80\xA2"));
    TEST_CHECK(host.click_button_contains("3\n\xE2\x80\xA2"));
    TEST_CHECK(host.has_text("Sun, 3 Jan 2027"));
    TEST_CHECK(host.click_button_text("Open Day"));
    TEST_CHECK(host.has_text("Morning review"));
    TEST_CHECK(host.click_button_text("Today"));

    // 4. Settings & uncompleted repeating habit advances across midnight even when opt_rollover == 0
    TEST_CHECK(host.click_button_text("\xEE\x85\x94"));
    TEST_CHECK(host.has_text("Task Settings"));
    TEST_CHECK(host.has_text("DEFAULT PRIORITY"));
    TEST_CHECK(host.click_button_text("Monday"));
    TEST_CHECK(host.click_button_text("\xEE\x81\x88"));

    host.init(584, 920);
    host.rtc_year = 2027; host.rtc_month = 1; host.rtc_day = 2;
    host.storage = "S\t0\t0\t1\t0\t2\t5\n" // opt_rollover = 0
                   "T\t0\t20270101\t2\t0\tStay on yesterday\n"
                   "T\t0\t20270101\t1\t1\tMissed daily habit\n"
                   "H\t20270101\t0\t2\n";
    argv_ptr[0] = reinterpret_cast<char*>(&host.api);
    TEST_CHECK(plugin_tasks::tasks_app_main(1, argv_ptr) == 0);
    TEST_CHECK(!host.has_text("Stay on yesterday")); // stayed on Jan 1
    TEST_CHECK(host.has_text("Missed daily habit")); // repeating habit advanced to Today

    // Jump Today after midnight rollover
    host.rtc_day = 3;
    TEST_CHECK(host.click_button_text("\xEE\x81\xAE")); // step back to Jan 1 -> shows Today button
    TEST_CHECK(host.click_button_text("Today"));
    TEST_CHECK(host.has_text("Sun, 3 Jan 2027"));
    TEST_CHECK(host.has_text("Missed daily habit"));

    // 5. Compact landscape layout (800x500) & MAX_TASKS (120) serialization ceiling <= 14336 B
    std::string full_tsv = "S\t0\t1\t0\t0\t1\t10\n";
    for (int i = 0; i < 120; ++i) {
        full_tsv += (i == 119 ? "T\t1\t20270102\t3\t0\t" : "T\t0\t20270102\t2\t0\t");
        full_tsv += "Task item number " + std::to_string(i) + " with extra details\n";
    }
    host.init(800, 500);
    host.rtc_year = 2027; host.rtc_month = 1; host.rtc_day = 2;
    host.storage = full_tsv;
    argv_ptr[0] = reinterpret_cast<char*>(&host.api);
    TEST_CHECK(plugin_tasks::tasks_app_main(1, argv_ptr) == 0);
    TEST_CHECK(host.has_text("1 / 120 done"));
    TEST_CHECK(host.has_text("Page 1 /"));
    host.prompt_opened = false;
    TEST_CHECK(host.click_button_text("\xEE\x84\xBD"));
    TEST_CHECK(!host.prompt_opened);
    TEST_CHECK(host.has_text("Task limit (120) reached"));

    TEST_CHECK(host.click_button_text("\xEE\x86\x8E")); // clear done
    TEST_CHECK(host.storage.size() <= 14336u);
    TEST_CHECK(!host.has_text("Task limit (120) reached"));
    TEST_CHECK(host.click_button_text("\xEE\x84\xBD"));
    TEST_CHECK(host.prompt_opened);

    // 6. Rollover decrements yesterday's incomplete history & weekly recurrence advances O(1) across years
    host.init(584, 920);
    host.rtc_year = 2029; host.rtc_month = 1; host.rtc_day = 15; // Monday
    host.storage = "S\t0\t1\t0\t0\t1\t0\n"
                   "T\t0\t20270101\t2\t0\tRolled forward task\n"
                   "T\t1\t20270101\t2\t0\tCompleted yesterday\n"
                   "T\t0\t20270101\t1\t3\tWeekly multi-year jump\n" // Fri 2027-01-01 -> Fri 2029-01-19
                   "H\t20270101\t1\t2\n";
    argv_ptr[0] = reinterpret_cast<char*>(&host.api);
    TEST_CHECK(plugin_tasks::tasks_app_main(1, argv_ptr) == 0);
    TEST_CHECK(host.has_text("Rolled forward task"));
    TEST_CHECK(host.storage.find("H\t20270101\t1\t1\n") != std::string::npos);
    TEST_CHECK(host.storage.find("T\t0\t20290119\t1\t3\tWeekly multi-year jump\n") != std::string::npos);
}

static void test_prayer_plugin_calc_csv_and_tracker() {
    MockHost host;
    host.rtc_year = 2027;
    host.rtc_month = 1;
    host.rtc_day = 1;
    host.rtc_hour = 15;
    host.rtc_min = 0;
    host.clock_24h = 1;  // System uses 24h -> plugin must default to 24h
    host.init(584, 920);
    char* argv_ptr[1] = {reinterpret_cast<char*>(&host.api)};
    TEST_CHECK(plugin_prayer::prayer_app_main(1, argv_ptr) == 0);
    TEST_CHECK(host.has_text("Dhaka"));
    TEST_CHECK(host.has_text("Fri, 1 Jan 2027"));
    TEST_CHECK(!host.has_text("WAQT ACTIVE"));
    TEST_CHECK(!host.has_text("Prayed"));
    TEST_CHECK(host.has_text("Sunrise"));
    TEST_CHECK(host.has_text("06:41"));
    TEST_CHECK(host.has_text("Sunset"));
    TEST_CHECK(host.has_text("17:22"));
    TEST_CHECK(host.has_text("Sehri"));
    TEST_CHECK(host.has_text("05:22"));
    TEST_CHECK(host.has_text("Iftar"));
    TEST_CHECK(host.has_text("17:24"));
    TEST_CHECK(host.has_text("Dhuhr"));
    TEST_CHECK(host.has_text("12:33"));  // Friday Dhuhr preserves its +30m Jamat
    TEST_CHECK(host.has_text("Jumu'ah"));
    TEST_CHECK(host.has_text("13:03"));  // Friday Jumu'ah 12:03 + 60m Jamat shown alongside Dhuhr
    TEST_CHECK(host.has_text("Asr"));
    TEST_CHECK(host.has_text("15:47"));  // Dhaka Jan 1 Hanafi Asr
    TEST_CHECK(host.has_text("in 47m"));
    TEST_CHECK(host.tick_cb != nullptr);

    // Calendar view allows browsing & picking another date (e.g., Feb 12, 2027 Friday) and returning via Today
    TEST_CHECK(host.click_button_text("\xEE\x8A\xB9"));  // calendar-days icon (U+E2B9)
    TEST_CHECK(host.has_text("Calendar"));
    TEST_CHECK(host.has_text("January 2027"));
    TEST_CHECK(host.click_button_text("\xEE\x81\xAF"));  // next month -> February 2027
    TEST_CHECK(host.has_text("February 2027"));
    TEST_CHECK(host.click_button_text("12"));
    TEST_CHECK(host.has_text("Fri, 12 Feb 2027"));
    TEST_CHECK(host.has_text("Dhuhr"));
    TEST_CHECK(host.has_text("Jumu'ah"));
    TEST_CHECK(host.click_button_text("Today"));
    TEST_CHECK(host.has_text("Fri, 1 Jan 2027"));
    TEST_CHECK(host.has_text("in 47m"));

    // Day-by-day navigation checks leap year (Feb 29, 2028) & Dec 31 -> Jan 1 year rollover
    TEST_CHECK(host.click_button_text("\xEE\x8A\xB9"));
    TEST_CHECK(host.click_button_text("+1Y"));
    TEST_CHECK(host.has_text("January 2028"));
    TEST_CHECK(host.click_button_text("\xEE\x81\xAF"));
    TEST_CHECK(host.has_text("February 2028"));
    TEST_CHECK(host.has_text("29"));
    TEST_CHECK(host.click_button_text("29"));
    TEST_CHECK(host.has_text("Tue, 29 Feb 2028"));
    TEST_CHECK(host.click_button_text("Today"));
    TEST_CHECK(host.click_button_text("\xEE\x81\xAE"));  // Prev day -> Dec 31, 2026
    TEST_CHECK(host.has_text("Thu, 31 Dec 2026"));
    TEST_CHECK(host.click_button_text("\xEE\x81\xAF"));  // Next day -> Jan 1, 2027
    TEST_CHECK(host.has_text("Fri, 1 Jan 2027"));

    // Minute tick updates countdown in-place without tearing down widgets
    const size_t wcnt = host.widgets.size();
    host.rtc_min = 1;
    host.tick_cb(host.tick_ctx);
    TEST_CHECK(host.widgets.size() == wcnt);
    TEST_CHECK(host.has_text("in 46m"));

    // Toggle Fajr checkbox in-place -> done_mask=1 saved to storage; future Maghrib must be blocked
    TEST_CHECK(host.click_button_text("Fajr"));
    TEST_CHECK(host.storage.find("\t20270101\t1\t") != std::string::npos);
    TEST_CHECK(host.click_button_text("Maghrib"));
    TEST_CHECK(host.has_text("Maghrib has not started yet"));
    TEST_CHECK(host.storage.find("\t20270101\t1\t") != std::string::npos);
    // Subsequent valid toggle clears the stale error banner on the fast path
    TEST_CHECK(host.click_button_text("Jumu'ah"));
    TEST_CHECK(host.storage.find("\t20270101\t3\t") != std::string::npos);
    TEST_CHECK(!host.has_text("Maghrib has not started yet"));
    TEST_CHECK(host.click_button_text("Jumu'ah"));
    TEST_CHECK(host.storage.find("\t20270101\t1\t") != std::string::npos);

    // Active waqt (between Asr Adhan 15:47 and Jamat 16:02) counts down to Jamat until marked done
    host.rtc_hour = 15;
    host.rtc_min = 52;
    host.tick_cb(host.tick_ctx);
    TEST_CHECK(host.has_text("Asr Jamat"));
    TEST_CHECK(host.has_text("16:02"));
    TEST_CHECK(host.has_text("in 10m"));
    TEST_CHECK(host.click_button_text("Asr"));
    TEST_CHECK(host.storage.find("\t20270101\t5\t") != std::string::npos);
    TEST_CHECK(host.has_text("Maghrib"));
    TEST_CHECK(host.click_button_text("Asr"));  // toggle back before Settings test
    TEST_CHECK(host.storage.find("\t20270101\t1\t") != std::string::npos);
    host.rtc_hour = 15;
    host.rtc_min = 1;
    host.tick_cb(host.tick_ctx);

    // Options view exposes Clock, IFB/Raw mode, CSV source, and checkmark reset cleanly
    TEST_CHECK(host.click_button_text("\xEE\x85\x94"));  // settings icon
    TEST_CHECK(host.has_text("Settings"));
    TEST_CHECK(host.has_text("TIME FORMAT"));
    TEST_CHECK(host.click_button_text("Astronomical only"));
    TEST_CHECK(host.click_button_text("With safety margin"));
    TEST_CHECK(host.click_button_text("\xEE\x81\x88"));
    TEST_CHECK(host.has_text("15:47"));

    // Switch Zila via 2-tap Division -> Zila picker (Sylhet)
    TEST_CHECK(host.click_button_contains("Dhaka"));
    TEST_CHECK(host.click_button_text("Sylhet", 0));  // Division 5: Sylhet
    TEST_CHECK(host.click_button_text("Sylhet", 1));  // Zila: Sylhet
    TEST_CHECK(host.has_text("Sylhet"));

    // Offline Wi-Fi CSV fetch reports helpful message; Wi-Fi ON caches CSV and switches source
    host.wifi_on = false;
    TEST_CHECK(host.click_button_text("\xEE\x85\x94"));
    TEST_CHECK(host.click_button_text("Download Sylhet timetable"));
    TEST_CHECK(host.has_text("Enable Wi-Fi"));
    host.wifi_on = true;
    TEST_CHECK(host.click_button_contains("Sylhet"));  // Location row
    TEST_CHECK(host.click_button_text("Dhaka", 0));   // Division 0: Dhaka
    TEST_CHECK(host.click_button_text("Dhaka", 1));   // Zila: Dhaka
    TEST_CHECK(host.click_button_text("\xEE\x85\x94"));
    TEST_CHECK(host.click_button_text("Download Dhaka timetable"));
    TEST_CHECK(host.has_text("Downloaded district CSV"));
    TEST_CHECK(host.has_text("Update Dhaka timetable"));
    TEST_CHECK(host.click_button_text("Use built-in math"));
    TEST_CHECK(host.has_text("Built-in solar calculation"));
    TEST_CHECK(host.click_button_text("Use SD card CSV"));
    TEST_CHECK(host.click_button_text("\xEE\x81\x88"));
    TEST_CHECK(!host.has_text("CSV to SD card"));
    TEST_CHECK(host.has_text("15:46"));  // overridden from downloaded SD CSV

    // After Isha rolls to tomorrow's Fajr; next calendar day auto-resets done_mask
    host.rtc_hour = 22;
    host.rtc_min = 10;
    host.tick_cb(host.tick_ctx);
    TEST_CHECK(host.has_text("05:23"));
    TEST_CHECK(host.has_text("in 7h 13m"));
    host.rtc_day = 2;
    host.rtc_hour = 13;
    host.rtc_min = 0;
    host.tick_cb(host.tick_ctx);
    TEST_CHECK(host.storage.find("\t20270102\t0\t") != std::string::npos);

    // Mark Dhuhr (started at 12:03), switch to 12h & adjust Asr Jamat offset, reload -> persisted
    TEST_CHECK(host.has_text("Sat, 2 Jan 2027"));
    TEST_CHECK(host.click_button_text("Dhuhr"));
    TEST_CHECK(host.storage.find("\t20270102\t2\t") != std::string::npos);
    TEST_CHECK(host.click_button_text("\xEE\x85\x94"));
    TEST_CHECK(host.click_button_text("12-hour"));
    TEST_CHECK(host.click_button_contains("Jamat offsets"));
    TEST_CHECK(host.has_text("Jamat Offsets"));
    TEST_CHECK(host.has_text("Jumu'ah (Fri)"));
    TEST_CHECK(host.click_button_text("+5", 2));  // Asr row (+15m -> +20m)
    TEST_CHECK(host.has_text("+20m"));
    TEST_CHECK(host.click_button_text("+5", 5));  // Jumu'ah row (+60m -> +65m)
    TEST_CHECK(host.has_text("+65m"));
    TEST_CHECK(host.click_button_text("\xEE\x81\x88"));
    TEST_CHECK(host.has_text("Settings"));
    TEST_CHECK(host.click_button_text("\xEE\x81\x88"));
    TEST_CHECK(host.has_text("12:03 PM"));
    TEST_CHECK(host.has_text("4:07 PM"));  // Jan 2 math 3:47 PM + 20m Jamat offset

    host.init(584, 920);
    TEST_CHECK(plugin_prayer::prayer_app_main(1, argv_ptr) == 0);
    TEST_CHECK(host.storage.find("\t20270102\t2\t") != std::string::npos);
    TEST_CHECK(host.has_text("12:03 PM"));
    TEST_CHECK(host.has_text("4:07 PM"));
    TEST_CHECK(host.click_button_text("\xEE\x85\x94"));
    TEST_CHECK(host.click_button_contains("Jamat offsets"));
    TEST_CHECK(host.click_button_contains("Reset defaults"));
    TEST_CHECK(host.click_button_text("\xEE\x81\x88"));
    TEST_CHECK(host.click_button_text("\xEE\x81\x88"));
    TEST_CHECK(host.has_text("4:02 PM"));  // restored default +15m offset

    host.rtc_year = 2020;  // unsynced RTC must not wipe today's checkmarks
    host.init(584, 920);
    TEST_CHECK(plugin_prayer::prayer_app_main(1, argv_ptr) == 0);
    TEST_CHECK(host.storage.find("\t20270102\t2\t") != std::string::npos);

    // Multi-chunk (>8.5 KB) CSV with quoted fields, YYYY-MM-DD, 12h PM, and bad row rejection
    std::string big_csv = "zila,date,fajr,sunrise,dhuhr,asr,maghrib,isha\n";
    for (int i = 0; i < 180; ++i) {
        big_csv += "Sylhet,06-15,04:00,05:15,12:00,16:30,18:40,20:00\n";
    }
    big_csv += "Dhaka,2027-01-01,05:20,06:40,12:00,03:45xyz,17:24,18:43\n";  // invalid -> ignored
    big_csv += "\"Dhaka\",\"2027-01-01\",\"05:21 AM\",\"06:41 AM\",\"12:05 PM\",\"03:49 PM\",\"05:24 PM\",\"06:43 PM\"\n";
    host.sd_files["data/dhaka.csv"] = big_csv;
    host.rtc_year = 2027;
    host.rtc_month = 1;
    host.rtc_day = 1;
    host.rtc_hour = 14;
    host.rtc_min = 0;
    host.init(684, 500);  // compact landscape mode on Friday (all 6 rows fit within h=500!)
    TEST_CHECK(plugin_prayer::prayer_app_main(1, argv_ptr) == 0);
    TEST_CHECK(host.has_text("3:49 PM"));
    for (const auto& w : host.widgets) {
        TEST_CHECK(w.y + w.h <= 500);
    }
    TEST_CHECK(host.click_button_text("Dhaka"));
    TEST_CHECK(host.has_text("Tangail"));  // all 13 Dhaka districts fit in landscape
    TEST_CHECK(host.click_button_text("\xEE\x81\x88"));
    TEST_CHECK(host.click_button_text("\xEE\x85\x94"));
    TEST_CHECK(host.click_button_text("Clear today's checkmarks"));
    TEST_CHECK(host.storage.find("\t20270101\t0\t") != std::string::npos);

    // Async download_sd_file (rc == 0) polls via tick_cb and updates Settings on completion
    host.async_dl_polls = 2;
    host.sd_files.erase("data/dhaka.csv");
    TEST_CHECK(host.click_button_text("\xEE\x81\x88"));
    TEST_CHECK(host.click_button_text("Dhaka"));
    TEST_CHECK(host.click_button_text("Sylhet", 0));
    TEST_CHECK(host.click_button_text("Sylhet", 1));
    TEST_CHECK(host.click_button_text("Sylhet"));
    TEST_CHECK(host.click_button_text("Dhaka", 0));
    TEST_CHECK(host.click_button_text("Dhaka", 1));
    TEST_CHECK(host.click_button_text("\xEE\x85\x94"));
    TEST_CHECK(host.click_button_text("Download Dhaka timetable"));
    TEST_CHECK(host.has_text("Downloading timetable"));
    host.tick_cb(host.tick_ctx);
    TEST_CHECK(host.has_text("Downloading timetable"));
    host.tick_cb(host.tick_ctx);
    TEST_CHECK(host.has_text("Saved Dhaka CSV to SD card"));
    TEST_CHECK(host.has_text("Downloaded district CSV"));

    // Jamat stepper saves immediately on edit (no OS Back data loss) & preserves in-place label updates
    TEST_CHECK(host.click_button_contains("Jamat offsets"));
    const size_t jwcnt = host.widgets.size();
    const int jsave_before = host.save_calls;
    TEST_CHECK(host.click_button_text("-5", 3));  // Maghrib +5m -> +0m
    TEST_CHECK(host.widgets.size() == jwcnt);
    TEST_CHECK(host.save_calls == jsave_before + 1);
    TEST_CHECK(host.click_button_text("-5", 3));  // clamped at +0m
    TEST_CHECK(host.has_text("+0m"));
    TEST_CHECK(host.click_button_contains("Reset defaults"));
    TEST_CHECK(host.click_button_text("\xEE\x81\x88"));

    host.async_dl_polls = 2;
    host.sd_files.erase("data/dhaka.csv");
    TEST_CHECK(host.click_button_contains("timetable"));
    TEST_CHECK(host.click_button_text("\xEE\x81\x88"));
    TEST_CHECK(host.click_button_text("Dhaka"));
    TEST_CHECK(host.click_button_text("Sylhet", 0));
    TEST_CHECK(host.click_button_text("Sylhet", 1));
    TEST_CHECK(host.has_text("Sylhet"));
    host.tick_cb(host.tick_ctx);
    host.tick_cb(host.tick_ctx);
    TEST_CHECK(host.has_text("Saved Dhaka CSV to SD card"));
    TEST_CHECK(host.has_text("Sylhet"));

    // Sorted CSV fast-path jumps near Dec 31 instead of reading all 365 days linearly
    std::string sorted_csv = "zila,date,fajr,sunrise,dhuhr,asr,maghrib,isha\n";
    for (int mo = 1; mo <= 12; ++mo) {
        static const int md[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
        for (int dy = 1; dy <= md[mo - 1]; ++dy) {
            char row[80];
            std::snprintf(row, sizeof(row),
                          "Dhaka,%02d-%02d,05:22,06:41,12:03,15:47,17:24,18:43\n", mo, dy);
            sorted_csv += row;
        }
    }
    host.sd_files["data/dhaka.csv"] = sorted_csv;
    host.read_calls = 0;
    int t1[6]{}, t2[6]{};
    const int smask = plugin_prayer::lookup_sd_csv_pair(
        &host.api, "data/dhaka.csv", "Dhaka", "dhaka", 12, 31, t1, 1, 1, t2);
    TEST_CHECK(smask == 3);
    TEST_CHECK(host.read_calls <= 4);

    // Non-monotonic CSV rows (e.g., Fajr > Sunrise) must be rejected cleanly
    int bad_row[6]{};
    int bad_tom[6]{};
    const char* bad_line = "Dhaka,03-10,06:50,06:10,12:08,16:00,18:05,19:20";
    TEST_CHECK(plugin_prayer::match_csv_line_pair(
        bad_line, std::strlen(bad_line), "Dhaka", "dhaka", "03-10", "03-11", bad_row, bad_tom) == 0);

    // Same-month day stepping hits the 31-day RAM month cache with zero extra SD file reads
    host.init(584, 920);
    host.rtc_year = 2027;
    host.rtc_month = 3;
    host.rtc_day = 10;
    host.read_calls = 0;
    TEST_CHECK(plugin_prayer::prayer_app_main(1, argv_ptr) == 0);
    const int after_open_reads = host.read_calls;
    TEST_CHECK(after_open_reads > 0);
    TEST_CHECK(host.click_button_text("\xEE\x81\xAF"));  // Next day -> Mar 11 (same month cache)
    TEST_CHECK(host.read_calls == after_open_reads);

    // Next-event math must never let a long Jamat offset bleed into Sunrise or Isha
    const int winter_mins[6] = {322, 401, 723, 947, 1044, 1123};
    const int long_offs[6] = {85, 30, 15, 90, 30, 60};
    int ns = -1, rem = -1, ij = -1, it = -1;
    plugin_prayer::pr_compute_next_event_ex(390, winter_mins, 322, long_offs, 0, 0, &ns, &rem, &ij, &it);
    TEST_CHECK(ns == 1 && ij == 0);  // Sunrise, not Fajr Jamat past Sunrise
    plugin_prayer::pr_compute_next_event_ex(1120, winter_mins, 322, long_offs, 0, 0, &ns, &rem, &ij, &it);
    TEST_CHECK(ns == 5 && ij == 0);  // Isha Adhan, not Maghrib Jamat past Isha
    plugin_prayer::pr_compute_next_event_ex(1125, winter_mins, 322, long_offs, 0, 0, &ns, &rem, &ij, &it);
    TEST_CHECK(ns == 5 && ij == 1);  // Isha Jamat, not Maghrib Jamat

    // Friday tracks both Dhuhr (+30m -> 12:33, slot 2) and Jumu'ah (+60m -> 13:03, slot 6)
    const int fri_offs[6] = {20, 30, 15, 5, 30, 60};
    plugin_prayer::pr_compute_next_event_ex(360, winter_mins, 322, fri_offs, 0, 1, &ns, &rem, &ij, &it);
    TEST_CHECK(ns == 1 && ij == 0);  // Unmarked Fajr at 06:00 -> Sunrise warning
    plugin_prayer::pr_compute_next_event_ex(360, winter_mins, 322, fri_offs, 1, 1, &ns, &rem, &ij, &it);
    TEST_CHECK(ns == 2 && ij == 0);  // Marked Fajr -> skip Sunrise to Dhuhr
    plugin_prayer::pr_compute_next_event_ex(735, winter_mins, 322, fri_offs, 1, 1, &ns, &rem, &ij, &it);
    TEST_CHECK(ns == 2 && ij == 1 && rem == 18);  // 12:15 Fri -> Dhuhr Jamat at 12:33
    plugin_prayer::pr_compute_next_event_ex(760, winter_mins, 322, fri_offs, 1, 1, &ns, &rem, &ij, &it);
    TEST_CHECK(ns == 6 && ij == 1 && rem == 23);  // 12:40 Fri -> Jumu'ah Jamat at 13:03

    // Early Jumu'ah offset (< Dhuhr offset) must never be shadowed by Dhuhr Jamat
    const int early_j_offs[6] = {20, 45, 15, 5, 30, 25};
    plugin_prayer::pr_compute_next_event_ex(735, winter_mins, 322, early_j_offs, 1, 1, &ns, &rem, &ij, &it);
    TEST_CHECK(ns == 6 && ij == 1 && rem == 13);  // 12:15 Fri -> Jumu'ah 12:28 before Dhuhr 12:48

    // Range-reduced float pr_sqrt stays accurate across extreme magnitudes
    const float sq_tiny = plugin_prayer::pr_sqrt(1e-8f);
    const float sq_big = plugin_prayer::pr_sqrt(1e12f);
    TEST_CHECK(std::abs(sq_tiny - 1e-4f) < 1e-8f);
    TEST_CHECK(std::abs(sq_big - 1e6f) < 1.0f);

    // Passive idle countdown throttles EPD redraws after 5 untouched ticks when rem > 10m
    host.init(584, 920);
    host.storage.clear();
    host.sd_files.clear();
    host.rtc_year = 2027; host.rtc_month = 1; host.rtc_day = 1;
    host.rtc_hour = 15; host.rtc_min = 0;
    TEST_CHECK(plugin_prayer::prayer_app_main(1, argv_ptr) == 0);
    TEST_CHECK(host.has_text("in 47m"));
    for (int m = 1; m <= 5; ++m) {
        host.rtc_min = m;
        host.tick_cb(host.tick_ctx);
    }
    TEST_CHECK(host.has_text("in 42m"));
    host.rtc_min = 6; // idle_cd_ticks == 6 > 5, min 6 % 5 != 0 -> skips EPD redraw, still holds "in 42m"
    host.tick_cb(host.tick_ctx);
    TEST_CHECK(host.has_text("in 42m"));
    host.rtc_min = 10; // min 10 % 5 == 0 -> resumes redraw cleanly
    host.tick_cb(host.tick_ctx);
    TEST_CHECK(host.has_text("in 37m"));

    // Toggle fast-path must surface SD save errors and roll view date across midnight
    host.init(584, 920);
    host.rtc_year = 2027;
    host.rtc_month = 3;
    host.rtc_day = 10;
    host.rtc_hour = 13;
    host.rtc_min = 0;
    TEST_CHECK(plugin_prayer::prayer_app_main(1, argv_ptr) == 0);
    host.fail_save = true;
    TEST_CHECK(host.click_button_text("Fajr"));
    TEST_CHECK(host.has_text("Could not save settings to SD card"));
    host.fail_save = false;
    host.rtc_day = 11;
    TEST_CHECK(host.click_button_text("Fajr"));
    TEST_CHECK(host.has_text("11 Mar 2027"));
}

int main() {
    TEST_CASE("calculator_plugin_layout_and_math", test_calculator_plugin_layout_and_math);
    TEST_CASE("tasks_plugin_sorting_icons_and_limit", test_tasks_plugin_sorting_icons_and_limit);
    TEST_CASE("prayer_plugin_calc_csv_and_tracker", test_prayer_plugin_calc_csv_and_tracker);
    return avocado::test::finish("test_plugins");
}

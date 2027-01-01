#include <algorithm>
#include <cstdint>
#include <cstring>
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
    bool prompt_opened = false;
    std::string prompt_title;
    void (*prompt_cb)(void*, const char*) = nullptr;
    void* prompt_ctx = nullptr;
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
        if (!mh) return -1;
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

    void init(int w, int h) {
        active_host = this;
        widgets.clear();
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
        api.prompt_text = s_prompt_text;
        api.set_button_style = s_set_button_style;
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
}

static void test_tasks_plugin_sorting_icons_and_limit() {
    MockHost host;
    host.init(584, 920);
    char* argv_ptr[1] = {reinterpret_cast<char*>(&host.api)};

    // Seed with 1 Done and 1 Open; All tab sorts Open tasks BEFORE Done tasks
    host.storage = "0\tOpen task newer\n1\tCompleted earlier\n";
    TEST_CHECK(plugin_tasks::tasks_app_main(1, argv_ptr) == 0);
    TEST_CHECK(host.has_text("1 open"));
    TEST_CHECK(host.has_text("1 done"));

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

    // Add a new task and verify it renders before existing Done tasks
    TEST_CHECK(host.click_button_text("+ New Task"));
    TEST_CHECK(host.prompt_opened && host.prompt_cb != nullptr);
    host.prompt_cb(host.prompt_ctx, "Buy E-Ink Stylus");
    TEST_CHECK(host.has_text("2 open"));

    // Verify MAX_TASKS (80) loads and enforces polite status banner instead of silent no-op
    std::string full_tsv;
    for (int i = 0; i < 80; ++i) {
        full_tsv += (i == 79 ? "1\t" : "0\t");
        full_tsv += "Task item " + std::to_string(i) + "\n";
    }
    host.storage = full_tsv;
    host.init(584, 920);
    host.storage = full_tsv;
    argv_ptr[0] = reinterpret_cast<char*>(&host.api);
    TEST_CHECK(plugin_tasks::tasks_app_main(1, argv_ptr) == 0);
    TEST_CHECK(host.has_text("79 open"));
    TEST_CHECK(host.has_text("Page 1 /"));
    host.prompt_opened = false;
    TEST_CHECK(host.click_button_text("+ New Task"));
    TEST_CHECK(!host.prompt_opened);
    TEST_CHECK(host.has_text("Task limit (80) reached"));

    // Clearing Done frees 1 slot and allows adding again
    TEST_CHECK(host.click_button_text("Clear Done"));
    TEST_CHECK(!host.has_text("Task limit (80) reached"));
    TEST_CHECK(host.click_button_text("+ New Task"));
    TEST_CHECK(host.prompt_opened);
}

int main() {
    TEST_CASE("calculator_plugin_layout_and_math", test_calculator_plugin_layout_and_math);
    TEST_CASE("tasks_plugin_sorting_icons_and_limit", test_tasks_plugin_sorting_icons_and_limit);
    return avocado::test::finish("test_plugins");
}

#include "hal/esp_hal_internal.h"
#include "avocado/hal/avocado_plugin_api.h"

extern "C" {
#include "esp_elf.h"
int __eqdf2(double, double);
int __gtdf2(double, double);
int __ltdf2(double, double);
int __ledf2(double, double);
int __nedf2(double, double);
int __gedf2(double, double);
int __unorddf2(double, double);
double __floatsidf(int);
double __floatunsidf(unsigned int);
int __fixdfsi(double);
unsigned int __fixunsdfsi(double);
int64_t __fixdfdi(double);
uint64_t __fixunsdfdi(double);
double __extendsfdf2(float);
float __truncdfsf2(double);
double __adddf3(double, double);
double __subdf3(double, double);
double __muldf3(double, double);
double __divdf3(double, double);
int64_t __divdi3(int64_t, int64_t);
int64_t __moddi3(int64_t, int64_t);
uint64_t __udivdi3(uint64_t, uint64_t);
uint64_t __umoddi3(uint64_t, uint64_t);
}

#include "avocado/core/avocado_util.h"
#include "avocado/core/avocado_paths.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace avocado {

namespace {

std::string read_plugin_manifest_sha256(const std::string& elf_path) {
    const size_t slash = elf_path.rfind('/');
    if (slash == std::string::npos) return "";
    const std::string mf_path = elf_path.substr(0, slash + 1) + "manifest.json";
    FILE* mf = std::fopen(mf_path.c_str(), "rb");
    if (!mf) return "";
    char m_buf[4096]{};
    const size_t n = std::fread(m_buf, 1, sizeof(m_buf) - 1, mf);
    std::fclose(mf);
    if (n == 0) return "";
    std::string sha;
    if (!json_extract_str(std::string(m_buf, n), "sha256", sha) || !is_valid_sha256_hex(sha)) {
        return "";
    }
    return sha;
}

struct PluginSession {
    std::atomic<bool> loaded{false};
    std::atomic<uint32_t> session_gen{0};
    bool elf_initialized = false;
    lv_obj_t* container = nullptr;
    std::string data_path;
    std::function<void(Hal::PluginTextPrompt)> prompt_handler;
    esp_elf_t elf{};
    avocado_plugin_api_t api{};
};

PluginSession s_plugin;
std::mutex s_plugin_mu;

void close_plugin_locked() {
    s_plugin.loaded.store(false, std::memory_order_release);
    s_plugin.session_gen.fetch_add(1, std::memory_order_acq_rel);
    std::string().swap(s_plugin.data_path);
    s_plugin.api = {};
    if (s_plugin.container) {
        lv_obj_t* c = s_plugin.container;
        s_plugin.container = nullptr;
        lv_obj_clean(c);
    }
    if (s_plugin.elf_initialized) {
        esp_elf_deinit(&s_plugin.elf);
        s_plugin.elf_initialized = false;
    }
}

static void p_exit_app(void* host) {
    if (host) static_cast<EspHal*>(host)->request_plugin_exit();
}

const lv_font_t* s_plugin_fonts[7]{};

static const lv_font_t* plugin_font(int size) {
    int idx = 1;
    if (size == AVOCADO_FONT_XS) idx = 0;
    else if (size == AVOCADO_FONT_SM) idx = 1;
    else if (size == AVOCADO_FONT_MD) idx = 2;
    else if (size == AVOCADO_FONT_LG) idx = 3;
    else if (size == AVOCADO_FONT_ICON) idx = 4;
    else if (size == AVOCADO_FONT_XL) idx = 5;
    else if (size == AVOCADO_FONT_ICON_LG) idx = 6;
    if (s_plugin_fonts[idx]) return s_plugin_fonts[idx];
    if (size == AVOCADO_FONT_XL && s_plugin_fonts[3]) return s_plugin_fonts[3];
    if (size == AVOCADO_FONT_ICON_LG && s_plugin_fonts[4]) return s_plugin_fonts[4];
    if (s_plugin_fonts[1]) return s_plugin_fonts[1];
#if defined(LV_FONT_MONTSERRAT_20) && LV_FONT_MONTSERRAT_20
    return &lv_font_montserrat_20;
#else
    return lv_font_get_default();
#endif
}

static void* p_label(void* parent, int x, int y, int w, int h, const char* text) {
    if (!parent) return nullptr;
    lv_obj_t* l = lv_label_create(static_cast<lv_obj_t*>(parent));
    lv_obj_set_pos(l, x, y);
    if (w > 0 && h > 0) lv_obj_set_size(l, w, h);
    lv_label_set_text(l, text ? text : "");
    lv_obj_set_style_text_color(l, lv_color_black(), 0);
    lv_obj_set_style_text_font(l, plugin_font(AVOCADO_FONT_SM), 0);
    return l;
}

static void apply_button_style(lv_obj_t* b, int style_kind) {
    const bool solid = (style_kind == AVOCADO_BTN_SOLID);
    lv_obj_set_style_border_width(b, style_kind == AVOCADO_BTN_BOLD ? 3 : 2, 0);
    lv_obj_set_style_bg_color(b, solid ? lv_color_black() : lv_color_white(), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    if (lv_obj_get_child_count(b) > 0) {
        if (lv_obj_t* lbl = lv_obj_get_child(b, 0)) {
            lv_obj_set_style_text_color(lbl, solid ? lv_color_white() : lv_color_black(), 0);
        }
    }
}

static void* p_button(void* parent, int x, int y, int w, int h, const char* text,
                      void (*on_click)(void* ctx), void* ctx, int style_kind) {
    if (!parent) return nullptr;
    lv_obj_t* b = lv_button_create(static_cast<lv_obj_t*>(parent));
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_border_color(b, lv_color_black(), 0);

    lv_obj_t* lbl = lv_label_create(b);
    lv_label_set_text(lbl, text ? text : "");
    lv_obj_set_style_text_font(lbl, plugin_font(AVOCADO_FONT_MD), 0);
    lv_obj_center(lbl);
    apply_button_style(b, style_kind);

    if (on_click) {
        lv_obj_set_user_data(b, ctx);
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            if (!s_plugin.loaded.load(std::memory_order_acquire)) return;
            auto fn = reinterpret_cast<void (*)(void*)>(lv_event_get_user_data(e));
            void* uctx = lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)));
            if (fn) fn(uctx);
        }, LV_EVENT_CLICKED, reinterpret_cast<void*>(on_click));
    }
    return b;
}

static void p_set_text(void* widget, const char* text) {
    if (!widget) return;
    auto* o = static_cast<lv_obj_t*>(widget);
    if (lv_obj_check_type(o, &lv_button_class) && lv_obj_get_child_count(o) > 0) {
        if (lv_obj_t* lbl = lv_obj_get_child(o, 0)) {
            lv_label_set_text(lbl, text ? text : "");
        }
        return;
    }
    lv_label_set_text(o, text ? text : "");
}

static void p_set_align(void* widget, int align) {
    if (!widget) return;
    auto* o = static_cast<lv_obj_t*>(widget);
    lv_text_align_t ta = LV_TEXT_ALIGN_LEFT;
    lv_align_t ba = LV_ALIGN_LEFT_MID;
    if (align == AVOCADO_ALIGN_CENTER) {
        ta = LV_TEXT_ALIGN_CENTER;
        ba = LV_ALIGN_CENTER;
    } else if (align == AVOCADO_ALIGN_RIGHT) {
        ta = LV_TEXT_ALIGN_RIGHT;
        ba = LV_ALIGN_RIGHT_MID;
    }
    lv_obj_set_style_text_align(o, ta, 0);
    if (lv_obj_check_type(o, &lv_button_class) && lv_obj_get_child_count(o) > 0) {
        lv_obj_t* lbl = lv_obj_get_child(o, 0);
        if (lbl) {
            lv_obj_align(lbl, ba, (ba == LV_ALIGN_LEFT_MID) ? 12 : (ba == LV_ALIGN_RIGHT_MID ? -12 : 0), 0);
            lv_obj_set_style_text_align(lbl, ta, 0);
            const int32_t rw = lv_obj_get_width(o);
            const int32_t sw = lv_obj_get_style_width(o, LV_PART_MAIN);
            const int32_t bw = (rw > 0) ? rw : sw;
            const int32_t rh = lv_obj_get_height(o);
            const int32_t sh = lv_obj_get_style_height(o, LV_PART_MAIN);
            const int32_t bh = (rh > 0) ? rh : sh;
            if (bw > 48 && bw <= 2048 && ba == LV_ALIGN_LEFT_MID) {
                lv_obj_set_width(lbl, bw - 24);
                lv_label_set_long_mode(lbl, (bh >= 68) ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT);
            }
        }
    }
}

static void p_set_font_size(void* widget, int size) {
    if (!widget) return;
    auto* o = static_cast<lv_obj_t*>(widget);
    const lv_font_t* f = plugin_font(size);
    lv_obj_set_style_text_font(o, f, 0);
    if (lv_obj_check_type(o, &lv_button_class) && lv_obj_get_child_count(o) > 0) {
        lv_obj_t* lbl = lv_obj_get_child(o, 0);
        if (lbl) lv_obj_set_style_text_font(lbl, f, 0);
    }
}

static void p_set_border(void* widget, int radius, int border_w) {
    if (!widget) return;
    auto* o = static_cast<lv_obj_t*>(widget);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_border_width(o, border_w, 0);
    lv_obj_set_style_border_color(o, lv_color_black(), 0);
    if (!lv_obj_check_type(o, &lv_button_class)) {
        lv_obj_set_style_bg_color(o, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    }
}

static void p_set_button_style(void* widget, int style_kind) {
    if (!widget) return;
    auto* o = static_cast<lv_obj_t*>(widget);
    if (lv_obj_check_type(o, &lv_button_class)) {
        apply_button_style(o, style_kind);
    }
}

static void p_clear(void* widget) {
    if (widget) lv_obj_clean(static_cast<lv_obj_t*>(widget));
}

static int p_load_data(void* host, char* buf, int max_len) {
    (void)host;
    if (!buf || max_len <= 1) return -1;
    std::string dpath;
    {
        std::lock_guard<std::mutex> lk(s_plugin_mu);
        dpath = s_plugin.data_path;
    }
    if (dpath.empty()) return -1;
    std::string contents;
    if (!read_file_str(dpath, contents, static_cast<size_t>(max_len - 1))) return -1;
    const size_t n = std::min(contents.size(), static_cast<size_t>(max_len - 1));
    if (n > 0) std::memcpy(buf, contents.data(), n);
    buf[n] = '\0';
    return static_cast<int>(n);
}

static int p_save_data(void* host, const char* data, int len) {
    (void)host;
    if (!data || len < 0 || len > 16384) return -1;
    std::string dpath;
    {
        std::lock_guard<std::mutex> lk(s_plugin_mu);
        dpath = s_plugin.data_path;
    }
    if (dpath.empty()) return -1;
    const std::string tmp = dpath + ".tmp";
    if (!write_file_str(tmp, std::string_view(data, static_cast<size_t>(len))) ||
        !atomic_replace_file(tmp, dpath)) {
        std::remove(tmp.c_str());
        return -1;
    }
    return 0;
}

static int p_get_date(void* host, int* year, int* month, int* day) {
    if (!host) return -1;
    const auto dt = static_cast<EspHal*>(host)->get_time();
    if (year) *year = dt.year;
    if (month) *month = dt.month;
    if (day) *day = dt.day;
    return 0;
}

static void p_prompt_text(void* host, const char* title, const char* placeholder,
                          const char* initial, int max_len,
                          void (*on_done)(void* ctx, const char* text), void* ctx) {
    (void)host;
    std::function<void(Hal::PluginTextPrompt)> handler;
    uint32_t gen = 0;
    {
        std::lock_guard<std::mutex> lk(s_plugin_mu);
        if (!s_plugin.loaded.load(std::memory_order_acquire)) return;
        handler = s_plugin.prompt_handler;
        gen = s_plugin.session_gen.load(std::memory_order_acquire);
    }
    if (!handler) return;
    Hal::PluginTextPrompt req;
    req.title = title ? title : "Input";
    req.placeholder = placeholder ? placeholder : "";
    req.initial = initial ? initial : "";
    req.max_len = (max_len > 0 && max_len <= 128) ? max_len : 64;
    req.on_submit = [gen, on_done, ctx](const std::string& val) {
        if (!s_plugin.loaded.load(std::memory_order_acquire) ||
            s_plugin.session_gen.load(std::memory_order_acquire) != gen) {
            return;
        }
        if (on_done) on_done(ctx, val.c_str());
    };
    handler(std::move(req));
}

const esp_elfsym kPluginSyms[] = {
    ESP_ELFSYM_EXPORT(__eqdf2),
    ESP_ELFSYM_EXPORT(__gtdf2),
    ESP_ELFSYM_EXPORT(__ltdf2),
    ESP_ELFSYM_EXPORT(__ledf2),
    ESP_ELFSYM_EXPORT(__nedf2),
    ESP_ELFSYM_EXPORT(__gedf2),
    ESP_ELFSYM_EXPORT(__unorddf2),
    ESP_ELFSYM_EXPORT(__floatsidf),
    ESP_ELFSYM_EXPORT(__floatunsidf),
    ESP_ELFSYM_EXPORT(__fixdfsi),
    ESP_ELFSYM_EXPORT(__fixunsdfsi),
    ESP_ELFSYM_EXPORT(__fixdfdi),
    ESP_ELFSYM_EXPORT(__fixunsdfdi),
    ESP_ELFSYM_EXPORT(__extendsfdf2),
    ESP_ELFSYM_EXPORT(__truncdfsf2),
    ESP_ELFSYM_EXPORT(__adddf3),
    ESP_ELFSYM_EXPORT(__subdf3),
    ESP_ELFSYM_EXPORT(__muldf3),
    ESP_ELFSYM_EXPORT(__divdf3),
    ESP_ELFSYM_EXPORT(__divdi3),
    ESP_ELFSYM_EXPORT(__moddi3),
    ESP_ELFSYM_EXPORT(__udivdi3),
    ESP_ELFSYM_EXPORT(__umoddi3),
    ESP_ELFSYM_EXPORT(memcpy),
    ESP_ELFSYM_EXPORT(memset),
    ESP_ELFSYM_EXPORT(memmove),
    ESP_ELFSYM_EXPORT(strlen),
    ESP_ELFSYM_END
};

std::once_flag s_plugin_syms_once;

}  // namespace

void EspHal::set_plugin_fonts(const void* xs, const void* sm, const void* md, const void* lg,
                              const void* icon_sm, const void* xl, const void* icon_lg) {
    std::lock_guard<std::mutex> lk(s_plugin_mu);
    s_plugin_fonts[0] = static_cast<const lv_font_t*>(xs);
    s_plugin_fonts[1] = static_cast<const lv_font_t*>(sm);
    s_plugin_fonts[2] = static_cast<const lv_font_t*>(md);
    s_plugin_fonts[3] = static_cast<const lv_font_t*>(lg);
    s_plugin_fonts[4] = static_cast<const lv_font_t*>(icon_sm);
    s_plugin_fonts[5] = static_cast<const lv_font_t*>(xl);
    s_plugin_fonts[6] = static_cast<const lv_font_t*>(icon_lg);
}

void EspHal::set_plugin_prompt_handler(std::function<void(PluginTextPrompt)> fn) {
    std::lock_guard<std::mutex> lk(s_plugin_mu);
    s_plugin.prompt_handler = std::move(fn);
}

void EspHal::close_plugin() {
    std::lock_guard<std::mutex> lk(s_plugin_mu);
    close_plugin_locked();
    s_plugin.prompt_handler = nullptr;
}

bool EspHal::consume_plugin_exit_request() {
    return plugin_exit_requested_.exchange(false, std::memory_order_acq_rel);
}

bool EspHal::launch_plugin(const std::string& elf_path, void* lv_root, int w, int h,
                           std::string* err_out) {
    std::unique_lock<std::mutex> lk(s_plugin_mu);
    close_plugin_locked();
    plugin_exit_requested_.store(false, std::memory_order_relaxed);
    if (!lv_root) {
        if (err_out) *err_out = "Missing UI container";
        return false;
    }
    FILE* fp = std::fopen(elf_path.c_str(), "rb");
    if (!fp) {
        if (err_out) *err_out = "Cannot open plugin ELF";
        return false;
    }
    std::fseek(fp, 0, SEEK_END);
    long sz = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);
    if (sz < 52 || sz > 512 * 1024) {
        std::fclose(fp);
        if (err_out) *err_out = "Invalid ELF size";
        return false;
    }
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    const size_t rd = std::fread(buf.data(), 1, buf.size(), fp);
    std::fclose(fp);
    if (rd != buf.size()) {
        if (err_out) *err_out = "Failed reading ELF";
        return false;
    }
    if (buf[0] != 0x7Fu || buf[1] != 'E' || buf[2] != 'L' || buf[3] != 'F' ||
        buf[4] != 1u || buf[5] != 1u ||
        (static_cast<uint16_t>(buf[18]) | (static_cast<uint16_t>(buf[19]) << 8)) != 243u) {
        if (err_out) *err_out = "Invalid RISC-V ELF32 binary";
        return false;
    }

    const std::string expected_sha = read_plugin_manifest_sha256(elf_path);
    if (expected_sha.empty()) {
        if (err_out) *err_out = "Missing or invalid plugin SHA-256 in manifest.json";
        return false;
    }
    const std::string actual_sha = sha256_bytes(buf.data(), buf.size());
    if (!ct_equal_hex(actual_sha, expected_sha)) {
        if (err_out) *err_out = "Plugin SHA-256 mismatch — execution blocked";
        return false;
    }

    std::call_once(s_plugin_syms_once, []() { esp_elf_register_symbol(kPluginSyms); });
    if (esp_elf_init(&s_plugin.elf) != 0) {
        if (err_out) *err_out = "esp_elf_init failed";
        return false;
    }
    s_plugin.elf_initialized = true;
    if (esp_elf_relocate(&s_plugin.elf, buf.data(), buf.size()) != 0) {
        close_plugin_locked();
        if (err_out) *err_out = "esp_elf_relocate failed";
        return false;
    }
    // Release raw ELF file buffer immediately now that sections live in esp_elf heap
    buf.clear();
    buf.shrink_to_fit();

    auto* cont = static_cast<lv_obj_t*>(lv_root);
    s_plugin.container = cont;
    lv_obj_add_event_cb(cont, [](lv_event_t* e) {
        if (s_plugin.container == static_cast<lv_obj_t*>(lv_event_get_target(e))) {
            s_plugin.loaded.store(false, std::memory_order_release);
            s_plugin.session_gen.fetch_add(1, std::memory_order_acq_rel);
            s_plugin.container = nullptr;
        }
    }, LV_EVENT_DELETE, nullptr);

    const size_t slash = elf_path.rfind('/');
    s_plugin.data_path = (slash != std::string::npos) ? (elf_path.substr(0, slash + 1) + "data.tsv") : "";
    s_plugin.loaded.store(true, std::memory_order_release);
    s_plugin.api = {};
    s_plugin.api.abi_version = AVOCADO_PLUGIN_ABI_VERSION;
    s_plugin.api.width = w;
    s_plugin.api.height = h;
    s_plugin.api.root = lv_root;
    s_plugin.api.host = this;
    s_plugin.api.label = p_label;
    s_plugin.api.button = p_button;
    s_plugin.api.set_text = p_set_text;
    s_plugin.api.set_align = p_set_align;
    s_plugin.api.set_font_size = p_set_font_size;
    s_plugin.api.set_border = p_set_border;
    s_plugin.api.exit_app = p_exit_app;
    s_plugin.api.clear = p_clear;
    s_plugin.api.load_data = p_load_data;
    s_plugin.api.save_data = p_save_data;
    s_plugin.api.get_date = p_get_date;
    s_plugin.api.prompt_text = p_prompt_text;
    s_plugin.api.set_button_style = p_set_button_style;
    s_plugin.api.ext_magic = AVOCADO_PLUGIN_EXT_MAGIC;

    char* argv[1] = {reinterpret_cast<char*>(&s_plugin.api)};
    esp_elf_t* elf_ptr = &s_plugin.elf;
    lk.unlock();
    const int rc = esp_elf_request(elf_ptr, 0, 1, argv);
    if (rc != 0) {
        lk.lock();
        close_plugin_locked();
        if (err_out) *err_out = "Plugin entry returned error";
        return false;
    }
    return true;
}

}  // namespace avocado

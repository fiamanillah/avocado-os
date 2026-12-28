#include "hal/esp_hal_internal.h"
#include "avocado/hal/avocado_plugin_api.h"

extern "C" {
#include "esp_elf.h"
int __eqdf2(double, double);
int __gtdf2(double, double);
int __ltdf2(double, double);
int __nedf2(double, double);
int __gedf2(double, double);
double __floatsidf(int);
double __adddf3(double, double);
double __subdf3(double, double);
double __muldf3(double, double);
double __divdf3(double, double);
uint64_t __udivdi3(uint64_t, uint64_t);
uint64_t __umoddi3(uint64_t, uint64_t);
uint64_t __fixunsdfdi(double);
}

#include <cstdio>
#include <mutex>
#include <vector>

namespace avocado {

namespace {

struct PluginSession {
    bool loaded = false;
    esp_elf_t elf{};
    avocado_plugin_api_t api{};
};

PluginSession s_plugin;

static void* p_label(void* parent, int x, int y, int w, int h, const char* text) {
    if (!parent) return nullptr;
    lv_obj_t* l = lv_label_create(static_cast<lv_obj_t*>(parent));
    lv_obj_set_pos(l, x, y);
    if (w > 0 && h > 0) lv_obj_set_size(l, w, h);
    lv_label_set_text(l, text ? text : "");
    lv_obj_set_style_text_color(l, lv_color_black(), 0);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
    return l;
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
    lv_obj_set_style_border_width(b, style_kind == AVOCADO_BTN_BOLD ? 3 : 2, 0);
    const bool solid = (style_kind == AVOCADO_BTN_SOLID);
    lv_obj_set_style_bg_color(b, solid ? lv_color_black() : lv_color_white(), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);

    lv_obj_t* lbl = lv_label_create(b);
    lv_label_set_text(lbl, text ? text : "");
    lv_obj_set_style_text_color(lbl, solid ? lv_color_white() : lv_color_black(), 0);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_24, 0);
    lv_obj_center(lbl);

    if (on_click) {
        lv_obj_set_user_data(b, ctx);
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto fn = reinterpret_cast<void (*)(void*)>(lv_event_get_user_data(e));
            void* uctx = lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)));
            if (fn) fn(uctx);
        }, LV_EVENT_CLICKED, reinterpret_cast<void*>(on_click));
    }
    return b;
}

static void p_set_text(void* widget, const char* text) {
    if (widget) lv_label_set_text(static_cast<lv_obj_t*>(widget), text ? text : "");
}

static void p_set_align(void* widget, int align) {
    if (!widget) return;
    lv_text_align_t ta = LV_TEXT_ALIGN_LEFT;
    if (align == AVOCADO_ALIGN_CENTER) ta = LV_TEXT_ALIGN_CENTER;
    else if (align == AVOCADO_ALIGN_RIGHT) ta = LV_TEXT_ALIGN_RIGHT;
    lv_obj_set_style_text_align(static_cast<lv_obj_t*>(widget), ta, 0);
}

static void p_set_font_size(void* widget, int size) {
    if (!widget) return;
    const lv_font_t* f = &lv_font_montserrat_20;
    if (size == AVOCADO_FONT_XS) f = &lv_font_montserrat_16;
    else if (size == AVOCADO_FONT_MD) f = &lv_font_montserrat_24;
    else if (size == AVOCADO_FONT_LG) {
#if defined(LV_FONT_MONTSERRAT_28) && LV_FONT_MONTSERRAT_28
        f = &lv_font_montserrat_28;
#else
        f = &lv_font_montserrat_24;
#endif
    }
    lv_obj_set_style_text_font(static_cast<lv_obj_t*>(widget), f, 0);
}

static void p_set_border(void* widget, int radius, int border_w) {
    if (!widget) return;
    auto* o = static_cast<lv_obj_t*>(widget);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_border_width(o, border_w, 0);
    lv_obj_set_style_border_color(o, lv_color_black(), 0);
    lv_obj_set_style_bg_color(o, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
}

const esp_elfsym kPluginSyms[] = {
    ESP_ELFSYM_EXPORT(__eqdf2),
    ESP_ELFSYM_EXPORT(__gtdf2),
    ESP_ELFSYM_EXPORT(__ltdf2),
    ESP_ELFSYM_EXPORT(__nedf2),
    ESP_ELFSYM_EXPORT(__gedf2),
    ESP_ELFSYM_EXPORT(__floatsidf),
    ESP_ELFSYM_EXPORT(__adddf3),
    ESP_ELFSYM_EXPORT(__subdf3),
    ESP_ELFSYM_EXPORT(__muldf3),
    ESP_ELFSYM_EXPORT(__divdf3),
    ESP_ELFSYM_EXPORT(__udivdi3),
    ESP_ELFSYM_EXPORT(__umoddi3),
    ESP_ELFSYM_EXPORT(__fixunsdfdi),
    ESP_ELFSYM_END
};

std::once_flag s_plugin_syms_once;

}  // namespace

void EspHal::close_plugin() {
    if (s_plugin.loaded) {
        esp_elf_deinit(&s_plugin.elf);
        s_plugin.loaded = false;
    }
}

bool EspHal::launch_plugin(const std::string& elf_path, void* lv_root, int w, int h,
                           std::string* err_out) {
    close_plugin();
    FILE* fp = std::fopen(elf_path.c_str(), "rb");
    if (!fp) {
        if (err_out) *err_out = "Cannot open plugin ELF";
        return false;
    }
    std::fseek(fp, 0, SEEK_END);
    long sz = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);
    if (sz <= 64 || sz > 512 * 1024) {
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

    std::call_once(s_plugin_syms_once, []() { esp_elf_register_symbol(kPluginSyms); });
    if (esp_elf_init(&s_plugin.elf) != 0) {
        if (err_out) *err_out = "esp_elf_init failed";
        return false;
    }
    if (esp_elf_relocate(&s_plugin.elf, buf.data(), buf.size()) != 0) {
        esp_elf_deinit(&s_plugin.elf);
        if (err_out) *err_out = "esp_elf_relocate failed";
        return false;
    }
    s_plugin.loaded = true;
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
    s_plugin.api.exit_app = nullptr;

    char* argv[1] = {reinterpret_cast<char*>(&s_plugin.api)};
    const int rc = esp_elf_request(&s_plugin.elf, 0, 1, argv);
    if (rc != 0) {
        close_plugin();
        if (err_out) *err_out = "Plugin entry returned error";
        return false;
    }
    return true;
}

const esp_elfsym kPluginSyms[] = {
    ESP_ELFSYM_EXPORT(__eqdf2),
    ESP_ELFSYM_EXPORT(__gtdf2),
    ESP_ELFSYM_EXPORT(__ltdf2),
    ESP_ELFSYM_EXPORT(__nedf2),
    ESP_ELFSYM_EXPORT(__gedf2),
    ESP_ELFSYM_EXPORT(__floatsidf),
    ESP_ELFSYM_EXPORT(__adddf3),
    ESP_ELFSYM_EXPORT(__subdf3),
    ESP_ELFSYM_EXPORT(__muldf3),
    ESP_ELFSYM_EXPORT(__divdf3),
    ESP_ELFSYM_EXPORT(__udivdi3),
    ESP_ELFSYM_EXPORT(__umoddi3),
    ESP_ELFSYM_EXPORT(__fixunsdfdi),
    ESP_ELFSYM_END
};

std::once_flag s_plugin_syms_once;

}  // namespace avocado

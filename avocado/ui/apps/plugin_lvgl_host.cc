#include "avocado/ui/apps/plugin_lvgl_host.h"

#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"
#include <lvgl.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <thread>

namespace fs = std::filesystem;

#ifdef AVOCADO_TARGET_ESP32S31
extern void LvAdapterEpdiy_WakeTick();
#endif

namespace avocado {

namespace {

struct PluginSessionState {
    std::mutex mu;
    std::atomic<bool> loaded{false};
    std::atomic<uint32_t> session_gen{0};
    std::atomic<bool> exit_requested{false};
    Hal* hal = nullptr;
    lv_obj_t* container = nullptr;
    std::string plugin_dir;
    std::string sd_root;
    std::string data_path;
    std::function<void(Hal::PluginTextPrompt)> prompt_handler;
    void (*tick_cb)(void* ctx) = nullptr;
    void* tick_ctx = nullptr;
    std::atomic<bool> has_tick_cb{false};
    std::atomic<int> tick_interval_ms{60000};
    std::chrono::steady_clock::time_point last_tick_at{};
    std::thread dl_worker;
    std::atomic<bool> dl_busy{false};
    std::atomic<int> dl_result{-4};  // -4=idle, 0=busy, >0=saved bytes, -1=err, -2=wifi off
    FILE* read_fp = nullptr;
    std::string read_path;
    int read_off = 0;
    avocado_plugin_api_t api{};
    const lv_font_t* fonts[7]{};
    bool clock_24h = false;
};

constexpr const char* kAllowedPluginDownloadPrefixes[] = {
    "https://raw.githubusercontent.com/fiamanillah/avocado-os/",
    "https://api.aladhan.com/",
};

bool is_allowed_plugin_download_url(const std::string& url) {
    for (const char* pfx : kAllowedPluginDownloadPrefixes) {
        if (url.rfind(pfx, 0) == 0) return true;
    }
    return false;
}

PluginSessionState s_sess;

const lv_font_t* plugin_font(int size) {
    int idx = 1;
    if (size == AVOCADO_FONT_XS) idx = 0;
    else if (size == AVOCADO_FONT_SM) idx = 1;
    else if (size == AVOCADO_FONT_MD) idx = 2;
    else if (size == AVOCADO_FONT_LG) idx = 3;
    else if (size == AVOCADO_FONT_ICON) idx = 4;
    else if (size == AVOCADO_FONT_XL) idx = 5;
    else if (size == AVOCADO_FONT_ICON_LG) idx = 6;
    if (s_sess.fonts[idx]) return s_sess.fonts[idx];
    if (size == AVOCADO_FONT_XL && s_sess.fonts[3]) return s_sess.fonts[3];
    if (size == AVOCADO_FONT_ICON_LG && s_sess.fonts[4]) return s_sess.fonts[4];
    if (s_sess.fonts[1]) return s_sess.fonts[1];
#if defined(LV_FONT_MONTSERRAT_20) && LV_FONT_MONTSERRAT_20
    return &lv_font_montserrat_20;
#else
    return lv_font_get_default();
#endif
}

bool is_safe_rel_path(const char* raw, std::string& clean_out) {
    clean_out.clear();
    if (!raw || !*raw) return false;
    std::string s(raw);
    while (!s.empty() && s.front() == '/') s.erase(s.begin());
    if (s.empty() || s.size() > 160 || s.back() == '/') return false;
    if (s.find('\\') != std::string::npos || s.find("..") != std::string::npos ||
        s.find("//") != std::string::npos) {
        return false;
    }
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F) return false;
    }
    clean_out = std::move(s);
    return true;
}

bool is_valid_downloaded_csv(const std::string& body) {
    if (body.empty() || body[0] == '<' || body[0] == '{') return false;
    const size_t nl = body.find('\n');
    if (nl == std::string::npos || nl + 1 >= body.size()) return false;
    int commas = 0;
    for (size_t i = 0; i < nl; ++i) {
        if (body[i] == ',') ++commas;
    }
    return commas >= 7;
}

// 4x4 subtle E-Ink stipple dot tile (transparent background with soft gray micro-dots over #EFEFEF base)
constexpr uint8_t kDottedTilePixels[4 * 4 * 4] = {
    0xB0, 0xB0, 0xB0, 0xFF,  0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00,  0xB0, 0xB0, 0xB0, 0xFF,  0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00,
};

const lv_image_dsc_t kDottedTileImg = {
    {
        LV_IMAGE_HEADER_MAGIC,
        LV_COLOR_FORMAT_ARGB8888,
        0,
        4,
        4,
        16,
        0,
    },
    sizeof(kDottedTilePixels),
    kDottedTilePixels,
    nullptr,
    nullptr,
};

void apply_button_style(lv_obj_t* b, int style_kind) {
    const bool solid = (style_kind == AVOCADO_BTN_SOLID);
    const bool dotted = (style_kind == AVOCADO_BTN_DOTTED);
    const bool transp = (style_kind == AVOCADO_BTN_TRANSP);
    lv_obj_set_style_border_width(b, transp ? 0 : (style_kind == AVOCADO_BTN_BOLD ? 3 : 2), 0);
    lv_obj_set_style_bg_color(b, solid ? lv_color_black() : (dotted ? lv_color_hex(0xEFEFEF) : lv_color_white()), 0);
    lv_obj_set_style_bg_opa(b, transp ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_set_style_bg_image_src(b, dotted ? &kDottedTileImg : nullptr, 0);
    lv_obj_set_style_bg_image_tiled(b, dotted, 0);
    if (lv_obj_get_child_count(b) > 0) {
        if (lv_obj_t* lbl = lv_obj_get_child(b, 0)) {
            lv_obj_set_style_text_color(lbl, solid ? lv_color_white() : lv_color_black(), 0);
        }
    }
}

void* p_label(void* parent, int x, int y, int w, int h, const char* text) {
    if (!parent) return nullptr;
    lv_obj_t* l = lv_label_create(static_cast<lv_obj_t*>(parent));
    lv_obj_set_pos(l, x, y);
    if (w > 0 && h > 0) lv_obj_set_size(l, w, h);
    lv_label_set_text(l, text ? text : "");
    lv_obj_set_style_text_color(l, lv_color_black(), 0);
    lv_obj_set_style_text_font(l, plugin_font(AVOCADO_FONT_SM), 0);
    return l;
}

void* p_button(void* parent, int x, int y, int w, int h, const char* text,
               void (*on_click)(void* ctx), void* ctx, int style_kind) {
    if (!parent) return nullptr;
    lv_obj_t* b = lv_button_create(static_cast<lv_obj_t*>(parent));
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_border_color(b, lv_color_black(), 0);

    lv_obj_t* lbl = lv_label_create(b);
    lv_label_set_text(lbl, text ? text : "");
    lv_obj_set_style_text_font(lbl, plugin_font(AVOCADO_FONT_MD), 0);
    lv_obj_set_style_text_align(b, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(lbl);
    apply_button_style(b, style_kind);

    if (on_click) {
        lv_obj_set_user_data(b, ctx);
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            if (!s_sess.loaded.load(std::memory_order_acquire)) return;
            auto fn = reinterpret_cast<void (*)(void*)>(lv_event_get_user_data(e));
            void* uctx = lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)));
            if (fn) fn(uctx);
        }, LV_EVENT_CLICKED, reinterpret_cast<void*>(on_click));
    } else {
        lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
    }
    return b;
}

void p_set_text(void* widget, const char* text) {
    if (!widget) return;
    auto* o = static_cast<lv_obj_t*>(widget);
    if (lv_obj_check_type(o, &lv_button_class) && lv_obj_get_child_count(o) > 0) {
        if (lv_obj_t* lbl = lv_obj_get_child(o, 0)) {
            lv_label_set_text(lbl, text ? text : "");
        }
        return;
    }
    if (lv_obj_check_type(o, &lv_label_class)) {
        lv_label_set_text(o, text ? text : "");
    }
}

void align_button_label_bounds(lv_obj_t* btn, lv_obj_t* lbl, lv_align_t ba, lv_text_align_t ta) {
    lv_obj_align(lbl, ba, (ba == LV_ALIGN_LEFT_MID) ? 12 : (ba == LV_ALIGN_RIGHT_MID ? -12 : 0), 0);
    lv_obj_set_style_text_align(lbl, ta, 0);
    const int32_t rw = lv_obj_get_width(btn);
    const int32_t sw = lv_obj_get_style_width(btn, LV_PART_MAIN);
    const int32_t bw = (rw > 0) ? rw : sw;
    const int32_t rh = lv_obj_get_height(btn);
    const int32_t sh = lv_obj_get_style_height(btn, LV_PART_MAIN);
    const int32_t bh = (rh > 0) ? rh : sh;
    if (bw > 24 && bw <= 2048) {
        const int32_t pad = (ba == LV_ALIGN_CENTER) ? 12 : 24;
        if (bw > pad) {
            lv_obj_set_width(lbl, bw - pad);
            lv_label_set_long_mode(lbl, (bh >= 68 && ba == LV_ALIGN_LEFT_MID) ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT);
        }
    }
}

void p_set_align(void* widget, int align) {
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
        if (lv_obj_t* lbl = lv_obj_get_child(o, 0)) {
            align_button_label_bounds(o, lbl, ba, ta);
        }
    }
}

void p_set_font_size(void* widget, int size) {
    if (!widget) return;
    auto* o = static_cast<lv_obj_t*>(widget);
    const lv_font_t* f = plugin_font(size);
    lv_obj_set_style_text_font(o, f, 0);
    if (lv_obj_check_type(o, &lv_button_class) && lv_obj_get_child_count(o) > 0) {
        lv_obj_t* lbl = lv_obj_get_child(o, 0);
        if (lbl) {
            lv_obj_set_style_text_font(lbl, f, 0);
            const lv_text_align_t ta = lv_obj_get_style_text_align(lbl, LV_PART_MAIN);
            const lv_align_t ba = (ta == LV_TEXT_ALIGN_LEFT)
                                      ? LV_ALIGN_LEFT_MID
                                      : (ta == LV_TEXT_ALIGN_RIGHT ? LV_ALIGN_RIGHT_MID : LV_ALIGN_CENTER);
            align_button_label_bounds(o, lbl, ba, ta);
        }
    }
}

void p_set_border(void* widget, int radius, int border_w) {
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

void p_set_button_style(void* widget, int style_kind) {
    if (!widget) return;
    auto* o = static_cast<lv_obj_t*>(widget);
    if (lv_obj_check_type(o, &lv_button_class)) {
        apply_button_style(o, style_kind);
    }
}

void p_clear(void* widget) {
    if (widget) lv_obj_clean(static_cast<lv_obj_t*>(widget));
}

void p_exit_app(void* host) {
    if (host) static_cast<PluginLvglHost*>(host)->request_exit();
}

int p_load_data(void* host, char* buf, int max_len) {
    (void)host;
    if (!buf || max_len <= 1) return -1;
    std::string dpath;
    {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        dpath = s_sess.data_path;
    }
    if (dpath.empty()) return -1;
    std::string contents;
    if (!read_file_str(dpath, contents, static_cast<size_t>(max_len - 1))) return -1;
    const size_t n = std::min(contents.size(), static_cast<size_t>(max_len - 1));
    if (n > 0) std::memcpy(buf, contents.data(), n);
    buf[n] = '\0';
    return static_cast<int>(n);
}

int p_save_data(void* host, const char* data, int len) {
    (void)host;
    if (!data || len < 0 || len > 16384) return -1;
    std::string dpath;
    {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        dpath = s_sess.data_path;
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

int p_get_date(void* host, int* year, int* month, int* day) {
    (void)host;
    Hal* h = nullptr;
    {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        h = s_sess.hal;
    }
    if (!h) return -1;
    const auto dt = h->get_time();
    if (year) *year = dt.year;
    if (month) *month = dt.month;
    if (day) *day = dt.day;
    return 0;
}

int p_get_time(void* host, int* hour, int* minute, int* second) {
    (void)host;
    Hal* h = nullptr;
    {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        h = s_sess.hal;
    }
    if (!h) return -1;
    const auto dt = h->get_time();
    if (hour) *hour = dt.hour;
    if (minute) *minute = dt.minute;
    if (second) *second = dt.second;
    return 0;
}

void p_set_tick_cb(void* host, void (*on_tick)(void* ctx), void* ctx, int interval_ms) {
    (void)host;
    std::lock_guard<std::mutex> lk(s_sess.mu);
    if (!s_sess.loaded.load(std::memory_order_acquire)) return;
    s_sess.tick_cb = on_tick;
    s_sess.tick_ctx = ctx;
    s_sess.has_tick_cb.store(on_tick != nullptr, std::memory_order_release);
    s_sess.tick_interval_ms.store((interval_ms >= 250) ? interval_ms : 250, std::memory_order_relaxed);
    s_sess.last_tick_at = std::chrono::steady_clock::now();
}

void close_read_stream_locked() {
    if (s_sess.read_fp) {
        std::fclose(s_sess.read_fp);
        s_sess.read_fp = nullptr;
    }
    s_sess.read_path.clear();
    s_sess.read_off = 0;
}

int p_read_sd_file(void* host, const char* rel_sd_path, int offset, char* buf, int max_len) {
    (void)host;
    if (!buf || max_len <= 1 || offset < 0) return -1;
    std::string rel;
    if (!is_safe_rel_path(rel_sd_path, rel)) return -1;
    std::lock_guard<std::mutex> lk(s_sess.mu);
    std::string full;
    if (rel.rfind("apps/", 0) == 0 || rel.rfind("plugin_data/", 0) == 0 || rel == "prayer_bd.csv") {
        if (s_sess.sd_root.empty()) return -1;
        full = s_sess.sd_root + "/" + rel;
    } else {
        if (s_sess.plugin_dir.empty()) return -1;
        full = s_sess.plugin_dir + "/" + rel;
    }
    if (!s_sess.read_fp || s_sess.read_path != full || s_sess.read_off != offset) {
        close_read_stream_locked();
        s_sess.read_fp = std::fopen(full.c_str(), "rb");
        if (!s_sess.read_fp) return -1;
        if (offset > 0 && std::fseek(s_sess.read_fp, static_cast<long>(offset), SEEK_SET) != 0) {
            close_read_stream_locked();
            return -1;
        }
        s_sess.read_path = std::move(full);
        s_sess.read_off = offset;
    }
    const size_t want = static_cast<size_t>(std::min(max_len - 1, 8192));
    const size_t got = std::fread(buf, 1, want, s_sess.read_fp);
    const bool err = (std::ferror(s_sess.read_fp) != 0);
    s_sess.read_off += static_cast<int>(got);
    if (err || got < want) {
        close_read_stream_locked();
    }
    if (err) return -1;
    buf[got] = '\0';
    return static_cast<int>(got);
}

int p_download_sd_file(void* host, const char* url, const char* rel_sd_path) {
    (void)host;
    if (!url && !rel_sd_path) {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        if (s_sess.dl_busy.load(std::memory_order_acquire)) return 0;
        const int res = s_sess.dl_result.load(std::memory_order_acquire);
        if (res != -4) s_sess.dl_result.store(-4, std::memory_order_release);
        return res;
    }
    if (!url || !*url) return -1;
    std::string rel;
    if (!is_safe_rel_path(rel_sd_path, rel)) return -1;
    // Restrict downloads to data/*.csv or data/*.json so plugins cannot overwrite binaries or manifests.
    if (rel.rfind("data/", 0) != 0) return -1;
    const bool is_csv = (rel.size() > 4 && rel.compare(rel.size() - 4, 4, ".csv") == 0);
    const bool is_json = (rel.size() > 5 && rel.compare(rel.size() - 5, 5, ".json") == 0);
    if (!is_csv && !is_json) return -1;

    const std::string u(url);
    if (!is_allowed_plugin_download_url(u)) return -1;

    Hal* h = nullptr;
    std::string pdir;
    uint32_t gen = 0;
    std::thread old_worker;
    {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        close_read_stream_locked();
        if (s_sess.dl_busy.load(std::memory_order_acquire)) return 0;
        if (s_sess.dl_worker.joinable()) old_worker = std::move(s_sess.dl_worker);
        h = s_sess.hal;
        pdir = s_sess.plugin_dir;
        gen = s_sess.session_gen.load(std::memory_order_acquire);
        if (!h || pdir.empty()) {
            // Join any finished previous worker outside lock below.
        } else if (h->wifi_enabled()) {
            s_sess.dl_busy.store(true, std::memory_order_release);
            s_sess.dl_result.store(0, std::memory_order_release);
        }
    }
    if (old_worker.joinable()) old_worker.join();
    if (!h || pdir.empty()) return -1;
    if (!h->wifi_enabled()) {
        s_sess.dl_busy.store(false, std::memory_order_release);
        return -2;
    }

    const std::string dst = pdir + "/" + rel;
    {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        s_sess.dl_worker = std::thread([h, u, dst, is_csv, gen]() {
            int rc = -1;
            if (h->wifi_enabled()) {
                const HttpResponse resp = h->http_request(
                    "GET", u, {"Accept: text/csv,application/json,*/*"}, "");
                if (s_sess.loaded.load(std::memory_order_acquire) &&
                    s_sess.session_gen.load(std::memory_order_acquire) == gen) {
                    if (resp.status_code == 200 && !resp.body.empty() &&
                        resp.body.size() <= 1048576u &&
                        (!is_csv || is_valid_downloaded_csv(resp.body))) {
                        std::error_code ec;
                        const fs::path parent = fs::path(dst).parent_path();
                        if (!parent.empty()) fs::create_directories(parent, ec);
                        if (!ec) {
                            const std::string tmp = dst + ".tmp";
                            if (write_file_str(tmp, resp.body) && atomic_replace_file(tmp, dst)) {
                                rc = static_cast<int>(resp.body.size());
                            } else {
                                std::remove(tmp.c_str());
                            }
                        }
                    }
                }
            } else {
                rc = -2;
            }
            std::lock_guard<std::mutex> lk(s_sess.mu);
            if (s_sess.session_gen.load(std::memory_order_acquire) == gen) {
                s_sess.dl_result.store(rc, std::memory_order_release);
            }
            s_sess.dl_busy.store(false, std::memory_order_release);
#ifdef AVOCADO_TARGET_ESP32S31
            LvAdapterEpdiy_WakeTick();
#endif
        });
    }
    return 0;
}

int p_get_clock_24h(void* host) {
    (void)host;
    std::lock_guard<std::mutex> lk(s_sess.mu);
    return s_sess.clock_24h ? 1 : 0;
}

void p_prompt_text(void* host, const char* title, const char* placeholder,
                   const char* initial, int max_len,
                   void (*on_done)(void* ctx, const char* text), void* ctx) {
    (void)host;
    std::function<void(Hal::PluginTextPrompt)> handler;
    uint32_t gen = 0;
    {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        if (!s_sess.loaded.load(std::memory_order_acquire)) return;
        handler = s_sess.prompt_handler;
        gen = s_sess.session_gen.load(std::memory_order_acquire);
    }
    if (!handler) return;
    Hal::PluginTextPrompt req;
    req.title = title ? title : "Input";
    req.placeholder = placeholder ? placeholder : "";
    req.initial = initial ? initial : "";
    req.max_len = (max_len > 0 && max_len <= 128) ? max_len : 64;
    req.on_submit = [gen, on_done, ctx](const std::string& val) {
        if (!s_sess.loaded.load(std::memory_order_acquire) ||
            s_sess.session_gen.load(std::memory_order_acquire) != gen) {
            return;
        }
        if (on_done) on_done(ctx, val.c_str());
    };
    handler(std::move(req));
}

void cleanup_locked(bool clear_prompt) {
    s_sess.loaded.store(false, std::memory_order_release);
    s_sess.session_gen.fetch_add(1, std::memory_order_acq_rel);
    s_sess.tick_cb = nullptr;
    s_sess.tick_ctx = nullptr;
    s_sess.has_tick_cb.store(false, std::memory_order_release);
    s_sess.tick_interval_ms.store(60000, std::memory_order_relaxed);
    s_sess.dl_result.store(-4, std::memory_order_release);
    close_read_stream_locked();
    s_sess.hal = nullptr;
    std::string().swap(s_sess.plugin_dir);
    std::string().swap(s_sess.sd_root);
    std::string().swap(s_sess.data_path);
    s_sess.api = {};
    if (clear_prompt) s_sess.prompt_handler = nullptr;
    if (s_sess.container) {
        lv_obj_t* c = s_sess.container;
        s_sess.container = nullptr;
        lv_obj_clean(c);
    }
}

}  // namespace

PluginLvglHost& PluginLvglHost::instance() {
    static PluginLvglHost inst;
    return inst;
}

PluginLvglHost::~PluginLvglHost() {
    wait_downloads();
}

void PluginLvglHost::wait_downloads() {
    std::thread w;
    {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        cleanup_locked(true);
        if (s_sess.dl_worker.joinable()) w = std::move(s_sess.dl_worker);
    }
    if (w.joinable()) w.join();
}

void PluginLvglHost::set_fonts(const void* xs, const void* sm, const void* md, const void* lg,
                               const void* icon_sm, const void* xl, const void* icon_lg,
                               bool clock_24h) {
    std::lock_guard<std::mutex> lk(s_sess.mu);
    s_sess.fonts[0] = static_cast<const lv_font_t*>(xs);
    s_sess.fonts[1] = static_cast<const lv_font_t*>(sm);
    s_sess.fonts[2] = static_cast<const lv_font_t*>(md);
    s_sess.fonts[3] = static_cast<const lv_font_t*>(lg);
    s_sess.fonts[4] = static_cast<const lv_font_t*>(icon_sm);
    s_sess.fonts[5] = static_cast<const lv_font_t*>(xl);
    s_sess.fonts[6] = static_cast<const lv_font_t*>(icon_lg);
    s_sess.clock_24h = clock_24h;
}

void PluginLvglHost::set_prompt_handler(std::function<void(Hal::PluginTextPrompt)> fn) {
    std::lock_guard<std::mutex> lk(s_sess.mu);
    s_sess.prompt_handler = std::move(fn);
}

bool PluginLvglHost::prepare_session(Hal* hal, const std::string& plugin_entry_path, void* lv_root,
                                     int w, int h, avocado_plugin_api_t** out_api) {
    if (!hal || !lv_root || !out_api) return false;
    std::lock_guard<std::mutex> lk(s_sess.mu);
    cleanup_locked(false);
    s_sess.exit_requested.store(false, std::memory_order_relaxed);
    s_sess.hal = hal;

    auto* cont = static_cast<lv_obj_t*>(lv_root);
    s_sess.container = cont;
    lv_obj_add_event_cb(cont, [](lv_event_t* e) {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        if (s_sess.container == static_cast<lv_obj_t*>(lv_event_get_target(e))) {
            s_sess.loaded.store(false, std::memory_order_release);
            s_sess.session_gen.fetch_add(1, std::memory_order_acq_rel);
            s_sess.tick_cb = nullptr;
            s_sess.tick_ctx = nullptr;
            s_sess.container = nullptr;
        }
    }, LV_EVENT_DELETE, nullptr);

    const size_t slash = plugin_entry_path.rfind('/');
    s_sess.plugin_dir = (slash != std::string::npos) ? plugin_entry_path.substr(0, slash) : "";
    s_sess.data_path = s_sess.plugin_dir.empty() ? "" : (s_sess.plugin_dir + "/data.tsv");
    const size_t apps_pos = plugin_entry_path.rfind("/apps/");
    s_sess.sd_root = (apps_pos != std::string::npos) ? plugin_entry_path.substr(0, apps_pos) : "";

    s_sess.loaded.store(true, std::memory_order_release);
    s_sess.api = {};
    s_sess.api.abi_version = AVOCADO_PLUGIN_ABI_VERSION;
    s_sess.api.width = w;
    s_sess.api.height = h;
    s_sess.api.root = lv_root;
    s_sess.api.host = this;
    s_sess.api.label = p_label;
    s_sess.api.button = p_button;
    s_sess.api.set_text = p_set_text;
    s_sess.api.set_align = p_set_align;
    s_sess.api.set_font_size = p_set_font_size;
    s_sess.api.set_border = p_set_border;
    s_sess.api.exit_app = p_exit_app;
    s_sess.api.clear = p_clear;
    s_sess.api.load_data = p_load_data;
    s_sess.api.save_data = p_save_data;
    s_sess.api.get_date = p_get_date;
    s_sess.api.prompt_text = p_prompt_text;
    s_sess.api.set_button_style = p_set_button_style;
    s_sess.api.ext_magic = AVOCADO_PLUGIN_EXT_MAGIC;
    s_sess.api.get_time = p_get_time;
    s_sess.api.set_tick_cb = p_set_tick_cb;
    s_sess.api.read_sd_file = p_read_sd_file;
    s_sess.api.download_sd_file = p_download_sd_file;
    s_sess.api.get_clock_24h = p_get_clock_24h;
    s_sess.api.ext3_magic = AVOCADO_PLUGIN_EXT3_MAGIC;
    *out_api = &s_sess.api;
    return true;
}

void PluginLvglHost::mark_failed() {
    cleanup_session(false);
}

void PluginLvglHost::cleanup_session(bool clear_prompt) {
    std::thread finished;
    {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        cleanup_locked(clear_prompt);
        if (!s_sess.dl_busy.load(std::memory_order_acquire) && s_sess.dl_worker.joinable()) {
            finished = std::move(s_sess.dl_worker);
        }
    }
    if (finished.joinable()) finished.join();
}

bool PluginLvglHost::is_plugin_open(const std::string& id) const {
    if (id.empty()) return false;
    std::lock_guard<std::mutex> lk(s_sess.mu);
    if (!s_sess.loaded.load(std::memory_order_acquire) || s_sess.plugin_dir.empty()) return false;
    const std::string suffix = "/" + id;
    return s_sess.plugin_dir == id ||
           (s_sess.plugin_dir.size() >= suffix.size() &&
            s_sess.plugin_dir.compare(s_sess.plugin_dir.size() - suffix.size(), suffix.size(), suffix) == 0);
}

void PluginLvglHost::dispatch_tick() {
    void (*cb)(void*) = nullptr;
    void* ctx = nullptr;
    Hal* hal = nullptr;
    uint32_t gen = 0;
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        if (!s_sess.loaded.load(std::memory_order_acquire) || !s_sess.tick_cb || !s_sess.hal) return;
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - s_sess.last_tick_at).count();
        if (elapsed < s_sess.tick_interval_ms.load(std::memory_order_relaxed) &&
            s_sess.dl_result.load(std::memory_order_acquire) == -4) return;
        s_sess.last_tick_at = now;
        cb = s_sess.tick_cb;
        ctx = s_sess.tick_ctx;
        hal = s_sess.hal;
        gen = s_sess.session_gen.load(std::memory_order_acquire);
    }
    if (hal->epd_busy()) return;
    if (!s_sess.loaded.load(std::memory_order_acquire) ||
        s_sess.session_gen.load(std::memory_order_acquire) != gen) {
        return;
    }
    cb(ctx);
}

void PluginLvglHost::dispatch_minute_tick() {
    void (*cb)(void*) = nullptr;
    void* ctx = nullptr;
    Hal* hal = nullptr;
    uint32_t gen = 0;
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lk(s_sess.mu);
        if (!s_sess.loaded.load(std::memory_order_acquire) || !s_sess.tick_cb || !s_sess.hal) return;
        if (s_sess.tick_interval_ms.load(std::memory_order_relaxed) < 30000) return;
        s_sess.last_tick_at = now;
        cb = s_sess.tick_cb;
        ctx = s_sess.tick_ctx;
        hal = s_sess.hal;
        gen = s_sess.session_gen.load(std::memory_order_acquire);
    }
    if (hal->epd_busy()) return;
    if (!s_sess.loaded.load(std::memory_order_acquire) ||
        s_sess.session_gen.load(std::memory_order_acquire) != gen) {
        return;
    }
    cb(ctx);
}

uint32_t PluginLvglHost::next_tick_wait_ms() const {
    if (s_sess.dl_result.load(std::memory_order_acquire) != -4) return 250u;
    if (s_sess.dl_busy.load(std::memory_order_acquire)) return 1000u;
    if (!s_sess.loaded.load(std::memory_order_acquire) ||
        !s_sess.has_tick_cb.load(std::memory_order_acquire)) return 60000u;
    const int iv = s_sess.tick_interval_ms.load(std::memory_order_relaxed);
    return (iv < 60000) ? static_cast<uint32_t>(std::max(250, iv)) : 60000u;
}

bool PluginLvglHost::is_download_active() const {
    return s_sess.dl_busy.load(std::memory_order_acquire);
}

void PluginLvglHost::request_exit() {
    s_sess.exit_requested.store(true, std::memory_order_release);
}

bool PluginLvglHost::consume_exit_request() {
    return s_sess.exit_requested.exchange(false, std::memory_order_acq_rel);
}

}  // namespace avocado

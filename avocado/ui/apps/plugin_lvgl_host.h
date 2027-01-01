#pragma once

#include "avocado/hal/avocado_hal.h"
#include "avocado/hal/avocado_plugin_api.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

struct _lv_obj_t;

namespace avocado {

// Shared LVGL runtime host for RISC-V ELF plugins (ESP32) and native C plugins (Simulator).
class PluginLvglHost {
public:
    static PluginLvglHost& instance();
    ~PluginLvglHost();

    void set_fonts(const void* xs, const void* sm, const void* md, const void* lg,
                   const void* icon_sm, const void* xl, const void* icon_lg, bool clock_24h);
    void set_prompt_handler(std::function<void(Hal::PluginTextPrompt)> fn);

    // Prepare LVGL root container & API struct before executing plugin app_main().
    bool prepare_session(Hal* hal, const std::string& plugin_entry_path, void* lv_root,
                         int w, int h, avocado_plugin_api_t** out_api);
    void mark_failed();
    void cleanup_session(bool clear_prompt = false);
    void wait_downloads();
    bool is_plugin_open(const std::string& id) const;

    // Invoke registered periodic/minute callback on main UI thread when !epd_busy().
    void dispatch_tick();
    void dispatch_minute_tick();
    uint32_t next_tick_wait_ms() const;
    bool is_download_active() const;

    void request_exit();
    bool consume_exit_request();
};

}  // namespace avocado

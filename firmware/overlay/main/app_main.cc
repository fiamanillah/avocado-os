/**
 * @file app_main.cc
 * @brief Avocado OS entry point for Metalio E-Ink 4 Plus (ESP32-S31 / 470-global).
 *        Runs on a single unified UI thread (32 KB lv_epdiy_tick) with direct
 *        Avocado ownership of touch, top-edge QuickBar swipe, bezel keys, and buttons.
 */
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

#include <esp_event.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <lvgl.h>
#include <nvs_flash.h>
#include <zlib.h>

#include "avocado/core/avocado_paths.h"
#include "avocado/ui/avocado_app.h"
#include "avocado_esp_hal.h"
#include "boards/common/bluetooth/ble_page_turner.h"
#include "boards/common/board/board.h"
#include "boards/common/input/input.h"
#include "boards/common/power/power_hw.h"
#include "boards/common/storage/sdmmc/sdmmc_storage.h"
#include "boards/common/storage/usb_virtual_disk.h"
#include "config.h"
#include "sysmgmt/power/policy/power_policy.h"
#include "sysmgmt/power/power_lifecycle.h"
#include "ui/application_ui.h"
#include "ui/common/drawing/adapter/epdiy/lv_adapter_epdiy.h"

extern const uint8_t avocado_icons_gz_start[] asm("_binary_avocado_icons_ttf_gz_start");
extern const uint8_t avocado_icons_gz_end[] asm("_binary_avocado_icons_ttf_gz_end");
extern "C" bool InputTakeScreenshotCombo(void);

extern void LvAdapterEpdiy_WakeTick();
extern void AvocadoFlushFactoryVcomCache();

namespace {

constexpr const char* kTag = "AvocadoMain";

struct PendingKeyEvent {
    avocado::HardwareKey key;
    avocado::KeyPressType press;
};

QueueHandle_t g_key_queue = nullptr;
std::atomic<bool> g_boot_ready{false};
std::atomic<bool> g_top_swipe_pending{false};
std::atomic<bool> g_ble_pager_inited{false};
std::atomic<bool> g_ble_pager_active{false};
avocado::AvocadoApp* g_app = nullptr;

void post_key(avocado::HardwareKey key, avocado::KeyPressType press) {
    if (!g_key_queue) return;
    PendingKeyEvent ev{key, press};
    xQueueSend(g_key_queue, &ev, 0);
    LvAdapterEpdiy_WakeTick();
}

void on_ble_pager_cmd(BlePageTurnerAction action, BlePageTurnerKeyPhase phase) {
    if (phase != BlePageTurnerKeyPhase::kClick) return;
    PowerPolicy::GetInstance().NotifyUserActivity();
    if (action == BlePageTurnerAction::kPrevious) {
        post_key(avocado::HardwareKey::BlePrev, avocado::KeyPressType::Short);
    } else if (action == BlePageTurnerAction::kNext) {
        post_key(avocado::HardwareKey::BleNext, avocado::KeyPressType::Short);
    } else if (action == BlePageTurnerAction::kStandby) {
        post_key(avocado::HardwareKey::Power, avocado::KeyPressType::Short);
    }
}

void write_gz_asset_if_missing(const char* path, const uint8_t* start, const uint8_t* end) {
    if (!SdmmcStorage_Ok() || !path || !start || end <= start) return;
    const size_t gz_len = static_cast<size_t>(end - start);
    uint64_t expected_size = 0;
    if (gz_len >= 18) {
        expected_size = static_cast<uint64_t>(start[gz_len - 4]) |
                        (static_cast<uint64_t>(start[gz_len - 3]) << 8) |
                        (static_cast<uint64_t>(start[gz_len - 2]) << 16) |
                        (static_cast<uint64_t>(start[gz_len - 1]) << 24);
    }
    std::error_code ec;
    const uint64_t existing_size = std::filesystem::exists(path, ec)
                                       ? std::filesystem::file_size(path, ec)
                                       : 0;
    if (existing_size > 1024 && (expected_size <= 1024 || existing_size == expected_size)) {
        return;
    }
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    std::string tmp = std::string(path) + ".tmp";
    FILE* fp = std::fopen(tmp.c_str(), "wb");
    if (!fp) return;

    z_stream zs{};
    zs.next_in = const_cast<Bytef*>(start);
    zs.avail_in = static_cast<uInt>(end - start);
    if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) {
        std::fclose(fp);
        std::filesystem::remove(tmp, ec);
        return;
    }
    std::vector<uint8_t> out_buf(4096);
    int ret = Z_OK;
    size_t total_written = 0;
    while (ret == Z_OK) {
        zs.next_out = out_buf.data();
        zs.avail_out = static_cast<uInt>(out_buf.size());
        ret = inflate(&zs, Z_NO_FLUSH);
        size_t have = out_buf.size() - zs.avail_out;
        if (have > 0) {
            if (std::fwrite(out_buf.data(), 1, have, fp) != have) {
                ret = Z_ERRNO;
                break;
            }
            total_written += have;
        }
    }
    inflateEnd(&zs);
    std::fflush(fp);
    std::fclose(fp);
    if (ret == Z_STREAM_END && total_written > 0 && avocado::atomic_replace_file(tmp, path)) {
        ESP_LOGI(kTag, "Installed system asset %s (%u bytes)", path, static_cast<unsigned>(total_written));
    } else {
        std::filesystem::remove(tmp, ec);
        ESP_LOGW(kTag, "Failed to unpack system asset %s (zlib=%d)", path, ret);
    }
}

void materialize_system_assets() {
    // Only icons (~40 KB) live in flash; user provides custom Bangla/English/Arabic fonts on /sdcard/fonts/
    write_gz_asset_if_missing("/sdcard/metalio/e-ink/system/avocado_icons.ttf",
                              avocado_icons_gz_start, avocado_icons_gz_end);
}

void poll_hardware_buttons(avocado::AvocadoApp& app) {
    if (InputTakeScreenshotCombo()) {
        PowerPolicy::GetInstance().NotifyUserActivity();
        app.on_key(avocado::HardwareKey::ScreenshotCombo, avocado::KeyPressType::Short);
    }
    if (InputTakeShutdownRequest()) {
        PowerPolicy::GetInstance().NotifyUserActivity();
        app.on_key(avocado::HardwareKey::Power, avocado::KeyPressType::Long);
    }
    if (InputTakePowerClick()) {
        PowerPolicy::GetInstance().NotifyUserActivity();
        app.on_key(avocado::HardwareKey::Power, avocado::KeyPressType::Short);
    }
    InputEvent ev{};
    while (InputTakeEvent(&ev)) {
        avocado::HardwareKey hk = avocado::HardwareKey::Count;
        switch (ev.key) {
            case InputKeyPower: hk = avocado::HardwareKey::Power; break;
            case InputKeyBoot: hk = avocado::HardwareKey::Boot; break;
            case InputKeyVolumeUp: hk = avocado::HardwareKey::VolumeUp; break;
            case InputKeyVolumeDown: hk = avocado::HardwareKey::VolumeDown; break;
            default: break;
        }
        if (hk == avocado::HardwareKey::Count) continue;
        PowerPolicy::GetInstance().NotifyUserActivity();
        if (ev.action == InputClick) {
            app.on_key(hk, avocado::KeyPressType::Short);
        } else if (ev.action == InputDoubleClick) {
            app.on_key(hk, avocado::KeyPressType::Double);
        } else if (ev.action == InputLongPress) {
            app.on_key(hk, avocado::KeyPressType::Long);
        }
    }
    PendingKeyEvent kev{};
    while (g_key_queue && xQueueReceive(g_key_queue, &kev, 0) == pdTRUE) {
        PowerPolicy::GetInstance().NotifyUserActivity();
        app.on_key(kev.key, kev.press);
    }
}

}  // namespace

// Direct hook from lv_adapter_epdiy_touch.cc for top-edge swipe-down gesture
void AvocadoOnTopSwipeDown() {
    g_top_swipe_pending.store(true, std::memory_order_release);
    LvAdapterEpdiy_WakeTick();
}

// Adaptive tick delay (called on DisplayTickTask itself, zero race)
uint32_t AvocadoSuggestedIdleMs() {
    if (!g_app) return 10u;
    return g_app->suggested_idle_ms();
}

// Direct hook from lv_adapter_epdiy_touch.cc for off-screen capacitive bezel keys (0=Prev, 1=Home, 2=Next)
void AvocadoPostBezelKey(int idx, bool long_press) {
    avocado::HardwareKey hk = avocado::HardwareKey::Count;
    if (idx == 0) hk = avocado::HardwareKey::BezelPrev;
    else if (idx == 1) hk = avocado::HardwareKey::BezelHome;
    else if (idx == 2) hk = avocado::HardwareKey::BezelNext;
    if (hk == avocado::HardwareKey::Count) return;
    post_key(hk, long_press ? avocado::KeyPressType::Long : avocado::KeyPressType::Short);
}

void AvocadoPostBezelKeyEvent(int idx, int press_type) {
    avocado::HardwareKey hk = avocado::HardwareKey::Count;
    if (idx == 0) hk = avocado::HardwareKey::BezelPrev;
    else if (idx == 1) hk = avocado::HardwareKey::BezelHome;
    else if (idx == 2) hk = avocado::HardwareKey::BezelNext;
    if (hk == avocado::HardwareKey::Count) return;
    post_key(hk, static_cast<avocado::KeyPressType>(press_type));
}

extern "C" bool AvocadoKeyHasDoubleBinding(int input_key) {
    if (!g_app) return false;
    avocado::HardwareKey hk = avocado::HardwareKey::Count;
    if (input_key == 0) hk = avocado::HardwareKey::Boot;
    else if (input_key == 2) hk = avocado::HardwareKey::VolumeUp;
    else if (input_key == 3) hk = avocado::HardwareKey::VolumeDown;
    else return false;
    return g_app->key_has_double_binding(static_cast<int>(hk));
}

extern "C" bool AvocadoKeyCanFireOnPressDown(int input_key) {
    // Only single-action Boot skips release wait; Vol+/Vol- keep release dispatch so Vol++Vol- chord never turns pages.
    if (!g_app || input_key != 0) return false;
    constexpr int kBootIdx = static_cast<int>(avocado::HardwareKey::Boot);
    return !g_app->key_has_long_binding(kBootIdx) && !g_app->key_has_double_binding(kBootIdx);
}

extern "C" bool AvocadoBezelHasDoubleBinding(int idx) {
    if (!g_app || idx < 0 || idx > 2) return false;
    return g_app->key_has_double_binding(static_cast<int>(avocado::HardwareKey::BezelPrev) + idx);
}

extern "C" bool AvocadoBezelHasHoldBinding(int idx) {
    if (!g_app || idx < 0 || idx > 2) return false;
    const int hk_idx = static_cast<int>(avocado::HardwareKey::BezelPrev) + idx;
    return g_app->key_has_long_binding(hk_idx) || g_app->bezel_has_peek_binding(idx);
}

void AvocadoFlushPendingHaptic() {
    if (g_app) g_app->flush_pending_haptic();
}

// On-demand NimBLE page turner init (never runs at boot; called only when user enables BLE pager)
void AvocadoEnsureBlePagerInit() {
    if (!g_ble_pager_inited.exchange(true, std::memory_order_acq_rel)) {
        BlePageTurnerInit(on_ble_pager_cmd);
    }
}

bool AvocadoIsBlePagerInited() {
    return g_ble_pager_inited.load(std::memory_order_acquire);
}

void AvocadoSetBlePagerActive(bool active) {
    g_ble_pager_active.store(active, std::memory_order_release);
}

bool AvocadoIsBlePagerActive() {
    return g_ble_pager_inited.load(std::memory_order_acquire) &&
           g_ble_pager_active.load(std::memory_order_acquire);
}

bool AvocadoTriggerBleScan() {
    AvocadoEnsureBlePagerInit();
    AvocadoSetBlePagerActive(true);
    return BlePageTurnerScan(on_ble_pager_cmd, false);
}

// Runs inside LvAdapterEpdiy::Tick() on the 32 KB internal-DRAM lv_epdiy_tick task with LVGL lock held.
void AvocadoOnDisplayTick() {
    if (!g_boot_ready.load(std::memory_order_acquire)) {
        return;
    }

    static bool s_inited = false;
    static avocado::EspHal* s_hal = nullptr;
    static avocado::AvocadoApp* s_app = nullptr;

    if (!s_inited) {
        s_inited = true;
        ESP_LOGI(kTag, "Starting Avocado OS UI on unified lv_epdiy_tick (Core %d)", xPortGetCoreID());
        materialize_system_assets();

        if (lv_obj_t* scr = lv_screen_active()) {
            lv_obj_clean(scr);
        }
        s_hal = new avocado::EspHal();
        s_app = new avocado::AvocadoApp(*s_hal);
        g_app = s_app;
        s_app->init();
        if (auto* epd = LvAdapterEpdiy::Instance()) {
            epd->RequestFullOnNextCommit();
        }
        // Runs on internal-DRAM stack so SPI-flash / MMU cache freeze is 100% safe.
        esp_ota_mark_app_valid_cancel_rollback();
        ESP_LOGI(kTag, "Avocado OS ready (OTA image marked valid)");
        return;
    }

    AvocadoFlushFactoryVcomCache();
    if (AvocadoIsBlePagerActive()) {
        BlePageTurnerPoll();
    }
    if (g_top_swipe_pending.exchange(false, std::memory_order_acq_rel)) {
        s_app->on_top_swipe_down();
    }
    poll_hardware_buttons(*s_app);
    const uint32_t now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
    s_app->tick(now_ms);
}

extern "C" void app_main(void) {
    esp_log_level_set("pm", ESP_LOG_WARN);
    PowerLifecycleInit();
    power_hw_boot_prepare();

    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    g_key_queue = xQueueCreate(16, sizeof(PendingKeyEvent));

    // Must register DisplayUi / navigation hooks BEFORE Board::GetInstance() creates LvAdapterEpdiy.
    UiInitializeApplications();

    ESP_LOGI(kTag, "Bringing up Metalio E-Ink 4 Plus board (ESP32-S31)...");
    Board& board = Board::GetInstance();
    (void)board;
    UsbVirtualDisk::GetInstance().Init();

    // Release AvocadoOnDisplayTick() on the unified lv_epdiy_tick task; app_main exits cleanly.
    g_boot_ready.store(true, std::memory_order_release);
}

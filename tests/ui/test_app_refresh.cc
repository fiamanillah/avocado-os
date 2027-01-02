#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "lvgl.h"
#include "avocado/core/avocado_config.h"
#include "avocado/core/avocado_util.h"
#include "avocado/ui/avocado_app.h"
#include "avocado/ui/theme/avocado_icons.h"
#include "tests/test_common.h"

namespace {

class CountingHal final : public avocado::test::StubHal {
public:
    explicit CountingHal(std::string root) : sd_root_(std::move(root)) {}

    std::string sd_root() const override { return sd_root_; }
    avocado::RtcDateTime get_time() const override {
        return use_custom_time ? custom_time : avocado::test::StubHal::get_time();
    }
    bool use_custom_time = false;
    avocado::RtcDateTime custom_time{};

    void request_full_refresh() override { ++full_refresh_calls; }
    void request_clean_full_refresh() override {
        ++full_refresh_calls;
        ++clean_full_refresh_calls;
    }

    void request_screen_change(bool full_gc, int direction, bool effect, bool clean_clear = false) override {
        ++screen_change_calls;
        last_screen_full_gc = full_gc;
        last_screen_dir = direction;
        last_screen_wave = effect;
        last_screen_clean_clear = clean_clear;
    }

    void request_ui_page_turn(int direction, bool effect) override {
        ++ui_page_turn_calls;
        last_ui_turn_dir = direction;
        last_ui_turn_wave = effect;
    }

    void request_page_turn(int direction, bool wipe_effect) override {
        ++page_turn_calls;
        last_page_turn_dir = direction;
        last_page_turn_wipe = wipe_effect;
    }

    void set_full_refresh_interval(uint8_t n) override {
        ++set_interval_calls;
        last_full_refresh_interval = n;
    }

    void set_reader_aa_mode(bool on) override {
        ++set_reader_aa_calls;
        last_reader_aa = on;
    }

    avocado::BatteryState get_battery() const override {
        ++battery_poll_calls;
        return bat_state;
    }

    void trigger_haptic(uint16_t ms) override {
        haptic_ms.push_back(ms);
    }

    void set_face_down_sleep(bool on) override { face_down_enabled = on; }
    bool poll_face_down() override { return face_down_enabled && sim_face_down; }
    bool epd_busy() const override { return sim_epd_busy; }
    void set_touch_locked(bool locked) override { sim_touch_locked = locked; }
    bool touch_locked() const override { return sim_touch_locked; }

    bool set_usb_msc_enabled(bool on) override {
        ++usb_msc_calls;
        usb_state = on ? avocado::UsbMscState::ConnectedHost : avocado::UsbMscState::Off;
        return true;
    }
    avocado::UsbMscState usb_msc_state() const override { return usb_state; }
    void set_cpu_work_boost(bool active) override {
        if (active) {
            ++cpu_boost_depth;
            ++cpu_boost_activations;
        } else if (cpu_boost_depth > 0) {
            --cpu_boost_depth;
        }
    }

    void reset_counters() {
        full_refresh_calls = 0;
        screen_change_calls = 0;
        ui_page_turn_calls = 0;
        page_turn_calls = 0;
        last_screen_dir = 0;
        last_ui_turn_dir = 0;
        last_page_turn_dir = 0;
        haptic_ms.clear();
        clean_full_refresh_calls = 0;
        last_screen_clean_clear = false;
    }

    int cpu_boost_depth = 0;
    int cpu_boost_activations = 0;
    int full_refresh_calls = 0;
    int clean_full_refresh_calls = 0;
    int screen_change_calls = 0;
    bool last_screen_full_gc = false;
    int last_screen_dir = 0;
    bool last_screen_wave = false;
    bool last_screen_clean_clear = false;
    int ui_page_turn_calls = 0;
    int last_ui_turn_dir = 0;
    bool last_ui_turn_wave = false;
    int page_turn_calls = 0;
    int last_page_turn_dir = 0;
    bool last_page_turn_wipe = false;
    int set_interval_calls = 0;
    uint8_t last_full_refresh_interval = 255;
    int set_reader_aa_calls = 0;
    bool last_reader_aa = true;
    mutable int battery_poll_calls = 0;
    avocado::BatteryState bat_state{};
    std::vector<uint16_t> haptic_ms;
    bool face_down_enabled = false;
    bool sim_face_down = false;
    bool park_sd_for_sleep() override {
        ++sd_park_calls;
        return !sim_fail_sd_park;
    }
    bool sim_fail_sd_park = false;
    int sd_park_calls = 0;
    bool sim_epd_busy = false;
    bool sim_touch_locked = false;
    void set_wifi_enabled(bool on) override {
        ++wifi_toggle_calls;
        if (!on) ++wifi_off_calls;
        sim_wifi_on = on;
        if (!on) sim_wifi_connected = false;
    }
    bool wifi_enabled() const override { return sim_wifi_on || sim_ap_on; }
    bool set_wifi_hotspot(bool on, const std::string& = "Avocado-EInk4") override {
        sim_ap_on = on;
        return on;
    }
    bool wifi_hotspot_active() const override { return sim_ap_on; }
    std::string wifi_ssid() const override {
        return sim_ap_on ? "Avocado-EInk4" : (sim_wifi_on && sim_wifi_connected ? sim_wifi_ssid : "");
    }
    std::string local_ip() const override {
        return (sim_wifi_on && sim_wifi_connected) ? "127.0.0.1" : "";
    }
    std::vector<std::string> saved_wifi_ssids() const override { return sim_saved_ssids; }
    std::vector<avocado::WifiNetwork> scan_wifi() override {
        ++scan_calls;
        if (!sim_scan_results.empty()) return sim_scan_results;
        return avocado::test::StubHal::scan_wifi();
    }
    bool connect_saved_wifi(const std::string& ssid) override {
        ++saved_connect_calls;
        last_saved_connect_ssid = ssid;
        if (sim_fail_saved_connect) {
            sim_wifi_connected = false;
            return false;
        }
        for (const auto& s : sim_saved_ssids) {
            if (s == ssid) {
                sim_wifi_on = true;
                sim_wifi_connected = true;
                sim_wifi_ssid = ssid;
                return true;
            }
        }
        return false;
    }
    bool forget_wifi(const std::string& ssid) override {
        sim_saved_ssids.erase(
            std::remove(sim_saved_ssids.begin(), sim_saved_ssids.end(), ssid),
            sim_saved_ssids.end());
        if (sim_wifi_ssid == ssid) {
            sim_wifi_ssid.clear();
            sim_wifi_connected = false;
        }
        return true;
    }
    avocado::HttpResponse http_request(const std::string& method, const std::string& url,
                                       const std::vector<std::string>& headers,
                                       const std::string& body) override {
        if (sim_http_req) return sim_http_req(method, url, headers, body);
        return avocado::test::StubHal::http_request(method, url, headers, body);
    }
    bool http_download_file(const std::string& url, const std::vector<std::string>& headers,
                            const std::string& dest_path, std::string* err_out = nullptr,
                            avocado::TransferProgressCb progress_cb = nullptr,
                            const std::atomic<bool>* cancel_flag = nullptr) override {
        if (sim_http_dl) return sim_http_dl(url, headers, dest_path, err_out);
        return avocado::test::StubHal::http_download_file(url, headers, dest_path, err_out,
                                                          std::move(progress_cb), cancel_flag);
    }

    void set_plugin_prompt_handler(std::function<void(avocado::Hal::PluginTextPrompt)> fn) override {
        sim_prompt_handler = std::move(fn);
    }
    bool launch_plugin(const std::string&, void*, int, int, std::string* err_out = nullptr) override {
        if (!sim_launch_ok) {
            if (err_out) *err_out = sim_launch_err;
            return false;
        }
        return true;
    }
    void close_plugin() override {
        ++plugin_close_calls;
        sim_prompt_handler = nullptr;
    }

    std::function<avocado::HttpResponse(const std::string&, const std::string&,
                                        const std::vector<std::string>&, const std::string&)> sim_http_req;
    std::function<bool(const std::string&, const std::vector<std::string>&,
                       const std::string&, std::string*)> sim_http_dl;
    std::function<void(avocado::Hal::PluginTextPrompt)> sim_prompt_handler;
    bool sim_launch_ok = false;
    std::string sim_launch_err = "Plugin entry returned error";
    int plugin_close_calls = 0;

    int usb_msc_calls = 0;
    avocado::UsbMscState usb_state = avocado::UsbMscState::Off;
    bool sim_wifi_on = true;
    bool sim_wifi_connected = true;
    bool sim_fail_saved_connect = false;
    bool sim_ap_on = false;
    std::string sim_wifi_ssid = "TestWiFi";
    std::vector<std::string> sim_saved_ssids;
    int wifi_toggle_calls = 0;
    int wifi_off_calls = 0;
    int saved_connect_calls = 0;
    int scan_calls = 0;
    std::string last_saved_connect_ssid;
    std::vector<avocado::WifiNetwork> sim_scan_results;

private:
    std::string sd_root_;
};

void reset_lvgl_layers() {
    if (lv_obj_t* scr = lv_screen_active()) lv_obj_clean(scr);
    if (lv_obj_t* top = lv_layer_top()) lv_obj_clean(top);
}

std::string make_sample_txt_book(avocado::test::TempDir& tmp, const std::string& rel) {
    std::string body;
    body.reserve(220000);
    for (int i = 0; i < 1200; ++i) {
        body += "Paragraph " + std::to_string(i + 1) +
                ": The quick brown fox jumps over the lazy dog across crisp monochrome paper. "
                "Every page turn stays sharp and fast when grayscale chrome does not sneak in.\n\n";
    }
    tmp.write_file(rel, body);
    return (tmp.path() / rel).string();
}

}  // namespace

static void test_aa_defaults_and_scope_sync() {
    avocado::DeviceConfig fresh;
    TEST_CHECK(fresh.aa_scope == 1);
    TEST_CHECK(fresh.anti_aliasing == false);

    // Legacy contradictory config (aa_scope=0, anti_aliasing=false) normalizes on init to (1, false).
    avocado::test::TempDir tmp("avocado_test_aa");
    tmp.write_file("metalio/e-ink/settings/sys_config.json",
                   "{\n  \"version\": 2,\n  \"aa_scope\": 0,\n  \"anti_aliasing\": false\n}\n");

    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();
    TEST_CHECK(app.config().aa_scope == 1);
    TEST_CHECK(app.config().anti_aliasing == false);
    TEST_CHECK(app.ui_aa_enabled() == true);
    TEST_CHECK(app.reader_aa_enabled() == false);
    TEST_CHECK(hal.last_reader_aa == false);

    // Turning Reader AA On from Home (1) -> Everywhere (0).
    app.set_reader_aa(true);
    TEST_CHECK(app.config().aa_scope == 0);
    TEST_CHECK(app.config().anti_aliasing == true);
    TEST_CHECK(app.ui_aa_enabled() == true);
    TEST_CHECK(app.reader_aa_enabled() == true);
    TEST_CHECK(hal.last_reader_aa == true);

    // Setting global scope Off (3) disables both; turning Reader AA On -> Reader-only (2).
    app.set_aa_scope(3);
    TEST_CHECK(app.config().aa_scope == 3);
    TEST_CHECK(app.config().anti_aliasing == false);
    TEST_CHECK(app.ui_aa_enabled() == false);
    TEST_CHECK(app.reader_aa_enabled() == false);
    TEST_CHECK(hal.last_reader_aa == false);

    app.set_reader_aa(true);
    TEST_CHECK(app.config().aa_scope == 2);
    TEST_CHECK(app.config().anti_aliasing == true);
    TEST_CHECK(app.ui_aa_enabled() == false);
    TEST_CHECK(app.reader_aa_enabled() == true);
    TEST_CHECK(hal.last_reader_aa == true);

    app.set_reader_aa(false);
    TEST_CHECK(app.config().aa_scope == 3);
    TEST_CHECK(app.config().anti_aliasing == false);
    TEST_CHECK(app.reader_aa_enabled() == false);
}

static void test_cached_library_open_and_nav_direction() {
    avocado::test::TempDir tmp("avocado_test_lib_nav");
    make_sample_txt_book(tmp, "books/Sample.txt");

    reset_lvgl_layers();
    {
        CountingHal hal(tmp.str());
        avocado::AvocadoApp app(hal);
        app.init();
        app.tick(100);
        app.tick(2500);  // Exit boot -> Home
        TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);

        hal.reset_counters();
        app.request_open_library();
        // Cached Library opens directly without ScreenId::Loading or double refresh, with global wave enabled by default.
        TEST_CHECK(app.current_screen() == avocado::ScreenId::Library);
        TEST_CHECK(hal.screen_change_calls == 1);
        TEST_CHECK(hal.last_screen_dir == +1);
        TEST_CHECK(hal.last_screen_wave == true);
        TEST_CHECK(hal.full_refresh_calls == 0);

        // Navigating back passes -1 direction to request_screen_change.
        hal.reset_counters();
        app.go_back();
        TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);
        TEST_CHECK(hal.screen_change_calls == 1);
        TEST_CHECK(hal.last_screen_dir == -1);
        TEST_CHECK(hal.last_screen_wave == true);
    }

    // Separate global & reader wave toggles load from config and gate HAL flags independently.
    tmp.write_file("metalio/e-ink/settings/sys_config.json",
                   "{\n  \"version\": 3,\n  \"ui_wave_anim\": false,\n  \"reader_wave_anim\": false\n}\n");
    reset_lvgl_layers();
    {
        CountingHal hal_off(tmp.str());
        avocado::AvocadoApp app_off(hal_off);
        app_off.init();
        app_off.tick(100);
        app_off.tick(2500);
        hal_off.reset_counters();
        app_off.request_open_library();
        TEST_CHECK(hal_off.screen_change_calls == 1 && !hal_off.last_screen_wave);
        TEST_CHECK(app_off.open_book_path((tmp.path() / "books/Sample.txt").string(), false));
        hal_off.reset_counters();
        app_off.on_key(avocado::HardwareKey::BezelNext, avocado::KeyPressType::Short);
        TEST_CHECK(hal_off.page_turn_calls == 1 && !hal_off.last_page_turn_wipe);
    }
}

static void test_modal_switches_and_toc_bounds() {
    avocado::test::TempDir tmp("avocado_test_modals");
    std::string book_path = make_sample_txt_book(tmp, "books/ModalBook.txt");

    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();
    app.tick(100);
    app.tick(2500);

    // Library filter sheet replacement should NOT fire full refresh; dismiss SHOULD fire exactly 1.
    app.request_open_library();
    hal.reset_counters();
    app.open_library_sheet();
    app.open_library_sheet();  // Replace sheet in place
    TEST_CHECK(hal.full_refresh_calls == 0);
    app.close_library_sheet();
    TEST_CHECK(hal.full_refresh_calls == 1);

    // Open book -> Reader modal switches must NOT fire full refresh; dismissing fires exactly 1.
    TEST_CHECK(app.open_book_path(book_path, false));
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Reader);
    hal.reset_counters();
    app.on_key(avocado::HardwareKey::BezelNext, avocado::KeyPressType::Short);
    TEST_CHECK(hal.page_turn_calls == 1 && hal.last_page_turn_wipe == true);

    hal.reset_counters();
    app.open_reader_controls();
    app.open_reader_display(0);
    app.open_reader_display(2);
    app.open_reader_status_lines();
    app.open_reader_toc();
    TEST_CHECK(hal.full_refresh_calls == 0);

    // Pressing NextPage on a 1-page TOC must be a complete no-op (no redraw / flash / turn).
    app.on_key(avocado::HardwareKey::BezelNext, avocado::KeyPressType::Short);
    TEST_CHECK(hal.full_refresh_calls == 0);
    TEST_CHECK(hal.ui_page_turn_calls == 0);

    // Dismissing TOC back to bare Reader fires exactly 1 clean full refresh.
    app.go_back();
    TEST_CHECK(hal.full_refresh_calls == 1);

    // Opening Quickbar then switching screens must NOT fire extra close_quickbar full refresh.
    hal.reset_counters();
    app.toggle_quickbar();
    TEST_CHECK(app.quickbar_open());
    app.open_settings();
    TEST_CHECK(!app.quickbar_open());
    TEST_CHECK(hal.full_refresh_calls == 0);
    TEST_CHECK(hal.screen_change_calls == 1);
}

static void test_interval_zero_and_reader_battery_poll() {
    avocado::test::TempDir tmp("avocado_test_interval");
    std::string book_path = make_sample_txt_book(tmp, "books/LongBook.txt");
    tmp.write_file("metalio/e-ink/settings/sys_config.json",
                   "{\n  \"version\": 2,\n  \"full_refresh_interval\": 0\n}\n");

    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();
    TEST_CHECK(hal.last_full_refresh_interval == 0);
    TEST_CHECK(app.open_book_path(book_path, false));
    // Finish incremental chapter pagination so 12 turns stay well below the 95% finish prompt.
    for (uint32_t t = 100; t <= 2000; t += 50) app.tick(t);

    hal.reset_counters();
    for (int i = 0; i < 12; ++i) {
        app.on_key(avocado::HardwareKey::BezelNext, avocado::KeyPressType::Short);
    }
    TEST_CHECK(hal.page_turn_calls == 12);
    TEST_CHECK(hal.full_refresh_calls == 0);

    // Verify 60s battery polling runs while reading on ScreenId::Reader.
    const int polls_before = hal.battery_poll_calls;
    hal.bat_state.percent = 71;
    app.tick(65000);
    TEST_CHECK(hal.battery_poll_calls > polls_before);
}

static void test_companion_settings_thread_safety() {
    avocado::test::TempDir tmp("avocado_test_companion_ts");
    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();

    std::atomic<bool> stop{false};
    std::atomic<int> ok_count{0};
    std::atomic<bool> bad_resp{false};

    std::thread reader([&]() {
        for (int i = 0; i < 200 && !stop.load(std::memory_order_relaxed); ++i) {
            int code = 0;
            std::string ctype, body;
            const bool handled = app.companion_api_request("GET", "/api/settings", "", code, ctype, body);
            if (!handled || code != 200 || body.find("\"selected_wallpaper\":") == std::string::npos ||
                body.find("\"ui_font\":") == std::string::npos) {
                bad_resp.store(true, std::memory_order_relaxed);
                break;
            }
            ok_count.fetch_add(1, std::memory_order_relaxed);
        }
    });

    for (int i = 0; i < 200; ++i) {
        app.select_wallpaper("wallpaper_long_name_" + std::to_string(i) + "_padding_reallocation.jpg", 1);
        app.set_aa_scope(static_cast<uint8_t>(i & 3));
    }
    reader.join();
    stop.store(true, std::memory_order_relaxed);

    TEST_CHECK(!bad_resp.load());
    TEST_CHECK(ok_count.load() == 200);

    // POST /api/settings must ignore reserved internal __* keys (pairing state cannot be spoofed remotely)
    int scode = 0;
    std::string sctype, sbody;
    TEST_CHECK(app.companion_api_request(
        "POST", "/api/settings",
        "__pair_device__=evil|phone|spoof\n__forget_paired__=1\nfl_brightness=37\n",
        scode, sctype, sbody));
    TEST_CHECK(scode == 200);
    app.tick(20);
    TEST_CHECK(app.config().frontlight.brightness == 37);
    TEST_CHECK(app.config().paired_devices.empty());
}

static void test_separate_button_and_touch_haptics() {
    avocado::test::TempDir tmp("avocado_test_haptics");
    reset_lvgl_layers();
    lv_indev_t* ptr = lv_indev_create();
    lv_indev_set_type(ptr, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(ptr, [](lv_indev_t*, lv_indev_data_t* d) {
        d->state = LV_INDEV_STATE_RELEASED;
    });
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();
    app.tick(100);
    app.tick(2500);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);

    hal.reset_counters();
    // 1. Both ON at Medium strength: Touch Tap uses smooth lighter pulse (35ms), Button uses 50ms.
    app.trigger_haptic_for_test(0 /*Tap*/, 1 /*Touch*/);
    app.trigger_haptic_for_test(1 /*PageTurn*/, 0 /*Button*/);
    TEST_CHECK(hal.haptic_ms.size() == 2);
    TEST_CHECK(hal.haptic_ms[0] == 35);
    TEST_CHECK(hal.haptic_ms[1] == 50);

    // 2. Touch OFF, Button ON: Screen Tap suppressed, Button still fires.
    hal.reset_counters();
    app.set_haptics_config(true, false, 2);
    app.trigger_haptic_for_test(0 /*Tap*/, 1 /*Touch*/);
    app.trigger_haptic_for_test(1 /*PageTurn*/, 0 /*Button*/);
    TEST_CHECK(hal.haptic_ms.size() == 1 && hal.haptic_ms[0] == 50);

    // 3. Button OFF, Touch ON + real LVGL button LV_EVENT_PRESSED via lv_indev_send_event (lv_event_get_param check).
    app.tick(2600);
    hal.reset_counters();
    app.set_haptics_config(false, true, 2);
    app.on_key(avocado::HardwareKey::Boot, avocado::KeyPressType::Short);
    TEST_CHECK(hal.haptic_ms.empty());

    // Tapping empty root background must NOT buzz; tapping clickable button MUST buzz immediately.
    lv_indev_send_event(ptr, LV_EVENT_PRESSED, lv_screen_active());
    app.flush_pending_haptic();
    TEST_CHECK(hal.haptic_ms.empty());

    lv_obj_t* btn = lv_button_create(lv_screen_active());
    lv_obj_set_size(btn, 120, 48);
    lv_indev_send_event(ptr, LV_EVENT_PRESSED, btn);
    app.flush_pending_haptic();
    TEST_CHECK(hal.haptic_ms.size() == 1 && hal.haptic_ms[0] == 35);
    lv_indev_delete(ptr);
}

static void test_reader_exit_requests_clean_gc() {
    avocado::test::TempDir tmp("avocado_test_reader_exit_gc");
    const std::string book_path = make_sample_txt_book(tmp, "books/Sample.txt");

    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();
    app.tick(100);
    app.tick(2500);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);

    // Home -> Library uses fast/wave transition (full_gc == false).
    hal.reset_counters();
    app.request_open_library();
    TEST_CHECK(hal.screen_change_calls == 1 && !hal.last_screen_full_gc && !hal.last_screen_clean_clear);

    // Opening Reader uses fast/wave transition, whereas holding BezelHome to exit Reader requests clean GC16 + clear.
    hal.reset_counters();
    TEST_CHECK(app.open_book_path(book_path, false));
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Reader);
    TEST_CHECK(hal.screen_change_calls == 1 && !hal.last_screen_full_gc && !hal.last_screen_clean_clear);

    hal.reset_counters();
    app.on_key(avocado::HardwareKey::BezelHome, avocado::KeyPressType::Long);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);
    TEST_CHECK(hal.screen_change_calls == 1);
    TEST_CHECK(hal.last_screen_full_gc == true);
    TEST_CHECK(hal.last_screen_clean_clear == true);

    // Entering & waking Sleep both request a clean full refresh to wipe ghosting under cards/wallpapers.
    hal.reset_counters();
    app.on_key(avocado::HardwareKey::Power, avocado::KeyPressType::Short);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Sleep);
    TEST_CHECK(hal.clean_full_refresh_calls >= 1);

    hal.reset_counters();
    app.on_key(avocado::HardwareKey::Power, avocado::KeyPressType::Short);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);
    TEST_CHECK(hal.clean_full_refresh_calls >= 1);
}

static void test_face_down_auto_sleep_and_usb_eject_loading() {
    avocado::test::TempDir tmp("avocado_test_facedown_usb");
    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();
    app.tick(100);
    app.tick(2500);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);
    TEST_CHECK(hal.face_down_enabled == true);

    // Brief face-down (<1.2s) or while EPD is busy must NOT trigger sleep
    hal.sim_face_down = true;
    hal.sim_epd_busy = true;
    app.tick(3000);
    app.tick(4500);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);

    hal.sim_epd_busy = false;
    app.tick(5000);  // starts face_down_since_ms_ = 5000
    TEST_CHECK(app.suggested_idle_ms() <= 1250u);  // wake quickly to confirm sustained face-down
    app.tick(5800);  // +800ms < 1200ms
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);

    // Sustained >=1200ms (polled every 750ms) triggers Sleep and powers down face-down tracking
    app.tick(6600);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Sleep);
    TEST_CHECK(hal.face_down_enabled == false);

    // Sleep after 15s grace parks SD promptly and returns long idle (>=10s) rather than 200ms spinning
    app.tick(7200);
    app.tick(23000);
    TEST_CHECK(app.suggested_idle_ms() >= 10000u);

    // Waking up resets debounce so it does not immediately re-sleep
    app.tick(7000);
    hal.sim_face_down = false;
    app.on_key(avocado::HardwareKey::Power, avocado::KeyPressType::Short);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);
    TEST_CHECK(hal.face_down_enabled == true);

    // USB Drive Mode eject shows Loading screen immediately, then ejects on tick()
    TEST_CHECK(app.enable_usb_msc(true));
    TEST_CHECK(hal.usb_state == avocado::UsbMscState::ConnectedHost);
    app.eject_usb_msc_async(avocado::ScreenId::Transfer);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Loading);
    TEST_CHECK(hal.usb_state == avocado::UsbMscState::ConnectedHost);
    app.tick(7100);
    app.tick(7160);
    TEST_CHECK(hal.usb_state == avocado::UsbMscState::Off);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Transfer);
}

static void test_touch_lock_and_plugin_manager() {
    avocado::test::TempDir tmp("avocado_test_tlock_plugins");
    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();
    app.tick(100);
    app.tick(2500);

    // Long Boot toggles Touch Lock ON, Quickbar temporarily unlocks & restores on close, Sleep wake clears it
    TEST_CHECK(!hal.touch_locked());
    app.on_key(avocado::HardwareKey::Boot, avocado::KeyPressType::Long);
    TEST_CHECK(hal.touch_locked());
    app.on_key(avocado::HardwareKey::Boot, avocado::KeyPressType::Short);
    TEST_CHECK(!hal.touch_locked());
    app.on_key(avocado::HardwareKey::Boot, avocado::KeyPressType::Short);
    TEST_CHECK(hal.touch_locked());
    app.on_key(avocado::HardwareKey::Power, avocado::KeyPressType::Short);
    app.tick(3000);
    app.on_key(avocado::HardwareKey::Power, avocado::KeyPressType::Short);
    TEST_CHECK(!hal.touch_locked());

    // PluginManager install, RISC-V ELF32 + SHA-256 verification, path-traversal/HTTP downgrade rejection, Companion API & async store install
    const std::string apps_dir = tmp.str() + "/apps";
    auto make_rv32_elf = []() {
        std::string e(128, '\0');
        e[0] = '\x7f'; e[1] = 'E'; e[2] = 'L'; e[3] = 'F';
        e[4] = 1; e[5] = 1;  // ELFCLASS32, little-endian
        e[16] = 3;           // ET_DYN
        e[18] = static_cast<char>(243);  // EM_RISCV
        return e;
    };
    const std::string fake_elf = make_rv32_elf();
    std::string bad_arch_elf = fake_elf;
    bad_arch_elf[18] = 62;  // x86-64 must be rejected
    const std::string bad_arch_sha = avocado::sha256_bytes(bad_arch_elf.data(), bad_arch_elf.size());
    const std::string elf_sha = avocado::sha256_bytes(fake_elf.data(), fake_elf.size());
    const std::string manifest_nosha =
        R"({"id":"calculator","name":"Calculator","version":"1.0.0","description":"Math","entry":"app.elf"})";
    const std::string manifest_badsha =
        R"({"id":"calculator","name":"Calculator","version":"1.0.0","description":"Math","entry":"app.elf","sha256":"0000000000000000000000000000000000000000000000000000000000000000"})";
    const std::string manifest_badarch =
        std::string(R"({"id":"calculator","name":"Calculator","version":"1.0.0","description":"Math","entry":"app.elf","sha256":")") +
        bad_arch_sha + R"("})";
    const std::string manifest =
        std::string(R"({"id":"calculator","name":"Calculator","version":"1.0.0","description":"Math","entry":"app.elf","sha256":")") +
        elf_sha + R"("})";
    TEST_CHECK(!avocado::PluginManager::install_files(apps_dir, "../bad", manifest, fake_elf));
    TEST_CHECK(!avocado::PluginManager::install_files(apps_dir, "calculator", manifest, "not-elf"));
    TEST_CHECK(!avocado::PluginManager::install_files(apps_dir, "calculator", manifest_badarch, bad_arch_elf));
    TEST_CHECK(!avocado::PluginManager::install_files(apps_dir, "calculator", manifest_nosha, fake_elf));
    TEST_CHECK(!avocado::PluginManager::install_files(apps_dir, "calculator", manifest_badsha, fake_elf));
    TEST_CHECK(avocado::PluginManager::install_files(apps_dir, "calculator", manifest, fake_elf));
    auto list = avocado::PluginManager::list_installed(apps_dir);
    TEST_CHECK(list.size() == 1 && list[0].id == "calculator" && list[0].name == "Calculator" &&
               list[0].sha256 == elf_sha);
    TEST_CHECK(avocado::PluginManager::compare_semver("1.0.10", "1.0.2") > 0);
    TEST_CHECK(avocado::PluginManager::compare_semver("1.1.0", "1.0.9") > 0);
    TEST_CHECK(avocado::PluginManager::compare_semver("1.0", "1.0.0") == 0);
    TEST_CHECK(avocado::PluginManager::compare_semver("1.0.0", "1.1.0") < 0);

    auto http_cat = avocado::PluginManager::parse_catalog_json(
        R"({"plugins":[{"id":"bad","name":"Bad","elf_url":"http://example.com/app.elf","sha256":")" + elf_sha + R"("}]})");
    TEST_CHECK(http_cat.empty());
    auto unpinned_cat = avocado::PluginManager::parse_catalog_json(
        R"({"plugins":[{"id":"bad2","name":"Bad2","elf_url":"https://example.com/app.elf"}]})");
    TEST_CHECK(unpinned_cat.empty());
    auto cat = avocado::PluginManager::parse_catalog_json(
        R"({"plugins":[{"id":"calculator","name":"Calculator","version":"1.0.0","icon":"calculator","description":"Uses } & { braces","elf_url":"https://example.com/app.elf","sha256":")" +
        elf_sha + R"("}]})");
    TEST_CHECK(cat.size() == 1 && cat[0].id == "calculator" && cat[0].icon == "calculator" && cat[0].sha256 == elf_sha);
    TEST_CHECK(avocado::PluginManager::remove_plugin(apps_dir, "calculator"));
    TEST_CHECK(avocado::PluginManager::list_installed(apps_dir).empty());

    // Companion /api/plugins/install end-to-end requires valid SHA-256 and installs cleanly
    int code = 0;
    std::string ctype, body;
    TEST_CHECK(app.companion_api_request("POST", "/api/plugins/install?id=calculator", fake_elf, code, ctype, body));
    TEST_CHECK(code == 422);
    TEST_CHECK(app.companion_api_request("POST", "/api/plugins/install?id=calculator&name=Calc&sha256=" + elf_sha,
                                         fake_elf, code, ctype, body));
    TEST_CHECK(code == 200 && avocado::PluginManager::list_installed(apps_dir).size() == 1);
    TEST_CHECK(app.companion_api_request("POST", "/api/plugins/remove?id=calculator", "", code, ctype, body));
    TEST_CHECK(code == 200 && avocado::PluginManager::list_installed(apps_dir).empty());

    // Async GitHub Plugin Store catalog fetch + catalog SHA-256 pin verification + install
    hal.sim_http_req = [&](const std::string&, const std::string& url,
                           const std::vector<std::string>&, const std::string&) -> avocado::HttpResponse {
        avocado::HttpResponse r;
        r.status_code = 200;
        if (url.find("plugins.json") != std::string::npos) {
            r.body = R"({"plugins":[{"id":"calculator","name":"Calculator","version":"1.0.0","description":"Math","elf_url":"https://example.com/calculator-app.elf","manifest_url":"https://example.com/calculator-manifest.json","sha256":")" +
                     elf_sha + R"("}]})";
        } else {
            r.body = manifest;
        }
        return r;
    };
    hal.sim_http_dl = [&](const std::string&, const std::vector<std::string>&,
                          const std::string& dst, std::string*) -> bool {
        std::filesystem::create_directories(std::filesystem::path(dst).parent_path());
        std::ofstream f(dst, std::ios::binary | std::ios::trunc);
        f.write(fake_elf.data(), static_cast<std::streamsize>(fake_elf.size()));
        return f.good();
    };
    app.open_plugin_store();
    std::function<lv_obj_t*(lv_obj_t*, const char*)> find_lbl = [&](lv_obj_t* obj, const char* txt_prefix) -> lv_obj_t* {
        if (!obj) return nullptr;
        const uint32_t n = lv_obj_get_child_count(obj);
        for (uint32_t i = 0; i < n; ++i) {
            lv_obj_t* ch = lv_obj_get_child(obj, i);
            if (lv_obj_check_type(ch, &lv_label_class)) {
                const char* t = lv_label_get_text(ch);
                if (t && std::string(t).rfind(txt_prefix, 0) == 0) return ch;
            }
            if (lv_obj_t* hit = find_lbl(ch, txt_prefix)) return hit;
        }
        return nullptr;
    };
    std::function<int(lv_obj_t*, const char*)> count_lbl = [&](lv_obj_t* obj, const char* exact) -> int {
        if (!obj) return 0;
        int cnt = 0;
        if (lv_obj_check_type(obj, &lv_label_class)) {
            const char* t = lv_label_get_text(obj);
            if (t && std::string(t) == exact) ++cnt;
        }
        const uint32_t n = lv_obj_get_child_count(obj);
        for (uint32_t i = 0; i < n; ++i) cnt += count_lbl(lv_obj_get_child(obj, i), exact);
        return cnt;
    };
    lv_obj_t* fetch_lbl = find_lbl(lv_screen_active(), "Fetch Plugins");
    if (!fetch_lbl) fetch_lbl = find_lbl(lv_screen_active(), "Switch to Full Mode & Fetch");
    TEST_CHECK(fetch_lbl != nullptr);
    lv_obj_send_event(lv_obj_get_parent(fetch_lbl), LV_EVENT_CLICKED, nullptr);
    for (int i = 0; i < 60 && !find_lbl(lv_screen_active(), "Install"); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        app.tick(3500u + static_cast<uint32_t>(i * 20));
    }
    lv_obj_t* inst_lbl = find_lbl(lv_screen_active(), "Install");
    TEST_CHECK(inst_lbl != nullptr && count_lbl(lv_screen_active(), "Calculator") == 1);
    lv_obj_send_event(lv_obj_get_parent(inst_lbl), LV_EVENT_CLICKED, nullptr);
    for (int i = 0; i < 60 && avocado::PluginManager::list_installed(apps_dir).empty(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        app.tick(5000u + static_cast<uint32_t>(i * 20));
    }
    app.tick(6500);
    TEST_CHECK(avocado::PluginManager::list_installed(apps_dir).size() == 1);
    TEST_CHECK(!std::filesystem::exists(tmp.str() + "/metalio/e-ink/cache/plugin_dl.elf"));
    // Deduplicated card: Calculator appears once with Open and Delete (no false Update)
    TEST_CHECK(count_lbl(lv_screen_active(), "Calculator") == 1);
    TEST_CHECK(find_lbl(lv_screen_active(), "Open") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Delete") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Update") == nullptr);

    // Clicking Open (which passes installed_plugins_[i].id) must not UAF when refreshing plugins
    lv_obj_t* open_lbl = find_lbl(lv_screen_active(), "Open");
    lv_obj_send_event(lv_obj_get_parent(open_lbl), LV_EVENT_CLICKED, nullptr);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Calculator);
    app.open_plugin_store();
    TEST_CHECK(find_lbl(lv_screen_active(), "Delete") != nullptr);

    // Remote v1.1.0 triggers Update button on the unified card
    hal.sim_http_req = [&](const std::string&, const std::string&,
                           const std::vector<std::string>&, const std::string&) -> avocado::HttpResponse {
        avocado::HttpResponse r;
        r.status_code = 200;
        r.body = R"({"plugins":[{"id":"calculator","name":"Calculator","version":"1.1.0","icon":"calculator","description":"Math","elf_url":"https://example.com/calculator-app.elf","sha256":")" +
                 elf_sha + R"("}]})";
        return r;
    };
    lv_obj_t* refetch = find_lbl(lv_screen_active(), "Fetch Plugins");
    TEST_CHECK(refetch != nullptr);
    lv_obj_send_event(lv_obj_get_parent(refetch), LV_EVENT_CLICKED, nullptr);
    for (int i = 0; i < 60 && !find_lbl(lv_screen_active(), "Update"); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        app.tick(7000u + static_cast<uint32_t>(i * 20));
    }
    TEST_CHECK(find_lbl(lv_screen_active(), "Update") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Open") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Delete") != nullptr);
    lv_obj_t* del_lbl = find_lbl(lv_screen_active(), "Delete");
    lv_obj_send_event(lv_obj_get_parent(del_lbl), LV_EVENT_CLICKED, nullptr);
    TEST_CHECK(avocado::PluginManager::list_installed(apps_dir).empty());
    TEST_CHECK(find_lbl(lv_screen_active(), "Install") != nullptr);
}

static void test_companion_api_tick_and_digests() {
    avocado::test::TempDir tmp("avocado_test_companion_api");
    make_sample_txt_book(tmp, "books/Alpha.txt");
    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();
    app.tick(100);
    app.tick(2500);

    int code = 0;
    std::string ctype, body;
    // Manifest returns valid TSV without probes
    TEST_CHECK(app.companion_api_request("GET", "/api/sync/manifest", "", code, ctype, body));
    TEST_CHECK(code == 200 && body.find("Alpha.txt") != std::string::npos);

    // Progress push + tick() MUST NOT self-deadlock on companion_mu_
    code = 0;
    TEST_CHECK(app.companion_api_request(
        "POST", "/api/sync/progress?book=Alpha.txt&pct=45&ch=1&pg=2&ts=1700000500&force=1", "",
        code, ctype, body));
    TEST_CHECK(code == 200 && body.find("\"ok\":true") != std::string::npos);
    app.tick(2600);

    // Highlight add sets dirty My Clippings & exposes quote in /api/clippings
    code = 0;
    TEST_CHECK(app.companion_api_request(
        "POST", "/api/clippings/add",
        "book=Alpha.txt\nch=1\npg=2\nts=1700000600\ntext=Audit quote\nnote=Note one\n",
        code, ctype, body));
    TEST_CHECK(code == 200);
    app.tick(2700);
    code = 0;
    TEST_CHECK(app.companion_api_request("GET", "/api/clippings", "", code, ctype, body));
    TEST_CHECK(code == 200 && body.find("Audit quote") != std::string::npos);

    // Metadata update commits atomically to book_meta.tsv & My Clippings flushes after cooldown
    code = 0;
    TEST_CHECK(app.companion_api_request(
        "POST", "/api/book/meta?path=Alpha.txt",
        "title=Alpha Edited\nauthor=Tester\n",
        code, ctype, body));
    TEST_CHECK(code == 200);
    app.tick(4500);
    TEST_CHECK(std::filesystem::exists(tmp.str() + "/My Clippings.txt"));
    TEST_CHECK(std::filesystem::exists(tmp.str() + "/metalio/e-ink/settings/book_meta.tsv"));

    app.on_key(avocado::HardwareKey::BezelHome, avocado::KeyPressType::Short);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);
}

static void test_transfer_open_wifi_and_saved_networks() {
    avocado::test::TempDir tmp("avocado_test_transfer_wifi");
    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    hal.sim_wifi_on = false;
    hal.sim_wifi_connected = false;
    hal.sim_saved_ssids = {"avocado", "HomeWiFi"};
    avocado::AvocadoApp app(hal);
    app.init();
    app.tick(100);
    app.tick(2500);

    // 1. Open Same-Wi-Fi Transfer without connected Wi-Fi, then click Open Wi-Fi Settings
    app.open_transfer_mode(2);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Transfer);
    const int off_before = hal.wifi_off_calls;
    app.open_wifi_settings_from_transfer();
    TEST_CHECK(app.current_screen() == avocado::ScreenId::SettingsDetail);
    TEST_CHECK(app.settings_detail() == 3);
    TEST_CHECK(hal.wifi_enabled());
    TEST_CHECK(hal.wifi_off_calls == off_before);

    // 2. Remembered networks in SsidManager/HAL are recognized without password prompt
    TEST_CHECK(app.is_wifi_saved("avocado"));
    TEST_CHECK(app.is_wifi_saved("HomeWiFi"));
    TEST_CHECK(!app.is_wifi_saved("UnknownGuest"));

    app.start_wifi_connect_async("avocado", "", false, true);
    for (int t = 0; t < 20 && hal.saved_connect_calls == 0; ++t) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        app.tick(2600u + static_cast<uint32_t>(t * 50));
    }
    app.tick(3800);
    TEST_CHECK(hal.saved_connect_calls == 1);
    TEST_CHECK(hal.last_saved_connect_ssid == "avocado");
    TEST_CHECK(hal.wifi_ssid() == "avocado");
    TEST_CHECK(hal.local_ip() == "127.0.0.1");

    // 3. Pressing Back returns smoothly to Same-Wi-Fi Transfer (no "Stopping Transfer" hang)
    app.go_back();
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Transfer);
    TEST_CHECK(app.transfer_mode_for_test() == 2);

    // 4. Failed saved-network connect records wifi_last_failed_saved_ssid_ so user isn't locked out
    hal.sim_wifi_connected = false;
    hal.sim_wifi_ssid.clear();
    hal.sim_saved_ssids = {"BrokenSaved"};
    hal.sim_fail_saved_connect = true;
    TEST_CHECK(app.is_wifi_saved("BrokenSaved"));
    app.start_wifi_connect_async("BrokenSaved", "", false, true);
    for (int t = 0; t < 50 && app.wifi_last_failed_saved_ssid_for_test().empty(); ++t) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        app.tick(3900u + static_cast<uint32_t>(t * 50));
    }
    TEST_CHECK(hal.saved_connect_calls == 2);
    TEST_CHECK(app.wifi_last_failed_saved_ssid_for_test() == "BrokenSaved");

    // 5. Render Wi-Fi settings, trigger Rescan Networks, and click BrokenSaved's Forget button directly
    hal.sim_scan_results = {{"BrokenSaved", -48, true}};
    app.open_wifi_settings_from_transfer();
    std::function<lv_obj_t*(lv_obj_t*, const char*)> find_btn_with_label = [&](lv_obj_t* obj, const char* want) -> lv_obj_t* {
        if (!obj) return nullptr;
        uint32_t cnt = lv_obj_get_child_count(obj);
        for (uint32_t idx = 0; idx < cnt; ++idx) {
            lv_obj_t* ch = lv_obj_get_child(obj, idx);
            if (lv_obj_check_type(ch, &lv_label_class)) {
                const char* txt = lv_label_get_text(ch);
                if (txt && std::string(txt) == want) {
                    return lv_obj_get_parent(ch);
                }
            }
            if (lv_obj_t* hit = find_btn_with_label(ch, want)) return hit;
        }
        return nullptr;
    };
    const int scans_before = hal.scan_calls;
    if (lv_obj_t* full_btn = find_btn_with_label(lv_screen_active(), "Switch to Full Mode & Enable Wi-Fi")) {
        lv_obj_send_event(full_btn, LV_EVENT_CLICKED, nullptr);
    } else if (lv_obj_t* rescan_btn = find_btn_with_label(lv_screen_active(), "Rescan Networks")) {
        lv_obj_send_event(rescan_btn, LV_EVENT_CLICKED, nullptr);
    }
    for (int t = 0; t < 40 && hal.scan_calls == scans_before; ++t) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        app.tick(5100u + static_cast<uint32_t>(t * 50));
    }
    lv_obj_t* forget_btn = nullptr;
    for (int t = 0; t < 40 && !forget_btn; ++t) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        app.tick(5600u + static_cast<uint32_t>(t * 50));
        forget_btn = find_btn_with_label(lv_screen_active(), "Forget");
    }
    TEST_CHECK(forget_btn != nullptr);
    if (forget_btn) {
        lv_obj_update_layout(lv_screen_active());
        TEST_CHECK(lv_obj_get_height(forget_btn) >= 44);
        TEST_CHECK(!lv_obj_has_flag(forget_btn, LV_OBJ_FLAG_EVENT_BUBBLE));
        TEST_CHECK(!lv_obj_has_flag(forget_btn, LV_OBJ_FLAG_GESTURE_BUBBLE));
        lv_obj_send_event(forget_btn, LV_EVENT_CLICKED, nullptr);
        TEST_CHECK(!app.is_wifi_saved("BrokenSaved"));
        TEST_CHECK(app.wifi_last_failed_saved_ssid_for_test().empty());
    }
}

static void test_highlights_app_delete_button_touch() {
    avocado::test::TempDir tmp("avocado_test_hl_del");
    reset_lvgl_layers();
    static lv_indev_data_t ptr_state{};
    ptr_state.state = LV_INDEV_STATE_RELEASED;
    lv_indev_t* ptr = lv_indev_create();
    lv_indev_set_type(ptr, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(ptr, [](lv_indev_t*, lv_indev_data_t* d) {
        *d = ptr_state;
    });

    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();
    app.tick(100);
    app.tick(2500);

    // 1. Seed both a normal book highlight and an orphan/legacy .pos file with empty path=
    avocado::BookProgressStore ps(tmp.str() + "/metalio/e-ink/settings");
    avocado::BookProgress bp1;
    bp1.book_path = tmp.str() + "/books/Sajid.epub";
    bp1.book_title = "Sajid";
    bp1.highlights.push_back({4, 8, 1, "\xE0\xA6\x95\xE0\xA6\xB0\xE0\xA7\x87\xE0\xA6\x9B\xE0\xA7\x87\xE0\xA6\xA8\xE0\xA5\xA4", 0, 2, 1700000200, ""});
    TEST_CHECK(ps.save(bp1.book_path, bp1));

    const std::string orphan_pos = tmp.str() + "/metalio/e-ink/settings/books/deadbeef12345678.pos";
    {
        std::ofstream pf(orphan_pos);
        pf << "version=1\npath=\ntitle=Orphan Book\nchapter=1\npage=2\n"
              "updated_ts=1700000100\nhighlight_c=1|2|0|0|1|1700000100|Orphan quote text\n";
    }

    app.open_highlights_app(0);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::HighlightsApp);
    TEST_CHECK(app.highlights_count() == 2);

    // Find the first 52x52 delete button on screen and simulate a real LVGL pointer tap at its center
    auto find_del_btn = []() -> lv_obj_t* {
        lv_obj_t* scr = lv_screen_active();
        lv_obj_update_layout(scr);
        std::vector<lv_obj_t*> stack{scr};
        while (!stack.empty()) {
            lv_obj_t* o = stack.back();
            stack.pop_back();
            if (lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) &&
                lv_obj_get_width(o) == 52 && lv_obj_get_height(o) == 52) {
                return o;
            }
            const uint32_t n = lv_obj_get_child_count(o);
            for (uint32_t c = 0; c < n; ++c) stack.push_back(lv_obj_get_child(o, c));
        }
        return nullptr;
    };

    auto tap_obj = [&](lv_obj_t* target) {
        TEST_CHECK(target != nullptr);
        lv_area_t ca{};
        lv_obj_get_coords(target, &ca);
        ptr_state.point.x = (ca.x1 + ca.x2) / 2;
        ptr_state.point.y = (ca.y1 + ca.y2) / 2;
        ptr_state.state = LV_INDEV_STATE_PRESSED;
        lv_indev_read(ptr);
        app.tick(2600);
        ptr_state.state = LV_INDEV_STATE_RELEASED;
        lv_indev_read(ptr);
        app.tick(2700);
    };

    tap_obj(find_del_btn());
    TEST_CHECK(app.current_screen() == avocado::ScreenId::HighlightsApp);
    TEST_CHECK(app.highlights_count() == 1);

    // Delete remaining orphan/empty-path highlight too
    tap_obj(find_del_btn());
    TEST_CHECK(app.current_screen() == avocado::ScreenId::HighlightsApp);
    TEST_CHECK(app.highlights_count() == 0);

    lv_indev_delete(ptr);
}

static void test_companion_sync_state_move_and_legacy_path() {
    avocado::test::TempDir tmp("avocado_test_sync_state");
    make_sample_txt_book(tmp, "books/Alpha.txt");
    make_sample_txt_book(tmp, "books/Beta.txt");
    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();
    app.tick(100);
    app.tick(2500);

    int code = 0;
    std::string ctype, body;
    // 1. Legacy /metalio/e-ink/books/ path resolves cleanly on progress & clipping endpoints
    TEST_CHECK(app.companion_api_request(
        "POST", "/api/sync/progress?book=%2Fmetalio%2Fe-ink%2Fbooks%2FAlpha.txt&pct=62&ch=2&pg=3&ts=1700001000",
        "", code, ctype, body));
    TEST_CHECK(code == 200 && body.find("\"progress_pct\":62") != std::string::npos);

    TEST_CHECK(app.companion_api_request(
        "POST", "/api/clippings/add",
        "book=/metalio/e-ink/books/Alpha.txt\nch=2\npg=3\nts=1700001001\ntext=Legacy path highlight\n",
        code, ctype, body));
    TEST_CHECK(code == 200);

    // 2. RAM-only /api/sync/state returns stats_sig + per-book hl_sig
    TEST_CHECK(app.companion_api_request("GET", "/api/sync/state", "", code, ctype, body));
    TEST_CHECK(code == 200 && body.find("\"stats_sig\":\"") != std::string::npos);
    TEST_CHECK(body.find("\"hl_sig\":\"") != std::string::npos && body.find("Alpha.txt") != std::string::npos);

    // 3. Per-book /api/clippings?book= filters cleanly
    TEST_CHECK(app.companion_api_request("GET", "/api/clippings?book=Alpha.txt", "", code, ctype, body));
    TEST_CHECK(code == 200 && body.find("Legacy path highlight") != std::string::npos);
    TEST_CHECK(app.companion_api_request("GET", "/api/clippings?book=Beta.txt", "", code, ctype, body));
    TEST_CHECK(code == 200 && body == "[]");

    // 4. Moving book via /api/fs/move preserves .pos progress & updates path
    TEST_CHECK(app.companion_api_request(
        "POST", "/api/fs/move?root=books&src=Alpha.txt&dst=SciFi%2FAlpha.txt", "", code, ctype, body));
    TEST_CHECK(code == 200);
    TEST_CHECK(std::filesystem::exists(tmp.str() + "/books/SciFi/Alpha.txt"));
    TEST_CHECK(!std::filesystem::exists(tmp.str() + "/books/Alpha.txt"));
    app.tick(2600);
    TEST_CHECK(app.companion_api_request("GET", "/api/sync/state", "", code, ctype, body));
    TEST_CHECK(code == 200 && body.find("SciFi/Alpha.txt") != std::string::npos &&
               body.find("\"pct\":62") != std::string::npos);

    // 5. delete-book-sync resets progress & clippings while leaving the moved EPUB/TXT on disk
    TEST_CHECK(app.companion_api_request(
        "POST", "/api/sync/delete-book-sync?book=SciFi%2FAlpha.txt", "", code, ctype, body));
    TEST_CHECK(code == 200 && std::filesystem::exists(tmp.str() + "/books/SciFi/Alpha.txt"));
    app.tick(2700);
    TEST_CHECK(app.companion_api_request("GET", "/api/clippings?book=SciFi%2FAlpha.txt", "", code, ctype, body));
    TEST_CHECK(code == 200 && body == "[]");
}

static void test_power_settings_layout_and_sync_fixes() {
    avocado::test::TempDir tmp("avocado_test_power_ui");
    make_sample_txt_book(tmp, "books/Alpha.txt");
    tmp.write_file("metalio/e-ink/settings/sys_config.json",
                   "{\n  \"version\": 2,\n  \"fl_auto_off\": true,\n  \"fl_timeout_sec\": 300\n}\n");
    reset_lvgl_layers();

    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();

    // 1. Power & Sleep UI with Light While Reading active must fit cleanly with no overlap/clipping
    app.open_settings_category(8);
    lv_obj_t* scr = lv_screen_active();
    lv_obj_update_layout(scr);
    lv_obj_t* body = nullptr;
    for (uint32_t i = 0; i < lv_obj_get_child_count(scr); ++i) {
        lv_obj_t* ch = lv_obj_get_child(scr, i);
        if (lv_obj_get_height(ch) == avocado::kDisplayHeight - 156 - 16) {
            body = ch;
            break;
        }
    }
    TEST_CHECK(body != nullptr);
    lv_area_t body_coords{};
    lv_obj_get_coords(body, &body_coords);
    const uint32_t cnt = lv_obj_get_child_count(body);
    TEST_CHECK(cnt >= 8);
    int32_t prev_y2 = body_coords.y1 - 1;
    for (uint32_t i = 0; i < cnt; ++i) {
        lv_obj_t* child = lv_obj_get_child(body, i);
        lv_area_t c{};
        lv_obj_get_coords(child, &c);
        TEST_CHECK(c.y1 > prev_y2);          // No vertical overlap
        TEST_CHECK(c.y2 <= body_coords.y2);  // Lock Screen Style + Sleep Now inside viewport
        prev_y2 = c.y2;
    }
    std::function<bool(lv_obj_t*, const char*)> has_label = [&](lv_obj_t* obj, const char* want) -> bool {
        if (!obj) return false;
        const uint32_t n = lv_obj_get_child_count(obj);
        for (uint32_t idx = 0; idx < n; ++idx) {
            lv_obj_t* ch = lv_obj_get_child(obj, idx);
            if (lv_obj_check_type(ch, &lv_label_class)) {
                const char* txt = lv_label_get_text(ch);
                if (txt && std::string(txt) == want) return true;
            }
            if (has_label(ch, want)) return true;
        }
        return false;
    };
    TEST_CHECK(has_label(body, "Lock Screen Style"));
    TEST_CHECK(has_label(body, "Sleep Now"));
    TEST_CHECK(!has_label(body, "Screen Power Saver"));

    // 2. Closed-book KoSync pct-only update resets stale chapter/page; note edit bumps clip_sig & updated_ts
    int code = 0;
    std::string ctype, body_s;
    TEST_CHECK(app.companion_api_request(
        "POST", "/api/sync/progress?book=Alpha.txt&pct=25&ch=3&pg=2&ts=1700001000", "", code, ctype, body_s));
    TEST_CHECK(code == 200 && body_s.find("\"chapter_idx\":3") != std::string::npos);

    TEST_CHECK(app.companion_api_request(
        "POST", "/api/sync/progress?book=Alpha.txt&pct=65&ts=1700002000", "", code, ctype, body_s));
    TEST_CHECK(code == 200 && body_s.find("\"chapter_idx\":0") != std::string::npos &&
               body_s.find("\"page_idx\":0") != std::string::npos);

    TEST_CHECK(app.companion_api_request(
        "POST", "/api/clippings/add",
        "book=Alpha.txt\nch=1\npg=2\nts=1700002100\ntext=First quote\nnote=Initial\n",
        code, ctype, body_s));
    TEST_CHECK(code == 200);
    std::string state1;
    TEST_CHECK(app.companion_api_request("GET", "/api/sync/state", "", code, ctype, state1));
    TEST_CHECK(state1.find("\"ts\":1700002100") != std::string::npos);

    TEST_CHECK(app.companion_api_request(
        "POST", "/api/clippings/add",
        "book=Alpha.txt\nch=1\npg=2\nts=1700002200\ntext=First quote\nnote=Edited note\n",
        code, ctype, body_s));
    TEST_CHECK(code == 200);
    std::string state2;
    TEST_CHECK(app.companion_api_request("GET", "/api/sync/state", "", code, ctype, state2));
    TEST_CHECK(state2 != state1 && state2.find("\"ts\":1700002200") != std::string::npos);

    // 3. Remote /api/settings aligns with on-device Sleep/Power-Off "Never" (0) and restores discrete values
    std::string cfg_before, cfg_after;
    TEST_CHECK(app.companion_api_request("GET", "/api/settings", "", code, ctype, cfg_before));
    TEST_CHECK(app.companion_api_request("POST", "/api/settings", "standby_min=0\npoweroff_min=0\n", code, ctype, body_s));
    app.tick(20000);
    TEST_CHECK(app.companion_api_request("GET", "/api/settings", "", code, ctype, cfg_after));
    TEST_CHECK(cfg_after.find("\"standby_min\":0") != std::string::npos);
    TEST_CHECK(cfg_after.find("\"poweroff_min\":0") != std::string::npos);
    TEST_CHECK(app.companion_api_request("POST", "/api/settings", "standby_min=5\npoweroff_min=60\n", code, ctype, body_s));
    app.tick(20000);
    TEST_CHECK(app.companion_api_request("GET", "/api/settings", "", code, ctype, cfg_after));
    TEST_CHECK(cfg_after.find("\"standby_min\":5") != std::string::npos);
    TEST_CHECK(cfg_after.find("\"poweroff_min\":60") != std::string::npos);

    // 4. Flashcard flip updates only card body while keeping chrome header child intact
    app.vocab_store().add_word("ephemeral", "Lasting for a very short time.");
    app.open_flashcards_app(true);
    lv_obj_t* root_scr = lv_screen_active();
    TEST_CHECK(root_scr && lv_obj_get_child_count(root_scr) >= 2);
    lv_obj_t* title_hdr_before = lv_obj_get_child(root_scr, 0);
    app.flashcard_flip();
    TEST_CHECK(lv_obj_get_child(root_scr, 0) == title_hdr_before);
    TEST_CHECK(has_label(root_scr, "Again"));
    TEST_CHECK(has_label(root_scr, "Easy"));
}

void test_library_caching_and_app_drawer() {
    avocado::test::TempDir tmp("avocado_test_lib_drawer");
    for (int i = 0; i < 7; ++i) {
        tmp.write_file("books/Book_" + std::to_string(i + 1) + ".txt",
                       "Sample plain-text book #" + std::to_string(i + 1) + ".\n");
    }

    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();
    app.tick(100);
    app.tick(1500);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);

    // 1. Instant Library open + O(1) in-place pagination preserves header chrome child
    app.request_open_library();
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Library);
    TEST_CHECK(app.library_total_pages() >= 2);
    lv_obj_t* lib_scr = lv_screen_active();
    TEST_CHECK(lib_scr && lv_obj_get_child_count(lib_scr) >= 2);
    lv_obj_t* hdr_before = lv_obj_get_child(lib_scr, 0);

    hal.reset_counters();
    app.library_turn_page(+1);
    TEST_CHECK(app.library_page() == 1);
    TEST_CHECK(lv_obj_get_child(lv_screen_active(), 0) == hdr_before);
    TEST_CHECK(hal.ui_page_turn_calls == 1);

    // 2. App Drawer opens as a grouped overlay without leaving current screen; Reading Sync clickable in Light Mode
    app.set_power_mode(avocado::CpuPowerMode::PowerSaving);
    app.open_apps_menu(0);
    TEST_CHECK(app.apps_drawer_open());
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Library);

    std::function<lv_obj_t*(lv_obj_t*, const char*)> find_label = [&](lv_obj_t* obj, const char* want) -> lv_obj_t* {
        if (!obj) return nullptr;
        const uint32_t n = lv_obj_get_child_count(obj);
        for (uint32_t i = 0; i < n; ++i) {
            lv_obj_t* ch = lv_obj_get_child(obj, i);
            if (lv_obj_check_type(ch, &lv_label_class)) {
                const char* txt = lv_label_get_text(ch);
                if (txt && std::string(txt) == want) return ch;
            }
            if (lv_obj_t* hit = find_label(ch, want)) return hit;
        }
        return nullptr;
    };
    TEST_CHECK(find_label(lv_layer_top(), "App Drawer") != nullptr);
    TEST_CHECK(find_label(lv_layer_top(), "Light · View") == nullptr);
    lv_obj_t* tools_lbl = find_label(lv_layer_top(), "11 tools");
    TEST_CHECK(tools_lbl != nullptr);
    const lv_font_t* tools_font = lv_obj_get_style_text_font(tools_lbl, LV_PART_MAIN);
    TEST_CHECK(tools_font && tools_font->line_height >= 20);
    lv_obj_t* sync_lbl = find_label(lv_layer_top(), "Sync");
    TEST_CHECK(sync_lbl != nullptr);
    lv_obj_t* sync_tile = lv_obj_get_parent(sync_lbl);
    TEST_CHECK(sync_tile && !lv_obj_has_state(sync_tile, LV_STATE_DISABLED));

    // Close button in App Drawer must be >= 56x56 inside overflow-visible header and dismiss drawer on click
    std::function<lv_obj_t*(lv_obj_t*)> find_close_btn = [&](lv_obj_t* obj) -> lv_obj_t* {
        if (!obj) return nullptr;
        if (lv_obj_check_type(obj, &lv_button_class) &&
            lv_obj_get_style_radius(obj, LV_PART_MAIN) == LV_RADIUS_CIRCLE) {
            return obj;
        }
        const uint32_t n = lv_obj_get_child_count(obj);
        for (uint32_t i = 0; i < n; ++i) {
            if (lv_obj_t* hit = find_close_btn(lv_obj_get_child(obj, i))) return hit;
        }
        return nullptr;
    };
    lv_obj_t* xbtn = find_close_btn(lv_layer_top());
    TEST_CHECK(xbtn != nullptr);
    lv_obj_update_layout(lv_layer_top());
    TEST_CHECK(lv_obj_get_width(xbtn) >= 56 && lv_obj_get_height(xbtn) >= 56);
    TEST_CHECK(lv_obj_has_flag(lv_obj_get_parent(xbtn), LV_OBJ_FLAG_OVERFLOW_VISIBLE));
    lv_obj_send_event(xbtn, LV_EVENT_CLICKED, nullptr);
    TEST_CHECK(!app.apps_drawer_open());
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Library);

    app.open_apps_menu(0);
    TEST_CHECK(app.apps_drawer_open());
    app.go_back();
    TEST_CHECK(!app.apps_drawer_open());
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Library);

    // 3. App Drawer pagination when 2+ plugins overflow the 12-tile page grid
    std::string pg_elf(128, '\0');
    pg_elf[0] = '\x7f'; pg_elf[1] = 'E'; pg_elf[2] = 'L'; pg_elf[3] = 'F';
    pg_elf[4] = 1; pg_elf[5] = 1; pg_elf[16] = 3; pg_elf[18] = static_cast<char>(243);
    const std::string pg_sha = avocado::sha256_bytes(pg_elf.data(), pg_elf.size());
    for (int pi = 1; pi <= 2; ++pi) {
        const std::string pid = "plug_" + std::to_string(pi);
        const std::string manifest = "{\"id\":\"" + pid + "\",\"name\":\"Plug " + std::to_string(pi) +
                                     "\",\"version\":\"1.0.0\",\"entry\":\"app.elf\",\"sha256\":\"" + pg_sha + "\"}";
        TEST_CHECK(avocado::PluginManager::install_files(tmp.str() + "/apps", pid, manifest,
                                                         pg_elf, nullptr));
    }
    app.open_apps_menu(0);
    TEST_CHECK(find_label(lv_layer_top(), "13 tools") != nullptr);
    TEST_CHECK(find_label(lv_layer_top(), "Page 1 / 2") != nullptr);
    TEST_CHECK(find_label(lv_layer_top(), "Plug 1") != nullptr);
    TEST_CHECK(find_label(lv_layer_top(), "Plug 2") == nullptr);
    lv_obj_t* next_lbl = find_label(lv_layer_top(), "Next >");
    TEST_CHECK(next_lbl != nullptr);
    lv_obj_send_event(lv_obj_get_parent(next_lbl), LV_EVENT_CLICKED, nullptr);
    TEST_CHECK(find_label(lv_layer_top(), "Page 2 / 2") != nullptr);
    TEST_CHECK(find_label(lv_layer_top(), "Plug 2") != nullptr);
    app.close_apps_menu(false);
}

static void test_plugin_prompt_and_error_recovery() {
    avocado::test::TempDir tmp("avocado_test_plugin_prompt");
    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();

    const std::string apps_dir = tmp.str() + "/apps";
    std::string fake_elf(128, '\0');
    fake_elf[0] = 0x7F; fake_elf[1] = 'E'; fake_elf[2] = 'L'; fake_elf[3] = 'F';
    fake_elf[4] = 1; fake_elf[5] = 1;
    fake_elf[16] = 3;  // ET_DYN
    fake_elf[18] = static_cast<char>(243);
    const std::string elf_sha = avocado::sha256_bytes(fake_elf.data(), fake_elf.size());
    const std::string mf = R"({"id":"tasks","name":"Tasks","version":"1.1.0","icon":"tasks","entry":"app.elf","sha256":")" + elf_sha + "\"}";
    std::string ierr;
    TEST_CHECK(avocado::PluginManager::install_files(apps_dir, "tasks", mf, fake_elf, &ierr));
    // Re-install / upgrade path exercises backup & atomic replace cleanly
    TEST_CHECK(avocado::PluginManager::install_files(apps_dir, "tasks", mf, fake_elf, &ierr));

    auto find_lbl = [](lv_obj_t* obj, const char* exact) -> lv_obj_t* {
        std::function<lv_obj_t*(lv_obj_t*)> walk = [&](lv_obj_t* n) -> lv_obj_t* {
            if (!n) return nullptr;
            if (lv_obj_check_type(n, &lv_label_class)) {
                const char* t = lv_label_get_text(n);
                if (t && std::string(t) == exact) return n;
            }
            const uint32_t cnt = lv_obj_get_child_count(n);
            for (uint32_t i = 0; i < cnt; ++i) {
                if (lv_obj_t* hit = walk(lv_obj_get_child(n, i))) return hit;
            }
            return nullptr;
        };
        return walk(obj);
    };

    // 1. Launch error clears active_plugin_id_, shows OS-version hint + Back to Store
    hal.sim_launch_ok = false;
    app.open_plugin_app("tasks");
    TEST_CHECK(find_lbl(lv_screen_active(), "Back to Store") != nullptr);
    lv_obj_t* back_lbl = find_lbl(lv_screen_active(), "Back to Store");
    lv_obj_send_event(lv_obj_get_parent(back_lbl), LV_EVENT_CLICKED, nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Plugin Store") != nullptr);

    // 2. Valid plugin prompt_text opens AvocadoKeyboard and delivers text on Enter
    hal.sim_launch_ok = true;
    app.open_plugin_app("tasks");
    TEST_CHECK(hal.sim_prompt_handler != nullptr);
    std::string submitted;
    avocado::Hal::PluginTextPrompt req;
    req.title = "New Task";
    req.placeholder = "Task...";
    req.max_len = 63;
    req.on_submit = [&](const std::string& v) { submitted = v; };
    hal.sim_prompt_handler(req);
    TEST_CHECK(app.keyboard_open());
    app.on_text_input("Buy coffee");
    app.on_keyboard_enter();
    TEST_CHECK(!app.keyboard_open());
    TEST_CHECK(submitted == "Buy coffee");

    // 3. Shared uninstall_plugin closes running plugin session before deleting files
    const int before_close = hal.plugin_close_calls;
    std::string removed_name;
    TEST_CHECK(app.uninstall_plugin("tasks", &removed_name));
    TEST_CHECK(removed_name == "Tasks");
    TEST_CHECK(hal.plugin_close_calls == before_close + 1);
    TEST_CHECK(avocado::PluginManager::list_installed(apps_dir).empty());
}

static void test_drawer_customize_swipes_and_cleanup() {
    avocado::test::TempDir tmp("avocado_test_drawer_swipe");
    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    hal.sim_launch_ok = true;
    avocado::AvocadoApp app(hal);
    app.init();
    app.tick(100);
    app.tick(2500);  // Boot -> Home

    auto find_lbl = [](lv_obj_t* obj, const char* exact) -> lv_obj_t* {
        std::function<lv_obj_t*(lv_obj_t*)> walk = [&](lv_obj_t* n) -> lv_obj_t* {
            if (!n) return nullptr;
            if (lv_obj_check_type(n, &lv_label_class)) {
                const char* t = lv_label_get_text(n);
                if (t && std::string(t) == exact) return n;
            }
            const uint32_t cnt = lv_obj_get_child_count(n);
            for (uint32_t i = 0; i < cnt; ++i) {
                if (lv_obj_t* hit = walk(lv_obj_get_child(n, i))) return hit;
            }
            return nullptr;
        };
        return walk(obj);
    };

    // 1. Vertical swipe toggles Quick Controls (down) & App Drawer (up) cleanly
    app.handle_vertical_swipe(false);
    TEST_CHECK(app.quickbar_open());
    app.handle_vertical_swipe(true);  // Swipe up closes Quickbar first
    TEST_CHECK(!app.quickbar_open() && !app.apps_drawer_open());
    app.handle_vertical_swipe(true);  // Swipe up again opens App Drawer
    TEST_CHECK(app.apps_drawer_open());
    app.handle_vertical_swipe(false);  // Swipe down closes App Drawer
    TEST_CHECK(!app.apps_drawer_open());

    // 1b. on_top_swipe_down closes App Drawer rather than stacking Quickbar on top
    app.open_apps_menu(0);
    TEST_CHECK(app.apps_drawer_open());
    app.on_top_swipe_down();
    TEST_CHECK(!app.apps_drawer_open() && !app.quickbar_open());

    // 2. App Drawer reorder, visibility toggle & reset persists across DeviceConfig roundtrip
    app.open_apps_menu(0);
    app.toggle_drawer_edit_mode();
    app.move_drawer_item_to("settings", "library");
    app.toggle_drawer_item_hidden("dict");
    const auto vis = app.drawer_visible_keys();
    TEST_CHECK(!vis.empty() && vis[0] == "settings");
    TEST_CHECK(std::find(vis.begin(), vis.end(), "dict") == vis.end());
    app.close_apps_menu(false);

    avocado::DeviceConfig reloaded;
    TEST_CHECK(avocado::load_device_config(tmp.str() + "/metalio/e-ink/settings", reloaded));
    TEST_CHECK(!reloaded.drawer_order.empty() && reloaded.drawer_order[0] == "settings");
    TEST_CHECK(std::find(reloaded.drawer_hidden.begin(), reloaded.drawer_hidden.end(), "dict") !=
               reloaded.drawer_hidden.end());

    app.open_apps_menu(0);
    app.toggle_drawer_edit_mode();
    app.reset_drawer_customization();
    const auto vis_reset = app.drawer_visible_keys();
    TEST_CHECK(!vis_reset.empty() && vis_reset[0] == "library");
    TEST_CHECK(std::find(vis_reset.begin(), vis_reset.end(), "dict") != vis_reset.end());
    app.close_apps_menu(false);

    // 2b. Display Settings reorg shows clean Light & Screen / Quality & Panel without stale labels
    app.open_settings_category(0);
    TEST_CHECK(find_lbl(lv_screen_active(), "Light & Screen") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Frontlight") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Refresh mode") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Calendar") == nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Clock") == nullptr);
    lv_obj_t* qtab = find_lbl(lv_screen_active(), "Quality & Panel");
    TEST_CHECK(qtab != nullptr);
    lv_obj_send_event(lv_obj_get_parent(qtab), LV_EVENT_CLICKED, nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Anti-aliasing") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "White Level (VCOM)") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Auto-off (hw)") == nullptr);

    // 3. Plugin-to-plugin & screen switching cleans previous plugin ELF allocation
    const std::string apps_dir = tmp.str() + "/apps";
    std::string fake_elf(128, '\0');
    fake_elf[0] = 0x7F; fake_elf[1] = 'E'; fake_elf[2] = 'L'; fake_elf[3] = 'F';
    fake_elf[4] = 1; fake_elf[5] = 1; fake_elf[16] = 3; fake_elf[18] = static_cast<char>(243);
    const std::string sha = avocado::sha256_bytes(fake_elf.data(), fake_elf.size());
    TEST_CHECK(avocado::PluginManager::install_files(
        apps_dir, "calculator",
        R"({"id":"calculator","name":"Calculator","version":"1.0.0","entry":"app.elf","sha256":")" + sha + "\"}",
        fake_elf));
    TEST_CHECK(avocado::PluginManager::install_files(
        apps_dir, "tasks",
        R"({"id":"tasks","name":"Tasks","version":"1.1.0","entry":"app.elf","sha256":")" + sha + "\"}",
        fake_elf));

    const int c0 = hal.plugin_close_calls;
    app.open_plugin_app("calculator");
    app.handle_vertical_swipe(true);  // Swipe up to open App Drawer inside Calculator
    TEST_CHECK(app.apps_drawer_open());
    app.close_apps_menu(false);
    app.open_plugin_app("tasks");
    TEST_CHECK(hal.plugin_close_calls == c0 + 1);
    app.open_settings_category(9);
    TEST_CHECK(hal.plugin_close_calls == c0 + 2);
    TEST_CHECK(find_lbl(lv_screen_active(), "Web App Update") != nullptr ||
               find_lbl(lv_screen_active(), "Web OTA (Full Mode)") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "GitHub Wi-Fi Update") != nullptr);

    // 4. Power-off overlay renders pill badge without top POWERED OFF header
    app.on_key(avocado::HardwareKey::Power, avocado::KeyPressType::Long);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Sleep);
    TEST_CHECK(find_lbl(lv_screen_active(), "POWERED OFF  ·  Hold Power to turn on") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "AVOCADO · POWERED OFF") == nullptr);
}

static void test_datetime_footnote_back_and_lock_icon() {
    avocado::test::TempDir tmp("avocado_test_dt_fn_lock");
    const std::string book_path = make_sample_txt_book(tmp, "books/MultiPage.txt");

    auto find_lbl = [](lv_obj_t* root, const char* txt) -> lv_obj_t* {
        if (!root || !txt) return nullptr;
        std::vector<lv_obj_t*> st{root};
        while (!st.empty()) {
            lv_obj_t* o = st.back();
            st.pop_back();
            if (lv_obj_check_type(o, &lv_label_class)) {
                const char* cur = lv_label_get_text(o);
                if (cur && std::string(cur) == txt) return o;
            }
            for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i) st.push_back(lv_obj_get_child(o, i));
        }
        return nullptr;
    };

    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    hal.sim_wifi_on = false;
    avocado::AvocadoApp app(hal);
    app.init();

    // 1. Redesigned Date & Time page keeps all controls organized cleanly without overflow
    app.open_settings_category(7);
    TEST_CHECK(find_lbl(lv_screen_active(), "Date & Time") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "24h") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "12h") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Timezone") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Wi-Fi NTP Sync") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Hour (24h)") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Minute") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Day") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Month") != nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Year") != nullptr);

    lv_obj_t* btn_12h = find_lbl(lv_screen_active(), "12h");
    TEST_CHECK(btn_12h != nullptr);
    lv_obj_send_event(lv_obj_get_parent(btn_12h), LV_EVENT_CLICKED, nullptr);
    lv_obj_t* sync_lbl = find_lbl(lv_screen_active(), "Wi-Fi Off");
    TEST_CHECK(sync_lbl != nullptr);
    lv_obj_send_event(lv_obj_get_parent(sync_lbl), LV_EVENT_CLICKED, nullptr);
    TEST_CHECK(find_lbl(lv_screen_active(), "Connect Wi-Fi") != nullptr);

    // 2. Reader footnote "Back" pill persists across multiple page turns & returns cleanly,
    //    and Touch Lock renders ICON_LOCK instead of literal "[LOCK]" text in top bar.
    TEST_CHECK(app.open_book_path(book_path, false));
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Reader);

    app.on_key(avocado::HardwareKey::Boot, avocado::KeyPressType::Long);
    TEST_CHECK(hal.touch_locked());
    TEST_CHECK(find_lbl(lv_screen_active(), avocado::icons::ICON_LOCK) != nullptr);
    auto has_lock_text = [&](lv_obj_t* node) {
        std::vector<lv_obj_t*> st{node};
        while (!st.empty()) {
            lv_obj_t* o = st.back();
            st.pop_back();
            if (lv_obj_check_type(o, &lv_label_class)) {
                const char* t = lv_label_get_text(o);
                if (t && std::string(t).find("[LOCK]") != std::string::npos) return true;
            }
            for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i) st.push_back(lv_obj_get_child(o, i));
        }
        return false;
    };
    TEST_CHECK(!has_lock_text(lv_screen_active()));
    app.on_key(avocado::HardwareKey::Boot, avocado::KeyPressType::Long);
    TEST_CHECK(!hal.touch_locked());
    TEST_CHECK(find_lbl(lv_screen_active(), avocado::icons::ICON_LOCK) == nullptr);

    // Jump from page 0 to paragraph further on, turn 4 pages, Back button MUST remain visible,
    // and reading progress must stay preserved at page 0 across debounced ticks!
    app.jump_to_anchor(0, 60, true);
    TEST_CHECK(find_lbl(lv_screen_active(), "Back") != nullptr);
    for (int t = 0; t < 4; ++t) {
        app.on_key(avocado::HardwareKey::BezelNext, avocado::KeyPressType::Short);
        lv_obj_t* back_lbl = find_lbl(lv_screen_active(), "Back");
        TEST_CHECK(back_lbl != nullptr && !lv_obj_has_flag(lv_obj_get_parent(back_lbl), LV_OBJ_FLAG_HIDDEN));
    }
    app.tick(2500);
    avocado::BookProgress mid_prog;
    avocado::BookProgressStore bp_store(tmp.str() + "/metalio/e-ink/reading_state");
    if (bp_store.load(book_path, mid_prog)) {
        TEST_CHECK(mid_prog.page_idx == 0 && !mid_prog.finished);
    }
    app.reader_link_go_back();
    lv_obj_t* back_after = find_lbl(lv_screen_active(), "Back");
    TEST_CHECK(back_after == nullptr || lv_obj_has_flag(lv_obj_get_parent(back_after), LV_OBJ_FLAG_HIDDEN));

    // 3. Switching to Settings from Quickbar while Touch Lock was active leaves Settings unlocked,
    //    and opening Calculator -> Back restores Reader with open book instead of empty prompt.
    app.on_key(avocado::HardwareKey::Boot, avocado::KeyPressType::Long);
    TEST_CHECK(hal.touch_locked());
    app.handle_vertical_swipe(false);
    lv_obj_t* qb_set = find_lbl(lv_layer_top(), "Settings");
    TEST_CHECK(qb_set != nullptr);
    lv_obj_send_event(lv_obj_get_parent(qb_set), LV_EVENT_CLICKED, nullptr);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Settings);
    TEST_CHECK(!hal.touch_locked());

    app.go_back();
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Reader);
    app.handle_vertical_swipe(true);
    std::string calc_elf(128, '\0');
    calc_elf[0] = 0x7F; calc_elf[1] = 'E'; calc_elf[2] = 'L'; calc_elf[3] = 'F';
    calc_elf[4] = 1; calc_elf[5] = 1; calc_elf[16] = 3; calc_elf[18] = static_cast<char>(243);
    const std::string csha = avocado::sha256_bytes(calc_elf.data(), calc_elf.size());
    TEST_CHECK(avocado::PluginManager::install_files(
        tmp.str() + "/apps", "calculator",
        R"({"id":"calculator","name":"Calculator","version":"1.0.0","entry":"app.elf","sha256":")" + csha + "\"}",
        calc_elf));
    app.close_apps_menu(false);
    app.open_plugin_app("calculator");
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Calculator);
    app.go_back();
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Reader);
    TEST_CHECK(find_lbl(lv_screen_active(), "Open a book from Library.") == nullptr);
}

static void test_highlight_reflow_and_white_screen_guards() {
    namespace fs = std::filesystem;
    avocado::test::TempDir tmp("avocado_test_hl_reflow");
    fs::create_directories(tmp.path() / "fonts");
    if (fs::exists("simulator/sim_sdcard/fonts/UnifiedReader-AllInOne.ttf")) {
        fs::copy_file("simulator/sim_sdcard/fonts/UnifiedReader-AllInOne.ttf",
                      tmp.path() / "fonts/UnifiedReader-AllInOne.ttf");
    }
    if (fs::exists("assets/fonts/NotoSerif-Regular.ttf")) {
        fs::copy_file("assets/fonts/NotoSerif-Regular.ttf",
                      tmp.path() / "fonts/NotoSerif-Regular.ttf");
    }

    // 1. White-screen guard A: missing/corrupt fonts either fall back to a readable font (with laid-out words)
    //    or show an explicit diagnostic label rather than a blank white page.
    {
        avocado::test::TempDir nofont_tmp("avocado_test_nofont");
        nofont_tmp.write_file("fonts/UnifiedReader-AllInOne.ttf", "corrupt_font_header");
        const std::string p = make_sample_txt_book(nofont_tmp, "books/NoFont.txt");
        struct CwdGuard {
            fs::path prev;
            explicit CwdGuard(const fs::path& next) : prev(fs::current_path()) { fs::current_path(next); }
            ~CwdGuard() { fs::current_path(prev); }
        } cwd_guard(nofont_tmp.path());
        reset_lvgl_layers();
        CountingHal hal(nofont_tmp.str());
        avocado::AvocadoApp app(hal);
        app.init();
        TEST_CHECK(app.open_book_path(p, false));
        TEST_CHECK(app.current_screen() == avocado::ScreenId::Reader);
        auto find_substr = [&](lv_obj_t* root, const char* needle) -> bool {
            std::vector<lv_obj_t*> st{root};
            while (!st.empty()) {
                lv_obj_t* o = st.back(); st.pop_back();
                if (lv_obj_check_type(o, &lv_label_class)) {
                    const char* t = lv_label_get_text(o);
                    if (t && std::string(t).find(needle) != std::string::npos) return true;
                }
                for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i) st.push_back(lv_obj_get_child(o, i));
            }
            return false;
        };
        if (app.renderer_has_fonts_for_test()) {
            TEST_CHECK(app.reader_word_count() > 0);
        } else {
            TEST_CHECK(find_substr(lv_screen_active(), "No readable font"));
        }
    }

    // 2. Highlight anchors stay on the exact highlighted words across font-size increases & decreases,
    //    repagination stays on the active paragraph, and jumping to the clipping opens the new page!
    if (!fs::exists(tmp.path() / "fonts/NotoSerif-Regular.ttf")) return;
    std::string body_txt;
    for (int i = 0; i < 65; ++i) {
        body_txt += "Paragraph number " + std::to_string(i) + " contains distinctive token_marker_" +
                    std::to_string(i) + " for exact highlight tracking across font changes.\n\n";
    }
    const std::string book_path = (tmp.path() / "books/ReflowBook.txt").string();
    tmp.write_file("books/ReflowBook.txt", body_txt);

    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();
    TEST_CHECK(app.open_book_path(book_path, false));

    // Advance several pages then highlight 2 distinctive words
    app.jump_to_anchor(0, 12, false);
    const int nwords = app.reader_word_count();
    TEST_CHECK(nwords >= 6);
    int wlo = 1, whi = 3;
    app.select_reader_word_at(wlo, false);
    app.select_reader_word_at(whi, true);
    const std::string expected_hl = app.selected_reader_text();
    TEST_CHECK(!expected_hl.empty());
    app.reader_highlight_selection_for_test();
    TEST_CHECK(!app.book_progress_for_test().highlights.empty());
    const auto hl = app.book_progress_for_test().highlights[0];
    TEST_CHECK(hl.start_para >= 0 && hl.end_para >= hl.start_para);
    const int orig_page = app.reader_page_for_test();

    // Increase font size markedly so chapter reflows onto later pages
    app.set_reading_font_size_for_test(40);
    app.reader_repaginate_for_test(true);
    const int big_page = app.reader_page_for_test();
    TEST_CHECK(big_page >= orig_page);

    // Jump away to page 0, then jump to clipping: MUST land on the reflowed big_page with matching words highlighted!
    app.jump_to_chapter(0, 0);
    TEST_CHECK(app.reader_page_for_test() == 0);
    app.jump_to_clipping_in_reader(hl.chapter_idx, hl.page_idx, hl.text, hl.start_para, hl.start_para_word);
    TEST_CHECK(app.reader_page_for_test() == big_page || std::abs(app.reader_page_for_test() - big_page) <= 1);
    const auto ranges_big = app.reader_page_highlight_ranges_for_test();
    TEST_CHECK(!ranges_big.empty());
    app.select_reader_word_at(ranges_big[0].first, false);
    app.select_reader_word_at(ranges_big[0].second, true);
    TEST_CHECK(app.selected_reader_text() == expected_hl);
    app.clear_reader_selection();

    // Now decrease font size back down and verify highlight still highlights the exact same words!
    app.set_reading_font_size_for_test(18);
    app.reader_repaginate_for_test(true);
    const auto ranges_small = app.reader_page_highlight_ranges_for_test();
    TEST_CHECK(!ranges_small.empty());
    app.select_reader_word_at(ranges_small[0].first, false);
    app.select_reader_word_at(ranges_small[0].second, true);
    TEST_CHECK(app.selected_reader_text() == expected_hl);

    // 3. White-screen guard B: EPUB starting with blank cover/half-title HTML skips directly to readable chapter!
    std::string skip_epub = (tmp.path() / "books/BlankCover.epub").string();
    {
        auto wr16 = [](std::string& b, uint16_t v) {
            b.push_back(static_cast<char>(v & 0xFF));
            b.push_back(static_cast<char>((v >> 8) & 0xFF));
        };
        auto wr32 = [](std::string& b, uint32_t v) {
            for (int s = 0; s < 32; s += 8) b.push_back(static_cast<char>((v >> s) & 0xFF));
        };
        std::vector<std::pair<std::string, std::string>> entries = {
            {"mimetype", "application/epub+zip"},
            {"META-INF/container.xml",
             "<?xml version=\"1.0\"?><container version=\"1.0\"><rootfiles>"
             "<rootfile full-path=\"OEBPS/content.opf\"/></rootfiles></container>"},
            {"OEBPS/content.opf",
             "<package><metadata><dc:title>Blank Lead</dc:title></metadata><manifest>"
             "<item id=\"c0\" href=\"cover.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"c1\" href=\"blank.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "<item id=\"c2\" href=\"ch1.xhtml\" media-type=\"application/xhtml+xml\"/>"
             "</manifest><spine><itemref idref=\"c0\"/><itemref idref=\"c1\"/><itemref idref=\"c2\"/></spine></package>"},
            {"OEBPS/cover.xhtml", "<html><body><svg/></body></html>"},
            {"OEBPS/blank.xhtml", "<html><body><!-- only comment --></body></html>"},
            {"OEBPS/ch1.xhtml", "<html><body><p>Actual chapter opening text renders immediately.</p></body></html>"},
        };
        std::string zb, cd;
        uint16_t cnt = 0;
        for (const auto& [name, data] : entries) {
            uint32_t lho = static_cast<uint32_t>(zb.size());
            zb += "PK\x03\x04";
            wr16(zb, 20); wr16(zb, 0); wr16(zb, 0); wr16(zb, 0); wr16(zb, 0);
            wr32(zb, 0);
            wr32(zb, static_cast<uint32_t>(data.size()));
            wr32(zb, static_cast<uint32_t>(data.size()));
            wr16(zb, static_cast<uint16_t>(name.size()));
            wr16(zb, 0);
            zb += name + data;
            cd += "PK\x01\x02";
            wr16(cd, 20); wr16(cd, 20); wr16(cd, 0); wr16(cd, 0);
            wr16(cd, 0); wr16(cd, 0); wr32(cd, 0);
            wr32(cd, static_cast<uint32_t>(data.size()));
            wr32(cd, static_cast<uint32_t>(data.size()));
            wr16(cd, static_cast<uint16_t>(name.size()));
            wr16(cd, 0); wr16(cd, 0); wr16(cd, 0); wr16(cd, 0);
            wr32(cd, 0); wr32(cd, lho);
            cd += name;
            ++cnt;
        }
        uint32_t cd_off = static_cast<uint32_t>(zb.size());
        zb += cd + "PK\x05\x06";
        wr16(zb, 0); wr16(zb, 0); wr16(zb, cnt); wr16(zb, cnt);
        wr32(zb, static_cast<uint32_t>(cd.size()));
        wr32(zb, cd_off); wr16(zb, 0);
        std::ofstream ef(skip_epub, std::ios::binary);
        ef.write(zb.data(), static_cast<std::streamsize>(zb.size()));
    }
    TEST_CHECK(app.open_book_path(skip_epub, false));
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Reader);
    TEST_CHECK(app.reader_word_count() >= 5);
}

static void test_plugin_entry_validation_and_home_prayer() {
    avocado::test::TempDir tmp("avocado_test_home_prayer");
    reset_lvgl_layers();

    // 1. PluginManager::install_files falls back/rejects non-.elf entry like manifest.json or data.tsv
    std::string elf_bytes(64, '\0');
    elf_bytes[0] = 0x7F; elf_bytes[1] = 'E'; elf_bytes[2] = 'L'; elf_bytes[3] = 'F';
    elf_bytes[4] = 1; elf_bytes[5] = 1;
    elf_bytes[16] = 3; elf_bytes[18] = 243;  // ET_DYN + EM_RISCV
    const std::string sha = avocado::sha256_bytes(elf_bytes.data(), elf_bytes.size());
    const std::string apps_dir = tmp.str() + "/apps";
    const std::string bad_mf =
        "{\"id\":\"prayer\",\"name\":\"Prayer Times\",\"version\":\"1.0.0\",\"entry\":\"manifest.json\",\"sha256\":\"" +
        sha + "\"}";
    TEST_CHECK(avocado::PluginManager::install_files(apps_dir, "prayer", bad_mf, elf_bytes));
    const auto list = avocado::PluginManager::list_installed(apps_dir);
    TEST_CHECK(list.size() == 1);
    TEST_CHECK(list[0].elf_path == apps_dir + "/prayer/app.elf");
    std::string mf_disk;
    TEST_CHECK(avocado::read_file_str(apps_dir + "/prayer/manifest.json", mf_disk));
    TEST_CHECK(mf_disk.find("\"Prayer Times\"") != std::string::npos);

    // 2. Home screen shows Next Prayer strip when prayer plugin is installed, updates on minute tick, and hides on uninstall
    CountingHal hal(tmp.str());
    hal.use_custom_time = true;
    hal.custom_time = {2027, 1, 1, 15, 0, 0};
    avocado::AvocadoApp app(hal);
    app.init();
    app.tick(100);
    app.tick(2500);  // Boot -> Home
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);

    auto has_substr = [](lv_obj_t* obj, const char* needle) -> bool {
        std::function<bool(lv_obj_t*)> walk = [&](lv_obj_t* n) -> bool {
            if (!n) return false;
            if (lv_obj_check_type(n, &lv_label_class)) {
                const char* t = lv_label_get_text(n);
                if (t && std::strstr(t, needle) != nullptr) return true;
            }
            const uint32_t cnt = lv_obj_get_child_count(n);
            for (uint32_t i = 0; i < cnt; ++i) {
                if (walk(lv_obj_get_child(n, i))) return true;
            }
            return false;
        };
        return walk(obj);
    };

    TEST_CHECK(has_substr(lv_screen_active(), "Asr"));
    TEST_CHECK(has_substr(lv_screen_active(), "J 16:02"));
    TEST_CHECK(has_substr(lv_screen_active(), "in 47m"));

    hal.custom_time.minute = 1;
    app.tick(3500);
    TEST_CHECK(has_substr(lv_screen_active(), "in 46m"));

    // Active waqt between Adhan (15:47) and Jamat (16:02) shows Jamat countdown on Home
    hal.custom_time.minute = 52;
    app.tick(4500);
    TEST_CHECK(has_substr(lv_screen_active(), "Asr Jamat"));
    TEST_CHECK(has_substr(lv_screen_active(), "16:02"));
    TEST_CHECK(has_substr(lv_screen_active(), "in 10m"));

    // Friday keeps Dhuhr (12:03 -> 12:33) and also tracks Jumu'ah Jamat (+60m -> 13:03) on Home
    hal.custom_time.hour = 11;
    hal.custom_time.minute = 30;
    app.tick(5500);
    TEST_CHECK(has_substr(lv_screen_active(), "Dhuhr"));
    TEST_CHECK(has_substr(lv_screen_active(), "J 12:33"));

    hal.custom_time.hour = 12;
    hal.custom_time.minute = 40;
    app.tick(6500);
    TEST_CHECK(has_substr(lv_screen_active(), "Jumu'ah Jamat"));
    TEST_CHECK(has_substr(lv_screen_active(), "13:03"));
    TEST_CHECK(has_substr(lv_screen_active(), "in 23m"));

    // Unsynced pre-2024 RTC falls back cleanly to static offline Home strip instead of hiding
    hal.custom_time.year = 2020;
    hal.custom_time.minute = 41;
    app.tick(7500);
    TEST_CHECK(has_substr(lv_screen_active(), "Daily Salah"));

    TEST_CHECK(app.uninstall_plugin("prayer"));
    app.open_plugin_store();
    app.go_back();
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Home);
    TEST_CHECK(!has_substr(lv_screen_active(), "Jumu'ah Jamat"));
}

static void test_sleep_sd_park_failure_resumes_book() {
    const std::string epub_src = "simulator/sim_sdcard/books/quran_en.epub";
    if (!std::filesystem::exists(epub_src)) return;

    avocado::test::TempDir tmp("avocado_test_sdpark_fail");
    std::filesystem::create_directories(tmp.path() / "books");
    std::string book_path = (tmp.path() / "books" / "quran_en.epub").string();
    std::filesystem::copy_file(epub_src, book_path);

    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    hal.sim_fail_sd_park = true;
    avocado::AvocadoApp app(hal);
    app.init();
    TEST_CHECK(app.open_book_path(book_path, false));
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Reader);

    // Enter Sleep, cross 15s SD-park window with park failing, then wake up -> Reader still turns chapters cleanly!
    app.tick(200);
    app.on_key(avocado::HardwareKey::Power, avocado::KeyPressType::Short);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Sleep);
    app.tick(500);
    app.tick(16000);
    TEST_CHECK(hal.sd_park_calls >= 1);
    // Repeated SD park failures cap retry streak and return 30s deep idle rather than spinning at 200ms
    app.tick(22000);
    app.tick(33000);
    TEST_CHECK(hal.sd_park_calls == 3);
    TEST_CHECK(app.suggested_idle_ms() == 30000u);

    app.on_key(avocado::HardwareKey::Power, avocado::KeyPressType::Short);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Reader);
    app.jump_to_anchor(1, 0, false);
    app.on_key(avocado::HardwareKey::BezelNext, avocado::KeyPressType::Short);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Reader);
}

static void test_audit15_snappiness_and_bounds() {
    const std::string epub_src = "simulator/sim_sdcard/books/quran_en.epub";
    if (!std::filesystem::exists(epub_src)) return;

    avocado::test::TempDir tmp("avocado_test_audit15");
    std::filesystem::create_directories(tmp.path() / "books");
    std::filesystem::copy_file(epub_src, tmp.path() / "books" / "book1.epub");
    std::filesystem::copy_file(epub_src, tmp.path() / "books" / "book2.epub");

    reset_lvgl_layers();
    CountingHal hal(tmp.str());
    avocado::AvocadoApp app(hal);
    app.init();

    auto has_substr = [](lv_obj_t* obj, const char* needle) -> bool {
        std::function<bool(lv_obj_t*)> walk = [&](lv_obj_t* n) -> bool {
            if (!n) return false;
            if (lv_obj_check_type(n, &lv_label_class)) {
                const char* t = lv_label_get_text(n);
                if (t && std::strstr(t, needle) != nullptr) return true;
            }
            for (uint32_t i = 0; i < lv_obj_get_child_count(n); ++i) {
                if (walk(lv_obj_get_child(n, i))) return true;
            }
            return false;
        };
        return walk(obj);
    };
    auto find_btn = [&](lv_obj_t* root_obj, const char* needle) -> lv_obj_t* {
        std::vector<lv_obj_t*> stack = {root_obj};
        while (!stack.empty()) {
            lv_obj_t* cur = stack.back();
            stack.pop_back();
            if (!cur) continue;
            if (lv_obj_check_type(cur, &lv_button_class) && has_substr(cur, needle)) return cur;
            for (uint32_t c = 0; c < lv_obj_get_child_count(cur); ++c) {
                stack.push_back(lv_obj_get_child(cur, c));
            }
        }
        return nullptr;
    };

    // 1. QuickBar toggles update action tiles in-place and close_quickbar doesn't poll HAL battery
    app.tick(200);
    app.toggle_quickbar();
    TEST_CHECK(app.quickbar_open());
    const int bat_before = hal.battery_poll_calls;
    lv_obj_t* mode_btn = find_btn(lv_layer_top(), "Full Mode");
    TEST_CHECK(mode_btn != nullptr);
    if (mode_btn) {
        lv_obj_t* parent_grid = lv_obj_get_parent(mode_btn);
        lv_obj_send_event(mode_btn, LV_EVENT_CLICKED, nullptr);
        TEST_CHECK(app.quickbar_open());
        TEST_CHECK(lv_obj_get_parent(mode_btn) == parent_grid);
        TEST_CHECK(has_substr(mode_btn, "Light Mode"));
    }
    app.toggle_quickbar();
    TEST_CHECK(!app.quickbar_open());
    TEST_CHECK(hal.battery_poll_calls == bat_before);

    // 2. Cycling recents on Home swaps hero card in-place without triggering a screen change
    app.tick(300);
    hal.reset_counters();
    if (app.home_recent_index() == 0) {
        const int before_idx = app.home_recent_index();
        app.home_cycle_recent(+1);
        TEST_CHECK(hal.screen_change_calls == 0);
        if (before_idx != app.home_recent_index()) {
            app.home_cycle_recent(-1);
            TEST_CHECK(app.home_recent_index() == before_idx);
        }
    }

    // 3. Boundary < Chapter button at chapter 0 must be disabled
    hal.cpu_boost_activations = 0;
    TEST_CHECK(app.open_book_path((tmp.path() / "books" / "book1.epub").string(), false));
    TEST_CHECK(hal.cpu_boost_activations > 0 && hal.cpu_boost_depth == 0);
    TEST_CHECK(app.current_screen() == avocado::ScreenId::Reader);
    app.jump_to_chapter(0, 0);
    app.open_reader_controls();
    lv_obj_t* prev_ch_btn = find_btn(lv_layer_top(), "Chapter");
    TEST_CHECK(prev_ch_btn != nullptr);
    if (prev_ch_btn) {
        TEST_CHECK(!lv_obj_has_flag(prev_ch_btn, LV_OBJ_FLAG_CLICKABLE));
    }

    // 4. StatusLines toggles update pills in-place without rebuilding the modal
    app.open_reader_status_lines();
    lv_obj_t* prog_pill = find_btn(lv_layer_top(), "Progress:");
    TEST_CHECK(prog_pill != nullptr);
    if (prog_pill) {
        lv_obj_t* pill_row = lv_obj_get_parent(prog_pill);
        lv_obj_send_event(prog_pill, LV_EVENT_CLICKED, nullptr);
        TEST_CHECK(lv_obj_get_parent(prog_pill) == pill_row);
    }
    app.go_back();

    // 5. After background pre-cache drains, suggested_idle_ms() stays > 10ms and CPU boost stays balanced
    for (int t = 1; t <= 40; ++t) app.tick(500u + static_cast<uint32_t>(t) * 50u);
    TEST_CHECK(app.suggested_idle_ms() > 10u);
    TEST_CHECK(hal.cpu_boost_depth == 0);
}

int main() {
    lv_init();
    lv_display_t* disp = lv_display_create(avocado::kDisplayWidth, avocado::kDisplayHeight);
    static std::vector<uint8_t> draw_buf(avocado::kDisplayWidth * 64 * 4, 0);
    lv_display_set_buffers(disp, draw_buf.data(), nullptr, draw_buf.size(), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, [](lv_display_t* d, const lv_area_t*, uint8_t*) {
        lv_display_flush_ready(d);
    });

    TEST_CASE("aa_defaults_and_scope_sync", test_aa_defaults_and_scope_sync);
    TEST_CASE("cached_library_open_and_nav_direction", test_cached_library_open_and_nav_direction);
    TEST_CASE("modal_switches_and_toc_bounds", test_modal_switches_and_toc_bounds);
    TEST_CASE("interval_zero_and_reader_battery_poll", test_interval_zero_and_reader_battery_poll);
    TEST_CASE("companion_settings_thread_safety", test_companion_settings_thread_safety);
    TEST_CASE("separate_button_and_touch_haptics", test_separate_button_and_touch_haptics);
    TEST_CASE("reader_exit_requests_clean_gc", test_reader_exit_requests_clean_gc);
    TEST_CASE("face_down_auto_sleep_and_usb_eject_loading", test_face_down_auto_sleep_and_usb_eject_loading);
    TEST_CASE("touch_lock_and_plugin_manager", test_touch_lock_and_plugin_manager);
    TEST_CASE("companion_api_tick_and_digests", test_companion_api_tick_and_digests);
    TEST_CASE("transfer_open_wifi_and_saved_networks", test_transfer_open_wifi_and_saved_networks);
    TEST_CASE("highlights_app_delete_button_touch", test_highlights_app_delete_button_touch);
    TEST_CASE("companion_sync_state_move_and_legacy_path", test_companion_sync_state_move_and_legacy_path);
    TEST_CASE("power_settings_layout_and_sync_fixes", test_power_settings_layout_and_sync_fixes);
    TEST_CASE("library_caching_and_app_drawer", test_library_caching_and_app_drawer);
    TEST_CASE("plugin_prompt_and_error_recovery", test_plugin_prompt_and_error_recovery);
    TEST_CASE("drawer_customize_swipes_and_cleanup", test_drawer_customize_swipes_and_cleanup);
    TEST_CASE("datetime_footnote_back_and_lock_icon", test_datetime_footnote_back_and_lock_icon);
    TEST_CASE("highlight_reflow_and_white_screen_guards", test_highlight_reflow_and_white_screen_guards);
    TEST_CASE("plugin_entry_validation_and_home_prayer", test_plugin_entry_validation_and_home_prayer);
    TEST_CASE("sleep_sd_park_failure_resumes_book", test_sleep_sd_park_failure_resumes_book);
    TEST_CASE("audit15_snappiness_and_bounds", test_audit15_snappiness_and_bounds);

    reset_lvgl_layers();
    lv_deinit();
    return avocado::test::finish("test_app_refresh");
}

#pragma once

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <unistd.h>
#include <vector>

#include "avocado/hal/avocado_hal.h"

namespace avocado::test {

struct TestStats {
    int passed = 0;
    int failed = 0;
};

inline TestStats& stats() {
    static TestStats s;
    return s;
}

inline void fail_check(const char* file, int line, const char* expr) {
    std::fprintf(stderr, "FAIL [%s:%d]: %s\n", file, line, expr);
    ++stats().failed;
    std::exit(1);
}

#define TEST_CHECK(expr)                                                     \
    do {                                                                     \
        if (!(expr)) ::avocado::test::fail_check(__FILE__, __LINE__, #expr); \
        else ++::avocado::test::stats().passed;                              \
    } while (0)

#define TEST_CASE(name, body) \
    do {                      \
        body();               \
        std::printf("  ok  %s\n", (name)); \
    } while (0)

inline int finish(const char* suite_name) {
    std::printf("PASS: %s (%d assertions)\n", suite_name, stats().passed);
    return stats().failed == 0 ? 0 : 1;
}

// RAII isolated temporary directory safe for parallel/repeated test runs.
class TempDir {
public:
    explicit TempDir(const char* prefix) {
        const auto ns = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() /
                (std::string(prefix) + "_" + std::to_string(static_cast<long long>(::getpid())) +
                 "_" + std::to_string(static_cast<long long>(ns)));
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    const std::filesystem::path& path() const { return path_; }
    std::string str() const { return path_.string(); }

    void write_file(const std::string& rel, const std::string& content) const {
        auto p = path_ / rel;
        std::filesystem::create_directories(p.parent_path());
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
    }

private:
    std::filesystem::path path_;
};

// Minimal reusable Hal stub for unit tests (override only what a test needs).
class StubHal : public avocado::Hal {
public:
    void set_frontlight(const avocado::FrontlightState&) override {}
    avocado::FrontlightState get_frontlight() const override { return {}; }
    void request_full_refresh() override {}
    void set_refresh_mode(avocado::RefreshMode) override {}
    void set_wifi_enabled(bool) override {}
    bool wifi_enabled() const override { return true; }
    std::string wifi_ssid() const override { return "TestWiFi"; }
    std::string local_ip() const override { return "127.0.0.1"; }
    void set_bt_audio_mode(avocado::BtAudioMode) override {}
    avocado::BtAudioMode bt_audio_mode() const override { return avocado::BtAudioMode::Off; }
    std::string bt_audio_device() const override { return ""; }
    void set_ble_pager_enabled(bool) override {}
    bool ble_pager_enabled() const override { return false; }
    std::string ble_pager_name() const override { return ""; }
    std::string sd_root() const override { return ""; }
    avocado::RtcDateTime get_time() const override { return {}; }
    bool set_time(const avocado::RtcDateTime&) override { return true; }
    avocado::BatteryState get_battery() const override { return {}; }
    void trigger_haptic(uint16_t) override {}
    void enter_sleep() override {}
    void power_off() override {}
    void log(const char*, const std::string&) override {}
};

}  // namespace avocado::test

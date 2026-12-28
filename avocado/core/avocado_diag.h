#pragma once

#include <cstdint>
#include <string>

namespace avocado {

enum class LogLevel : uint8_t {
    Info = 0,
    Warn,
    Error,
};

// Minimal zero-overhead crash reporter + error-only rotating SD log.
// - No RAM ring buffer, no background thread, no per-info disk writes.
// - Lock-free static breadcrumbs read by an async-signal-safe POSIX crash handler
//   to write /settings/crash_report.txt on fatal signals (SIGSEGV/ABRT/BUS/FPE/ILL).
// - Only warnings & errors append to /settings/avocado.log (auto-rotated at 32 KB).
class DiagLogger {
public:
    static constexpr uint64_t kMaxLogBytes = 32u * 1024u;

    DiagLogger() = default;

    void init(std::string settings_dir, bool install_signals = true);
    void log(LogLevel level, const char* tag, const std::string& msg, uint32_t uptime_sec = 0);
    void log_auto(const char* tag, const std::string& msg, uint32_t uptime_sec = 0);

    // Lock-free crash breadcrumbs (read by signal handler with zero allocation)
    static void set_breadcrumb(const char* screen_name, const char* context_detail = "");
    static void set_uptime_sec(uint32_t sec);

    bool has_crash_report() const;
    std::string read_crash_report() const;
    bool clear_crash_report();
    bool write_test_crash_report(const char* reason);
    void clear_logs();

    std::string log_path() const { return settings_dir_.empty() ? "" : (settings_dir_ + "/avocado.log"); }
    std::string crash_path() const { return settings_dir_.empty() ? "" : (settings_dir_ + "/crash_report.txt"); }

private:
    void append_disk(LogLevel level, const char* tag, const std::string& msg, uint32_t uptime_sec);

    std::string settings_dir_;
};

}  // namespace avocado

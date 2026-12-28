#include "avocado/core/avocado_diag.h"
#include "avocado/core/avocado_paths.h"

#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace avocado {

namespace {

// Async-signal-safe fixed static buffers (zero heap allocation, zero locks in handler)
char g_crash_path[256] = {};
char g_bc_screen[64] = "Boot";
char g_bc_detail[128] = "";
char g_last_err[160] = "";
std::atomic<uint32_t> g_uptime_sec{0};

void copy_cstr(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    for (; i + 1 < cap && src[i] != '\0'; ++i) dst[i] = src[i];
    dst[i] = '\0';
}

#ifndef AVOCADO_TARGET_ESP32S31
void write_all_fd(int fd, const char* s) {
    if (fd < 0 || !s) return;
    size_t len = 0;
    while (s[len] != '\0') ++len;
    if (len > 0) {
        ssize_t r = ::write(fd, s, len);
        (void)r;
    }
}

void write_uint_fd(int fd, uint32_t v) {
    char buf[16];
    int n = 0;
    if (v == 0) {
        buf[n++] = '0';
    } else {
        char rev[16];
        int r = 0;
        while (v > 0 && r < 15) {
            rev[r++] = static_cast<char>('0' + (v % 10));
            v /= 10;
        }
        while (r > 0) buf[n++] = rev[--r];
    }
    buf[n] = '\0';
    write_all_fd(fd, buf);
}

const char* sig_name(int sig) {
    switch (sig) {
        case SIGSEGV: return "SIGSEGV (Segmentation fault)";
        case SIGABRT: return "SIGABRT (Abort)";
        case SIGBUS: return "SIGBUS (Bus error)";
        case SIGFPE: return "SIGFPE (Arithmetic exception)";
        case SIGILL: return "SIGILL (Illegal instruction)";
        default: return "SIGNAL";
    }
}

void crash_signal_handler(int sig) {
    if (g_crash_path[0] != '\0') {
        int fd = ::open(g_crash_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            write_all_fd(fd, "=== Avocado OS Crash Report ===\n");
            write_all_fd(fd, "Signal: ");
            write_all_fd(fd, sig_name(sig));
            write_all_fd(fd, "\nUptime(s): ");
            write_uint_fd(fd, g_uptime_sec.load(std::memory_order_relaxed));
            write_all_fd(fd, "\nScreen: ");
            write_all_fd(fd, g_bc_screen);
            write_all_fd(fd, "\nContext: ");
            write_all_fd(fd, g_bc_detail);
            write_all_fd(fd, "\nLastError: ");
            write_all_fd(fd, g_last_err);
            write_all_fd(fd, "\n");
            ::fsync(fd);
            ::close(fd);
        }
    }
    ::signal(sig, SIG_DFL);
    ::raise(sig);
}
#endif

}  // namespace

void DiagLogger::init(std::string settings_dir, bool install_signals) {
    settings_dir_ = std::move(settings_dir);
    std::error_code ec;
    if (!settings_dir_.empty()) {
        fs::create_directories(settings_dir_, ec);
        copy_cstr(g_crash_path, sizeof(g_crash_path), crash_path().c_str());
    }
#ifndef AVOCADO_TARGET_ESP32S31
    if (install_signals) {
        struct sigaction sa{};
        sa.sa_handler = crash_signal_handler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESETHAND;
        ::sigaction(SIGSEGV, &sa, nullptr);
        ::sigaction(SIGABRT, &sa, nullptr);
        ::sigaction(SIGBUS, &sa, nullptr);
        ::sigaction(SIGFPE, &sa, nullptr);
        ::sigaction(SIGILL, &sa, nullptr);
    }
#else
    (void)install_signals;
#endif
}

void DiagLogger::set_breadcrumb(const char* screen_name, const char* context_detail) {
    copy_cstr(g_bc_screen, sizeof(g_bc_screen), screen_name ? screen_name : "");
    copy_cstr(g_bc_detail, sizeof(g_bc_detail), context_detail ? context_detail : "");
}

void DiagLogger::set_uptime_sec(uint32_t sec) {
    g_uptime_sec.store(sec, std::memory_order_relaxed);
}

void DiagLogger::log(LogLevel level, const char* tag, const std::string& msg, uint32_t uptime_sec) {
    // Zero disk writes for routine Info events — only Warn/Error hit microSD flash
    if (level == LogLevel::Info) return;
    uint32_t ts = uptime_sec > 0 ? uptime_sec : g_uptime_sec.load(std::memory_order_relaxed);
    std::string clean = msg;
    for (char& c : clean) {
        if (c == '\n' || c == '\r') c = ' ';
    }
    std::string line = std::string("[") + (tag ? tag : "sys") + "] " + clean;
    copy_cstr(g_last_err, sizeof(g_last_err), line.c_str());
    append_disk(level, tag ? tag : "sys", clean, ts);
}

void DiagLogger::log_auto(const char* tag, const std::string& msg, uint32_t uptime_sec) {
    std::string low = msg;
    std::transform(low.begin(), low.end(), low.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (low.find("fail") != std::string::npos || low.find("error") != std::string::npos ||
        low.find("crash") != std::string::npos || low.find("corrupt") != std::string::npos) {
        log(LogLevel::Error, tag, msg, uptime_sec);
    } else if (low.find("warn") != std::string::npos || low.find("timeout") != std::string::npos ||
               low.find("short") != std::string::npos || low.find("clamp") != std::string::npos) {
        log(LogLevel::Warn, tag, msg, uptime_sec);
    }
}

void DiagLogger::append_disk(LogLevel level, const char* tag, const std::string& msg, uint32_t uptime_sec) {
    if (settings_dir_.empty()) return;
    std::string path = settings_dir_ + "/avocado.log";
    std::error_code ec;
    uint64_t cur_sz = fs::exists(path, ec) ? fs::file_size(path, ec) : 0;
    if (cur_sz >= kMaxLogBytes) {
        atomic_replace_file(path, path + ".prev");
    }
    std::ofstream f(path, std::ios::app);
    if (!f.good()) return;
    char buf[40];
    std::snprintf(buf, sizeof(buf), "[%05us][%s][%-9s] ",
                  static_cast<unsigned>(uptime_sec), level == LogLevel::Error ? "ERR" : "WRN", tag);
    f << buf << msg << "\n";
}

bool DiagLogger::has_crash_report() const {
    std::error_code ec;
    std::string p = crash_path();
    return !p.empty() && fs::exists(p, ec) && fs::file_size(p, ec) > 0;
}

std::string DiagLogger::read_crash_report() const {
    std::string p = crash_path();
    if (p.empty()) return "";
    std::ifstream f(p);
    if (!f.good()) return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool DiagLogger::clear_crash_report() {
    std::error_code ec;
    std::string p = crash_path();
    if (p.empty()) return false;
    return fs::remove(p, ec) && !ec;
}

bool DiagLogger::write_test_crash_report(const char* reason) {
    std::string p = crash_path();
    if (p.empty()) return false;
    std::ofstream f(p, std::ios::trunc);
    if (!f.good()) return false;
    f << "=== Avocado OS Crash Report ===\n"
      << "Signal: " << (reason ? reason : "Self-Test") << "\n"
      << "Uptime(s): " << g_uptime_sec.load(std::memory_order_relaxed) << "\n"
      << "Screen: " << g_bc_screen << "\n"
      << "Context: " << g_bc_detail << "\n"
      << "LastError: " << g_last_err << "\n";
    return f.good();
}

void DiagLogger::clear_logs() {
    if (settings_dir_.empty()) return;
    std::error_code ec;
    std::string p = settings_dir_ + "/avocado.log";
    fs::remove(p, ec);
    fs::remove(p + ".prev", ec);
}

}  // namespace avocado

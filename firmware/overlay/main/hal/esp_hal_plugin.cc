#include "hal/esp_hal_internal.h"
#include "avocado/ui/apps/plugin_lvgl_host.h"
#include "avocado/core/avocado_util.h"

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

#include <cstdio>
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

esp_elf_t s_elf{};
bool s_elf_initialized = false;
std::mutex s_elf_mu;

void close_elf_locked() {
    PluginLvglHost::instance().cleanup_session(false);
    if (s_elf_initialized) {
        esp_elf_deinit(&s_elf);
        s_elf_initialized = false;
    }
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
                              const void* icon_sm, const void* xl, const void* icon_lg,
                              bool clock_24h) {
    PluginLvglHost::instance().set_fonts(xs, sm, md, lg, icon_sm, xl, icon_lg, clock_24h);
}

void EspHal::set_plugin_prompt_handler(std::function<void(PluginTextPrompt)> fn) {
    PluginLvglHost::instance().set_prompt_handler(std::move(fn));
}

void EspHal::close_plugin() {
    std::lock_guard<std::mutex> lk(s_elf_mu);
    close_elf_locked();
    PluginLvglHost::instance().set_prompt_handler(nullptr);
}

void EspHal::tick_plugin() {
    PluginLvglHost::instance().dispatch_tick();
}

bool EspHal::consume_plugin_exit_request() {
    return PluginLvglHost::instance().consume_exit_request();
}

bool EspHal::launch_plugin(const std::string& elf_path, void* lv_root, int w, int h,
                           std::string* err_out) {
    std::unique_lock<std::mutex> lk(s_elf_mu);
    close_elf_locked();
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
    std::unique_ptr<uint8_t, decltype(&std::free)> buf(
        static_cast<uint8_t*>(std::malloc(static_cast<size_t>(sz))), std::free);
    if (!buf) {
        std::fclose(fp);
        if (err_out) *err_out = "Out of memory loading plugin ELF";
        return false;
    }
    const size_t rd = std::fread(buf.get(), 1, static_cast<size_t>(sz), fp);
    std::fclose(fp);
    if (rd != static_cast<size_t>(sz)) {
        if (err_out) *err_out = "Failed reading ELF";
        return false;
    }
    const uint8_t* elf_bytes = buf.get();
    if (elf_bytes[0] != 0x7Fu || elf_bytes[1] != 'E' || elf_bytes[2] != 'L' || elf_bytes[3] != 'F' ||
        elf_bytes[4] != 1u || elf_bytes[5] != 1u ||
        (static_cast<uint16_t>(elf_bytes[18]) | (static_cast<uint16_t>(elf_bytes[19]) << 8)) != 243u) {
        if (err_out) *err_out = "Invalid RISC-V ELF32 binary";
        return false;
    }

    const std::string expected_sha = read_plugin_manifest_sha256(elf_path);
    if (expected_sha.empty()) {
        if (err_out) *err_out = "Missing or invalid plugin SHA-256 in manifest.json";
        return false;
    }
    const std::string actual_sha = sha256_bytes(elf_bytes, static_cast<size_t>(sz));
    if (!ct_equal_hex(actual_sha, expected_sha)) {
        if (err_out) *err_out = "Plugin SHA-256 mismatch — execution blocked";
        return false;
    }

    std::call_once(s_plugin_syms_once, []() { esp_elf_register_symbol(kPluginSyms); });
    if (esp_elf_init(&s_elf) != 0) {
        if (err_out) *err_out = "esp_elf_init failed";
        return false;
    }
    s_elf_initialized = true;
    if (esp_elf_relocate(&s_elf, elf_bytes, static_cast<size_t>(sz)) != 0) {
        close_elf_locked();
        if (err_out) *err_out = "esp_elf_relocate failed";
        return false;
    }
    buf.reset();

    avocado_plugin_api_t* api_ptr = nullptr;
    if (!PluginLvglHost::instance().prepare_session(this, elf_path, lv_root, w, h, &api_ptr)) {
        close_elf_locked();
        if (err_out) *err_out = "Failed initializing plugin session";
        return false;
    }

    char* argv[1] = {reinterpret_cast<char*>(api_ptr)};
    esp_elf_t* elf_ptr = &s_elf;
    lk.unlock();
    const int rc = esp_elf_request(elf_ptr, 0, 1, argv);
    if (rc != 0) {
        lk.lock();
        close_elf_locked();
        if (err_out) *err_out = "Plugin entry returned error";
        return false;
    }
    return true;
}

}  // namespace avocado

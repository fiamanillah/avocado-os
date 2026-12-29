#include "avocado/engine/plugins/plugin_manager.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace avocado {

namespace {

constexpr size_t kMaxPluginElfBytes = 512u * 1024u;
constexpr size_t kMaxPluginManifestBytes = 8192u;

bool is_valid_riscv32_elf_header(const std::string& elf_bytes) {
    if (elf_bytes.size() < 52u || elf_bytes.size() > kMaxPluginElfBytes) return false;
    const auto* b = reinterpret_cast<const uint8_t*>(elf_bytes.data());
    if (b[0] != 0x7Fu || b[1] != 'E' || b[2] != 'L' || b[3] != 'F') return false;
    if (b[4] != 1u || b[5] != 1u) return false;  // ELFCLASS32, ELFDATA2LSB
    const uint16_t e_type = static_cast<uint16_t>(b[16]) | (static_cast<uint16_t>(b[17]) << 8);
    const uint16_t e_machine = static_cast<uint16_t>(b[18]) | (static_cast<uint16_t>(b[19]) << 8);
    if ((e_type != 2u && e_type != 3u) || e_machine != 243u) return false;  // ET_EXEC/ET_DYN + EM_RISCV
    return true;
}

bool write_temp_file(const std::string& path, const std::string& data) {
    return write_file_str(path, data);
}

std::string clean_plugin_id(const std::string& raw) {
    if (raw.find("..") != std::string::npos || raw.find('/') != std::string::npos ||
        raw.find('\\') != std::string::npos) {
        return "";
    }
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_') {
            out.push_back(c);
        }
    }
    return out;
}

std::string clean_entry_name(const std::string& raw) {
    if (raw.empty() || raw.find("..") != std::string::npos ||
        raw.find('/') != std::string::npos || raw.find('\\') != std::string::npos) {
        return "";
    }
    return raw;
}

bool read_file_str_local(const std::string& path, std::string& out) {
    return read_file_str(path, out);
}

}  // namespace

std::vector<PluginInfo> PluginManager::list_installed(const std::string& apps_dir) {
    std::vector<PluginInfo> res;
    std::error_code ec;
    if (!fs::exists(apps_dir, ec) || !fs::is_directory(apps_dir, ec)) return res;

    for (fs::directory_iterator it(apps_dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code iec;
        if (!it->is_directory(iec)) continue;
        const std::string dir = it->path().string();
        const std::string id = clean_plugin_id(it->path().filename().string());
        if (id.empty()) continue;

        std::string mj;
        if (!read_file_str_local(dir + "/manifest.json", mj)) continue;

        PluginInfo info;
        info.id = id;
        info.dir_path = dir;
        json_extract_str(mj, "name", info.name);
        json_extract_str(mj, "version", info.version);
        json_extract_str(mj, "description", info.description);
        json_extract_str(mj, "sha256", info.sha256);
        std::string entry = "app.elf";
        json_extract_str(mj, "entry", entry);
        entry = clean_entry_name(entry);
        if (entry.empty()) entry = "app.elf";
        info.elf_path = dir + "/" + entry;
        if (!fs::exists(info.elf_path, iec)) continue;
        if (info.name.empty()) info.name = info.id;
        if (info.version.empty()) info.version = "1.0";
        res.push_back(std::move(info));
    }
    std::sort(res.begin(), res.end(), [](const PluginInfo& a, const PluginInfo& b) {
        return a.name < b.name;
    });
    return res;
}

bool PluginManager::install_files(const std::string& apps_dir, const std::string& raw_id,
                                  const std::string& manifest_json, const std::string& elf_bytes,
                                  std::string* err_out) {
    const std::string id = clean_plugin_id(raw_id);
    if (id.empty()) {
        if (err_out) *err_out = "Invalid plugin id";
        return false;
    }
    if (manifest_json.empty() || manifest_json.size() > kMaxPluginManifestBytes) {
        if (err_out) *err_out = "Invalid plugin manifest size";
        return false;
    }
    if (!is_valid_riscv32_elf_header(elf_bytes)) {
        if (err_out) *err_out = "Invalid RISC-V ELF plugin binary";
        return false;
    }
    std::string expected_sha;
    if (!json_extract_str(manifest_json, "sha256", expected_sha) || !is_valid_sha256_hex(expected_sha)) {
        if (err_out) *err_out = "Plugin manifest missing valid SHA-256 digest";
        return false;
    }
    const std::string actual_sha = sha256_bytes(elf_bytes.data(), elf_bytes.size());
    if (!ct_equal_hex(actual_sha, expected_sha)) {
        if (err_out) *err_out = "Plugin SHA-256 verification failed";
        return false;
    }
    std::error_code ec;
    const std::string pdir = apps_dir + "/" + id;
    fs::create_directories(pdir, ec);
    if (ec) {
        if (err_out) *err_out = "Cannot create plugin directory";
        return false;
    }
    std::string entry = "app.elf";
    json_extract_str(manifest_json, "entry", entry);
    entry = clean_entry_name(entry);
    if (entry.empty()) entry = "app.elf";

    // Remove stale previous entry binary if manifest entry filename changed across upgrade
    std::string prev_mj;
    if (read_file_str(pdir + "/manifest.json", prev_mj)) {
        std::string prev_entry = "app.elf";
        json_extract_str(prev_mj, "entry", prev_entry);
        prev_entry = clean_entry_name(prev_entry);
        if (!prev_entry.empty() && prev_entry != entry) {
            fs::remove(pdir + "/" + prev_entry, ec);
        }
    }

    const std::string tmp_elf = pdir + "/" + entry + ".tmp";
    const std::string dst_elf = pdir + "/" + entry;
    const std::string tmp_mf = pdir + "/manifest.json.tmp";
    const std::string dst_mf = pdir + "/manifest.json";

    if (!write_temp_file(tmp_elf, elf_bytes) || !atomic_replace_file(tmp_elf, dst_elf)) {
        fs::remove(tmp_elf, ec);
        if (err_out) *err_out = "Failed writing ELF binary";
        return false;
    }
    if (!write_temp_file(tmp_mf, manifest_json) || !atomic_replace_file(tmp_mf, dst_mf)) {
        fs::remove(tmp_mf, ec);
        if (err_out) *err_out = "Failed writing manifest.json";
        return false;
    }
    return true;
}

bool PluginManager::remove_plugin(const std::string& apps_dir, const std::string& raw_id) {
    const std::string id = clean_plugin_id(raw_id);
    if (id.empty()) return false;
    std::error_code ec;
    return fs::remove_all(apps_dir + "/" + id, ec) > 0 && !ec;
}

std::vector<RemotePluginEntry> PluginManager::parse_catalog_json(const std::string& json) {
    std::vector<RemotePluginEntry> out;
    size_t lb = json_find_key_value(json, "plugins");
    size_t start_pos = (lb != std::string::npos && lb < json.size() && json[lb] == '[') ? (lb + 1) : 0;
    if (start_pos == 0) {
        const size_t arr = json.find('[');
        if (arr != std::string::npos) start_pos = arr + 1;
    }
    json_for_each_object(json, start_pos, [&](std::string_view sv) {
        std::string obj(sv);
        RemotePluginEntry e;
        json_extract_str(obj, "id", e.id);
        json_extract_str(obj, "name", e.name);
        json_extract_str(obj, "version", e.version);
        json_extract_str(obj, "description", e.description);
        json_extract_str(obj, "elf_url", e.elf_url);
        json_extract_str(obj, "manifest_url", e.manifest_url);
        json_extract_str(obj, "sha256", e.sha256);
        e.id = clean_plugin_id(e.id);
        if (!e.manifest_url.empty() && !is_https_url(e.manifest_url)) {
            e.manifest_url.clear();
        }
        if (!e.id.empty() && is_https_url(e.elf_url)) {
            if (e.name.empty()) e.name = e.id;
            out.push_back(std::move(e));
        }
    });
    return out;
}

}  // namespace avocado

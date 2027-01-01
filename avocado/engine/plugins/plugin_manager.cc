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
    if (raw.empty() || raw.front() == '.' ||
        raw.find("..") != std::string::npos ||
        raw.find('/') != std::string::npos || raw.find('\\') != std::string::npos) {
        return "";
    }
    if (raw.size() <= 4 || raw.compare(raw.size() - 4, 4, ".elf") != 0) {
        return "";
    }
    return raw;
}

}  // namespace

int PluginManager::compare_semver(const std::string& a, const std::string& b) {
    auto next_part = [](const std::string& s, size_t& pos) -> int {
        while (pos < s.size() && (s[pos] == 'v' || s[pos] == 'V' || s[pos] == '.')) ++pos;
        if (pos >= s.size()) return 0;
        int val = 0;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
            if (val < 100000) val = val * 10 + (s[pos] - '0');
            ++pos;
        }
        while (pos < s.size() && s[pos] != '.') ++pos;
        return val;
    };
    size_t pa = 0, pb = 0;
    for (int i = 0; i < 4; ++i) {
        const int va = next_part(a, pa);
        const int vb = next_part(b, pb);
        if (va != vb) return (va < vb) ? -1 : 1;
        if (pa >= a.size() && pb >= b.size()) break;
    }
    return 0;
}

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
        if (!read_file_str(dir + "/manifest.json", mj)) continue;

        PluginInfo info;
        info.id = id;
        info.dir_path = dir;
        json_extract_str(mj, "name", info.name);
        json_extract_str(mj, "version", info.version);
        json_extract_str(mj, "description", info.description);
        json_extract_str(mj, "icon", info.icon);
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
    const std::string bak_elf = pdir + "/" + entry + ".bak";
    const std::string tmp_mf = pdir + "/manifest.json.tmp";
    const std::string dst_mf = pdir + "/manifest.json";

    if (!write_file_str(tmp_elf, elf_bytes) || !write_file_str(tmp_mf, manifest_json)) {
        fs::remove(tmp_elf, ec);
        fs::remove(tmp_mf, ec);
        if (err_out) *err_out = "Failed staging plugin files";
        return false;
    }
    const bool had_dst_elf = fs::exists(dst_elf, ec);
    if (had_dst_elf && !atomic_replace_file(dst_elf, bak_elf)) {
        fs::remove(tmp_elf, ec);
        fs::remove(tmp_mf, ec);
        fs::remove(bak_elf, ec);
        if (err_out) *err_out = "Failed backing up ELF binary";
        return false;
    }
    if (!atomic_replace_file(tmp_elf, dst_elf)) {
        fs::remove(tmp_elf, ec);
        fs::remove(tmp_mf, ec);
        if (had_dst_elf && fs::exists(bak_elf, ec)) {
            atomic_replace_file(bak_elf, dst_elf);
        }
        fs::remove(bak_elf, ec);
        if (err_out) *err_out = "Failed writing ELF binary";
        return false;
    }
    if (!atomic_replace_file(tmp_mf, dst_mf)) {
        fs::remove(tmp_mf, ec);
        if (had_dst_elf && fs::exists(bak_elf, ec)) {
            atomic_replace_file(bak_elf, dst_elf);
        } else {
            fs::remove(dst_elf, ec);
            fs::remove(bak_elf, ec);
        }
        if (err_out) *err_out = "Failed writing manifest.json";
        return false;
    }
    fs::remove(bak_elf, ec);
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
        RemotePluginEntry e;
        json_for_each_kv(sv, [&](std::string_view k, std::string_view v) {
            if (k == "id") json_decode_sv_str(v, e.id);
            else if (k == "name") json_decode_sv_str(v, e.name);
            else if (k == "version") json_decode_sv_str(v, e.version);
            else if (k == "description") json_decode_sv_str(v, e.description);
            else if (k == "icon") json_decode_sv_str(v, e.icon);
            else if (k == "elf_url") json_decode_sv_str(v, e.elf_url);
            else if (k == "manifest_url") json_decode_sv_str(v, e.manifest_url);
            else if (k == "sha256") json_decode_sv_str(v, e.sha256);
        });
        e.id = clean_plugin_id(e.id);
        if (!e.manifest_url.empty() && !is_https_url(e.manifest_url)) {
            e.manifest_url.clear();
        }
        if (!e.id.empty() && is_https_url(e.elf_url) && is_valid_sha256_hex(e.sha256)) {
            if (e.name.empty()) e.name = e.id;
            out.push_back(std::move(e));
        }
    });
    return out;
}

}  // namespace avocado

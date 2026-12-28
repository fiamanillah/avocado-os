#include "avocado/engine/plugins/plugin_manager.h"
#include "avocado/core/avocado_util.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace avocado {

namespace {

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

bool read_file_str(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f.good()) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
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
        if (!read_file_str(dir + "/manifest.json", mj)) continue;

        PluginInfo info;
        info.id = id;
        info.dir_path = dir;
        json_extract_str(mj, "name", info.name);
        json_extract_str(mj, "version", info.version);
        json_extract_str(mj, "description", info.description);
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
    if (manifest_json.empty() || elf_bytes.size() < 64 ||
        elf_bytes[0] != '\x7f' || elf_bytes[1] != 'E' || elf_bytes[2] != 'L' || elf_bytes[3] != 'F') {
        if (err_out) *err_out = "Invalid plugin manifest or ELF binary";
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

    {
        std::ofstream mf(pdir + "/manifest.json", std::ios::binary | std::ios::trunc);
        if (!mf.good()) {
            if (err_out) *err_out = "Failed writing manifest.json";
            return false;
        }
        mf.write(manifest_json.data(), static_cast<std::streamsize>(manifest_json.size()));
    }
    {
        std::ofstream ef(pdir + "/" + entry, std::ios::binary | std::ios::trunc);
        if (!ef.good()) {
            if (err_out) *err_out = "Failed writing ELF binary";
            return false;
        }
        ef.write(elf_bytes.data(), static_cast<std::streamsize>(elf_bytes.size()));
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
    size_t pos = json.find('[');
    if (pos == std::string::npos) pos = 0;
    while (pos < json.size()) {
        size_t ob = json.find('{', pos);
        if (ob == std::string::npos) break;
        size_t cb = json.find('}', ob);
        if (cb == std::string::npos) break;
        std::string obj = json.substr(ob, cb - ob + 1);
        pos = cb + 1;

        RemotePluginEntry e;
        json_extract_str(obj, "id", e.id);
        json_extract_str(obj, "name", e.name);
        json_extract_str(obj, "version", e.version);
        json_extract_str(obj, "description", e.description);
        json_extract_str(obj, "elf_url", e.elf_url);
        json_extract_str(obj, "manifest_url", e.manifest_url);
        e.id = clean_plugin_id(e.id);
        if (!e.id.empty() && !e.elf_url.empty()) {
            if (e.name.empty()) e.name = e.id;
            out.push_back(std::move(e));
        }
    }
    return out;
}

}  // namespace avocado

#pragma once

#include <string>
#include <vector>

namespace avocado {

struct PluginInfo {
    std::string id;
    std::string name;
    std::string version;
    std::string description;
    std::string icon;
    std::string elf_path;
    std::string dir_path;
    std::string sha256;
};

struct RemotePluginEntry {
    std::string id;
    std::string name;
    std::string version;
    std::string description;
    std::string icon;
    std::string elf_url;
    std::string manifest_url;
    std::string sha256;
};

class PluginManager {
public:
    static int compare_semver(const std::string& a, const std::string& b);
    static std::vector<PluginInfo> list_installed(const std::string& apps_dir);
    static bool install_files(const std::string& apps_dir, const std::string& raw_id,
                              const std::string& manifest_json, const std::string& elf_bytes,
                              std::string* err_out = nullptr);
    static bool remove_plugin(const std::string& apps_dir, const std::string& raw_id);
    static std::vector<RemotePluginEntry> parse_catalog_json(const std::string& json);
};

}  // namespace avocado

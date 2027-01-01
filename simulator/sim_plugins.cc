#include "avocado/hal/avocado_plugin_api.h"

#include <dlfcn.h>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {

namespace sim_calc {
#define app_main calc_app_main
#include "plugins/calculator/calculator.c"
#undef app_main
}  // namespace sim_calc

namespace sim_tasks {
#define app_main tasks_app_main
#include "plugins/tasks/tasks.c"
#undef app_main
}  // namespace sim_tasks

namespace sim_prayer {
#define app_main prayer_app_main
#include "plugins/prayer/prayer.c"
#undef app_main
}  // namespace sim_prayer

void* s_so_handle = nullptr;

}  // namespace

namespace avocado {

void sim_close_native_plugin() {
    if (s_so_handle) {
        dlclose(s_so_handle);
        s_so_handle = nullptr;
    }
}

bool sim_run_native_plugin(const std::string& elf_path, avocado_plugin_api_t* api,
                           std::string* err_out) {
    sim_close_native_plugin();
    if (!api) return false;

    const fs::path ep(elf_path);
    const fs::path dir = ep.parent_path();
    const std::string id = dir.filename().string();
    char* argv[1] = {reinterpret_cast<char*>(api)};

    // Hot-load companion host shared object if present beside app.elf
    const fs::path so_path = dir / "app.sim.so";
    std::error_code ec;
    if (fs::exists(so_path, ec)) {
        s_so_handle = dlopen(so_path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (s_so_handle) {
            using EntryFn = int (*)(int, char**);
            auto* fn = reinterpret_cast<EntryFn>(dlsym(s_so_handle, "app_main"));
            if (fn) {
                const int rc = fn(1, argv);
                if (rc != 0) {
                    sim_close_native_plugin();
                    if (err_out) *err_out = "Plugin entry returned error";
                    return false;
                }
                return true;
            }
            sim_close_native_plugin();
        }
    }

    int rc = -1;
    if (id == "calculator") {
        rc = sim_calc::calc_app_main(1, argv);
    } else if (id == "tasks") {
        rc = sim_tasks::tasks_app_main(1, argv);
    } else if (id == "prayer") {
        rc = sim_prayer::prayer_app_main(1, argv);
    } else {
        if (err_out) *err_out = "Plugin '" + id + "' requires ESP32 ELF or app.sim.so";
        return false;
    }
    if (rc != 0) {
        if (err_out) *err_out = "Plugin entry returned error";
        return false;
    }
    return true;
}

}  // namespace avocado

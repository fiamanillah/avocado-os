#include "avocado/ui/avocado_app.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/book_cache.h"
#include "avocado/ui/avocado_ui_helpers.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "avocado/ui/theme/avocado_icons.h"

namespace fs = std::filesystem;

namespace avocado {

void AvocadoApp::start_wifi_scan_async(bool enable_first) {
    if (wifi_scan_job_.active.load(std::memory_order_relaxed)) return;
    if (wifi_scan_job_.worker.joinable()) wifi_scan_job_.worker.join();
    wifi_scan_job_.active.store(true, std::memory_order_relaxed);
    wifi_scan_job_.done.store(false, std::memory_order_relaxed);
    wifi_scan_job_.results.clear();
    wifi_scan_job_.worker = std::thread([this, enable_first]() {
        if (enable_first && !hal_.wifi_enabled()) {
            hal_.set_wifi_enabled(true);
        }
        wifi_scan_job_.results = hal_.scan_wifi();
        wifi_scan_job_.done.store(true, std::memory_order_release);
    });
}

bool AvocadoApp::is_wifi_saved(const std::string& ssid) const {
    if (ssid.empty()) return false;
    if (!cfg_.wifi_ssid.empty() && cfg_.wifi_ssid == ssid) return true;
    const auto saved = hal_.saved_wifi_ssids();
    for (const auto& s : saved) {
        if (s == ssid) return true;
    }
    return false;
}

void AvocadoApp::start_wifi_connect_async(const std::string& ssid, const std::string& pass,
                                          bool save_creds, bool from_saved) {
    if (wifi_connect_job_.active.load(std::memory_order_relaxed)) return;
    if (wifi_connect_job_.worker.joinable()) wifi_connect_job_.worker.join();
    wifi_connect_job_.active.store(true, std::memory_order_relaxed);
    wifi_connect_job_.done.store(false, std::memory_order_relaxed);
    wifi_connect_job_.ok = false;
    wifi_connect_job_.save_creds = save_creds;
    wifi_connect_job_.from_saved = from_saved;
    wifi_connect_job_.ssid = ssid;
    wifi_connect_job_.pass = pass;
    wifi_connecting_ = true;
    wifi_status_ = "Connecting to " + ssid + "...";
    wifi_connect_job_.worker = std::thread([this, ssid, pass, from_saved]() {
        bool ok = false;
        if (from_saved) {
            ok = hal_.connect_saved_wifi(ssid);
        }
        if (!ok && (!from_saved || !pass.empty())) {
            ok = hal_.connect_wifi(ssid, pass);
        }
        wifi_connect_job_.ok = ok;
        wifi_connect_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::start_bt_mode_async(BtAudioMode mode, bool auto_scan_if_empty,
                                     const std::string& connect_addr) {
    if (bt_job_.active.load(std::memory_order_relaxed)) return;
    if (bt_job_.worker.joinable()) bt_job_.worker.join();
    bt_job_.active.store(true, std::memory_order_relaxed);
    bt_job_.done.store(false, std::memory_order_relaxed);
    bt_job_.kind = 0;
    bt_job_.target_mode = mode;
    bt_job_.results.clear();
    const bool do_scan = auto_scan_if_empty && mode == BtAudioMode::HeadphonesTx && bt_audio_devices_.empty();
    bt_job_.worker = std::thread([this, mode, do_scan, connect_addr]() {
        hal_.set_bt_audio_mode(mode);
        if (mode == BtAudioMode::HeadphonesTx && !connect_addr.empty() && hal_.bt_audio_device().empty()) {
            hal_.connect_bt_audio(connect_addr);
        }
        if (do_scan) bt_job_.results = hal_.scan_bt_audio();
        bt_job_.ok = true;
        bt_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::start_bt_scan_async() {
    if (bt_job_.active.load(std::memory_order_relaxed)) return;
    if (bt_job_.worker.joinable()) bt_job_.worker.join();
    bt_job_.active.store(true, std::memory_order_relaxed);
    bt_job_.done.store(false, std::memory_order_relaxed);
    bt_job_.kind = 1;
    bt_job_.results.clear();
    bt_job_.worker = std::thread([this]() {
        bt_job_.results = hal_.scan_bt_audio();
        bt_job_.ok = true;
        bt_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::start_bt_connect_async(const BtDevice& dev) {
    if (bt_job_.active.load(std::memory_order_relaxed)) return;
    if (bt_job_.worker.joinable()) bt_job_.worker.join();
    bt_job_.active.store(true, std::memory_order_relaxed);
    bt_job_.done.store(false, std::memory_order_relaxed);
    bt_job_.kind = 2;
    bt_job_.dev = dev;
    bt_job_.worker = std::thread([this, dev]() {
        bt_job_.ok = hal_.connect_bt_audio(dev.addr);
        bt_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::start_ble_toggle_async(bool enable) {
    if (bt_job_.active.load(std::memory_order_relaxed)) return;
    if (bt_job_.worker.joinable()) bt_job_.worker.join();
    bt_job_.active.store(true, std::memory_order_relaxed);
    bt_job_.done.store(false, std::memory_order_relaxed);
    bt_job_.kind = 3;
    bt_job_.ble_enable = enable;
    bt_job_.results.clear();
    bt_job_.worker = std::thread([this, enable]() {
        hal_.set_ble_pager_enabled(enable);
        if (enable) bt_job_.results = hal_.scan_ble_devices();
        bt_job_.ok = true;
        bt_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::start_ble_scan_async() {
    if (bt_job_.active.load(std::memory_order_relaxed)) return;
    if (bt_job_.worker.joinable()) bt_job_.worker.join();
    bt_job_.active.store(true, std::memory_order_relaxed);
    bt_job_.done.store(false, std::memory_order_relaxed);
    bt_job_.kind = 4;
    bt_job_.results.clear();
    bt_job_.worker = std::thread([this]() {
        if (!hal_.ble_pager_enabled()) hal_.set_ble_pager_enabled(true);
        bt_job_.results = hal_.scan_ble_devices();
        bt_job_.ok = true;
        bt_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::start_ble_connect_async(const BtDevice& dev) {
    if (bt_job_.active.load(std::memory_order_relaxed)) return;
    if (bt_job_.worker.joinable()) bt_job_.worker.join();
    bt_job_.active.store(true, std::memory_order_relaxed);
    bt_job_.done.store(false, std::memory_order_relaxed);
    bt_job_.kind = 5;
    bt_job_.dev = dev;
    bt_job_.results.clear();
    bt_job_.worker = std::thread([this, dev]() {
        bt_job_.ok = hal_.connect_ble_device(dev.addr);
        if (bt_job_.ok) bt_job_.results = hal_.scan_ble_devices();
        bt_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::start_ntp_sync_async() {
    if (ntp_job_.active.load(std::memory_order_relaxed)) return;
    if (ntp_job_.worker.joinable()) ntp_job_.worker.join();
    ntp_job_.active.store(true, std::memory_order_relaxed);
    ntp_job_.done.store(false, std::memory_order_relaxed);
    ntp_job_.ok = false;
    ntp_status_ = "Syncing...";
    ntp_job_.worker = std::thread([this]() {
        ntp_job_.ok = hal_.sync_time_ntp();
        ntp_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::start_storage_stats_async() {
    if (storage_stats_job_.active.load(std::memory_order_relaxed)) return;
    if (storage_stats_job_.worker.joinable()) storage_stats_job_.worker.join();
    storage_stats_job_.cancel.store(false, std::memory_order_relaxed);
    storage_stats_job_.active.store(true, std::memory_order_relaxed);
    storage_stats_job_.done.store(false, std::memory_order_relaxed);
    storage_stats_job_.result = StorageStats{};
    storage_stats_job_.worker = std::thread([this]() {
        if (!storage_stats_job_.cancel.load(std::memory_order_relaxed)) {
            storage_stats_job_.result = paths_.compute_storage_stats();
        }
        storage_stats_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::start_library_probe_async(bool refresh_dir_scan, bool open_library_on_done) {
    if (library_probe_job_.active.load(std::memory_order_relaxed)) {
        if (open_library_on_done) library_probe_job_.open_library_on_done.store(true, std::memory_order_release);
        return;
    }
    if (library_probe_job_.worker.joinable()) library_probe_job_.worker.join();

    std::vector<MediaEntry> uncached;
    std::unordered_map<std::string, std::pair<uint64_t, uint64_t>> cached_snap;
    {
        std::lock_guard<std::mutex> lk(companion_mu_);
        library_index_.load();
        if (refresh_dir_scan) {
            cached_snap.reserve(library_index_.entries().size());
            for (const auto& kv : library_index_.entries()) {
                cached_snap.emplace(kv.first, std::make_pair(kv.second.size_bytes, kv.second.mtime_sec));
            }
        } else {
            for (const auto& b : cached_library_books_) {
                if (!b.is_dir && !library_index_.has_cached(b.full_path, b.size_bytes, b.mtime_sec)) {
                    uncached.push_back(b);
                }
            }
            if (uncached.empty()) return;
        }
    }

    library_probe_job_.cancel.store(false, std::memory_order_relaxed);
    library_probe_job_.active.store(true, std::memory_order_relaxed);
    library_probe_job_.done.store(false, std::memory_order_relaxed);
    library_probe_job_.open_library_on_done.store(open_library_on_done, std::memory_order_release);
    library_probe_job_.refresh_dir_scan = refresh_dir_scan;
    library_probe_job_.input_books = std::move(uncached);
    library_probe_job_.scanned_books.clear();
    library_probe_job_.scanned_root_dirs.clear();
    library_probe_job_.probed.clear();

    library_probe_job_.worker = std::thread([this, refresh_dir_scan, cached_snap = std::move(cached_snap)]() {
        std::vector<MediaEntry> to_probe;
        if (refresh_dir_scan) {
            if (!library_probe_job_.cancel.load(std::memory_order_relaxed)) {
                library_probe_job_.scanned_books = paths_.list_books_recursive();
            }
            if (!library_probe_job_.cancel.load(std::memory_order_relaxed)) {
                library_probe_job_.scanned_root_dirs = paths_.list_books("");
            }
            for (const auto& b : library_probe_job_.scanned_books) {
                if (b.is_dir) continue;
                auto it = cached_snap.find(b.full_path);
                if (it == cached_snap.end() ||
                    it->second.first != b.size_bytes || it->second.second != b.mtime_sec) {
                    to_probe.push_back(b);
                }
            }
        } else {
            to_probe = std::move(library_probe_job_.input_books);
        }
        library_probe_job_.probed.reserve(to_probe.size());
        for (const auto& b : to_probe) {
            if (library_probe_job_.cancel.load(std::memory_order_relaxed)) break;
            BookMeta meta = BookDocument::probe_meta(b.full_path);
            library_probe_job_.probed.push_back(
                LibraryProbedMeta{b.full_path, b.size_bytes, b.mtime_sec, std::move(meta)});
        }
        library_probe_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::start_plugin_catalog_fetch_async() {
    if (is_usb_msc_active() || wifi_scan_job_.active.load(std::memory_order_relaxed) ||
        wifi_connect_job_.active.load(std::memory_order_relaxed)) {
        plugin_status_ = "Wait for active Wi-Fi or USB task to finish.";
        return;
    }
    if (plugin_job_.active.load(std::memory_order_relaxed)) return;
    if (plugin_job_.worker.joinable()) plugin_job_.worker.join();
    if (is_power_saver()) set_power_mode(CpuPowerMode::Normal);
    plugin_job_.cancel.store(false, std::memory_order_relaxed);
    plugin_job_.active.store(true, std::memory_order_relaxed);
    plugin_job_.done.store(false, std::memory_order_relaxed);
    plugin_job_.kind = 0;
    plugin_job_.ok = false;
    plugin_job_.catalog.clear();
    plugin_job_.status.clear();
    plugin_status_ = "Fetching plugin catalog from GitHub…";
    if (screen_ == ScreenId::Calculator && active_plugin_id_.empty()) {
        show_screen(ScreenId::Calculator, -1, false);
    }
    plugin_job_.worker = std::thread([this]() {
        bool turned_on = false;
        if (!ensure_wifi_connected_brief(turned_on)) {
            if (turned_on) hal_.set_wifi_enabled(false);
            plugin_job_.status = "Wi-Fi not connected.";
            plugin_job_.done.store(true, std::memory_order_release);
            return;
        }
        auto r = hal_.http_request("GET",
            "https://raw.githubusercontent.com/fiamanillah/avocado-os/main/plugins/plugins.json",
            {{"User-Agent: AvocadoOS"}}, "");
        if (turned_on) hal_.set_wifi_enabled(false);
        if (plugin_job_.cancel.load(std::memory_order_relaxed)) {
            plugin_job_.done.store(true, std::memory_order_release);
            return;
        }
        if (r.status_code >= 200 && r.status_code < 300) {
            plugin_job_.catalog = PluginManager::parse_catalog_json(r.body);
            plugin_job_.ok = true;
            plugin_job_.status = "Found " + std::to_string(plugin_job_.catalog.size()) + " plugin(s) on GitHub.";
        } else {
            plugin_job_.status = !r.error.empty()
                                     ? ("GitHub fetch failed: " + r.error)
                                     : ("GitHub fetch failed (HTTP " + std::to_string(r.status_code) + ").");
        }
        plugin_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::start_plugin_install_async(const RemotePluginEntry& plugin) {
    if (is_usb_msc_active() || wifi_scan_job_.active.load(std::memory_order_relaxed) ||
        wifi_connect_job_.active.load(std::memory_order_relaxed)) {
        plugin_status_ = "Wait for active Wi-Fi or USB task to finish.";
        return;
    }
    if (plugin_job_.active.load(std::memory_order_relaxed)) return;
    if (plugin_job_.worker.joinable()) plugin_job_.worker.join();
    if (is_power_saver()) set_power_mode(CpuPowerMode::Normal);
    plugin_job_.cancel.store(false, std::memory_order_relaxed);
    plugin_job_.active.store(true, std::memory_order_relaxed);
    plugin_job_.done.store(false, std::memory_order_relaxed);
    plugin_job_.kind = 1;
    plugin_job_.ok = false;
    plugin_job_.status.clear();
    plugin_status_ = "Downloading " + plugin.name + "…";
    if (screen_ == ScreenId::Calculator && active_plugin_id_.empty()) {
        show_screen(ScreenId::Calculator, -1, false);
    }
    const std::string apps_dir = paths_.apps_dir();
    const std::string tmp_elf = paths_.cache_dir() + "/plugin_dl.elf";
    plugin_job_.worker = std::thread([this, plugin, apps_dir, tmp_elf]() {
        bool turned_on = false;
        auto finish_wifi = [&]() {
            if (turned_on) hal_.set_wifi_enabled(false);
        };
        if (!ensure_wifi_connected_brief(turned_on)) {
            if (turned_on) hal_.set_wifi_enabled(false);
            plugin_job_.status = "Wi-Fi not connected.";
            plugin_job_.done.store(true, std::memory_order_release);
            return;
        }
        if (!is_valid_sha256_hex(plugin.sha256)) {
            finish_wifi();
            plugin_job_.status = "Catalog entry missing valid SHA-256 digest.";
            plugin_job_.done.store(true, std::memory_order_release);
            return;
        }
        std::string mj = "{\"id\":\"" + json_escape(plugin.id) + "\",\"name\":\"" +
                         json_escape(plugin.name) + "\",\"version\":\"" + json_escape(plugin.version) +
                         "\",\"description\":\"" + json_escape(plugin.description) + "\"";
        if (!plugin.icon.empty()) mj += ",\"icon\":\"" + json_escape(plugin.icon) + "\"";
        mj += ",\"entry\":\"app.elf\",\"sha256\":\"" + json_escape(plugin.sha256) + "\"}";
        if (!plugin.manifest_url.empty()) {
            auto mr = hal_.http_request("GET", plugin.manifest_url, {{"User-Agent: AvocadoOS"}}, "");
            if (plugin_job_.cancel.load(std::memory_order_relaxed)) {
                finish_wifi();
                plugin_job_.status = "Download cancelled.";
                plugin_job_.done.store(true, std::memory_order_release);
                return;
            }
            if (mr.status_code >= 200 && mr.status_code < 300 && !mr.body.empty()) {
                std::string m_sha;
                const bool has_m_sha = json_extract_str(mr.body, "sha256", m_sha) && is_valid_sha256_hex(m_sha);
                if (has_m_sha && !ct_equal_hex(m_sha, plugin.sha256)) {
                    finish_wifi();
                    plugin_job_.status = "Manifest SHA-256 mismatch with catalog.";
                    plugin_job_.done.store(true, std::memory_order_release);
                    return;
                }
                mj = mr.body;
                if (!has_m_sha) {
                    const size_t rb = mj.rfind('}');
                    if (rb != std::string::npos) {
                        mj.insert(rb, ",\"sha256\":\"" + json_escape(plugin.sha256) + "\"");
                    }
                }
            }
        }
        std::string check_sha;
        if (!json_extract_str(mj, "sha256", check_sha) || !is_valid_sha256_hex(check_sha)) {
            finish_wifi();
            plugin_job_.status = "Plugin manifest missing valid SHA-256 digest.";
            plugin_job_.done.store(true, std::memory_order_release);
            return;
        }
        std::string err;
        const bool dl_ok = hal_.http_download_file(plugin.elf_url, {{"User-Agent: AvocadoOS"}},
                                                   tmp_elf, &err, nullptr, &plugin_job_.cancel);
        finish_wifi();
        if (!dl_ok || plugin_job_.cancel.load(std::memory_order_relaxed)) {
            std::remove(tmp_elf.c_str());
            plugin_job_.status = plugin_job_.cancel.load(std::memory_order_relaxed)
                                     ? "Download cancelled."
                                     : ("Download failed: " + err);
            plugin_job_.done.store(true, std::memory_order_release);
            return;
        }
        std::string elf_bytes;
        if (!read_file_str(tmp_elf, elf_bytes, 512u * 1024u)) {
            std::error_code ec;
            if (fs::exists(tmp_elf, ec) && fs::file_size(tmp_elf, ec) > 512u * 1024u) {
                err = "Plugin ELF exceeds 512 KB limit";
            }
        }
        std::remove(tmp_elf.c_str());
        if (!err.empty()) {
            plugin_job_.status = err;
        } else if (elf_bytes.empty()) {
            plugin_job_.status = "Downloaded plugin ELF was empty or unreadable";
        } else if (PluginManager::install_files(apps_dir, plugin.id, mj, elf_bytes, &err)) {
            plugin_job_.ok = true;
            plugin_job_.status = "Installed " + plugin.name + " to /apps/" + plugin.id;
        } else {
            plugin_job_.status = err;
        }
        plugin_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::process_async_radio_jobs_tick(uint32_t now_ms) {
    // 0a. Async microSD storage scan completion
    if (storage_stats_job_.done.exchange(false, std::memory_order_acquire)) {
        if (storage_stats_job_.worker.joinable()) storage_stats_job_.worker.join();
        storage_stats_job_.active.store(false, std::memory_order_relaxed);
        if (!storage_stats_job_.cancel.load(std::memory_order_relaxed)) {
            storage_stats_ = std::move(storage_stats_job_.result);
            storage_stats_valid_ = true;
            if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 10) {
                show_screen(ScreenId::SettingsDetail, 10, false);
            }
        }
    }

    // 0b. Async EPUB metadata probe / Library directory scan completion
    if (library_probe_job_.done.exchange(false, std::memory_order_acquire)) {
        if (library_probe_job_.worker.joinable()) library_probe_job_.worker.join();
        library_probe_job_.active.store(false, std::memory_order_relaxed);
        const bool was_cancelled = library_probe_job_.cancel.load(std::memory_order_relaxed);
        const bool open_lib = library_probe_job_.open_library_on_done.exchange(false, std::memory_order_acq_rel) && !was_cancelled;
        const bool had_probes = !library_probe_job_.probed.empty();
        bool list_changed = had_probes;
        if (!was_cancelled) {
            {
                std::lock_guard<std::mutex> lk(companion_mu_);
                if (library_probe_job_.refresh_dir_scan) {
                    if (cached_library_books_.size() != library_probe_job_.scanned_books.size()) {
                        list_changed = true;
                    } else {
                        for (size_t i = 0; i < cached_library_books_.size(); ++i) {
                            if (cached_library_books_[i].full_path != library_probe_job_.scanned_books[i].full_path ||
                                cached_library_books_[i].size_bytes != library_probe_job_.scanned_books[i].size_bytes ||
                                cached_library_books_[i].mtime_sec != library_probe_job_.scanned_books[i].mtime_sec) {
                                list_changed = true;
                                break;
                            }
                        }
                    }
                    cached_library_books_ = std::move(library_probe_job_.scanned_books);
                    cached_library_root_dirs_ = std::move(library_probe_job_.scanned_root_dirs);
                    for (const auto& b : cached_library_books_) {
                        if (!b.is_dir) cover_cache_.register_signature(b.full_path, b.size_bytes, b.mtime_sec);
                    }
                    library_index_.prune_missing(cached_library_books_);
                    library_cache_valid_ = true;
                    library_total_items_ = static_cast<int>(cached_library_books_.size());
                }
                for (const auto& p : library_probe_job_.probed) {
                    library_index_.put_probed(p.full_path, p.size_bytes, p.mtime_sec, p.meta);
                }
                library_index_.save();
                if (list_changed) invalidate_library_sorted_cache();
            }
            // Automatically warm missing covers in background once library index finishes syncing
            queue_uncached_media_precache();
        }
        library_probe_job_.probed.clear();
        if (open_lib && screen_ == ScreenId::Loading) {
            show_screen(ScreenId::Library, -1, false);
        } else if (!was_cancelled && list_changed && screen_ == ScreenId::Library) {
            show_screen(ScreenId::Library, -1, false);
        }
    }

    // 0c. Async GitHub plugin catalog / installer completion
    if (plugin_job_.done.exchange(false, std::memory_order_acquire)) {
        if (plugin_job_.worker.joinable()) plugin_job_.worker.join();
        plugin_job_.active.store(false, std::memory_order_relaxed);
        const bool was_cancelled = plugin_job_.cancel.load(std::memory_order_relaxed);
        if (!was_cancelled) {
            if (plugin_job_.kind == 0 && plugin_job_.ok) {
                remote_plugins_ = std::move(plugin_job_.catalog);
                plugins_page_ = 0;
            }
            if (plugin_job_.kind == 1 && plugin_job_.ok) {
                home_prayer_cache_.valid = false;
                ensure_installed_plugins(true);
                haptic(HapticEvent::Confirm, HapticSource::Any);
            }
            if (!plugin_job_.status.empty()) plugin_status_ = plugin_job_.status;
            if (screen_ == ScreenId::Calculator && active_plugin_id_.empty()) {
                show_screen(ScreenId::Calculator, -1, false);
            } else if (apps_drawer_open() && apps_drawer_body_) {
                ensure_installed_plugins(false);
                lv_obj_clean(apps_drawer_body_);
                render_apps_drawer_body();
            }
        }
        plugin_job_.catalog.clear();
    }

    // 1. Async Wi-Fi scan completion
    if (wifi_scan_job_.done.exchange(false, std::memory_order_acquire)) {
        if (wifi_scan_job_.worker.joinable()) wifi_scan_job_.worker.join();
        wifi_scan_job_.active.store(false, std::memory_order_relaxed);
        wifi_networks_ = std::move(wifi_scan_job_.results);
        wifi_page_ = 0;
        wifi_status_ = "Found " + std::to_string(wifi_networks_.size()) + " network(s).";
        refresh_status_bar();
        if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 3) {
            show_screen(ScreenId::SettingsDetail, 3, false);
        }
    }

    // 2. Async Wi-Fi connect completion
    if (wifi_connect_job_.done.exchange(false, std::memory_order_acquire)) {
        if (wifi_connect_job_.worker.joinable()) wifi_connect_job_.worker.join();
        wifi_connect_job_.active.store(false, std::memory_order_relaxed);
        wifi_connecting_ = false;
        if (wifi_connect_job_.ok) {
            wifi_last_failed_saved_ssid_.clear();
            if (wifi_connect_job_.save_creds) {
                cfg_.wifi_ssid = wifi_connect_job_.ssid;
                cfg_.wifi_pass = wifi_connect_job_.pass;
                save_config();
            } else if (wifi_connect_job_.from_saved && cfg_.wifi_ssid != wifi_connect_job_.ssid) {
                cfg_.wifi_ssid = wifi_connect_job_.ssid;
                cfg_.wifi_pass.clear();
                save_config();
            }
            wifi_status_ = "Connected to " + wifi_connect_job_.ssid;
            if (cfg_.ntp_auto_sync) start_ntp_sync_async();
        } else {
            if (wifi_connect_job_.from_saved) {
                wifi_last_failed_saved_ssid_ = wifi_connect_job_.ssid;
                wifi_status_ = "Saved password failed for " + wifi_connect_job_.ssid + " · tap to re-enter";
            } else {
                wifi_status_ = "Connection failed for " + wifi_connect_job_.ssid;
            }
        }
        refresh_status_bar();
        if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 3) {
            show_screen(ScreenId::SettingsDetail, 3, false);
        }
    }

    // 3. Live Wi-Fi IP poll & auto-NTP on disconnect -> connect transition
    if (hal_.wifi_enabled() && now_ms - last_wifi_poll_ms_ >= 500u) {
        last_wifi_poll_ms_ = now_ms;
        const std::string ip = hal_.local_ip();
        const bool connected = !ip.empty();
        if (connected && !last_wifi_connected_ && cfg_.ntp_auto_sync) {
            start_ntp_sync_async();
        }
        if (connected != last_wifi_connected_) {
            refresh_status_bar();
        }
        if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 3 && ip != last_polled_wifi_ip_) {
            last_polled_wifi_ip_ = ip;
            refresh_status_bar();
            show_screen(ScreenId::SettingsDetail, 3, false);
        } else {
            last_polled_wifi_ip_ = ip;
        }
        last_wifi_connected_ = connected;
    } else if (!hal_.wifi_enabled()) {
        if (last_wifi_connected_) {
            refresh_status_bar();
        }
        last_wifi_connected_ = false;
        last_polled_wifi_ip_.clear();
    }

    // 4a. Live incremental BT audio scan results while inquiry is in progress
    const bool bt_audio_scanning = bt_job_.active.load(std::memory_order_relaxed) &&
                                   (bt_job_.kind == 1 || (bt_job_.kind == 0 && bt_job_.target_mode == BtAudioMode::HeadphonesTx));
    auto merge_bt_audio_list = [&](const std::vector<BtDevice>& scanned) -> std::vector<BtDevice> {
        std::vector<BtDevice> merged = scanned;
        const std::string cur_addr = hal_.bt_audio_connected_addr();
        bool has_saved = false;
        for (auto& d : merged) {
            if (!cfg_.bt_audio_paired_addr.empty() && d.addr == cfg_.bt_audio_paired_addr) {
                d.paired = true;
                has_saved = true;
            }
            if (!cur_addr.empty() && d.addr == cur_addr) d.connected = true;
        }
        if (!has_saved && !cfg_.bt_audio_paired_addr.empty()) {
            BtDevice saved;
            saved.addr = cfg_.bt_audio_paired_addr;
            saved.name = cfg_.bt_audio_paired_name.empty() ? cfg_.bt_audio_paired_addr : cfg_.bt_audio_paired_name;
            saved.rssi = -60;
            saved.paired = true;
            saved.connected = (!cur_addr.empty() && cur_addr == saved.addr);
            saved.is_audio = true;
            merged.insert(merged.begin(), std::move(saved));
        }
        return merged;
    };
    if (bt_audio_scanning && screen_ == ScreenId::SettingsDetail && settings_detail_ == 4 && bt_tab_ == 0 &&
        now_ms - last_bt_scan_poll_ms_ >= 1200u) {
        last_bt_scan_poll_ms_ = now_ms;
        auto live = hal_.peek_bt_audio_scan();
        if (!live.empty()) {
            auto merged = merge_bt_audio_list(live);
            bool changed = (merged.size() != bt_audio_devices_.size());
            if (!changed) {
                for (size_t i = 0; i < merged.size(); ++i) {
                    if (merged[i].addr != bt_audio_devices_[i].addr ||
                        merged[i].name != bt_audio_devices_[i].name) {
                        changed = true;
                        break;
                    }
                }
            }
            if (changed) {
                bt_audio_devices_ = std::move(merged);
                bt_status_ = "Scanning... found " + std::to_string(live.size()) + " device(s)";
                show_screen(ScreenId::SettingsDetail, 4, false);
            }
        }
    }

    // 4b. Async Bluetooth / BLE completion
    if (bt_job_.done.exchange(false, std::memory_order_acquire)) {
        if (bt_job_.worker.joinable()) bt_job_.worker.join();
        bt_job_.active.store(false, std::memory_order_relaxed);
        last_bt_scan_poll_ms_ = 0;
        if (bt_job_.kind == 0) {
            if (bt_job_.target_mode == BtAudioMode::Off) {
                for (auto& d : bt_audio_devices_) d.connected = false;
                bt_status_ = "Bluetooth audio off (low power).";
            } else if (bt_job_.target_mode == BtAudioMode::Speaker) {
                for (auto& d : bt_audio_devices_) d.connected = false;
                bt_status_ = "Audio routed to built-in speaker.";
            } else {
                if (!bt_job_.results.empty()) {
                    bt_audio_devices_ = merge_bt_audio_list(bt_job_.results);
                    bt_status_ = "Found " + std::to_string(bt_job_.results.size()) + " device(s). Tap one to connect.";
                } else {
                    bt_status_ = "BT Headphones ready. Put earbuds in pairing mode & tap Scan.";
                }
            }
        } else if (bt_job_.kind == 1) {
            const size_t found_n = bt_job_.results.size();
            bt_audio_devices_ = merge_bt_audio_list(bt_job_.results);
            bt_page_ = 0;
            if (found_n == 0) {
                bt_status_ = "No nearby audio devices found. Put earbuds in pairing mode & tap Scan.";
            } else {
                bt_status_ = "Found " + std::to_string(found_n) + " audio device(s). Tap one to connect.";
            }
        } else if (bt_job_.kind == 2) {
            if (bt_job_.ok) {
                cfg_.bt_audio_paired_addr = bt_job_.dev.addr;
                cfg_.bt_audio_paired_name = bt_job_.dev.name;
                save_config();
                for (auto& d : bt_audio_devices_) {
                    d.connected = (d.addr == bt_job_.dev.addr);
                    if (d.connected) d.paired = true;
                }
                bt_status_ = "Connected: " + bt_job_.dev.name + " (ready for audio)";
            } else {
                bt_status_ = "Could not connect to " + bt_job_.dev.name + ". Put earbuds in pairing mode & retry.";
            }
        } else if (bt_job_.kind == 3) {
            if (bt_job_.ble_enable) {
                ble_devices_ = std::move(bt_job_.results);
                bt_status_ = ble_devices_.empty()
                                 ? "BLE on. Hold pairing button on turner & tap Scan."
                                 : ("Found " + std::to_string(ble_devices_.size()) + " BLE page turner(s).");
            } else {
                ble_devices_.clear();
                bt_status_ = "BLE turned off.";
            }
        } else if (bt_job_.kind == 4) {
            ble_devices_ = std::move(bt_job_.results);
            bt_page_ = 0;
            bt_status_ = ble_devices_.empty()
                             ? "No BLE page turners found. Hold pairing button & tap Scan."
                             : ("Found " + std::to_string(ble_devices_.size()) + " BLE page turner(s).");
        } else if (bt_job_.kind == 5) {
            if (bt_job_.ok) {
                cfg_.ble_pager_paired_addr = bt_job_.dev.addr;
                cfg_.ble_pager_paired_name = bt_job_.dev.name;
                save_config();
                ble_devices_ = std::move(bt_job_.results);
                bt_status_ = "Paired BLE turner: " + bt_job_.dev.name;
            } else {
                bt_status_ = "Pairing failed for " + bt_job_.dev.name;
            }
        }
        refresh_status_bar();
        if (quickbar_open()) {
            open_quickbar();
        } else if (screen_ == ScreenId::AudiobookPlayer) {
            show_screen(ScreenId::AudiobookPlayer, -1, false);
        } else if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 4) {
            show_screen(ScreenId::SettingsDetail, 4, false);
        }
    }

    // 5. Async NTP sync completion
    if (ntp_job_.done.exchange(false, std::memory_order_acquire)) {
        if (ntp_job_.worker.joinable()) ntp_job_.worker.join();
        ntp_job_.active.store(false, std::memory_order_relaxed);
        if (ntp_job_.ok) {
            stats_store_.reconcile_clock_shift(hal_.get_time(), true);
        }
        ntp_status_ = ntp_job_.ok ? ("Synced " + format_clock()) : "Sync failed";
        refresh_status_bar();
        if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 7) {
            show_screen(ScreenId::SettingsDetail, 7, false);
        }
    }
}

void AvocadoApp::start_kosync_pull_async(const std::string& path) {
    if (is_power_saver() || !cfg_.kosync_enabled || cfg_.kosync_user.empty() || !hal_.wifi_enabled()) return;
    kosync_pull_job_.cancel.store(true, std::memory_order_relaxed);
    if (kosync_pull_job_.worker.joinable()) kosync_pull_job_.worker.join();
    kosync_pull_job_.cancel.store(false, std::memory_order_relaxed);
    kosync_pull_job_.active.store(true, std::memory_order_relaxed);
    kosync_pull_job_.done.store(false, std::memory_order_relaxed);
    kosync_pull_job_.ok = false;
    kosync_pull_job_.book_path = path;
    kosync_pull_job_.remote = KoSyncProgress{};

    const std::string url = cfg_.kosync_url;
    const std::string user = cfg_.kosync_user;
    const std::string pass = cfg_.kosync_pass;
    const bool by_name = cfg_.kosync_match_filename;
    kosync_pull_job_.worker = std::thread([this, path, url, user, pass, by_name]() {
        if (kosync_pull_job_.cancel.load(std::memory_order_relaxed)) {
            kosync_pull_job_.done.store(true, std::memory_order_release);
            return;
        }
        std::string hash = by_name ? KoSyncClient::document_filename_md5(path)
                                   : KoSyncClient::document_partial_md5(path);
        KoSyncProgress rem{};
        std::string err;
        bool ok = KoSyncClient::pull_progress(hal_, url, user, pass, hash, rem, &err);
        if (!kosync_pull_job_.cancel.load(std::memory_order_relaxed) && ok) {
            kosync_pull_job_.ok = true;
            kosync_pull_job_.remote = std::move(rem);
        }
        kosync_pull_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::process_kosync_pull_tick() {
    if (!kosync_pull_job_.done.exchange(false, std::memory_order_acquire)) return;
    if (kosync_pull_job_.worker.joinable()) kosync_pull_job_.worker.join();
    kosync_pull_job_.active.store(false, std::memory_order_relaxed);
    if (!kosync_pull_job_.ok || screen_ != ScreenId::Reader || !book_.is_open() ||
        book_.meta().path != kosync_pull_job_.book_path) {
        return;
    }
    const KoSyncProgress& rem = kosync_pull_job_.remote;
    const int remote_pct = std::clamp(static_cast<int>(std::lround(rem.percentage * 100.0f)), 0, 100);
    const int local_pct = static_cast<int>(cfg_.current_book_progress);
    bool xpath_newer = false;
    if (rem.progress_xpath.size() >= 4 && rem.progress_xpath[0] == 'c' && rem.progress_xpath[1] == 'h') {
        auto ppos = rem.progress_xpath.find('p', 2);
        if (ppos != std::string::npos && ppos + 1 < rem.progress_xpath.size()) {
            int rch = std::atoi(rem.progress_xpath.substr(2, ppos - 2).c_str());
            int rpg = std::atoi(rem.progress_xpath.substr(ppos + 1).c_str());
            if ((rch != cur_chapter_ || rpg != cur_page_) &&
                rem.timestamp > static_cast<int64_t>(book_prog_.updated_ts)) {
                xpath_newer = true;
            }
        }
    }
    if (std::abs(remote_pct - local_pct) >= 2 || xpath_newer) {
        show_kosync_resume_dialog(rem);
    }
}


}  // namespace avocado

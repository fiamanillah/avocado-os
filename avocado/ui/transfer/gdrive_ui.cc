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

void AvocadoApp::gdrive_enter_folder(const std::string& name, const std::string& id) {
    if (id.empty()) return;
    if (gdrive_stack_.size() >= 12) gdrive_stack_.erase(gdrive_stack_.begin());
    gdrive_stack_.push_back({name.empty() ? "Folder" : name, id});
    gdrive_page_ = 0;
    gdrive_refresh_current();
    show_screen(ScreenId::Transfer, -1, false);
}

void AvocadoApp::gdrive_refresh_current() {
    gdrive_files_.clear();
    if (gdrive_stack_.empty()) {
        transfer_status_.clear();
        return;
    }
    if (gdrive_list_job_.worker.joinable()) {
        if (gdrive_list_job_.active.load(std::memory_order_acquire) &&
            !gdrive_list_job_.done.load(std::memory_order_acquire)) {
            gdrive_list_job_.cancel.store(true, std::memory_order_relaxed);
            gdrive_refresh_pending_ = true;
            transfer_status_ = "Refreshing Google Drive folder...";
            return;
        }
        gdrive_list_job_.worker.join();
    }
    gdrive_refresh_pending_ = false;
    const std::string folder_id = gdrive_stack_.back().id;
    const std::string api_key = cfg_.gdrive_api_key;
    const std::string token = cfg_.gdrive_refresh_token;

    transfer_status_ = "Loading Google Drive folder...";
    gdrive_list_job_.cancel.store(false, std::memory_order_relaxed);
    gdrive_list_job_.done.store(false, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(gdrive_list_job_.mu);
        gdrive_list_job_.folder_id = folder_id;
        gdrive_list_job_.ok = false;
        gdrive_list_job_.files.clear();
        gdrive_list_job_.error.clear();
    }
    gdrive_list_job_.active.store(true, std::memory_order_release);

    // Run TLS/HTTPS listing off the UI thread so lv_epdiy_tick never blocks or overflows stack
    gdrive_list_job_.worker = std::thread([this, folder_id, api_key, token]() {
        bool ign = false;
        std::vector<GDriveFile> files;
        std::string err;
        bool ok = false;
        if (gdrive_list_job_.cancel.load(std::memory_order_relaxed)) {
            err = "Cancelled";
        } else if (!hal_.wifi_enabled() || hal_.local_ip().empty()) {
            if (!ensure_wifi_connected_brief(ign)) {
                err = "No Wi-Fi connection";
            } else {
                ok = GDriveClient::list_folder(hal_, folder_id, api_key, token, files, &err);
            }
        } else {
            ok = GDriveClient::list_folder(hal_, folder_id, api_key, token, files, &err);
        }
        {
            std::lock_guard<std::mutex> lk(gdrive_list_job_.mu);
            gdrive_list_job_.ok = ok;
            gdrive_list_job_.files = std::move(files);
            gdrive_list_job_.error = std::move(err);
        }
        gdrive_list_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::process_gdrive_list_tick() {
    if (!gdrive_list_job_.active.load(std::memory_order_acquire)) return;
    if (!gdrive_list_job_.done.load(std::memory_order_acquire)) return;

    if (gdrive_list_job_.worker.joinable()) gdrive_list_job_.worker.join();
    gdrive_list_job_.active.store(false, std::memory_order_release);
    gdrive_list_job_.done.store(false, std::memory_order_release);
    const bool cancelled = gdrive_list_job_.cancel.load(std::memory_order_relaxed);

    bool ok = false;
    std::string err;
    std::vector<GDriveFile> files;
    {
        std::lock_guard<std::mutex> lk(gdrive_list_job_.mu);
        ok = gdrive_list_job_.ok;
        files = std::move(gdrive_list_job_.files);
        err = std::move(gdrive_list_job_.error);
    }
    if (cancelled) {
        if (gdrive_refresh_pending_) {
            gdrive_refresh_pending_ = false;
            gdrive_refresh_current();
        }
        return;
    }
    if (ok) {
        gdrive_files_ = std::move(files);
        transfer_status_.clear();
    } else {
        gdrive_files_.clear();
        transfer_status_ = err;
    }
    if (screen_ == ScreenId::Transfer && transfer_mode_ == 3) {
        show_screen(ScreenId::Transfer, -1, false);
    }
}

void AvocadoApp::update_gdrive_progress_ui(uint8_t pct, uint64_t dl_bytes, uint64_t total_bytes) {
    gdrive_download_pct_ = std::min<uint8_t>(pct, 100);
    gdrive_dl_bytes_ = dl_bytes;
    gdrive_dl_total_ = total_bytes;
    auto fmt_b = [](uint64_t b) -> std::string {
        char buf[24];
        if (b >= 1024ull * 1024ull) std::snprintf(buf, sizeof(buf), "%.1f MB", b / (1024.0 * 1024.0));
        else if (b >= 1024ull) std::snprintf(buf, sizeof(buf), "%llu KB", static_cast<unsigned long long>(b / 1024ull));
        else std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(b));
        return buf;
    };
    if (gdrive_dl_banner_bar_) {
        lv_bar_set_value(gdrive_dl_banner_bar_, gdrive_download_pct_, LV_ANIM_OFF);
    }
    if (gdrive_dl_row_bar_) {
        lv_bar_set_value(gdrive_dl_row_bar_, gdrive_download_pct_, LV_ANIM_OFF);
    }
    if (gdrive_dl_pill_lbl_) {
        char pb[20];
        std::snprintf(pb, sizeof(pb), "%u%%", gdrive_download_pct_);
        lv_label_set_text(gdrive_dl_pill_lbl_, pb);
    }
    if (gdrive_dl_sub_lbl_) {
        std::string st = "Downloading · " + std::to_string(gdrive_download_pct_) + "%";
        if (dl_bytes > 0) {
            st += "  (" + fmt_b(dl_bytes);
            if (total_bytes > 0) st += " / " + fmt_b(total_bytes);
            st += ")";
        } else if (total_bytes > 0) {
            st += "  (0 B / " + fmt_b(total_bytes) + ")";
        }
        lv_label_set_text(gdrive_dl_sub_lbl_, st.c_str());
    }
    if (gdrive_dl_banner_lbl_) {
        std::string bt = std::to_string(gdrive_download_pct_) + "%";
        if (dl_bytes > 0) {
            bt += " · " + fmt_b(dl_bytes);
            if (total_bytes > 0) bt += " / " + fmt_b(total_bytes);
        } else if (total_bytes > 0) {
            bt += " · " + fmt_b(total_bytes);
        }
        lv_label_set_text(gdrive_dl_banner_lbl_, bt.c_str());
    }
}

void AvocadoApp::gdrive_cancel_download() {
    if (!gdrive_job_.active.load(std::memory_order_relaxed)) return;
    gdrive_job_.cancel.store(true, std::memory_order_relaxed);
    if (gdrive_dl_sub_lbl_) lv_label_set_text(gdrive_dl_sub_lbl_, "Cancelling download...");
    if (gdrive_dl_banner_lbl_) lv_label_set_text(gdrive_dl_banner_lbl_, "Cancelling...");
}

void AvocadoApp::process_gdrive_download_tick(uint32_t now_ms) {
    if (!gdrive_job_.active.load(std::memory_order_acquire)) return;

    if (gdrive_job_.done.load(std::memory_order_acquire)) {
        if (gdrive_job_.worker.joinable()) gdrive_job_.worker.join();
        gdrive_job_.active.store(false, std::memory_order_release);
        gdrive_job_.done.store(false, std::memory_order_release);
        const bool was_cancelled = gdrive_job_.cancel.load(std::memory_order_relaxed);

        bool ok = false;
        std::string saved, err;
        {
            std::lock_guard<std::mutex> lk(gdrive_job_.mu);
            ok = gdrive_job_.ok;
            saved = std::move(gdrive_job_.saved_path);
            err = std::move(gdrive_job_.error);
        }
        gdrive_downloading_id_.clear();
        gdrive_download_pct_ = 0;
        gdrive_dl_bytes_ = 0;
        gdrive_dl_total_ = 0;

        if (was_cancelled) {
            transfer_status_ = "Download cancelled.";
        } else if (ok) {
            haptic(HapticEvent::Confirm, HapticSource::Any);
            transfer_status_ = "Downloaded '" + fs::path(saved).filename().string() + "' · Ready to read";
            enqueue_book_precache(saved);
            incoming_fs_changed_.store(true, std::memory_order_release);
            process_incoming_transfers_tick();
        } else {
            transfer_status_ = "Download failed: " + err;
        }
        if (screen_ == ScreenId::Transfer && transfer_mode_ == 3) {
            show_screen(ScreenId::Transfer, -1, false);
        }
        return;
    }

    const uint64_t dl = gdrive_job_.dl_bytes.load(std::memory_order_relaxed);
    const uint64_t tot = gdrive_job_.total_bytes.load(std::memory_order_relaxed);
    uint8_t pct = 0;
    if (tot > 0) {
        pct = static_cast<uint8_t>(std::min<uint64_t>(100, (dl * 100ull) / tot));
    } else if (dl > 0) {
        pct = static_cast<uint8_t>(std::min<uint64_t>(99, (dl / 32768ull) * 5ull));
    }
    const bool pct_moved = (pct != gdrive_download_pct_);
    const bool bytes_moved = (dl != gdrive_dl_bytes_);
    if (pct_moved || (bytes_moved && (last_gdrive_ui_ms_ == 0 || now_ms - last_gdrive_ui_ms_ >= 150u))) {
        last_gdrive_ui_ms_ = now_ms;
        update_gdrive_progress_ui(pct, dl, tot);
    }
}

void AvocadoApp::gdrive_download_file(const GDriveFile& gf) {
    if (gf.id.empty() || gf.is_folder()) return;
    if (gdrive_job_.active.load(std::memory_order_acquire)) return;
    if (gdrive_job_.worker.joinable()) gdrive_job_.worker.join();

    gdrive_downloading_id_ = gf.id;
    gdrive_download_pct_ = 0;
    gdrive_dl_bytes_ = 0;
    gdrive_dl_total_ = gf.size_bytes;
    last_gdrive_ui_ms_ = 0;
    transfer_status_ = gf.name;

    gdrive_job_.cancel.store(false, std::memory_order_relaxed);
    gdrive_job_.done.store(false, std::memory_order_relaxed);
    gdrive_job_.dl_bytes.store(0, std::memory_order_relaxed);
    gdrive_job_.total_bytes.store(gf.size_bytes, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(gdrive_job_.mu);
        gdrive_job_.file = gf;
        gdrive_job_.ok = false;
        gdrive_job_.saved_path.clear();
        gdrive_job_.error.clear();
    }
    gdrive_job_.active.store(true, std::memory_order_release);

    show_screen(ScreenId::Transfer, -1, false);
    update_gdrive_progress_ui(0, 0, gf.size_bytes);

    const std::string api_key = cfg_.gdrive_api_key;
    const std::string token = cfg_.gdrive_refresh_token;
    const std::string sd_root = hal_.sd_root();

    gdrive_job_.worker = std::thread([this, gf, api_key, token, sd_root]() {
        auto on_prog = [this, expected = gf.size_bytes](uint64_t dl, uint64_t tot) {
            gdrive_job_.dl_bytes.store(dl, std::memory_order_relaxed);
            uint64_t denom = (tot > 0) ? tot : expected;
            if (denom > 0) gdrive_job_.total_bytes.store(denom, std::memory_order_relaxed);
        };
        std::string saved, err;
        bool ok = GDriveClient::download_file(hal_, gf, api_key, token, sd_root,
                                              &saved, &err, on_prog, &gdrive_job_.cancel);
        {
            std::lock_guard<std::mutex> lk(gdrive_job_.mu);
            gdrive_job_.ok = ok;
            gdrive_job_.saved_path = std::move(saved);
            gdrive_job_.error = std::move(err);
        }
        gdrive_job_.done.store(true, std::memory_order_release);
    });
}

void AvocadoApp::gdrive_turn_page(int delta) {
    if (!turn_list_page(gdrive_page_, gdrive_total_pages_, delta)) return;
    show_screen(ScreenId::Transfer, -1, false);
}

void AvocadoApp::gdrive_open_add_folder_prompt() {
    KeyboardConfig kc;
    kc.title = "Add Google Drive Folder";
    kc.placeholder = "Paste folder link or ID...";
    kc.submit_label = "Next";
    kc.max_length = 128;
    kc.on_submit = [this](const std::string& raw) {
        std::string fid = GDriveClient::extract_folder_id(raw);
        if (fid.empty()) {
            transfer_status_ = "Invalid Google Drive folder link or ID.";
            show_screen(ScreenId::Transfer, -1, false);
            return;
        }
        KeyboardConfig nc;
        nc.title = "Folder Label (Optional)";
        nc.placeholder = "e.g. Sci-Fi Books, Textbooks...";
        nc.submit_label = "Save";
        nc.max_length = 32;
        nc.on_submit = [this, fid](const std::string& label) {
            cfg_.add_gdrive_folder(label, fid);
            save_config();
            transfer_status_ = "Added Google Drive folder.";
            if (cfg_.gdrive_folders.size() == 1) {
                gdrive_stack_.clear();
                gdrive_stack_.push_back(cfg_.gdrive_folders[0]);
                gdrive_refresh_current();
            }
            show_screen(ScreenId::Transfer, -1, false);
        };
        open_keyboard(nc);
    };
    open_keyboard(kc);
}

void AvocadoApp::open_gdrive_preview(const std::vector<GDriveFolderEntry>& stack,
                                    const std::vector<GDriveFile>& sample_files,
                                    bool hide_downloaded,
                                    const std::string& downloading_id,
                                    const std::string& status_msg,
                                    uint8_t download_pct) {
    transfer_mode_ = 3;
    gdrive_hide_downloaded_ = hide_downloaded;
    gdrive_page_ = 0;
    gdrive_downloading_id_ = downloading_id;
    gdrive_download_pct_ = std::min<uint8_t>(download_pct, 100);
    gdrive_dl_total_ = 0;
    gdrive_dl_bytes_ = 0;
    for (const auto& f : sample_files) {
        if (!downloading_id.empty() && f.id == downloading_id) {
            gdrive_dl_total_ = f.size_bytes;
            gdrive_dl_bytes_ = (f.size_bytes * gdrive_download_pct_) / 100ull;
            break;
        }
    }
    gdrive_stack_ = stack;
    gdrive_files_ = sample_files;
    transfer_status_ = status_msg;
    show_screen(ScreenId::Transfer);
}


}  // namespace avocado

#include "avocado/ui/avocado_app.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/book_cache.h"
#include "avocado/ui/avocado_ui_helpers.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "avocado/ui/theme/avocado_icons.h"

namespace fs = std::filesystem;

namespace avocado {

void AvocadoApp::refresh_sync_digests_locked() {
    uint64_t bsig = 0x517cc1b727220a95ULL ^ static_cast<uint64_t>(cached_library_books_.size());
    for (const auto& f : cached_library_books_) {
        uint64_t e = fnv1a_64(f.rel_path);
        e ^= f.size_bytes * 0x9e3779b97f4a7c15ULL;
        e ^= (f.mtime_sec << 17) | (f.mtime_sec >> 47);
        bsig ^= e;
    }
    uint64_t ssig = 0x9e3779b97f4a7c15ULL;
    uint64_t csig = 0x243f6a8885a308d3ULL;
    size_t valid_summaries = 0;
    for (const auto& kv : progress_store_.cached_summaries()) {
        if (!kv.second.exists) continue;
        ++valid_summaries;
        const auto& se = kv.second;
        uint64_t kh = fnv1a_64(kv.first);
        uint64_t row = kh ^ (static_cast<uint64_t>(se.pct) << 1) ^ (se.ts << 9) ^
                       (static_cast<uint64_t>(se.chapter_idx) * 0xbf58476d1ce4e5b9ULL) ^
                       (static_cast<uint64_t>(se.page_idx) * 0x94d049bb133111ebULL) ^
                       (static_cast<uint64_t>(se.reading_seconds) << 19) ^
                       (static_cast<uint64_t>(se.highlight_count) << 27) ^
                       (static_cast<uint64_t>(se.bookmark_count) << 41) ^
                       (se.finished ? 0x8000000000000000ULL : 0ULL);
        ssig ^= row;
        if (se.highlight_count > 0 || se.hl_sig != 0) {
            csig += (kh ^ se.hl_sig ^ (se.ts << 13));
        }
    }
    ssig ^= static_cast<uint64_t>(valid_summaries) * 0x94d049bb133111ebULL;
    for (const auto& kv : category_store_.entries()) {
        uint32_t sidx_bits = 0;
        std::memcpy(&sidx_bits, &kv.second.series_index, sizeof(sidx_bits));
        uint64_t ch = fnv1a_64(kv.first) ^ fnv1a_64(kv.second.category, 0x94d049bb133111ebULL) ^
                      fnv1a_64(kv.second.series, 0xbf58476d1ce4e5b9ULL) ^
                      fnv1a_64(kv.second.genres, 0x517cc1b727220a95ULL) ^
                      (static_cast<uint64_t>(sidx_bits) << 23);
        ssig ^= ch;
    }
    sync_books_sig_.store(bsig ? bsig : 1ULL, std::memory_order_relaxed);
    sync_state_sig_.store(ssig ? ssig : 1ULL, std::memory_order_relaxed);
    sync_clip_sig_.store(csig ? csig : 1ULL, std::memory_order_relaxed);
}

void AvocadoApp::stop_transfer_services_async(ScreenId return_screen, int return_detail) {
    hal_.cancel_wifi_connect();
    web_drop_.request_stop();
    show_loading_screen(icons::ICON_WIFI, "Stopping Transfer…",
                        "Turning Wi-Fi off cleanly",
                        [this, return_screen, return_detail]() {
                            stop_transfer_services();
                            show_screen(return_screen, return_detail, false);
                        });
}

void AvocadoApp::open_wifi_settings_from_transfer() {
    transfer_start_pending_ = false;
    hal_.cancel_wifi_connect();
    web_drop_.request_stop();
    transfer_start_job_.cancel.store(true, std::memory_order_relaxed);
    if (transfer_start_job_.worker.joinable()) transfer_start_job_.worker.join();
    transfer_start_job_.active.store(false, std::memory_order_release);
    transfer_start_job_.done.store(false, std::memory_order_release);
    web_drop_.stop();
    transfer_mode_ = 0;
    transfer_resume_wifi_mode2_ = true;
    transfer_status_.clear();
    if (!hal_.wifi_enabled()) {
        hal_.set_wifi_enabled(true);
    }
    show_screen(ScreenId::SettingsDetail, 3, true, +1);
}

void AvocadoApp::stop_transfer_services() {
    transfer_start_pending_ = false;
    hal_.cancel_wifi_connect();
    web_drop_.request_stop();
    transfer_start_job_.cancel.store(true, std::memory_order_relaxed);
    if (transfer_start_job_.worker.joinable()) transfer_start_job_.worker.join();
    transfer_start_job_.active.store(false, std::memory_order_release);
    transfer_start_job_.done.store(false, std::memory_order_release);
    const bool had_web_drop = web_drop_.is_running();
    web_drop_.stop();
    if (had_web_drop) {
        hal_.log("transfer", "Web Drop server stopped cleanly");
    }
    // Drain all queued config/pair/book-delete items safely; defer full SD scans to lazy Library open.
    {
        std::vector<std::pair<std::string, std::string>> cfg_batch;
        bool need_book_refresh = false;
        {
            std::lock_guard<std::mutex> lk(incoming_mu_);
            if (!incoming_cfg_.empty()) cfg_batch.swap(incoming_cfg_);
            if (!incoming_books_.empty()) {
                incoming_books_.clear();
                need_book_refresh = true;
            }
            incoming_precache_all_ = false;
        }
        apply_incoming_cfg_batch(cfg_batch);
        if (incoming_fs_changed_.exchange(false, std::memory_order_acq_rel) || need_book_refresh) {
            std::lock_guard<std::mutex> clk(companion_mu_);
            library_cache_valid_ = false;
        }
    }
    flush_pending_saves(true);
    gdrive_list_job_.cancel.store(true, std::memory_order_relaxed);
    if (gdrive_list_job_.worker.joinable()) gdrive_list_job_.worker.join();
    gdrive_list_job_.active.store(false, std::memory_order_release);
    gdrive_list_job_.done.store(false, std::memory_order_release);
    if (transfer_mode_ == 1 || hal_.wifi_hotspot_active()) {
        hal_.set_wifi_hotspot(false);
    } else if (transfer_mode_ == 2) {
        hal_.set_wifi_enabled(false);
    }
    if (transfer_mode_ == 4 && is_usb_msc_active()) {
        enable_usb_msc(false);
    }
    transfer_mode_ = 0;
}

void AvocadoApp::apply_incoming_cfg_batch(const std::vector<std::pair<std::string, std::string>>& cfg_batch) {
    if (cfg_batch.empty()) return;
    for (const auto& kv : cfg_batch) {
        const auto& k = kv.first;
        const auto& v = kv.second;
        if (k == "gdrive_folder_id") {
            std::string fid = GDriveClient::extract_folder_id(v);
            cfg_.gdrive_folder_id = fid;
            if (!fid.empty()) cfg_.add_gdrive_folder("Google Drive", fid);
        } else if (k == "gdrive_add_folder") {
            auto bar = v.find('|');
            std::string nm = (bar == std::string::npos) ? "" : v.substr(0, bar);
            std::string fid = GDriveClient::extract_folder_id((bar == std::string::npos) ? v : v.substr(bar + 1));
            if (!fid.empty()) cfg_.add_gdrive_folder(nm, fid);
        } else if (k == "gdrive_remove_folder") {
            cfg_.remove_gdrive_folder(v);
        } else if (k == "gdrive_api_key") cfg_.gdrive_api_key = v;
        else if (k == "kosync_url") cfg_.kosync_url = v;
        else if (k == "kosync_user") cfg_.kosync_user = v;
        else if (k == "kosync_pass") cfg_.kosync_pass = v;
        else if (k == "kosync_enabled") cfg_.kosync_enabled = (v == "1" || v == "true" || v == "on");
        else if (k == "kosync_match_filename") cfg_.kosync_match_filename = (v == "1" || v == "true" || v == "on");
        else if (k == "daily_goal_min") cfg_.daily_goal_min = static_cast<uint16_t>(std::clamp(std::atoi(v.c_str()), 5, 240));
        else if (k == "yearly_book_goal") cfg_.yearly_book_goal = static_cast<uint16_t>(std::clamp(std::atoi(v.c_str()), 1, 365));
        else if (k == "standby_min") cfg_.standby_timeout_sec = static_cast<uint16_t>(std::clamp(std::atoi(v.c_str()), 0, 60) * 60);
        else if (k == "poweroff_min") cfg_.poweroff_timeout_min = static_cast<uint16_t>(std::clamp(std::atoi(v.c_str()), 0, 480));
        else if (k == "face_down_sleep") {
            cfg_.face_down_sleep = (v == "1" || v == "true" || v == "on");
            face_down_since_ms_ = 0;
            sync_accel_power();
        }
        else if (k == "owner_name") cfg_.owner_name = v;
        else if (k == "owner_contact") cfg_.owner_contact = v;
        else if (k == "owner_message") cfg_.owner_message = v;
        else if (k == "fl_enabled") {
            cfg_.frontlight.enabled = (v == "1" || v == "true" || v == "on");
            hal_.set_frontlight(cfg_.frontlight);
        } else if (k == "fl_brightness") {
            cfg_.frontlight.brightness = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 0, 100));
            hal_.set_frontlight(cfg_.frontlight);
        } else if (k == "fl_warmth") {
            cfg_.frontlight.warmth = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 0, 100));
            hal_.set_frontlight(cfg_.frontlight);
        } else if (k == "refresh_mode") {
            cfg_.refresh_mode = static_cast<RefreshMode>(std::clamp(std::atoi(v.c_str()), 0, 2));
            hal_.set_refresh_mode(cfg_.refresh_mode);
        } else if (k == "full_refresh_interval") {
            cfg_.full_refresh_interval = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 0, 30));
            hal_.set_full_refresh_interval(cfg_.full_refresh_interval);
        } else if (k == "sleep_style") {
            cfg_.sleep_style = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 0, 3));
            hal_.set_preserve_sleep_on_poweroff(cfg_.sleep_style == 0 || cfg_.sleep_style == 1);
        } else if (k == "selected_wallpaper") {
            cfg_.selected_wallpaper = v;
        } else if (k == "lock_show_clock") cfg_.lock_show_clock = (v == "1" || v == "true" || v == "on");
        else if (k == "lock_show_progress") cfg_.lock_show_progress = (v == "1" || v == "true" || v == "on");
        else if (k == "lock_show_owner") cfg_.lock_show_owner = (v == "1" || v == "true" || v == "on");
        else if (k == "lock_show_battery") cfg_.lock_show_battery = (v == "1" || v == "true" || v == "on");
        else if (k == "reading_font") {
            cfg_.reading_font = v;
            configure_page_renderer();
        } else if (k == "ui_font") {
            set_ui_font(v);
        } else if (k == "__deleted_book__") {
            std::lock_guard<std::mutex> clk(companion_mu_);
            close_book_if_matches(v);
            library_cache_valid_ = false;
            if (cfg_.current_book_path == v ||
                (!cfg_.current_book_path.empty() &&
                 BookProgressStore::hash_book_filename(cfg_.current_book_path) ==
                     BookProgressStore::hash_book_filename(v))) {
                select_next_active_book(v);
            }
        } else if (k == "__pair_device__") {
            auto b1 = v.find('|');
            auto b2 = (b1 == std::string::npos) ? std::string::npos : v.find('|', b1 + 1);
            if (b1 != std::string::npos && b2 != std::string::npos) {
                cfg_.add_paired_device(v.substr(0, b1), v.substr(b1 + 1, b2 - b1 - 1), v.substr(b2 + 1));
                {
                    std::lock_guard<std::mutex> slk(cfg_snap_mu_);
                    companion_forget_pending_ = false;
                }
                web_drop_.set_trusted_tokens(cfg_.paired_tokens());
                save_config_now();
            }
        } else if (k == "__forget_paired__") {
            cfg_.paired_devices.clear();
            {
                std::lock_guard<std::mutex> slk(cfg_snap_mu_);
                companion_forget_pending_ = false;
            }
            web_drop_.set_trusted_tokens({});
            save_config_now();
        }
        sync_rev_.fetch_add(1, std::memory_order_relaxed);
        log_event("config", "Updated " + k + " via Web Manager");
    }
    save_config();
}

void AvocadoApp::process_incoming_transfers_tick() {
    if (is_usb_msc_active()) return;
    std::vector<std::string> batch;
    std::vector<std::pair<std::string, std::string>> cfg_batch;
    bool run_precache_all = false;
    bool reload_dict = false;
    {
        std::lock_guard<std::mutex> lk(incoming_mu_);
        if (!incoming_books_.empty()) batch.swap(incoming_books_);
        if (!incoming_cfg_.empty()) cfg_batch.swap(incoming_cfg_);
        if (incoming_precache_all_) {
            run_precache_all = true;
            incoming_precache_all_ = false;
        }
        if (incoming_dict_reload_) {
            reload_dict = true;
            incoming_dict_reload_ = false;
        }
    }
    apply_incoming_cfg_batch(cfg_batch);
    bool saw_audio = false;
    bool saw_book = false;
    bool saw_wallpaper = false;
    if (!batch.empty()) {
        std::unique_lock<std::mutex> blk(companion_mu_, std::try_to_lock);
        if (!blk.owns_lock()) {
            std::lock_guard<std::mutex> il(incoming_mu_);
            incoming_books_.insert(incoming_books_.end(),
                                   std::make_move_iterator(batch.begin()),
                                   std::make_move_iterator(batch.end()));
        } else {
            for (const auto& p : batch) {
                std::string ext = fs::path(p).extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (ext == ".mp3") {
                    saw_audio = true;
                } else if (ext == ".epub" || ext == ".txt") {
                    library_index_.refresh_file(p);
                    saw_book = true;
                } else if (ext == ".jpg" || ext == ".jpeg" || ext == ".png" || ext == ".bmp") {
                    saw_wallpaper = true;
                }
                cover_cache_.invalidate(p);
                enqueue_precache_targets(p);
            }
            if (saw_book) {
                refresh_library_cache_unlocked(false);
                refresh_sync_digests_locked();
                sync_rev_.fetch_add(1, std::memory_order_relaxed);
            }
            if (saw_wallpaper) {
                wallpapers_cache_valid_ = false;
            }
        }
    }
    if (reload_dict) {
        dict_.close();
        dict_attempted_ = false;
        auto dicts = paths_.list_dictionaries();
        if (!dicts.empty() && dict_.open(dicts[0].full_path)) {
            hal_.log("dict", "Reloaded '" + dict_.name() + "' (" + std::to_string(dict_.word_count()) + " words)");
        }
    }
    if (saw_audio) {
        cached_audio_count_ = paths_.list_audiobooks().size();
        audio_cache_valid_ = false;
    }
    if (incoming_fs_changed_.exchange(false, std::memory_order_acq_rel)) {
        std::unique_lock<std::mutex> clk(companion_mu_, std::try_to_lock);
        if (!clk.owns_lock()) {
            // Defer to the next UI tick so HTTP I/O never freezes LVGL/E-Ink rendering.
            incoming_fs_changed_.store(true, std::memory_order_release);
        } else {
            invalidate_font_path_cache();
            category_store_.load(true);
            progress_store_.invalidate_cache();
            progress_store_.preload_dir();
            refresh_library_cache_unlocked(true);
            refresh_sync_digests_locked();
            audio_cache_valid_ = false;
            wallpapers_cache_valid_ = false;
            sync_rev_.fetch_add(1, std::memory_order_relaxed);
            if (book_.is_open()) {
                BookProgress latest;
                if (progress_store_.load(book_.meta().path, latest)) {
                    const bool hl_changed = (latest.highlights.size() != book_prog_.highlights.size());
                    book_prog_.highlights = latest.highlights;
                    book_prog_.bookmarks = latest.bookmarks;
                    if (hl_changed) {
                        for (auto& slot : page_cache_) {
                            slot.chapter = -1;
                            slot.page = -1;
                            slot.pixels.clear();
                            slot.words.clear();
                        }
                    }
                    bool jumped = false;
                    if (latest.updated_ts > book_prog_.updated_ts) {
                        const bool pos_changed = (latest.chapter_idx != cur_chapter_ || latest.page_idx != cur_page_ ||
                                                  latest.chapter_frac >= 0.0f ||
                                                  latest.progress_pct != book_prog_.progress_pct);
                        book_prog_.progress_pct = latest.progress_pct;
                        book_prog_.chapter_idx = latest.chapter_idx;
                        book_prog_.page_idx = latest.page_idx;
                        book_prog_.chapter_frac = latest.chapter_frac;
                        book_prog_.finished = latest.finished;
                        book_prog_.reading_seconds = std::max(book_prog_.reading_seconds, latest.reading_seconds);
                        book_prog_.updated_ts = latest.updated_ts;
                        cfg_.current_book_progress = latest.progress_pct;
                        if (pos_changed && screen_ == ScreenId::Reader) {
                            int ch = std::clamp(latest.chapter_idx, 0, std::max(0, book_.chapter_count() - 1));
                            int pg = std::max(0, latest.page_idx);
                            if (latest.chapter_idx == 0 && latest.page_idx == 0 && latest.chapter_frac < 0.0f &&
                                latest.progress_pct > 0 && !book_.chapter_byte_sizes().empty()) {
                                float cf = 0.0f;
                                map_percentage_to_chapter_page(book_.chapter_byte_sizes(),
                                                               static_cast<float>(latest.progress_pct) / 100.0f, ch, cf);
                                book_prog_.chapter_frac = cf;
                            }
                            jump_to_chapter(ch, pg);
                            jumped = true;
                        }
                    }
                    if (hl_changed && !jumped && screen_ == ScreenId::Reader && reader_modal_ == ReaderModal::None) {
                        if (!update_reader_in_place()) {
                            lv_obj_clean(root_);
                            render_reader();
                        }
                    }
                }
            }
        }
    }
    if (run_precache_all) {
        std::unique_lock<std::mutex> clk(companion_mu_, std::try_to_lock);
        if (clk.owns_lock()) {
            library_cache_valid_ = false;
            library_index_.sync(paths_);
            queue_uncached_media_precache();
        } else {
            std::lock_guard<std::mutex> il(incoming_mu_);
            incoming_precache_all_ = true;
        }
    }
    if (web_drop_.is_running() &&
        (last_web_status_ms_ == 0 || last_tick_ms_ < last_web_status_ms_ ||
         (last_tick_ms_ - last_web_status_ms_) >= 1500u)) {
        std::unique_lock<std::mutex> clk(companion_mu_, std::try_to_lock);
        if (clk.owns_lock()) {
            last_web_status_ms_ = last_tick_ms_;
            auto bat = hal_.get_battery();
            auto st = stats_store_.summarize(hal_.get_time(), cfg_.daily_goal_min);
            size_t books_cnt = !library_index_.entries().empty() ? library_index_.entries().size()
                                                                 : cached_library_books_.size();
            char js[256];
            std::snprintf(js, sizeof(js),
                          "{\"mode\":\"%s\",\"battery\":%u,\"books\":%zu,\"audio\":%zu,"
                          "\"today_min\":%u,\"streak\":%u,\"cache_queue\":%zu",
                          is_power_saver() ? "Light Mode" : "Full Mode",
                          static_cast<unsigned>(bat.percent), books_cnt, cached_audio_count_,
                          static_cast<unsigned>(st.today_minutes), static_cast<unsigned>(st.current_streak),
                          precache_jobs_.size());
            std::lock_guard<std::mutex> lk(incoming_mu_);
            web_status_json_ = js;
        }
    }
}

bool AvocadoApp::handle_companion_api(const std::string& method, const std::string& target,
                                      const std::string& body, int& out_code,
                                      std::string& out_ctype, std::string& out_body) {
    out_code = 200;
    out_ctype = "application/json";
    auto esc = [](const std::string& s) { return WebDropServer::json_escape(s); };
    auto resolve_book_full = [&](const std::string& rel_or_full) -> std::string {
        if (rel_or_full.empty()) return "";
        std::string raw = rel_or_full;
        const std::string bdir = paths_.books_dir();
        if (raw.rfind(bdir, 0) == 0) {
            raw = raw.substr(bdir.size());
            if (!raw.empty() && raw[0] == '/') raw.erase(0, 1);
        }
        std::string clean = WebDropServer::sanitize_rel_subpath(raw);
        if (clean.empty()) return "";
        return bdir + "/" + clean;
    };

    if (method == "GET" && target.rfind("/api/library", 0) == 0) {
        std::lock_guard<std::mutex> lk(companion_mu_);
        if (!library_cache_valid_) refresh_library_cache_unlocked(false);
        category_store_.load();
        const std::string off_s = WebDropServer::query_param(target, "offset");
        const std::string lim_s = WebDropServer::query_param(target, "limit");
        const size_t total = cached_library_books_.size();
        const size_t off = off_s.empty() ? 0u : static_cast<size_t>(std::max(0, std::atoi(off_s.c_str())));
        const size_t lim = lim_s.empty() ? total : static_cast<size_t>(std::max(0, std::atoi(lim_s.c_str())));
        const size_t start_i = std::min(off, total);
        const size_t end_i = (lim == 0) ? total : std::min(total, start_i + lim);

        std::ostringstream ss;
        ss << "[";
        bool first = true;
        for (size_t idx = start_i; idx < end_i; ++idx) {
            if (web_drop_.stop_requested()) return false;
            const auto& f = cached_library_books_[idx];
            BookMeta meta = library_index_.get_or_probe(f.full_path, f.size_bytes, f.mtime_sec, false);
            const auto* ce = category_store_.find(f.rel_path);
            std::string series = (ce && !ce->series.empty()) ? ce->series : meta.series;
            float sidx = (ce && ce->series_index > 0.0f) ? ce->series_index : meta.series_index;
            std::string genres = (ce && !ce->genres.empty()) ? ce->genres : meta.genres;
            std::string cat = category_store_.resolve_category(f.rel_path, series, genres);

            uint8_t pct = 0;
            uint64_t ts = 0;
            uint16_t bmk = 0;
            bool started = false;
            bool finished = false;
            uint32_t rsec = 0;
            uint16_t hcnt = 0;
            int ch_idx = 0;
            int pg_idx = 0;
            progress_store_.get_summary(f.full_path, pct, ts, &bmk, &started, &finished, &rsec, &hcnt, &ch_idx, &pg_idx);
            finished = finished || pct >= 100;
            if (!first) ss << ",";
            first = false;
            ss << "{\"rel_path\":\"" << esc(f.rel_path) << "\""
               << ",\"title\":\"" << esc(meta.title) << "\""
               << ",\"author\":\"" << esc(meta.author) << "\""
               << ",\"category\":\"" << esc(cat) << "\""
               << ",\"series\":\"" << esc(series) << "\""
               << ",\"series_index\":" << sidx
               << ",\"genres\":\"" << esc(genres) << "\""
               << ",\"progress_pct\":" << static_cast<int>(pct)
               << ",\"chapter_idx\":" << ch_idx
               << ",\"page_idx\":" << pg_idx
               << ",\"finished\":" << (finished ? "true" : "false")
               << ",\"reading_seconds\":" << rsec
               << ",\"updated_ts\":" << ts
               << ",\"bookmark_count\":" << bmk
               << ",\"highlight_count\":" << hcnt
               << ",\"size_bytes\":" << f.size_bytes
               << ",\"hash\":\"" << BookProgressStore::hash_book_filename(f.full_path) << "\""
               << ",\"fn_md5\":\"" << KoSyncClient::document_filename_md5(f.full_path) << "\"}";
        }
        ss << "]";
        out_body = ss.str();
        return true;
    }

    if (method == "GET" && target.rfind("/api/book/hash", 0) == 0) {
        std::string rel = WebDropServer::sanitize_rel_subpath(WebDropServer::query_param(target, "path"));
        std::string fp = resolve_book_full(rel);
        std::error_code ec;
        if (fp.empty() || !fs::exists(fp, ec)) {
            out_code = 404;
            out_ctype = "text/plain";
            out_body = "Book not found";
            return true;
        }
        std::string pmd5 = KoSyncClient::document_partial_md5(fp);
        std::string fmd5 = KoSyncClient::document_filename_md5(fp);
        out_body = "{\"rel_path\":\"" + esc(rel) + "\",\"partial_md5\":\"" + esc(pmd5) +
                   "\",\"fn_md5\":\"" + esc(fmd5) + "\"}";
        return true;
    }

    if ((method == "GET" || method == "POST") && target.rfind("/api/book/meta", 0) == 0) {
        std::string rel = WebDropServer::sanitize_rel_subpath(WebDropServer::query_param(target, "path"));
        std::string fp = resolve_book_full(rel);
        std::error_code ec;
        if (fp.empty() || !fs::exists(fp, ec)) {
            out_code = 404;
            out_ctype = "text/plain";
            out_body = "Book not found";
            return true;
        }
        struct SidecarMeta {
            std::string title, author, language, publisher, publish_year, isbn, genres, series, description;
            float series_index = 0.0f;
            int page_count = 0;
        };
        const std::string meta_tsv = paths_.settings_dir() + "/book_meta.tsv";
        auto clean_tsv = [](std::string s) {
            for (char& c : s) if (c == '\t' || c == '\r' || c == '\n') c = ' ';
            return s;
        };
        auto load_sidecar = [&]() {
            std::unordered_map<std::string, SidecarMeta> map;
            std::ifstream in(meta_tsv);
            std::string line;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty() || line[0] == '#') continue;
                std::vector<std::string> c;
                size_t st = 0;
                while (true) {
                    size_t tab = line.find('\t', st);
                    if (tab == std::string::npos) { c.push_back(line.substr(st)); break; }
                    c.push_back(line.substr(st, tab - st));
                    st = tab + 1;
                }
                if (c.size() < 2 || c[0].empty()) continue;
                SidecarMeta sm;
                if (c.size() > 1) sm.title = c[1];
                if (c.size() > 2) sm.author = c[2];
                if (c.size() > 3) sm.language = c[3];
                if (c.size() > 4) sm.publisher = c[4];
                if (c.size() > 5) sm.publish_year = c[5];
                if (c.size() > 6) sm.isbn = c[6];
                if (c.size() > 7) sm.genres = c[7];
                if (c.size() > 8) sm.series = c[8];
                if (c.size() > 9) sm.series_index = std::strtof(c[9].c_str(), nullptr);
                if (c.size() > 10) sm.page_count = std::atoi(c[10].c_str());
                if (c.size() > 11) sm.description = c[11];
                map[c[0]] = std::move(sm);
            }
            return map;
        };

        if (method == "POST") {
            std::lock_guard<std::mutex> lk(companion_mu_);
            auto map = load_sidecar();
            SidecarMeta sm = map[rel];
            std::istringstream iss(body);
            std::string line;
            while (std::getline(iss, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string k = line.substr(0, eq);
                std::string v = clean_tsv(line.substr(eq + 1));
                if (v.empty()) continue;
                if (k == "title") sm.title = v;
                else if (k == "author") sm.author = v;
                else if (k == "language") sm.language = v;
                else if (k == "publisher") sm.publisher = v;
                else if (k == "publish_year") sm.publish_year = v;
                else if (k == "isbn") sm.isbn = v;
                else if (k == "genres") sm.genres = v;
                else if (k == "series") sm.series = v;
                else if (k == "series_index") sm.series_index = std::strtof(v.c_str(), nullptr);
                else if (k == "page_count") sm.page_count = std::atoi(v.c_str());
                else if (k == "description") sm.description = v.substr(0, 1400);
            }
            map[rel] = std::move(sm);
            fs::create_directories(paths_.settings_dir(), ec);
            const std::string tmp_meta = meta_tsv + ".tmp";
            bool ok = false;
            {
                std::ofstream out(tmp_meta, std::ios::trunc);
                if (out) {
                    out << "# rel_path\ttitle\tauthor\tlanguage\tpublisher\tpublish_year\tisbn\tgenres\tseries\tseries_index\tpage_count\tdescription\n";
                    for (const auto& kv : map) {
                        const auto& x = kv.second;
                        out << clean_tsv(kv.first) << '\t' << clean_tsv(x.title) << '\t' << clean_tsv(x.author) << '\t'
                            << clean_tsv(x.language) << '\t' << clean_tsv(x.publisher) << '\t' << clean_tsv(x.publish_year) << '\t'
                            << clean_tsv(x.isbn) << '\t' << clean_tsv(x.genres) << '\t' << clean_tsv(x.series) << '\t'
                            << x.series_index << '\t' << x.page_count << '\t' << clean_tsv(x.description) << '\n';
                    }
                    out.flush();
                    ok = out.good();
                }
            }
            if (ok) ok = atomic_replace_file(tmp_meta, meta_tsv);
            if (!ok) fs::remove(tmp_meta, ec);
            if (ok) {
                refresh_sync_digests_locked();
                sync_rev_.fetch_add(1, std::memory_order_relaxed);
            }
            out_body = ok ? "{\"ok\":true}" : "{\"ok\":false}";
            if (!ok) out_code = 500;
            return true;
        }

        std::unordered_map<std::string, SidecarMeta> sidecar_map;
        {
            std::lock_guard<std::mutex> lk(companion_mu_);
            sidecar_map = load_sidecar();
        }
        auto sit = sidecar_map.find(rel);
        BookMeta m = BookDocument::probe_meta(fp);
        int est_pages = (sit != sidecar_map.end() && sit->second.page_count > 0) ? sit->second.page_count : 0;
        if (est_pages <= 0) {
            BookDocument doc;
            if (doc.open(fp, paths_.cache_dir())) {
                uint64_t tot_bytes = 0;
                for (uint32_t cb : doc.chapter_byte_sizes()) tot_bytes += cb;
                est_pages = static_cast<int>(std::max<uint64_t>(1ull, (tot_bytes + 1399ull) / 1400ull));
                if (m.author == "Unknown Author" && !doc.meta().author.empty()) m.author = doc.meta().author;
                if (m.language.empty() && !doc.meta().language.empty()) m.language = doc.meta().language;
                if (m.genres.empty() && !doc.meta().genres.empty()) m.genres = doc.meta().genres;
                if (m.publisher.empty() && !doc.meta().publisher.empty()) m.publisher = doc.meta().publisher;
                if (m.publish_year.empty() && !doc.meta().publish_year.empty()) m.publish_year = doc.meta().publish_year;
                if (m.isbn.empty() && !doc.meta().isbn.empty()) m.isbn = doc.meta().isbn;
                if (m.description.empty() && !doc.meta().description.empty()) m.description = doc.meta().description;
            }
        }
        if (sit != sidecar_map.end()) {
            const auto& sm = sit->second;
            if (!sm.title.empty()) m.title = sm.title;
            if (!sm.author.empty()) m.author = sm.author;
            if (!sm.language.empty()) m.language = sm.language;
            if (!sm.publisher.empty()) m.publisher = sm.publisher;
            if (!sm.publish_year.empty()) m.publish_year = sm.publish_year;
            if (!sm.isbn.empty()) m.isbn = sm.isbn;
            if (!sm.genres.empty()) m.genres = sm.genres;
            if (!sm.series.empty()) m.series = sm.series;
            if (sm.series_index > 0.0f) m.series_index = sm.series_index;
            if (sm.page_count > 0) est_pages = sm.page_count;
            if (!sm.description.empty()) m.description = sm.description;
        }
        std::ostringstream ss;
        ss << "{\"rel_path\":\"" << esc(rel) << "\""
           << ",\"title\":\"" << esc(m.title) << "\""
           << ",\"author\":\"" << esc(m.author) << "\""
           << ",\"language\":\"" << esc(m.language) << "\""
           << ",\"publisher\":\"" << esc(m.publisher) << "\""
           << ",\"publish_year\":\"" << esc(m.publish_year) << "\""
           << ",\"isbn\":\"" << esc(m.isbn) << "\""
           << ",\"genres\":\"" << esc(m.genres) << "\""
           << ",\"series\":\"" << esc(m.series) << "\""
           << ",\"series_index\":" << m.series_index
           << ",\"estimated_pages\":" << est_pages
           << ",\"description\":\"" << esc(m.description) << "\"}";
        out_body = ss.str();
        return true;
    }

    if (method == "GET" && target.rfind("/api/book/cover", 0) == 0) {
        std::string rel = WebDropServer::sanitize_rel_subpath(WebDropServer::query_param(target, "path"));
        std::string fp = resolve_book_full(rel);
        std::error_code ec;
        if (fp.empty() || !fs::exists(fp, ec)) {
            out_code = 404;
            out_ctype = "text/plain";
            out_body = "Book not found";
            return true;
        }
        BookDocument doc;
        std::vector<uint8_t> cov;
        if (!doc.open(fp, paths_.cache_dir()) || !doc.read_cover(cov) || cov.empty()) {
            out_code = 404;
            out_ctype = "text/plain";
            out_body = "No cover";
            return true;
        }
        bool is_png = (cov.size() >= 4 && cov[0] == 0x89 && cov[1] == 'P' && cov[2] == 'N' && cov[3] == 'G');
        out_ctype = is_png ? "image/png" : "image/jpeg";
        out_body.assign(reinterpret_cast<const char*>(cov.data()), cov.size());
        return true;
    }

    if (method == "GET" && target.rfind("/api/categories", 0) == 0) {
        std::lock_guard<std::mutex> lk(companion_mu_);
        category_store_.load();
        std::ostringstream ss;
        ss << "[";
        bool first = true;
        for (const auto& kv : category_store_.entries()) {
            if (!first) ss << ",";
            first = false;
            ss << "{\"rel_path\":\"" << esc(kv.second.rel_path) << "\""
               << ",\"category\":\"" << esc(kv.second.category) << "\""
               << ",\"series\":\"" << esc(kv.second.series) << "\""
               << ",\"series_index\":" << kv.second.series_index
               << ",\"genres\":\"" << esc(kv.second.genres) << "\"}";
        }
        ss << "]";
        out_body = ss.str();
        return true;
    }

    if (method == "POST" && target.rfind("/api/categories", 0) == 0) {
        std::lock_guard<std::mutex> lk(companion_mu_);
        std::string rel = WebDropServer::sanitize_rel_subpath(WebDropServer::query_param(target, "rel_path"));
        if (!rel.empty()) {
            CategoryStore::Entry e;
            e.rel_path = rel;
            e.category = WebDropServer::query_param(target, "category");
            e.series = WebDropServer::query_param(target, "series");
            e.series_index = std::strtof(WebDropServer::query_param(target, "series_index").c_str(), nullptr);
            e.genres = WebDropServer::query_param(target, "genres");
            category_store_.set_entry(e);
        } else if (!body.empty()) {
            std::vector<CategoryStore::Entry> rows;
            std::istringstream iss(body);
            std::string line;
            while (std::getline(iss, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty() || line[0] == '#') continue;
                std::vector<std::string> cols;
                size_t st = 0;
                while (true) {
                    size_t tab = line.find('\t', st);
                    if (tab == std::string::npos) { cols.push_back(line.substr(st)); break; }
                    cols.push_back(line.substr(st, tab - st));
                    st = tab + 1;
                }
                if (cols.size() < 2 || cols[0].empty()) continue;
                CategoryStore::Entry e;
                e.rel_path = WebDropServer::sanitize_rel_subpath(cols[0]);
                e.category = cols[1];
                if (cols.size() >= 3) e.series = cols[2];
                if (cols.size() >= 4) e.series_index = std::strtof(cols[3].c_str(), nullptr);
                if (cols.size() >= 5) e.genres = cols[4];
                if (!e.rel_path.empty()) rows.push_back(std::move(e));
            }
            category_store_.clear_and_replace(std::move(rows));
        }
        bool ok = category_store_.save();
        if (ok) {
            refresh_sync_digests_locked();
            sync_rev_.fetch_add(1, std::memory_order_relaxed);
        }
        incoming_fs_changed_.store(true, std::memory_order_release);
        out_body = ok ? "{\"ok\":true}" : "{\"ok\":false}";
        if (!ok) out_code = 500;
        return true;
    }

    const std::string qpath = [&]() {
        auto qm = target.find('?');
        return (qm == std::string::npos) ? target : target.substr(0, qm);
    }();
    if (method == "GET" && qpath == "/api/sync/manifest") {
        std::lock_guard<std::mutex> lk(companion_mu_);
        if (!library_cache_valid_) refresh_library_cache_unlocked(false);
        if (!progress_store_.dir_preloaded()) progress_store_.preload_dir();
        category_store_.load();
        refresh_sync_digests_locked();
        auto clean_tsv = [](std::string s) {
            for (char& ch : s) {
                if (ch == '\t' || ch == '\n' || ch == '\r') ch = ' ';
            }
            return s;
        };
        std::ostringstream ss;
        ss << "# rel_path\thash\tsize\tmtime\tpct\tch\tpg\tfin\trsec\tts\thl\tbmk\tcat\n";
        for (const auto& f : cached_library_books_) {
            if (web_drop_.stop_requested()) return false;
            const auto* ce = category_store_.find(f.rel_path);
            std::string series = ce ? ce->series : "";
            std::string genres = ce ? ce->genres : "";
            std::string cat = category_store_.resolve_category(f.rel_path, series, genres);
            uint8_t pct = 0;
            uint64_t ts = 0;
            uint16_t bmk = 0;
            bool started = false;
            bool finished = false;
            uint32_t rsec = 0;
            uint16_t hcnt = 0;
            int ch_idx = 0;
            int pg_idx = 0;
            progress_store_.get_summary(f.full_path, pct, ts, &bmk, &started, &finished, &rsec, &hcnt, &ch_idx, &pg_idx);
            finished = finished || pct >= 100;
            ss << clean_tsv(f.rel_path) << '\t'
               << BookProgressStore::hash_book_filename(f.full_path) << '\t'
               << f.size_bytes << '\t'
               << f.mtime_sec << '\t'
               << static_cast<int>(pct) << '\t'
               << ch_idx << '\t'
               << pg_idx << '\t'
               << (finished ? 1 : 0) << '\t'
               << rsec << '\t'
               << ts << '\t'
               << hcnt << '\t'
               << bmk << '\t'
               << clean_tsv(cat) << '\n';
        }
        out_ctype = "text/tab-separated-values; charset=utf-8";
        out_body = ss.str();
        return true;
    }

    if (method == "GET" && qpath == "/api/clippings") {
        std::lock_guard<std::mutex> lk(companion_mu_);
        std::unordered_map<std::string, std::pair<std::string, std::string>> fb;
        for (const auto& kv : library_index_.entries()) {
            fb[BookProgressStore::hash_book_filename(kv.first)] = {kv.first, kv.second.title};
        }
        auto all = progress_store_.list_all_highlights(fb);
        const std::string bdir = paths_.books_dir() + "/";
        const std::string ldir = paths_.legacy_books_dir() + "/";
        std::ostringstream ss;
        ss << "[";
        for (size_t i = 0; i < all.size(); ++i) {
            if (web_drop_.stop_requested()) return false;
            if (i > 0) ss << ",";
            const auto& h = all[i];
            std::string rel = (h.book_path.rfind(bdir, 0) == 0)
                                  ? h.book_path.substr(bdir.size())
                                  : ((h.book_path.rfind(ldir, 0) == 0)
                                         ? h.book_path.substr(ldir.size())
                                         : fs::path(h.book_path).filename().string());
            ss << "{\"book_path\":\"" << esc(h.book_path) << "\""
               << ",\"rel_path\":\"" << esc(rel) << "\""
               << ",\"book_title\":\"" << esc(h.book_title) << "\""
               << ",\"chapter_idx\":" << h.chapter_idx
               << ",\"page_idx\":" << h.page_idx
               << ",\"highlight_idx\":" << h.highlight_idx
               << ",\"updated_ts\":" << h.updated_ts
               << ",\"created_ts\":" << h.created_ts
               << ",\"text\":\"" << esc(h.text) << "\""
               << ",\"note\":\"" << esc(h.note) << "\"}";
        }
        ss << "]";
        out_body = ss.str();
        return true;
    }

    if (method == "POST" && target.rfind("/api/clippings/add", 0) == 0) {
        std::lock_guard<std::mutex> lk(companion_mu_);
        std::string bparam = WebDropServer::query_param(target, "book");
        std::string ch_s = WebDropServer::query_param(target, "ch");
        std::string pg_s = WebDropServer::query_param(target, "pg");
        std::string ts_s = WebDropServer::query_param(target, "ts");
        std::string htext = WebDropServer::query_param(target, "text");
        std::string hnote = WebDropServer::query_param(target, "note");
        if (!body.empty()) {
            std::istringstream iss(body);
            std::string line;
            while (std::getline(iss, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string k = line.substr(0, eq);
                std::string v = line.substr(eq + 1);
                if (k == "book" && !v.empty()) bparam = v;
                else if ((k == "ch" || k == "chapter_idx") && !v.empty()) ch_s = v;
                else if ((k == "pg" || k == "page_idx") && !v.empty()) pg_s = v;
                else if ((k == "ts" || k == "created_ts") && !v.empty()) ts_s = v;
                else if (k == "text" && !v.empty()) htext = v;
                else if (k == "note") hnote = v;
            }
        }
        auto flatten = [](std::string s) {
            for (char& c : s) {
                if (c == '\n' || c == '\r' || c == '|') c = ' ';
            }
            return s;
        };
        htext = flatten(htext);
        hnote = flatten(hnote);
        std::string full = resolve_book_full(bparam);
        std::error_code ec;
        if (full.empty() || !fs::exists(full, ec) || htext.empty()) {
            out_code = full.empty() || !fs::exists(full, ec) ? 404 : 400;
            out_body = "{\"ok\":false,\"error\":\"Book or highlight text missing\"}";
            return true;
        }
        BookProgress bp;
        (void)progress_store_.load(full, bp);
        bp.book_path = full;
        const int ch = ch_s.empty() ? 0 : std::max(0, std::atoi(ch_s.c_str()));
        const int pg = pg_s.empty() ? 0 : std::max(0, std::atoi(pg_s.c_str()));
        const uint64_t ts = ts_s.empty() ? rtc_epoch_sec() : static_cast<uint64_t>(std::strtoull(ts_s.c_str(), nullptr, 10));
        bool duplicate = false;
        for (auto& h : bp.highlights) {
            if (h.chapter_idx == ch && h.text == htext) {
                if (!hnote.empty() && h.note != hnote) h.note = hnote;
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            Highlight hl;
            hl.chapter_idx = ch;
            hl.page_idx = pg;
            hl.text = std::move(htext);
            hl.note = std::move(hnote);
            hl.created_ts = ts;
            bp.highlights.push_back(std::move(hl));
        }
        if (bp.updated_ts == 0) bp.updated_ts = ts;
        bool saved = progress_store_.save(full, bp);
        if (saved) {
            my_clippings_dirty_ms_.store(last_tick_ms_, std::memory_order_relaxed);
            my_clippings_dirty_.store(true, std::memory_order_release);
            BookProgressStore::export_koreader_sdr(full, bp);
            refresh_sync_digests_locked();
            sync_rev_.fetch_add(1, std::memory_order_relaxed);
            incoming_fs_changed_.store(true, std::memory_order_release);
        } else {
            out_code = 500;
        }
        out_body = saved ? "{\"ok\":true,\"count\":" + std::to_string(bp.highlights.size()) + "}" : "{\"ok\":false}";
        return true;
    }

    if (method == "POST" && target.rfind("/api/clippings/delete", 0) == 0) {
        std::lock_guard<std::mutex> lk(companion_mu_);
        std::string bparam = WebDropServer::query_param(target, "book");
        std::string idx_s = WebDropServer::query_param(target, "idx");
        std::string ch_s = WebDropServer::query_param(target, "ch");
        std::string htext = WebDropServer::query_param(target, "text");
        if (!body.empty()) {
            std::istringstream iss(body);
            std::string line;
            while (std::getline(iss, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string k = line.substr(0, eq);
                std::string v = line.substr(eq + 1);
                if (k == "book" && !v.empty()) bparam = v;
                else if (k == "idx" && !v.empty()) idx_s = v;
                else if ((k == "ch" || k == "chapter_idx") && !v.empty()) ch_s = v;
                else if (k == "text" && !v.empty()) htext = v;
            }
        }
        std::string full = resolve_book_full(bparam);
        size_t idx = idx_s.empty() ? static_cast<size_t>(-1) : static_cast<size_t>(std::strtoull(idx_s.c_str(), nullptr, 10));
        int ch = ch_s.empty() ? -1 : std::atoi(ch_s.c_str());
        if (full.empty() || !progress_store_.remove_highlight_match(full, idx, ch, htext)) {
            out_code = 404;
            out_body = "{\"ok\":false,\"error\":\"Clipping not found\"}";
            return true;
        }
        my_clippings_dirty_ms_.store(last_tick_ms_, std::memory_order_relaxed);
        my_clippings_dirty_.store(true, std::memory_order_release);
        BookProgress bp;
        if (progress_store_.load(full, bp)) {
            BookProgressStore::export_koreader_sdr(full, bp);
        }
        refresh_sync_digests_locked();
        sync_rev_.fetch_add(1, std::memory_order_relaxed);
        incoming_fs_changed_.store(true, std::memory_order_release);
        out_body = "{\"ok\":true}";
        return true;
    }

    if (method == "POST" && target.rfind("/api/sync/delete-book-sync", 0) == 0) {
        std::string bparam = WebDropServer::query_param(target, "book");
        std::string full = resolve_book_full(bparam);
        if (full.empty()) {
            out_code = 400;
            out_body = "{\"ok\":false,\"error\":\"Missing book parameter\"}";
            return true;
        }
        bool removed = false;
        {
            std::lock_guard<std::mutex> lk(companion_mu_);
            removed = progress_store_.remove_record_and_sdr(full);
            my_clippings_dirty_ms_.store(last_tick_ms_, std::memory_order_relaxed);
            my_clippings_dirty_.store(true, std::memory_order_release);
            refresh_sync_digests_locked();
            sync_rev_.fetch_add(1, std::memory_order_relaxed);
        }
        {
            std::lock_guard<std::mutex> ilk(incoming_mu_);
            incoming_cfg_.emplace_back("__deleted_book__", full);
        }
        incoming_fs_changed_.store(true, std::memory_order_release);
        out_body = std::string("{\"ok\":true,\"removed\":") + (removed ? "true}" : "false}");
        return true;
    }

    if (method == "POST" && target.rfind("/api/sync/progress", 0) == 0) {
        std::lock_guard<std::mutex> lk(companion_mu_);
        std::string bparam = WebDropServer::query_param(target, "book");
        std::string full = resolve_book_full(bparam);
        std::error_code ec;
        if (full.empty() || !fs::exists(full, ec)) {
            out_code = 404;
            out_body = "{\"ok\":false,\"error\":\"Book not found\"}";
            return true;
        }
        std::string pct_s = WebDropServer::query_param(target, "pct");
        std::string ch_s = WebDropServer::query_param(target, "ch");
        std::string pg_s = WebDropServer::query_param(target, "pg");
        std::string cfrac_s = WebDropServer::query_param(target, "cfrac");
        std::string ts_s = WebDropServer::query_param(target, "ts");
        std::string rsec_s = WebDropServer::query_param(target, "rsec");
        std::string fin_s = WebDropServer::query_param(target, "fin");
        std::string force_s = WebDropServer::query_param(target, "force");
        const bool force = (force_s == "1" || force_s == "true");
        int pct = std::clamp(std::atoi(pct_s.c_str()), 0, 100);
        uint64_t ts = ts_s.empty() ? 0ull : static_cast<uint64_t>(std::strtoull(ts_s.c_str(), nullptr, 10));

        BookProgress bp;
        (void)progress_store_.load(full, bp);
        bp.book_path = full;
        if (!force && !ts_s.empty() && bp.updated_ts > ts && pct <= static_cast<int>(bp.progress_pct)) {
            std::ostringstream ss;
            ss << "{\"ok\":true,\"skipped\":true"
               << ",\"progress_pct\":" << static_cast<int>(bp.progress_pct)
               << ",\"chapter_idx\":" << bp.chapter_idx
               << ",\"page_idx\":" << bp.page_idx
               << ",\"reading_seconds\":" << bp.reading_seconds
               << ",\"finished\":" << (bp.finished ? "true" : "false")
               << ",\"updated_ts\":" << bp.updated_ts << "}";
            out_body = ss.str();
            return true;
        }
        bp.progress_pct = static_cast<uint8_t>(pct);
        if (!ch_s.empty()) bp.chapter_idx = std::max(0, std::atoi(ch_s.c_str()));
        if (!pg_s.empty()) bp.page_idx = std::max(0, std::atoi(pg_s.c_str()));
        bp.chapter_frac = !cfrac_s.empty()
            ? std::clamp(std::strtof(cfrac_s.c_str(), nullptr), 0.0f, 1.0f)
            : -1.0f;
        if (ch_s.empty() && pg_s.empty() && pct > 0 && book_.is_open() && book_.meta().path == full &&
            !book_.chapter_byte_sizes().empty()) {
            float mfrac = 0.0f;
            int mch = 0;
            map_percentage_to_chapter_page(book_.chapter_byte_sizes(), static_cast<float>(pct) / 100.0f, mch, mfrac);
            bp.chapter_idx = mch;
            bp.chapter_frac = mfrac;
        }
        if (!rsec_s.empty()) {
            uint32_t rsec = static_cast<uint32_t>(std::strtoul(rsec_s.c_str(), nullptr, 10));
            bp.reading_seconds = std::max(bp.reading_seconds, rsec);
        }
        if (fin_s == "1" || fin_s == "true" || pct >= 100) bp.finished = true;
        bp.updated_ts = (ts > 0) ? ts : rtc_epoch_sec();
        bool saved = progress_store_.save(full, bp);
        BookProgressStore::export_koreader_sdr(full, bp);
        if (saved) {
            refresh_sync_digests_locked();
            sync_rev_.fetch_add(1, std::memory_order_relaxed);
        }
        incoming_fs_changed_.store(true, std::memory_order_release);
        if (!saved) {
            out_code = 500;
            out_body = "{\"ok\":false}";
        } else {
            std::ostringstream ss;
            ss << "{\"ok\":true"
               << ",\"progress_pct\":" << static_cast<int>(bp.progress_pct)
               << ",\"chapter_idx\":" << bp.chapter_idx
               << ",\"page_idx\":" << bp.page_idx
               << ",\"reading_seconds\":" << bp.reading_seconds
               << ",\"finished\":" << (bp.finished ? "true" : "false")
               << ",\"updated_ts\":" << bp.updated_ts << "}";
            out_body = ss.str();
        }
        return true;
    }

    if (method == "GET" && target.rfind("/api/stats", 0) == 0) {
        uint16_t dg = 20;
        uint16_t yg = 12;
        {
            std::lock_guard<std::mutex> slk(cfg_snap_mu_);
            dg = companion_cfg_snapshot_.daily_goal_min;
            yg = companion_cfg_snapshot_.yearly_book_goal;
        }
        std::lock_guard<std::mutex> lk(companion_mu_);
        const auto today = hal_.get_time();
        const auto sum = stats_store_.summarize(today, dg);
        std::ostringstream ss;
        ss << "{\"today_minutes\":" << sum.today_minutes
           << ",\"today_pages\":" << sum.today_pages
           << ",\"week_minutes\":" << sum.week_minutes
           << ",\"month_minutes\":" << sum.month_minutes
           << ",\"total_minutes\":" << sum.total_minutes
           << ",\"total_pages\":" << sum.total_pages
           << ",\"avg_week_minutes\":" << sum.avg_week_minutes
           << ",\"current_streak\":" << sum.current_streak
           << ",\"longest_streak\":" << sum.longest_streak
           << ",\"active_days\":" << sum.active_days
           << ",\"books_finished_year\":" << sum.books_finished_year
           << ",\"books_finished_total\":" << sum.books_finished_total
           << ",\"daily_goal_min\":" << dg
           << ",\"yearly_book_goal\":" << yg
           << ",\"days\":[";
        // Include raw reading_stats.tsv lines parsed from disk so multi-month heatmaps work on Android
        std::ifstream sf(paths_.settings_dir() + "/reading_stats.tsv");
        std::string line;
        bool dfirst = true;
        while (std::getline(sf, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#' || line.rfind("DONE\t", 0) == 0) continue;
            std::istringstream ls(line);
            std::string dk, ms, ps, bs;
            if (!std::getline(ls, dk, '\t') || !std::getline(ls, ms, '\t') || !std::getline(ls, ps, '\t')) continue;
            std::getline(ls, bs, '\t');
            if (!dfirst) ss << ",";
            dfirst = false;
            ss << "{\"date\":\"" << esc(dk) << "\",\"minutes\":" << std::strtoul(ms.c_str(), nullptr, 10)
               << ",\"pages\":" << std::strtoul(ps.c_str(), nullptr, 10)
               << ",\"finished\":" << std::strtoul(bs.c_str(), nullptr, 10) << "}";
        }
        ss << "]}";
        out_body = ss.str();
        return true;
    }

    if (method == "GET" && target.rfind("/api/settings", 0) == 0) {
        DeviceConfig snap;
        {
            std::lock_guard<std::mutex> lk(cfg_snap_mu_);
            snap = companion_cfg_snapshot_;
        }
        auto fonts = paths_.list_fonts();
        auto walls = paths_.list_wallpapers();
        auto dicts = paths_.list_dictionaries();
        std::ostringstream ss;
        ss << "{\"fl_enabled\":" << (snap.frontlight.enabled ? "true" : "false")
           << ",\"fl_brightness\":" << static_cast<int>(snap.frontlight.brightness)
           << ",\"fl_warmth\":" << static_cast<int>(snap.frontlight.warmth)
           << ",\"refresh_mode\":" << static_cast<int>(snap.refresh_mode)
           << ",\"full_refresh_interval\":" << static_cast<int>(snap.full_refresh_interval)
           << ",\"sleep_style\":" << static_cast<int>(snap.sleep_style)
           << ",\"selected_wallpaper\":\"" << esc(snap.selected_wallpaper) << "\""
           << ",\"lock_show_clock\":" << (snap.lock_show_clock ? "true" : "false")
           << ",\"lock_show_progress\":" << (snap.lock_show_progress ? "true" : "false")
           << ",\"lock_show_owner\":" << (snap.lock_show_owner ? "true" : "false")
           << ",\"lock_show_battery\":" << (snap.lock_show_battery ? "true" : "false")
           << ",\"owner_name\":\"" << esc(snap.owner_name) << "\""
           << ",\"owner_contact\":\"" << esc(snap.owner_contact) << "\""
           << ",\"owner_message\":\"" << esc(snap.owner_message) << "\""
           << ",\"reading_font\":\"" << esc(snap.reading_font) << "\""
           << ",\"ui_font\":\"" << esc(snap.ui_font) << "\""
           << ",\"daily_goal_min\":" << snap.daily_goal_min
           << ",\"yearly_book_goal\":" << snap.yearly_book_goal
           << ",\"standby_min\":" << (snap.standby_timeout_sec / 60)
           << ",\"poweroff_min\":" << snap.poweroff_timeout_min
           << ",\"face_down_sleep\":" << (snap.face_down_sleep ? "true" : "false")
           << ",\"cpu_mode\":" << static_cast<int>(snap.cpu_mode)
           << ",\"kosync_enabled\":" << (snap.kosync_enabled ? "true" : "false")
           << ",\"kosync_url\":\"" << esc(snap.kosync_url) << "\""
           << ",\"kosync_user\":\"" << esc(snap.kosync_user) << "\""
           << ",\"kosync_match_filename\":" << (snap.kosync_match_filename ? "true" : "false")
           << ",\"available_fonts\":[";
        for (size_t i = 0; i < fonts.size(); ++i) {
            if (i > 0) ss << ",";
            ss << "\"" << esc(fonts[i].name) << "\"";
        }
        ss << "],\"available_wallpapers\":[";
        for (size_t i = 0; i < walls.size(); ++i) {
            if (i > 0) ss << ",";
            ss << "\"" << esc(walls[i].name) << "\"";
        }
        ss << "],\"available_dicts\":[";
        for (size_t i = 0; i < dicts.size(); ++i) {
            if (i > 0) ss << ",";
            ss << "\"" << esc(dicts[i].name) << "\"";
        }
        ss << "]}";
        out_body = ss.str();
        return true;
    }

    if (method == "POST" && target.rfind("/api/settings", 0) == 0) {
        std::istringstream iss(body);
        std::string line;
        std::lock_guard<std::mutex> lk(incoming_mu_);
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            auto eq = line.find('=');
            if (eq == std::string::npos || eq == 0) continue;
            incoming_cfg_.emplace_back(line.substr(0, eq), line.substr(eq + 1));
        }
        out_body = "{\"ok\":true}";
        return true;
    }

    if (method == "GET" && target.rfind("/api/plugins", 0) == 0) {
        auto list = PluginManager::list_installed(paths_.apps_dir());
        std::ostringstream ss;
        ss << "[";
        for (size_t i = 0; i < list.size(); ++i) {
            if (i) ss << ",";
            ss << "{\"id\":\"" << json_escape(list[i].id) << "\",\"name\":\"" << json_escape(list[i].name)
               << "\",\"version\":\"" << json_escape(list[i].version) << "\",\"description\":\""
               << json_escape(list[i].description) << "\"}";
        }
        ss << "]";
        out_body = ss.str();
        return true;
    }

    if (method == "POST" && target.rfind("/api/plugins/install", 0) == 0) {
        std::string id = WebDropServer::query_param(target, "id");
        std::string name = WebDropServer::query_param(target, "name");
        std::string ver = WebDropServer::query_param(target, "version");
        std::string desc = WebDropServer::query_param(target, "description");
        if (name.empty()) name = id;
        if (ver.empty()) ver = "1.0.0";
        std::string mj = "{\"id\":\"" + json_escape(id) + "\",\"name\":\"" + json_escape(name) +
                         "\",\"version\":\"" + json_escape(ver) + "\",\"description\":\"" +
                         json_escape(desc) + "\",\"entry\":\"app.elf\"}";
        std::string err;
        if (!PluginManager::install_files(paths_.apps_dir(), id, mj, body, &err)) {
            out_code = 400;
            out_body = "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}";
            return true;
        }
        incoming_fs_changed_.store(true, std::memory_order_release);
        out_body = "{\"ok\":true}";
        return true;
    }

    if (method == "POST" && target.rfind("/api/pair/forget", 0) == 0) {
        {
            std::lock_guard<std::mutex> lk(cfg_snap_mu_);
            companion_cfg_snapshot_.paired_devices.clear();
            companion_forget_pending_ = true;
        }
        {
            std::lock_guard<std::mutex> ilk(incoming_mu_);
            incoming_cfg_.emplace_back("__forget_paired__", "1");
        }
        web_drop_.set_trusted_tokens({});
        out_body = "{\"ok\":true}";
        return true;
    }

    if (method == "POST" && target.rfind("/api/pair", 0) == 0) {
        auto clean_pair_part = [](std::string s, const char* fallback) {
            for (char& ch : s) {
                if (ch == '|' || ch == ';' || ch == '\n' || ch == '\r') ch = ' ';
            }
            while (!s.empty() && s.front() == ' ') s.erase(s.begin());
            while (!s.empty() && s.back() == ' ') s.pop_back();
            return s.empty() ? std::string(fallback) : s;
        };
        std::string dev_id = clean_pair_part(WebDropServer::query_param(target, "id"), "companion_default");
        std::string dev_name = clean_pair_part(WebDropServer::query_param(target, "name"), "Avocado Companion");
        std::string tok = WebDropServer::mint_device_token();
        {
            std::lock_guard<std::mutex> lk(cfg_snap_mu_);
            companion_forget_pending_ = false;
            companion_cfg_snapshot_.add_paired_device(dev_id, dev_name, tok);
            web_drop_.set_trusted_tokens(companion_cfg_snapshot_.paired_tokens());
        }
        {
            std::lock_guard<std::mutex> ilk(incoming_mu_);
            incoming_cfg_.emplace_back("__pair_device__", dev_id + "|" + dev_name + "|" + tok);
        }
        out_body = "{\"ok\":true,\"paired\":true,\"token\":\"" + esc(tok) + "\"}";
        return true;
    }

    if (method == "POST" && target.rfind("/api/plugins/remove", 0) == 0) {
        const std::string id = WebDropServer::query_param(target, "id");
        const bool ok = PluginManager::remove_plugin(paths_.apps_dir(), id);
        if (ok) incoming_fs_changed_.store(true, std::memory_order_release);
        out_body = ok ? "{\"ok\":true}" : "{\"ok\":false}";
        return true;
    }
    return false;
}

bool AvocadoApp::start_web_drop_server() {
    sync_companion_cfg_snapshot();
    {
        std::lock_guard<std::mutex> lk(companion_mu_);
        if (!library_cache_valid_) refresh_library_cache_unlocked(false);
        if (!progress_store_.dir_preloaded()) progress_store_.preload_dir();
        category_store_.load();
        refresh_sync_digests_locked();
        auto bat = hal_.get_battery();
        auto st = stats_store_.summarize(hal_.get_time(), cfg_.daily_goal_min);
        size_t books_cnt = !library_index_.entries().empty() ? library_index_.entries().size()
                                                             : cached_library_books_.size();
        char js[256];
        std::snprintf(js, sizeof(js),
                      "{\"mode\":\"%s\",\"battery\":%u,\"books\":%zu,\"audio\":%zu,"
                      "\"today_min\":%u,\"streak\":%u,\"cache_queue\":%zu",
                      is_power_saver() ? "Light Mode" : "Full Mode",
                      static_cast<unsigned>(bat.percent), books_cnt, cached_audio_count_,
                      static_cast<unsigned>(st.today_minutes), static_cast<unsigned>(st.current_streak),
                      precache_jobs_.size());
        std::lock_guard<std::mutex> ilk(incoming_mu_);
        web_status_json_ = js;
    }
    auto on_cfg = [this](const std::string& k, const std::string& v) {
        std::lock_guard<std::mutex> lk(incoming_mu_);
        incoming_cfg_.emplace_back(k, v);
    };
    auto on_upload = [this](const std::string& dest, const std::string& full_path) {
        if (dest == "dict") {
            std::lock_guard<std::mutex> lk(incoming_mu_);
            incoming_dict_reload_ = true;
            hal_.log("transfer", "Queued dictionary reload for " + fs::path(full_path).filename().string());
        } else if (dest == "books" || dest == "music" || dest == "audiobooks" || dest == "wallpapers") {
            enqueue_book_precache(full_path);
            hal_.log("transfer", "Queued cover pre-cache for " + fs::path(full_path).filename().string());
        }
    };
    auto on_status = [this]() -> std::string {
        std::string base;
        {
            std::lock_guard<std::mutex> lk(incoming_mu_);
            base = web_status_json_;
        }
        if (base.empty()) {
            base = "{\"mode\":\"Full Mode\",\"battery\":84,\"books\":0,\"audio\":0,\"today_min\":0,\"streak\":0,\"cache_queue\":0";
        }
        auto hex64 = [](uint64_t v) {
            char b[17];
            std::snprintf(b, sizeof(b), "%016llx", static_cast<unsigned long long>(v));
            return std::string(b);
        };
        return base + ",\"sync_rev\":" + std::to_string(sync_rev_.load(std::memory_order_relaxed)) +
               ",\"boot_id\":" + std::to_string(boot_session_id_) +
               ",\"books_sig\":\"" + hex64(sync_books_sig_.load(std::memory_order_relaxed)) + "\"" +
               ",\"state_sig\":\"" + hex64(sync_state_sig_.load(std::memory_order_relaxed)) + "\"" +
               ",\"clip_sig\":\"" + hex64(sync_clip_sig_.load(std::memory_order_relaxed)) + "\"}";
    };
    auto on_precache = [this]() {
        std::lock_guard<std::mutex> lk(incoming_mu_);
        incoming_precache_all_ = true;
    };
    auto on_ota = [this](const std::string& bin_path, std::string& out_msg) -> bool {
        std::string err;
        if (!hal_.ota_apply_file(bin_path, &err)) {
            out_msg = err.empty() ? "OTA apply failed" : err;
            return false;
        }
        out_msg = "Firmware validated & staged to inactive OTA slot. Rebooting...";
        ota_reboot_requested_ms_.store(0, std::memory_order_relaxed);
        ota_reboot_pending_.store(true, std::memory_order_release);
        return true;
    };
    auto on_fs_changed = [this]() {
        incoming_fs_changed_.store(true, std::memory_order_release);
    };
    auto on_api = [this](const std::string& method, const std::string& target,
                         const std::string& body, int& out_code,
                         std::string& out_ctype, std::string& out_body) -> bool {
        return handle_companion_api(method, target, body, out_code, out_ctype, out_body);
    };
    web_drop_.set_trusted_tokens(cfg_.paired_tokens());
    if (web_drop_.start(hal_.sd_root(), 8080, on_cfg, on_upload, on_status, on_precache, on_ota, on_fs_changed, on_api)) {
        hal_.log("transfer", "Avocado Web Manager live at " + web_drop_.url());
        return true;
    }
    return false;
}


}  // namespace avocado

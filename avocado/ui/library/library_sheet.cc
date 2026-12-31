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

void AvocadoApp::set_library_view(bool grid, LibraryTab tab, LibraryStatusFilter status,
                                 LibraryFormatFilter format, LibrarySort sort, bool asc) {
    cfg_.library_grid_view = grid;
    library_query_.tab = tab;
    library_query_.status = status;
    library_query_.format = format;
    library_query_.sort = sort;
    library_query_.sort_asc = asc;
    library_query_.active_category.clear();
    library_query_.active_subdir.clear();
    library_query_.page = 0;
    show_screen(ScreenId::Library);
}

void AvocadoApp::library_turn_page(int delta) {
    if (!turn_list_page(library_query_.page, library_total_pages_, delta)) return;
    if (screen_ == ScreenId::Library && library_cards_wrap_ && refresh_library_page_in_place()) {
        return;
    }
    show_screen(ScreenId::Library, -1, false);
}

void AvocadoApp::enqueue_book_precache(const std::string& book_path) {
    if (book_path.empty()) return;
    std::lock_guard<std::mutex> lk(incoming_mu_);
    incoming_books_.push_back(book_path);
}

AvocadoApp::~AvocadoApp() {
    stop_cover_worker();
    gdrive_job_.cancel.store(true, std::memory_order_relaxed);
    if (gdrive_job_.worker.joinable()) gdrive_job_.worker.join();
    gdrive_list_job_.cancel.store(true, std::memory_order_relaxed);
    if (gdrive_list_job_.worker.joinable()) gdrive_list_job_.worker.join();
    kosync_pull_job_.cancel.store(true, std::memory_order_relaxed);
    if (kosync_pull_job_.worker.joinable()) kosync_pull_job_.worker.join();
    kosync_push_job_.cancel.store(true, std::memory_order_relaxed);
    if (kosync_push_job_.worker.joinable()) kosync_push_job_.worker.join();
    if (wifi_scan_job_.worker.joinable()) wifi_scan_job_.worker.join();
    if (wifi_connect_job_.worker.joinable()) wifi_connect_job_.worker.join();
    if (bt_job_.worker.joinable()) bt_job_.worker.join();
    if (ntp_job_.worker.joinable()) ntp_job_.worker.join();
    storage_stats_job_.cancel.store(true, std::memory_order_relaxed);
    if (storage_stats_job_.worker.joinable()) storage_stats_job_.worker.join();
    storage_stats_job_.active.store(false, std::memory_order_release);
    storage_stats_job_.done.store(false, std::memory_order_release);
    library_probe_job_.cancel.store(true, std::memory_order_relaxed);
    if (library_probe_job_.worker.joinable()) library_probe_job_.worker.join();
    library_probe_job_.active.store(false, std::memory_order_release);
    library_probe_job_.done.store(false, std::memory_order_release);
    plugin_job_.cancel.store(true, std::memory_order_relaxed);
    if (plugin_job_.worker.joinable()) plugin_job_.worker.join();
    plugin_job_.active.store(false, std::memory_order_release);
    plugin_job_.done.store(false, std::memory_order_release);
    kosync_pull_job_.cancel.store(true, std::memory_order_relaxed);
    if (kosync_pull_job_.worker.joinable()) kosync_pull_job_.worker.join();
    kosync_pull_job_.active.store(false, std::memory_order_release);
    kosync_pull_job_.done.store(false, std::memory_order_release);
    if (kosync_push_job_.worker.joinable()) kosync_push_job_.worker.join();
    kosync_push_job_.active.store(false, std::memory_order_release);
    kosync_push_job_.done.store(false, std::memory_order_release);
    transfer_start_job_.cancel.store(true, std::memory_order_relaxed);
    if (transfer_start_job_.worker.joinable()) transfer_start_job_.worker.join();
    transfer_start_job_.active.store(false, std::memory_order_release);
    transfer_start_job_.done.store(false, std::memory_order_release);
    wait_wifi_off_worker();
    transfer_start_pending_ = false;
    keyboard_.close();
    close_kosync_resume_dialog();
    close_library_sheet(false);
    close_quickbar(false);
    close_apps_menu(false);
    close_reader_modal(false);
    recorder_.stop_all();
    wait_wifi_off_worker();
    if (hal_.usb_msc_state() != UsbMscState::Off) hal_.set_usb_msc_enabled(false);
    stop_transfer_services();
    flush_pending_saves(true);
    stats_store_.save();
    library_index_.save();
    save_config();
    if (vol_toast_) {
        lv_obj_delete(vol_toast_);
        vol_toast_ = nullptr;
    }
    if (root_) {
        lv_obj_clean(root_);
        lv_obj_remove_style(root_, &st_flat_, 0);
        root_ = nullptr;
    }
    if (status_bar_) {
        lv_obj_delete(status_bar_);
        status_bar_ = nullptr;
        status_left_ = nullptr;
        status_left_badges_ = nullptr;
        clock_label_ = nullptr;
        status_right_ = nullptr;
    }
    lv_style_reset(&st_flat_);
    lv_style_reset(&st_card_);
    lv_style_reset(&st_row_);
    lv_style_reset(&st_btn_);
    lv_style_reset(&st_btn_solid_);
    free_ui_fonts();
    free_icon_fonts();
}

bool AvocadoApp::refresh_library_cache_unlocked(bool sync_index) {
    cached_library_books_ = paths_.list_books_recursive();
    cached_library_root_dirs_ = paths_.list_books("");
    for (const auto& b : cached_library_books_) {
        if (!b.is_dir) {
            cover_cache_.register_signature(b.full_path, b.size_bytes, b.mtime_sec);
        }
    }
    if (sync_index) {
        library_index_.sync_from(cached_library_books_);
    } else {
        library_index_.prune_missing(cached_library_books_);
        library_index_.save();
    }
    library_cache_valid_ = true;
    library_total_items_ = static_cast<int>(cached_library_books_.size());
    ++library_data_rev_;
    library_sorted_valid_ = false;
    return true;
}

void AvocadoApp::invalidate_library_sorted_cache() {
    ++library_data_rev_;
    library_sorted_valid_ = false;
    library_sorted_items_.clear();
    font_entries_valid_ = false;
}

void AvocadoApp::start_cover_worker() {
    std::lock_guard<std::mutex> lk(cover_bg_mu_);
    cover_worker_paused_ = false;
    if (cover_worker_.joinable()) {
        cover_bg_cv_.notify_one();
        return;
    }
    cover_worker_stop_ = false;
    cover_worker_ = std::thread([this]() {
        while (true) {
            PrecacheJob job;
            bool is_priority = false;
            bool do_prune = false;
            std::unordered_set<std::string> prune_seeds;
            {
                std::unique_lock<std::mutex> ul(cover_bg_mu_);
                cover_bg_cv_.wait(ul, [&]() {
                    return cover_worker_stop_ ||
                           (!cover_worker_paused_ &&
                            (cover_prune_pending_ || !cover_priority_jobs_.empty() || !cover_idle_jobs_.empty()));
                });
                if (cover_worker_stop_) break;
                if (cover_prune_pending_) {
                    do_prune = true;
                    cover_prune_pending_ = false;
                    prune_seeds = std::move(cover_prune_seeds_);
                    cover_prune_seeds_.clear();
                } else if (!cover_priority_jobs_.empty()) {
                    job = std::move(cover_priority_jobs_.front());
                    cover_priority_jobs_.pop_front();
                    is_priority = true;
                } else {
                    job = std::move(cover_idle_jobs_.front());
                    cover_idle_jobs_.pop_front();
                }
            }
            if (is_usb_msc_active()) continue;
            if (do_prune) {
                std::vector<PrecacheJob> queued;
                auto add_targets = [&](const std::string& path, bool is_audio) {
                    if (is_audio) {
                        for (int sz : {192, 88, 56}) {
                            if (!cover_cache_.has_disk_cache(path, sz, sz, true) &&
                                !cover_cache_.is_known_missing(path)) {
                                queued.push_back({path, sz, sz, true});
                            }
                        }
                    } else if (path.size() >= 5) {
                        std::string ext = fs::path(path).extension().string();
                        std::transform(ext.begin(), ext.end(), ext.begin(),
                                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                        if (ext == ".epub") {
                            if (!cover_cache_.has_disk_cache(path, 192, 288, false) &&
                                !cover_cache_.is_known_missing(path)) {
                                queued.push_back({path, 192, 288, false});
                            }
                            if (!cover_cache_.has_disk_cache(path, 76, 114, false) &&
                                !cover_cache_.is_known_missing(path)) {
                                queued.push_back({path, 76, 114, false});
                            }
                        }
                    }
                };
                for (const auto& sp : prune_seeds) add_targets(sp, false);
                for (const auto& a : paths_.list_audiobooks()) {
                    cover_cache_.register_signature(a.full_path, a.size_bytes, a.mtime_sec);
                    prune_seeds.insert(a.full_path);
                    add_targets(a.full_path, true);
                }
                for (const auto& w : paths_.list_wallpapers()) {
                    prune_seeds.insert(w.full_path);
                }
                (void)cover_cache_.prune_orphans(prune_seeds);
                if (!queued.empty()) {
                    std::lock_guard<std::mutex> lk(cover_bg_mu_);
                    for (auto& qj : queued) {
                        if (cover_idle_jobs_.size() >= 1024) break;
                        cover_idle_jobs_.push_back(std::move(qj));
                    }
                }
                continue;
            }
            if (!cover_cache_.has_disk_cache(job.path, job.w, job.h, job.preserve_aspect) &&
                !cover_cache_.is_known_missing(job.path)) {
                cover_cache_.warm_cover(job.path, job.w, job.h, job.preserve_aspect);
                hal_.log("cache", "BG cached " + std::to_string(job.w) + "x" + std::to_string(job.h) +
                                      " for " + fs::path(job.path).filename().string());
            }
            if (is_priority) {
                cover_ready_flag_.store(true, std::memory_order_release);
            }
        }
    });
}

void AvocadoApp::stop_cover_worker() {
    {
        std::lock_guard<std::mutex> lk(cover_bg_mu_);
        cover_worker_stop_ = true;
        cover_priority_jobs_.clear();
        cover_idle_jobs_.clear();
    }
    cover_bg_cv_.notify_all();
    if (cover_worker_.joinable()) {
        cover_worker_.join();
    }
}

void AvocadoApp::notify_cover_worker() {
    start_cover_worker();
    cover_bg_cv_.notify_one();
}

void AvocadoApp::refresh_library_cache(bool sync_index) {
    std::lock_guard<std::mutex> lk(companion_mu_);
    refresh_library_cache_unlocked(sync_index);
}

void AvocadoApp::release_all_sd_handles(bool suspend_book_only) {
    font_entries_valid_ = false;
    stop_cover_worker();
    // Stop network/transfer workers that might touch /sdcard
    hal_.cancel_wifi_connect();
    web_drop_.stop();
    gdrive_job_.cancel.store(true, std::memory_order_relaxed);
    if (gdrive_job_.worker.joinable()) gdrive_job_.worker.join();
    gdrive_job_.active.store(false, std::memory_order_release);
    gdrive_job_.done.store(false, std::memory_order_release);
    gdrive_list_job_.cancel.store(true, std::memory_order_relaxed);
    if (gdrive_list_job_.worker.joinable()) gdrive_list_job_.worker.join();
    gdrive_list_job_.active.store(false, std::memory_order_release);
    gdrive_list_job_.done.store(false, std::memory_order_release);
    storage_stats_job_.cancel.store(true, std::memory_order_relaxed);
    if (storage_stats_job_.worker.joinable()) storage_stats_job_.worker.join();
    storage_stats_job_.active.store(false, std::memory_order_release);
    storage_stats_job_.done.store(false, std::memory_order_release);
    library_probe_job_.cancel.store(true, std::memory_order_relaxed);
    if (library_probe_job_.worker.joinable()) library_probe_job_.worker.join();
    library_probe_job_.active.store(false, std::memory_order_release);
    library_probe_job_.done.store(false, std::memory_order_release);
    plugin_job_.cancel.store(true, std::memory_order_relaxed);
    if (plugin_job_.worker.joinable()) plugin_job_.worker.join();
    plugin_job_.active.store(false, std::memory_order_release);
    plugin_job_.done.store(false, std::memory_order_release);
    kosync_pull_job_.cancel.store(true, std::memory_order_relaxed);
    if (kosync_pull_job_.worker.joinable()) kosync_pull_job_.worker.join();
    kosync_pull_job_.active.store(false, std::memory_order_release);
    kosync_pull_job_.done.store(false, std::memory_order_release);
    if (kosync_push_job_.worker.joinable()) kosync_push_job_.worker.join();
    kosync_push_job_.active.store(false, std::memory_order_release);
    kosync_push_job_.done.store(false, std::memory_order_release);
    transfer_start_job_.cancel.store(true, std::memory_order_relaxed);
    if (transfer_start_job_.worker.joinable()) transfer_start_job_.worker.join();
    transfer_start_job_.active.store(false, std::memory_order_release);
    transfer_start_job_.done.store(false, std::memory_order_release);
    wait_wifi_off_worker();

    // Detach ALL widgets & reset fonts to built-in flash Montserrat BEFORE deleting any FreeType font (zero UAF)
    detach_all_ui_for_font_swap();
    free_ui_fonts();
    free_icon_fonts();

    // Close EVERY FreeType / HarfBuzz / FatFS handle held by renderers, book, audio, recorder, and dictionary
    renderer_.release_fonts();
    renderer_.release_buffer();
    dict_renderer_.release_fonts();
    dict_renderer_.release_buffer();
    font_preview_renderer_.release_fonts();
    font_preview_renderer_.release_buffer();
    font_preview_cache_key_.clear();
    font_preview_dsc_ = nullptr;
    ui_shaper_.release();
    if (suspend_book_only) {
        book_.suspend_for_sleep();
    } else {
        book_.close();
        sync_active_book_snapshot();
    }
    audio_player_.close();
    recorder_.stop_all();
    dict_.close();
    dict_attempted_ = false;
    pending_covers_.clear();
    precache_jobs_.clear();
    cover_cache_.clear_pins();
    cover_cache_.clear_memory_cache();
}

void AvocadoApp::enqueue_precache_targets(const std::string& path) {
    if (path.empty()) return;
    std::string ext = fs::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    auto push_if_missing = [&](int w, int h, bool preserve_aspect) {
        if (!cover_cache_.has_disk_cache(path, w, h, preserve_aspect) &&
            !cover_cache_.is_known_missing(path)) {
            for (const auto& j : precache_jobs_) {
                if (j.path == path && j.w == w && j.h == h && j.preserve_aspect == preserve_aspect) return;
            }
            if (precache_jobs_.size() < 1024) precache_jobs_.push_back({path, w, h, preserve_aspect});
        }
    };
    if (ext == ".mp3") {
        push_if_missing(192, 192, true);
        push_if_missing(88, 88, true);
        push_if_missing(56, 56, true);
    } else if (ext == ".epub") {
        push_if_missing(192, 288, false);
        push_if_missing(76, 114, false);
        if (path == cfg_.current_book_path) push_if_missing(302, 458, false);
    }
}

void AvocadoApp::queue_uncached_media_precache() {
    std::unordered_set<std::string> active_paths;
    {
        std::lock_guard<std::mutex> clk(companion_mu_);
        library_index_.load();
        active_paths.reserve(library_index_.entries().size() + 16);
        for (const auto& kv : library_index_.entries()) {
            cover_cache_.register_signature(kv.first, kv.second.size_bytes, kv.second.mtime_sec);
            active_paths.insert(kv.first);
        }
    }
    if (!cfg_.current_book_path.empty()) {
        active_paths.insert(cfg_.current_book_path);
        enqueue_precache_targets(cfg_.current_book_path);
    }
    {
        std::lock_guard<std::mutex> lk(cover_bg_mu_);
        cover_prune_seeds_ = std::move(active_paths);
        cover_prune_pending_ = true;
        while (!precache_jobs_.empty()) {
            cover_idle_jobs_.push_back(std::move(precache_jobs_.front()));
            precache_jobs_.pop_front();
        }
    }
    notify_cover_worker();
}

void AvocadoApp::queue_next_page_covers(const std::vector<std::string>& next_page_covers) {
    if (next_page_covers.empty()) return;
    const int tw = cfg_.library_grid_view ? 192 : 76;
    const int th = cfg_.library_grid_view ? 288 : 114;
    bool added = false;
    {
        std::lock_guard<std::mutex> lk(cover_bg_mu_);
        for (const auto& cpath : next_page_covers) {
            if (cover_idle_jobs_.size() >= 256) break;
            if (cover_cache_.has_disk_cache(cpath, tw, th) || cover_cache_.is_known_missing(cpath)) {
                continue;
            }
            bool dup = false;
            for (const auto& j : cover_idle_jobs_) {
                if (j.path == cpath && j.w == tw && j.h == th) { dup = true; break; }
            }
            if (!dup) {
                cover_idle_jobs_.push_front(PrecacheJob{cpath, tw, th});
                added = true;
            }
        }
    }
    if (added) notify_cover_worker();
}

void AvocadoApp::process_lazy_covers_tick() {
    if (is_usb_msc_active() || hal_.touch_active() || hal_.epd_busy()) return;
    auto attach_slot = [&](const PendingCoverSlot& slot, const lv_image_dsc_t* cov) {
        if (!cov || !slot.slot_obj) return;
        lv_obj_clean(slot.slot_obj);
        if (slot.preserve_aspect && cov->header.w > 0 && cov->header.h > 0) {
            if (slot.frame_obj && slot.frame_obj != slot.slot_obj) {
                lv_obj_set_size(slot.slot_obj, static_cast<int32_t>(cov->header.w),
                                static_cast<int32_t>(cov->header.h));
                lv_obj_set_size(slot.frame_obj, static_cast<int32_t>(cov->header.w) + 4,
                                static_cast<int32_t>(cov->header.h) + 4);
            }
        }
        lv_obj_t* img = lv_image_create(slot.slot_obj);
        lv_image_set_src(img, cov);
        lv_obj_center(img);
    };
    auto slot_valid = [&](const PendingCoverSlot& slot) {
        return slot.render_gen == library_render_gen_ && slot.slot_obj &&
               (screen_ == ScreenId::Home || screen_ == ScreenId::Library ||
                screen_ == ScreenId::WallpaperPicker || screen_ == ScreenId::Audiobooks ||
                screen_ == ScreenId::AudiobookPlayer);
    };

    cover_ready_flag_.store(false, std::memory_order_relaxed);
    std::deque<PendingCoverSlot> remaining;
    std::vector<PrecacheJob> missing_jobs;
    int attached = 0;

    // Batch-attach EVERY already-cached/background-finished thumbnail in one pass (zero UI-thread decode!).
    while (!pending_covers_.empty()) {
        PendingCoverSlot slot = std::move(pending_covers_.front());
        pending_covers_.pop_front();
        if (!slot_valid(slot)) continue;
        if (const lv_image_dsc_t* cached_cov =
                cover_cache_.get_cached_only(slot.book_path, slot.target_w, slot.target_h, slot.preserve_aspect)) {
            attach_slot(slot, cached_cov);
            ++attached;
            continue;
        }
        if (cover_cache_.is_known_missing(slot.book_path)) {
            continue;
        }
        missing_jobs.push_back(PrecacheJob{slot.book_path, slot.target_w, slot.target_h, slot.preserve_aspect});
        remaining.push_back(std::move(slot));
    }
    pending_covers_ = std::move(remaining);

    // Push missing covers & any queued precache work to background worker (zero UI freeze).
    const bool allow_idle = !(quickbar_open() || apps_drawer_open() || keyboard_.is_open() ||
                              library_sheet_open() || reader_modal_ != ReaderModal::None ||
                              (web_drop_.is_running() && last_http_burst_ms_ > 0 &&
                               last_tick_ms_ >= last_http_burst_ms_ &&
                               (last_tick_ms_ - last_http_burst_ms_) < 5000u));
    if (!missing_jobs.empty() || (allow_idle && !precache_jobs_.empty())) {
        {
            std::lock_guard<std::mutex> lk(cover_bg_mu_);
            for (auto& mj : missing_jobs) {
                bool dup = false;
                for (const auto& pj : cover_priority_jobs_) {
                    if (pj.path == mj.path && pj.w == mj.w && pj.h == mj.h &&
                        pj.preserve_aspect == mj.preserve_aspect) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) cover_priority_jobs_.push_back(std::move(mj));
            }
            if (allow_idle) {
                while (!precache_jobs_.empty()) {
                    cover_idle_jobs_.push_back(std::move(precache_jobs_.front()));
                    precache_jobs_.pop_front();
                }
            }
        }
        notify_cover_worker();
    }
    (void)attached;
}

void AvocadoApp::open_keyboard(const KeyboardConfig& cfg) {
    close_quickbar(false);
    close_library_sheet(false);
    KeyboardFonts kf{f_sm(), f_md(), font_icon_sm_};
    keyboard_.open(cfg, kf);
    sync_glyph_aa_mode();
}

void AvocadoApp::open_library_search() {
    KeyboardConfig kc;
    kc.title = "Search Library";
    kc.placeholder = "Book title, author, or folder...";
    kc.initial_text = library_query_.search;
    kc.submit_label = "Search";
    kc.max_length = 64;
    kc.on_submit = [this](const std::string& q) { set_library_search(q); };
    open_keyboard(kc);
}

void AvocadoApp::set_library_search(const std::string& q) {
    library_query_.search = q;
    library_query_.page = 0;
    show_screen(ScreenId::Library);
}

void AvocadoApp::close_library_sheet(bool full_refresh) {
    if (!library_sheet_backdrop_) return;
    lv_obj_delete(library_sheet_backdrop_);
    library_sheet_backdrop_ = nullptr;
    if (full_refresh) hal_.request_full_refresh();
}

void AvocadoApp::open_library_sheet() {
    if (screen_ != ScreenId::Library) return;
    close_library_sheet(false);

    library_sheet_backdrop_ = lv_obj_create(lv_layer_top());
    lv_obj_set_size(library_sheet_backdrop_, kDisplayWidth, kDisplayHeight - ui::kShellStatusH);
    lv_obj_align(library_sheet_backdrop_, LV_ALIGN_TOP_MID, 0, ui::kShellStatusH);
    lv_obj_clear_flag(library_sheet_backdrop_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(library_sheet_backdrop_, ui::ink(), 0);
    lv_obj_set_style_bg_opa(library_sheet_backdrop_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(library_sheet_backdrop_, 0, 0);
    lv_obj_set_style_pad_all(library_sheet_backdrop_, 0, 0);
    lv_obj_set_style_radius(library_sheet_backdrop_, 0, 0);
    lv_obj_add_event_cb(library_sheet_backdrop_, [](lv_event_t* e) {
        if (lv_event_get_target(e) == lv_event_get_current_target(e)) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_library_sheet();
        }
    }, LV_EVENT_CLICKED, this);

    lv_obj_t* sheet = lv_obj_create(library_sheet_backdrop_);
    lv_obj_set_size(sheet, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_align(sheet, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_style(sheet, &st_flat_, 0);
    lv_obj_clear_flag(sheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(sheet, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_border_side(sheet, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(sheet, 3, 0);
    lv_obj_set_style_border_color(sheet, ui::ink(), 0);
    lv_obj_set_style_radius(sheet, 18, 0);
    lv_obj_set_style_pad_hor(sheet, 28, 0);
    lv_obj_set_style_pad_top(sheet, 16, 0);
    lv_obj_set_style_pad_bottom(sheet, 28, 0);
    lv_obj_set_flex_flow(sheet, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(sheet, 16, 0);

    // Subtle centered handle bar + Header row
    lv_obj_t* handle = lv_obj_create(sheet);
    lv_obj_set_size(handle, 64, 5);
    lv_obj_set_style_bg_color(handle, ui::rule(), 0);
    lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(handle, 0, 0);
    lv_obj_set_style_radius(handle, 3, 0);
    lv_obj_set_style_margin_left(handle, (kDisplayWidth - 56 - 64) / 2, 0);

    lv_obj_t* hdr = lv_obj_create(sheet);
    lv_obj_set_size(hdr, LV_PCT(100), 52);
    lv_obj_add_style(hdr, &st_flat_, 0);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(hdr, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_align(ui::label(hdr, "Filter & Sort", f_lg(), ui::ink()), LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t* xbtn = lv_button_create(hdr);
    lv_obj_set_size(xbtn, 48, 48);
    lv_obj_align(xbtn, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_style(xbtn, &st_row_, 0);
    lv_obj_set_style_border_color(xbtn, ui::ink(), 0);
    lv_obj_set_style_radius(xbtn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_all(xbtn, 0, 0);
    lv_obj_set_ext_click_area(xbtn, 12);
    lv_obj_clear_flag(xbtn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    if (font_icon_sm_) lv_obj_center(ui::icon(xbtn, icons::ICON_CLOSE, font_icon_sm_, ui::ink()));
    lv_obj_add_event_cb(xbtn, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_library_sheet();
    }, LV_EVENT_CLICKED, this);

    auto make_chip_row = [&](const char* heading) -> lv_obj_t* {
        ui::label(sheet, heading, f_xs(), ui::muted());
        lv_obj_t* r = lv_obj_create(sheet);
        lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_add_style(r, &st_flat_, 0);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(r, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(r, 10, 0);
        lv_obj_set_style_pad_row(r, 10, 0);
        return r;
    };

    auto add_chip = [&](lv_obj_t* parent, const char* txt, bool active, uintptr_t tag, lv_event_cb_t cb) {
        lv_obj_t* b = lv_button_create(parent);
        lv_obj_add_style(b, active ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_color(b, active ? ui::ink() : ui::rule(), 0);
        lv_obj_set_style_radius(b, 20, 0);
        lv_obj_set_style_pad_hor(b, 18, 0);
        lv_obj_set_style_pad_ver(b, 8, 0);
        lv_obj_set_ext_click_area(b, 6);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        ui::label(b, txt, f_sm(), active ? ui::paper() : ui::ink());
        lv_obj_set_user_data(b, reinterpret_cast<void*>(tag));
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
    };

    // 1. Reading Status filter
    lv_obj_t* st_row = make_chip_row("READING STATUS");
    const std::pair<const char*, LibraryStatusFilter> statuses[] = {
        {"All", LibraryStatusFilter::All},
        {"Unread", LibraryStatusFilter::Unread},
        {"Reading", LibraryStatusFilter::Reading},
        {"Finished", LibraryStatusFilter::Finished},
    };
    for (const auto& s : statuses) {
        add_chip(st_row, s.first, library_query_.status == s.second, static_cast<uintptr_t>(s.second),
                 [](lv_event_t* e) {
                     auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                     a->library_query_.status = static_cast<LibraryStatusFilter>(reinterpret_cast<uintptr_t>(
                         lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                     a->library_query_.page = 0;
                     a->show_screen(ScreenId::Library);
                     a->open_library_sheet();
                 });
    }

    // 2. File Format filter
    lv_obj_t* fm_row = make_chip_row("FORMAT");
    const std::pair<const char*, LibraryFormatFilter> formats[] = {
        {"Any Format", LibraryFormatFilter::Any},
        {"EPUB", LibraryFormatFilter::Epub},
        {"TXT", LibraryFormatFilter::Txt},
    };
    for (const auto& fm : formats) {
        add_chip(fm_row, fm.first, library_query_.format == fm.second, static_cast<uintptr_t>(fm.second),
                 [](lv_event_t* e) {
                     auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                     a->library_query_.format = static_cast<LibraryFormatFilter>(reinterpret_cast<uintptr_t>(
                         lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                     a->library_query_.page = 0;
                     a->show_screen(ScreenId::Library);
                     a->open_library_sheet();
                 });
    }

    // 3. Sort field + Order
    lv_obj_t* so_row = make_chip_row("SORT BY");
    const std::pair<const char*, LibrarySort> sorts[] = {
        {"Recent", LibrarySort::Recent},
        {"Title", LibrarySort::Title},
        {"Author", LibrarySort::Author},
        {"Progress", LibrarySort::Progress},
        {"Size", LibrarySort::Size},
    };
    for (const auto& so : sorts) {
        add_chip(so_row, so.first, library_query_.sort == so.second, static_cast<uintptr_t>(so.second),
                 [](lv_event_t* e) {
                     auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                     a->library_query_.sort = static_cast<LibrarySort>(reinterpret_cast<uintptr_t>(
                         lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                     a->library_query_.page = 0;
                     a->show_screen(ScreenId::Library);
                     a->open_library_sheet();
                 });
    }

    lv_obj_t* ord_row = make_chip_row("ORDER");
    add_chip(ord_row, "Ascending", library_query_.sort_asc, 1, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->library_query_.sort_asc = true;
        a->library_query_.page = 0;
        a->show_screen(ScreenId::Library);
        a->open_library_sheet();
    });
    add_chip(ord_row, "Descending", !library_query_.sort_asc, 0, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->library_query_.sort_asc = false;
        a->library_query_.page = 0;
        a->show_screen(ScreenId::Library);
        a->open_library_sheet();
    });

    // Footer: Reset + Done
    lv_obj_t* foot = lv_obj_create(sheet);
    lv_obj_set_size(foot, kDisplayWidth - 56, 60);
    lv_obj_add_style(foot, &st_flat_, 0);
    lv_obj_clear_flag(foot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(foot, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(foot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t* reset_b = lv_button_create(foot);
    lv_obj_set_size(reset_b, 200, 54);
    lv_obj_add_style(reset_b, &st_btn_, 0);
    lv_obj_center(ui::label(reset_b, "Reset", f_sm(), ui::ink()));
    lv_obj_add_event_cb(reset_b, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        a->library_query_.status = LibraryStatusFilter::All;
        a->library_query_.format = LibraryFormatFilter::Any;
        a->library_query_.sort = LibrarySort::Recent;
        a->library_query_.sort_asc = true;
        a->library_query_.page = 0;
        a->show_screen(ScreenId::Library);
    }, LV_EVENT_CLICKED, this);

    lv_obj_t* done_b = lv_button_create(foot);
    lv_obj_set_size(done_b, 404, 54);
    lv_obj_add_style(done_b, &st_btn_solid_, 0);
    lv_obj_center(ui::label(done_b, "Done", f_sm(), ui::paper()));
    lv_obj_add_event_cb(done_b, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_library_sheet();
    }, LV_EVENT_CLICKED, this);
}


}  // namespace avocado

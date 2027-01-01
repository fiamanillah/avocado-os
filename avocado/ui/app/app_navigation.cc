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

void AvocadoApp::go_back() {
    if (keyboard_.is_open()) {
        keyboard_.close();
        return;
    }
    if (kosync_dialog_backdrop_) {
        close_kosync_resume_dialog();
        return;
    }
    if (apps_drawer_open()) {
        close_apps_menu();
        return;
    }
    if (library_sheet_open()) {
        close_library_sheet();
        return;
    }
    if (reader_selection_active()) {
        clear_reader_selection();
        return;
    }
    if (reader_modal_ != ReaderModal::None) {
        if (reader_modal_ == ReaderModal::StatusLines) {
            open_reader_display(2);  // Return smoothly from Status Lines back to Display -> Page tab
            return;
        }
        close_reader_modal();
        return;
    }

    // Intra-screen sub-states unwind before popping the navigation stack
    if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 2 && key_edit_idx_ >= 0) {
        key_edit_idx_ = -1;
        key_err_msg_.clear();
        show_screen(ScreenId::SettingsDetail, 2, false);
        return;
    }
    if (screen_ == ScreenId::Transfer && transfer_mode_ != 0) {
        if (transfer_mode_ == 3) {
            if (gdrive_stack_.size() > 1) {
                gdrive_stack_.pop_back();
                gdrive_page_ = 0;
                gdrive_refresh_current();
                show_screen(ScreenId::Transfer, -1, false);
                return;
            }
            if (gdrive_stack_.size() == 1 && cfg_.gdrive_folders.size() > 1) {
                gdrive_stack_.clear();
                gdrive_files_.clear();
                gdrive_page_ = 0;
                transfer_status_.clear();
                show_screen(ScreenId::Transfer, -1, false);
                return;
            }
            gdrive_stack_.clear();
            gdrive_files_.clear();
            gdrive_page_ = 0;
        }
        if (transfer_mode_ == 1 || transfer_mode_ == 2) {
            stop_transfer_services_async(ScreenId::Transfer);
            return;
        }
        stop_transfer_services();
        show_screen(ScreenId::Transfer, -1, false);
        return;
    }
    if (screen_ == ScreenId::AudiobookPlayer && audio_chapters_open_) {
        audio_chapters_open_ = false;
        show_screen(ScreenId::AudiobookPlayer, -1, false);
        return;
    }
    if (screen_ == ScreenId::Audiobooks && audio_tab_ == AudioLibraryTab::Folders && !active_audio_dir_.empty()) {
        fs::path cur(active_audio_dir_);
        fs::path parent = cur.parent_path();
        if (parent == fs::path(paths_.audiobooks_dir()) || parent == fs::path(paths_.music_dir()) ||
            parent == cur || parent.empty()) {
            active_audio_dir_.clear();
        } else {
            active_audio_dir_ = parent.string();
        }
        audio_page_ = 0;
        show_screen(ScreenId::Audiobooks, -1, false);
        return;
    }
    if (screen_ == ScreenId::Library) {
        if (library_query_.tab == LibraryTab::Categories && !library_query_.active_category.empty()) {
            library_query_.active_category.clear();
            library_query_.page = 0;
            show_screen(ScreenId::Library, -1, false);
            return;
        }
        if (library_query_.tab == LibraryTab::Folders && !library_query_.active_subdir.empty()) {
            if (library_query_.active_subdir == "__root__") {
                library_query_.active_subdir.clear();
            } else {
                auto slash = library_query_.active_subdir.rfind('/');
                library_query_.active_subdir =
                    (slash == std::string::npos) ? "" : library_query_.active_subdir.substr(0, slash);
            }
            library_query_.page = 0;
            show_screen(ScreenId::Library, -1, false);
            return;
        }
    }

    // Exit hooks when leaving current screen
    if (screen_ == ScreenId::Reader) {
        save_current_progress();
    } else if (screen_ == ScreenId::Recorder) {
        recorder_.stop_all();
    }

    if (screen_ == ScreenId::Home || screen_ == ScreenId::Boot || screen_ == ScreenId::Sleep) {
        return;
    }

    if (!nav_stack_.empty()) {
        NavEntry prev = nav_stack_.back();
        nav_stack_.pop_back();
        show_screen(prev.screen, prev.detail, false, -1);
        return;
    }
    show_screen(ScreenId::Home, -1, false, -1);
}

void AvocadoApp::execute_key_action(KeyAction action) {
    switch (action) {
        case KeyAction::None: break;
        case KeyAction::PowerOff:
            begin_power_off();
            break;
        case KeyAction::SleepWake: {
            const uint32_t cur_ms = app_now_ms();
            if (cur_ms > 0 && sleep_toggle_guard_ms_ > 0 &&
                cur_ms >= sleep_toggle_guard_ms_ &&
                (cur_ms - sleep_toggle_guard_ms_) < 1200u) {
                break;
            }
            sleep_toggle_guard_ms_ = cur_ms;
            if (screen_ == ScreenId::Sleep) {
                last_activity_ms_ = (hal_.monotonic_ms() != 0) ? cur_ms : last_tick_ms_.load(std::memory_order_relaxed);
                const ScreenId target = sleep_is_preview_
                                            ? ScreenId::LockScreenSettings
                                            : (prev_screen_ == ScreenId::Sleep ? ScreenId::Home : prev_screen_);
                // Always restore SD + fonts before rendering the resumed screen/book!
                if (sleep_hw_entered_ || sleep_sd_parked_) {
                    hal_.exit_sleep();
                    sleep_hw_entered_ = false;
                }
                const bool was_sd_parked = sleep_sd_parked_;
                std::string resume_book = std::move(sleep_resume_book_path_);
                sleep_resume_book_path_.clear();
                sleep_sd_parked_ = false;
                sd_park_retry_ms_ = 0;
                sd_park_fail_streak_ = 0;
                sleep_is_preview_ = false;
                sleep_is_poweroff_ = false;
                sleep_hw_enter_pending_ = false;
                fl_idle_dimmed_ = false;
                last_bat_poll_ms_ = 0;
                bool opened_book = false;
                if (was_sd_parked) {
                    reload_icon_fonts();
                    reload_ui_fonts();
                    dict_attempted_ = false;
                    if (target == ScreenId::Reader && book_.is_suspended_for_sleep() &&
                        book_.resume_from_sleep() && book_.meta().path == resume_book) {
                        const int want_h = std::max(320, reader_view_h() - reader_top_bar_h() - reader_footer_bar_h());
                        if (cur_pages_.empty() || !renderer_.has_fonts() ||
                            renderer_.width() != reader_view_w() || renderer_.height() != want_h) {
                            configure_page_renderer();
                        }
                        show_screen(ScreenId::Reader, -1, false);
                        opened_book = true;
                    } else if (target == ScreenId::Reader && !resume_book.empty()) {
                        opened_book = open_book_path(resume_book, /*precache_next=*/false);
                    }
                }
                if (!opened_book) {
                    show_screen(target, -1, false);
                    if (target != ScreenId::Reader) {
                        hal_.request_full_refresh();
                    }
                }
                hal_.set_touch_locked(false);
                cfg_.touch_locked = false;
                hal_.set_display_frozen(false);
                hal_.set_frontlight(cfg_.frontlight);
                // Drain any delayed button release/click from the waking press and refresh guard after SD/font restore.
                hal_.drain_wakeup_keys();
                const uint32_t awake_ms = app_now_ms();
                sleep_toggle_guard_ms_ = awake_ms;
                last_activity_ms_ = (hal_.monotonic_ms() != 0) ? awake_ms : last_tick_ms_.load(std::memory_order_relaxed);
                face_down_since_ms_ = 0;
            } else {
                recorder_.stop_all();
                flush_pending_saves(true);
                hal_.cancel_wifi_connect();
                web_drop_.request_stop();
                stop_transfer_services();
                if ((cfg_.wifi_auto_off_sleep || is_power_saver()) && hal_.wifi_enabled()) {
                    request_wifi_off_async();
                }
                if (is_power_saver() && hal_.ble_pager_enabled()) {
                    hal_.set_ble_pager_enabled(false);
                }
                if (!audio_player_.state().playing && hal_.bt_audio_mode() != BtAudioMode::Off) {
                    hal_.set_bt_audio_mode(BtAudioMode::Off);  // AT+MODE=4 sleep
                }
                prev_screen_ = screen_;
                sleep_is_preview_ = false;
                sleep_is_poweroff_ = false;
                close_quickbar(/*full_refresh=*/false);
                close_reader_modal(/*full_refresh=*/false);
                show_screen(ScreenId::Sleep);
                sleep_hw_enter_pending_ = !audio_player_.state().playing;
                sleep_hw_enter_at_ms_ = last_tick_ms_ + 250;
            }
            break;
        }
        case KeyAction::AppsMenu:
            if (screen_ != ScreenId::Sleep) {
                keyboard_.close();
                close_quickbar(false);
                close_library_sheet(false);
                close_reader_modal(false);
                if (apps_drawer_open()) close_apps_menu();
                else open_apps_menu();
            }
            break;
        case KeyAction::DictLookup:
            if (screen_ != ScreenId::Sleep) open_dictionary_app();
            break;
        case KeyAction::QuickControls:
            if (screen_ != ScreenId::Sleep) toggle_quickbar();
            break;
        case KeyAction::FrontlightToggle: {
            fl_idle_dimmed_ = false;
            auto fl = hal_.get_frontlight();
            fl.enabled = !fl.enabled;
            if (fl.enabled && fl.brightness == 0) fl.brightness = 35;
            cfg_.frontlight = fl;
            hal_.set_frontlight(fl);
            refresh_status_bar();
            save_config();
            break;
        }
        case KeyAction::FullRefresh:
            if (screen_ != ScreenId::Sleep) {
                if (vol_toast_) {
                    lv_obj_delete(vol_toast_);
                    vol_toast_ = nullptr;
                }
                hal_.request_full_refresh();
            }
            break;
        case KeyAction::TouchLock:
            if (screen_ != ScreenId::Sleep) {
                const bool next = !hal_.touch_locked();
                hal_.set_touch_locked(next);
                cfg_.touch_locked = next;
                if (screen_ == ScreenId::Reader) update_reader_footer_only();
                else refresh_status_bar();
            }
            break;
        case KeyAction::Back:
            if (apps_drawer_open()) close_apps_menu();
            else if (quickbar_open()) close_quickbar();
            else go_back();
            break;
        case KeyAction::Home:
            keyboard_.close();
            close_quickbar(false);
            close_apps_menu(false);
            close_library_sheet(false);
            close_reader_modal(false);
            if (screen_ == ScreenId::Reader || progress_dirty_) {
                save_current_progress();
            }
            show_screen(ScreenId::Home);
            break;
        case KeyAction::PrevPage:
            if (screen_ == ScreenId::Reader) {
                if (reader_modal_ == ReaderModal::Toc) {
                    if (turn_list_page(reader_toc_page_, reader_toc_total_pages_, -1)) {
                        open_reader_modal(ReaderModal::Toc);
                    }
                } else if (reader_modal_ == ReaderModal::None && !keyboard_.is_open()) {
                    reader_turn_page(-1);
                }
            }
            else if (screen_ == ScreenId::Library && !library_sheet_open() && !apps_drawer_open() && !quickbar_open() && !keyboard_.is_open()) library_turn_page(-1);
            else if ((apps_drawer_open() || screen_ == ScreenId::AppsMenu) && !quickbar_open()) apps_turn_page(-1);
            else if (screen_ == ScreenId::Transfer && transfer_mode_ == 3 && !quickbar_open() && !keyboard_.is_open()) gdrive_turn_page(-1);
            else if (screen_ == ScreenId::Audiobooks && !quickbar_open() && !keyboard_.is_open()) audio_turn_page(-1);
            else if (screen_ == ScreenId::WallpaperPicker && turn_list_page(wallpaper_page_, wallpaper_total_pages_, -1)) {
                show_screen(ScreenId::WallpaperPicker, -1, false);
            }
            else if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 1 && turn_list_page(fonts_page_, fonts_total_pages_, -1)) {
                show_screen(ScreenId::SettingsDetail, 1, false);
            }
            else if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 3 && turn_list_page(wifi_page_, wifi_total_pages_, -1)) {
                show_screen(ScreenId::SettingsDetail, 3, false);
            }
            else if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 4 && turn_list_page(bt_page_, bt_total_pages_, -1)) {
                show_screen(ScreenId::SettingsDetail, 4, false);
            }
            else if (screen_ == ScreenId::HighlightsApp && turn_list_page(highlights_page_, highlights_total_pages_, -1)) {
                show_screen(ScreenId::HighlightsApp, -1, false);
            }
            else if (screen_ == ScreenId::Flashcards && !flashcard_queue_.empty() && flashcard_revealed_) flashcard_rate(0);
            else if (screen_ == ScreenId::Recorder && turn_list_page(recorder_page_, recorder_total_pages_, -1)) {
                show_screen(ScreenId::Recorder, -1, false);
            }
            else if (screen_ == ScreenId::AudiobookPlayer) {
                if (audio_chapters_open_) {
                    if (turn_list_page(audio_chapters_page_, audio_chapters_total_pages_, -1)) {
                        show_screen(ScreenId::AudiobookPlayer, -1, false);
                    }
                } else {
                    audio_player_.seek_relative(-15);
                    update_audio_live_labels();
                }
            }
            else if (screen_ == ScreenId::Calculator && active_plugin_id_.empty() &&
                     turn_list_page(plugins_page_, plugins_total_pages_, -1)) {
                show_screen(ScreenId::Calculator, -1, false);
            }
            else if (screen_ == ScreenId::Home && !quickbar_open()) home_cycle_recent(-1);
            break;
        case KeyAction::NextPage:
            if (screen_ == ScreenId::Reader) {
                if (reader_modal_ == ReaderModal::Toc) {
                    if (turn_list_page(reader_toc_page_, reader_toc_total_pages_, +1)) {
                        open_reader_modal(ReaderModal::Toc);
                    }
                } else if (reader_modal_ == ReaderModal::None && !keyboard_.is_open()) {
                    reader_turn_page(+1);
                }
            }
            else if (screen_ == ScreenId::Library && !library_sheet_open() && !apps_drawer_open() && !quickbar_open() && !keyboard_.is_open()) library_turn_page(+1);
            else if ((apps_drawer_open() || screen_ == ScreenId::AppsMenu) && !quickbar_open()) apps_turn_page(+1);
            else if (screen_ == ScreenId::Transfer && transfer_mode_ == 3 && !quickbar_open() && !keyboard_.is_open()) gdrive_turn_page(+1);
            else if (screen_ == ScreenId::Audiobooks && !quickbar_open() && !keyboard_.is_open()) audio_turn_page(+1);
            else if (screen_ == ScreenId::WallpaperPicker && turn_list_page(wallpaper_page_, wallpaper_total_pages_, +1)) {
                show_screen(ScreenId::WallpaperPicker, -1, false);
            }
            else if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 1 && turn_list_page(fonts_page_, fonts_total_pages_, +1)) {
                show_screen(ScreenId::SettingsDetail, 1, false);
            }
            else if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 3 && turn_list_page(wifi_page_, wifi_total_pages_, +1)) {
                show_screen(ScreenId::SettingsDetail, 3, false);
            }
            else if (screen_ == ScreenId::SettingsDetail && settings_detail_ == 4 && turn_list_page(bt_page_, bt_total_pages_, +1)) {
                show_screen(ScreenId::SettingsDetail, 4, false);
            }
            else if (screen_ == ScreenId::HighlightsApp && turn_list_page(highlights_page_, highlights_total_pages_, +1)) {
                show_screen(ScreenId::HighlightsApp, -1, false);
            }
            else if (screen_ == ScreenId::Flashcards && !flashcard_queue_.empty()) {
                if (!flashcard_revealed_) flashcard_flip();
                else flashcard_rate(1);
            }
            else if (screen_ == ScreenId::Recorder && turn_list_page(recorder_page_, recorder_total_pages_, +1)) {
                show_screen(ScreenId::Recorder, -1, false);
            }
            else if (screen_ == ScreenId::AudiobookPlayer) {
                if (audio_chapters_open_) {
                    if (turn_list_page(audio_chapters_page_, audio_chapters_total_pages_, +1)) {
                        show_screen(ScreenId::AudiobookPlayer, -1, false);
                    }
                } else {
                    audio_player_.seek_relative(+30);
                    update_audio_live_labels();
                }
            }
            else if (screen_ == ScreenId::Calculator && active_plugin_id_.empty() &&
                     turn_list_page(plugins_page_, plugins_total_pages_, +1)) {
                show_screen(ScreenId::Calculator, -1, false);
            }
            else if (screen_ == ScreenId::Home && !quickbar_open()) home_cycle_recent(+1);
            break;
        default: break;
    }
}

void AvocadoApp::on_key(HardwareKey key, KeyPressType type) {
    notify_user_activity(last_tick_ms_);
    if (key == HardwareKey::ScreenshotCombo) {
        trigger_screenshot();
        return;
    }
    // Quick Page Peek on BezelPrev / BezelNext hold & release
    if (type == KeyPressType::HoldRelease) {
        if (page_peek_active_) reader_end_page_peek();
        return;
    }
    if (type == KeyPressType::HoldStart) {
        if (screen_ == ScreenId::Reader && cfg_.page_peek_enabled &&
            reader_modal_ == ReaderModal::None && !keyboard_.is_open() && !quickbar_open() &&
            (key == HardwareKey::BezelPrev || key == HardwareKey::BezelNext)) {
            reader_start_page_peek(key == HardwareKey::BezelPrev);
            return;
        }
        type = KeyPressType::Long;
    }
    const char* tag = (type == KeyPressType::Long) ? " [LONG]"
                      : (type == KeyPressType::Double ? " [DOUBLE]" : " [SHORT]");
    hal_.log("key", std::string(hardware_key_name(key)) + tag);

    if (screen_ == ScreenId::Boot) {
        show_screen(ScreenId::Home);
        return;
    }

    // Side VolumeUp/VolumeDown adjust audio volume everywhere EXCEPT active reading page-turns.
    if (screen_ != ScreenId::Sleep && type == KeyPressType::Short &&
        (key == HardwareKey::VolumeUp || key == HardwareKey::VolumeDown)) {
        const bool reader_turn_mode =
            (screen_ == ScreenId::Reader && cfg_.volume_keys_turn &&
             reader_modal_ == ReaderModal::None && !keyboard_.is_open() && !quickbar_open());
        if (!reader_turn_mode) {
            int delta = (key == HardwareKey::VolumeUp) ? +10 : -10;
            int next = std::clamp(static_cast<int>(cfg_.audio_volume) + delta, 0, 100);
            cfg_.audio_volume = static_cast<uint8_t>(next);
            if (cfg_.audio_volume > 0) prev_volume_ = cfg_.audio_volume;
            hal_.set_audio_volume(cfg_.audio_volume);
            mark_config_dirty();
            haptic(HapticEvent::Tap);
            if (quickbar_open()) {
                int boxes = std::clamp((cfg_.audio_volume + 5) / 10, 0, 10);
                update_quickbar_stepper_in_place(2, boxes, std::to_string(cfg_.audio_volume) + "%");
            } else {
                show_volume_toast();
            }
            return;
        }
    }

    auto slot = keys_.get(key);
    KeyAction act = (type == KeyPressType::Long) ? slot.long_action
                    : (type == KeyPressType::Double ? slot.double_action : slot.short_action);
    if (screen_ == ScreenId::Sleep) {
        if (sleep_is_preview_ &&
            (act == KeyAction::Back || act == KeyAction::Home || act == KeyAction::QuickControls)) {
            show_screen(ScreenId::LockScreenSettings, -1, false);
            return;
        }
        if (act != KeyAction::SleepWake && act != KeyAction::PowerOff) {
            return;
        }
    }
    if (act != KeyAction::None && screen_ != ScreenId::Sleep) {
        haptic(type == KeyPressType::Long ? HapticEvent::Confirm : HapticEvent::PageTurn);
    }
    execute_key_action(act);
}

bool AvocadoApp::turn_list_page(int& page, int total_pages, int delta) {
    const int next = std::clamp(page + delta, 0, std::max(0, total_pages - 1));
    if (next == page) return false;
    page = next;
    hal_.request_ui_page_turn(delta > 0 ? +1 : -1, cfg_.ui_wave_anim);
    return true;
}

void AvocadoApp::sync_key_binding_masks() {
    uint8_t long_m = 0;
    uint8_t dbl_m = 0;
    for (int i = 0; i < static_cast<int>(KeyBindings::kPhysicalCount); ++i) {
        const auto b = keys_.get(static_cast<HardwareKey>(i));
        if (b.long_action != KeyAction::None) long_m |= static_cast<uint8_t>(1u << i);
        if (b.double_action != KeyAction::None) dbl_m |= static_cast<uint8_t>(1u << i);
    }
    key_long_mask_.store(long_m, std::memory_order_release);
    key_double_mask_.store(dbl_m, std::memory_order_release);
}

void AvocadoApp::show_screen(ScreenId id, int detail_index, bool record_history, int nav_dir) {
    const int target_detail = (detail_index >= 0) ? detail_index : settings_detail_;
    const bool screen_changed = (screen_ != id);
    const bool detail_changed = (id == ScreenId::SettingsDetail && detail_index >= 0 && detail_index != settings_detail_);

    if (id == ScreenId::Home) {
        nav_stack_.clear();
    } else if (record_history && (screen_changed || detail_changed) &&
               screen_ != ScreenId::Boot && screen_ != ScreenId::Sleep && screen_ != ScreenId::BookLoading &&
               id != ScreenId::Boot && id != ScreenId::Sleep) {
        NavEntry cur{screen_, settings_detail_};
        if (nav_stack_.empty() || nav_stack_.back().screen != cur.screen ||
            (cur.screen == ScreenId::SettingsDetail && nav_stack_.back().detail != cur.detail)) {
            if (nav_stack_.size() >= 16) nav_stack_.erase(nav_stack_.begin());
            nav_stack_.push_back(cur);
        }
    }

    keyboard_.close();
    close_kosync_resume_dialog();
    close_quickbar(false);
    close_apps_menu(false);
    close_library_sheet(false);
    close_reader_modal(false);
    if (vol_toast_) {
        lv_obj_delete(vol_toast_);
        vol_toast_ = nullptr;
    }
    pending_covers_.clear();
    ++library_render_gen_;
    audio_time_lbl_ = nullptr;
    audio_rem_lbl_ = nullptr;
    audio_slider_ = nullptr;
    rec_time_lbl_ = nullptr;
    for (auto*& b : rec_vu_bars_) b = nullptr;
    gdrive_dl_banner_lbl_ = nullptr;
    gdrive_dl_banner_bar_ = nullptr;
    reader_page_img_ = nullptr;
    reader_top_bar_ = nullptr;
    reader_foot_bar_ = nullptr;
    reader_prog_bar_ = nullptr;
    reader_bmk_icon_ = nullptr;
    reset_reader_zone_widgets();
    gdrive_dl_pill_lbl_ = nullptr;
    gdrive_dl_sub_lbl_ = nullptr;
    gdrive_dl_row_bar_ = nullptr;
    if (screen_ == ScreenId::Calculator) {
        if (active_plugin_id_ == "prayer") {
            home_prayer_cache_.valid = false;
        }
        keyboard_.close();
        hal_.close_plugin();
        if (id != ScreenId::Calculator) active_plugin_id_.clear();
    }
    lv_obj_clean(root_);
    cover_cache_.clear_pins();
    if (id != ScreenId::Home && id != ScreenId::Library && id != ScreenId::BookDetail &&
        id != ScreenId::Sleep && id != ScreenId::WallpaperPicker &&
        id != ScreenId::Audiobooks && id != ScreenId::AudiobookPlayer) {
        cover_cache_.clear_memory_cache();
        precache_jobs_.clear();
    }
    if (id != ScreenId::DictionaryApp && id != ScreenId::Reader) {
        dict_renderer_.release_buffer();
        if (screen_ == ScreenId::DictionaryApp || screen_ == ScreenId::Reader) {
            dict_result_ = DictEntry{};
        }
    }
    if (id != ScreenId::HighlightsApp && screen_ == ScreenId::HighlightsApp) {
        all_highlights_.clear();
        all_highlights_.shrink_to_fit();
    }
    if (id != ScreenId::Audiobooks && id != ScreenId::AudiobookPlayer &&
        (screen_ == ScreenId::Audiobooks || screen_ == ScreenId::AudiobookPlayer)) {
        audio_cached_items_.clear();
        audio_cached_items_.shrink_to_fit();
        audio_cache_valid_ = false;
    }
    if (id != ScreenId::Sleep && id != ScreenId::WallpaperPicker &&
        (screen_ == ScreenId::Sleep || screen_ == ScreenId::WallpaperPicker)) {
        cached_wallpapers_.clear();
        cached_wallpapers_.shrink_to_fit();
        wallpapers_cache_valid_ = false;
    }
    if (id == ScreenId::Library && (screen_ == ScreenId::Reader || screen_ == ScreenId::BookDetail)) {
        invalidate_library_sorted_cache();
    }
    if (id == ScreenId::Sleep && screen_ == ScreenId::Reader) {
        reader_repaginate_pending_ = false;
        reader_refresh_only_pending_ = false;
        reader_repaginate_at_ms_ = 0;
        flush_pending_saves(true);
        stats_store_.save();
        hal_.set_orientation_auto(false);
        if (reader_orient_ != 0) {
            reader_orient_ = 0;
            hal_.set_display_orient(0);
        }
    } else if (id != ScreenId::Reader && screen_ == ScreenId::Reader) {
        reader_repaginate_pending_ = false;
        reader_refresh_only_pending_ = false;
        reader_repaginate_at_ms_ = 0;
        reader_last_page_had_image_ = false;
        flush_pending_saves(true);
        stats_store_.save();
        clear_page_cache(true);
        preloaded_chapter_idx_ = -1;
        prev_chapter_idx_ = -1;
        clipping_peek_active_ = false;
        reader_resume_pill_ = nullptr;
        std::vector<WordBox>().swap(cur_word_boxes_);
        std::vector<std::pair<int, int>>().swap(reader_link_back_stack_);
        renderer_.release_buffer();
        // Always return to Portrait and power down auto-rotate sensor outside Reader
        hal_.set_orientation_auto(false);
        if (reader_orient_ != 0) {
            reader_orient_ = 0;
            hal_.set_display_orient(0);
        }
    }
    // Reclaim active book & FreeType faces when entering SD-card plugins so ELF relocation has maximum RAM.
    if (id == ScreenId::Calculator && book_.is_open()) {
        clear_page_cache(true);
        std::vector<Paragraph>().swap(cur_paragraphs_);
        std::vector<RenderedPage>().swap(cur_pages_);
        std::vector<WordBox>().swap(cur_word_boxes_);
        chapter_page_counts_.clear();
        renderer_.release_buffer();
        renderer_.release_fonts();
        book_.close();
    }
    if (id == ScreenId::Reader && !book_.is_open() && !cfg_.current_book_path.empty()) {
        // Re-open the book seamlessly when returning (e.g. Back from a plugin) without polluting nav_stack_.
        screen_ = ScreenId::Loading;
        if (open_book_path(cfg_.current_book_path)) return;
    }
    if (id == ScreenId::Reader && screen_ != ScreenId::Reader) {
        reader_last_turn_ms_ = last_tick_ms_;
        const int target_ori = cfg_.landscape_mode ? 1 : 0;
        if (reader_orient_ != target_ori) {
            const bool waking_with_cached_pages = (screen_ == ScreenId::Sleep && book_.is_open() && !cur_pages_.empty());
            reader_orient_ = target_ori;
            hal_.set_display_orient(target_ori);
            if (!waking_with_cached_pages) {
                clear_page_cache(false);
                configure_page_renderer();
                if (book_.is_open() && !cur_paragraphs_.empty()) {
                    renderer_.paginate(cur_paragraphs_, cur_pages_);
                    cur_page_ = std::clamp(cur_page_, 0, std::max(0, static_cast<int>(cur_pages_.size()) - 1));
                }
            }
        }
        hal_.set_orientation_auto(cfg_.orientation_auto);
    }
    if (id != ScreenId::Transfer && screen_ == ScreenId::Transfer) {
        hal_.cancel_wifi_connect();
        web_drop_.request_stop();
        if (id != ScreenId::Sleep && id != ScreenId::Loading && (transfer_mode_ == 1 || transfer_mode_ == 2)) {
            stop_transfer_services_async(id, target_detail);
            return;
        }
        stop_transfer_services();
    }
    if (id == ScreenId::Home || id == ScreenId::Sleep) {
        transfer_resume_wifi_mode2_ = false;
    }
    if (id == ScreenId::Transfer && transfer_resume_wifi_mode2_) {
        transfer_resume_wifi_mode2_ = false;
        if (transfer_mode_ == 0) {
            transfer_mode_ = 2;
            transfer_status_.clear();
            if (!hal_.local_ip().empty() && !web_drop_.is_running()) {
                if (!start_web_drop_server()) {
                    transfer_status_ = "Failed to start local transfer server (port 8080).";
                }
            }
        }
    }
    if (id != ScreenId::AudiobookPlayer && screen_ == ScreenId::AudiobookPlayer) {
        audio_cache_valid_ = false;  // Refresh resume progress badges when leaving player
    }
    if (id != ScreenId::Recorder && screen_ == ScreenId::Recorder) {
        recorder_.stop_all();
        recordings_list_.clear();
        recordings_list_.shrink_to_fit();
        recordings_dur_sec_.clear();
        recordings_dur_sec_.shrink_to_fit();
    }
    if (id != ScreenId::SettingsDetail || target_detail != 1) {
        font_preview_renderer_.release_buffer();
        font_preview_cache_key_.clear();
        font_preview_dsc_ = nullptr;
    }
    const ScreenId old_screen = screen_;
    screen_ = id;
    sync_accel_power();
    if (id == ScreenId::Sleep) {
        sleep_entered_ms_ = last_tick_ms_;
        // Always turn frontlight OFF on Lock Screen without mutating saved cfg_.frontlight
        hal_.set_frontlight(FrontlightState{false, cfg_.frontlight.brightness, cfg_.frontlight.warmth});
    } else {
        sleep_entered_ms_ = 0;
        if (old_screen == ScreenId::Sleep) {
            if (sleep_hw_entered_ || sleep_sd_parked_) {
                hal_.exit_sleep();
                sleep_hw_entered_ = false;
            }
            if (sleep_sd_parked_) {
                sleep_sd_parked_ = false;
                reload_icon_fonts();
                reload_ui_fonts();
                dict_attempted_ = false;
            }
            sd_park_retry_ms_ = 0;
            sd_park_fail_streak_ = 0;
            sleep_resume_book_path_.clear();
            sleep_is_preview_ = false;
            sleep_hw_enter_pending_ = false;
            fl_idle_dimmed_ = false;
            face_down_since_ms_ = 0;
            last_face_down_poll_ms_ = 0;
            last_bat_poll_ms_ = 0;
            hal_.set_frontlight(cfg_.frontlight);
        }
    }
    if (detail_index >= 0) settings_detail_ = detail_index;
    static const char* kScrNames[] = {
        "Boot", "Home", "AppsMenu", "Library", "BookDetail", "BookLoading", "Reader", "DictionaryApp", "HighlightsApp",
        "Flashcards", "Audiobooks", "AudiobookPlayer", "Transfer", "ReadingSync", "Recorder",
        "Stats", "Calculator", "Loading", "Settings", "SettingsDetail", "LockScreenSettings",
        "WallpaperPicker", "Sleep",
    };
    size_t si = static_cast<size_t>(screen_);
    const char* sname = (si < sizeof(kScrNames) / sizeof(kScrNames[0])) ? kScrNames[si] : "Unknown";
    DiagLogger::set_breadcrumb(sname, screen_ == ScreenId::Reader ? cfg_.current_book_title.c_str() : "");
    refresh_status_bar();

    switch (screen_) {
        case ScreenId::Boot: render_boot(); break;
        case ScreenId::Home: render_home(); break;
        case ScreenId::AppsMenu: render_apps_menu(); break;
        case ScreenId::Library: render_library(); break;
        case ScreenId::BookDetail: render_book_detail(); break;
        case ScreenId::BookLoading: render_book_loading(); break;
        case ScreenId::Reader: render_reader(); break;
        case ScreenId::DictionaryApp: render_dictionary_app(); break;
        case ScreenId::HighlightsApp: render_highlights_app(); break;
        case ScreenId::Flashcards: render_flashcards_app(); break;
        case ScreenId::Audiobooks: render_audiobooks(); break;
        case ScreenId::AudiobookPlayer: render_audiobook_player(); break;
        case ScreenId::Transfer: render_transfer(); break;
        case ScreenId::ReadingSync: render_reading_sync(); break;
        case ScreenId::Recorder: render_recorder_app(); break;
        case ScreenId::Stats: render_stats_app(); break;
        case ScreenId::Calculator: render_plugin_host(); break;
        case ScreenId::Loading: render_loading_screen(); break;
        case ScreenId::Settings: render_settings(); break;
        case ScreenId::SettingsDetail: render_settings_detail(settings_detail_); break;
        case ScreenId::LockScreenSettings: render_lockscreen_settings(); break;
        case ScreenId::WallpaperPicker: render_wallpaper_picker(); break;
        case ScreenId::Sleep: render_sleep(); break;
    }

    sync_key_binding_masks();
    sync_glyph_aa_mode();
    if (id == ScreenId::Sleep || old_screen == ScreenId::Sleep) {
        hal_.request_clean_full_refresh();
    } else if ((screen_changed || detail_changed) &&
               id != ScreenId::Boot && id != ScreenId::BookLoading && id != ScreenId::Loading) {
        const int dir = (nav_dir != 0) ? nav_dir : +1;
        // Leaving a monochrome DU reading page clears latent text bias on rich Home/Library covers.
        const bool clean_on_leave_reader = (old_screen == ScreenId::Reader);
        hal_.request_screen_change(cfg_.one_flash_nav || clean_on_leave_reader, dir, cfg_.ui_wave_anim,
                                   clean_on_leave_reader);
    }
}

void AvocadoApp::request_open_library() {
    if (screen_ == ScreenId::Library) return;
    bool have_cached = false;
    {
        std::lock_guard<std::mutex> lk(companion_mu_);
        have_cached = library_cache_valid_ || !cached_library_books_.empty() || library_index_.size() > 0;
    }
    if (have_cached) {
        if (!library_cache_valid_) {
            start_library_probe_async(/*refresh_dir_scan=*/true, /*open_library_on_done=*/false);
        }
        show_screen(ScreenId::Library);
        return;
    }
    if (screen_ != ScreenId::Boot && screen_ != ScreenId::Sleep &&
        screen_ != ScreenId::BookLoading && screen_ != ScreenId::Loading) {
        NavEntry cur{screen_, settings_detail_};
        if (nav_stack_.empty() || nav_stack_.back().screen != cur.screen ||
            (cur.screen == ScreenId::SettingsDetail && nav_stack_.back().detail != cur.detail)) {
            if (nav_stack_.size() >= 16) nav_stack_.erase(nav_stack_.begin());
            nav_stack_.push_back(cur);
        }
    }
    start_library_probe_async(/*refresh_dir_scan=*/true, /*open_library_on_done=*/true);
    show_loading_screen(icons::ICON_LIBRARY, "Opening Library...",
                        "Scanning books and metadata...",
                        nullptr);
}

bool AvocadoApp::move_book_file(const std::string& src_path, const std::string& dst_dir,
                                std::string* out_new_path) {
    if (src_path.empty() || dst_dir.empty()) return false;
    std::error_code ec;
    fs::create_directories(dst_dir, ec);
    fs::path src(src_path);
    if (!fs::exists(src, ec)) return false;
    fs::path dst = fs::path(dst_dir) / src.filename();
    if (dst == src) {
        if (out_new_path) *out_new_path = dst.string();
        return true;
    }
    int n = 1;
    while (fs::exists(dst, ec) && n < 100) {
        dst = fs::path(dst_dir) / (src.stem().string() + " (" + std::to_string(n++) + ")" + src.extension().string());
    }
    fs::rename(src, dst, ec);
    if (ec) {
        // Cross-directory fallback
        fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
        if (ec) return false;
        fs::remove(src, ec);
    }
    const std::string new_p = dst.string();
    progress_store_.rename_record(src_path, new_p);
    library_index_.remove_entry(src_path);
    library_index_.refresh_file(new_p);
    library_index_.save();
    if (cfg_.current_book_path == src_path) cfg_.current_book_path = new_p;
    if (book_.is_open() && book_.meta().path == src_path) book_prog_.book_path = new_p;
    library_cache_valid_ = false;
    if (out_new_path) *out_new_path = new_p;
    return true;
}

int AvocadoApp::reader_view_w() const {
    return (reader_orient_ != 0) ? kDisplayHeight : kDisplayWidth;
}

int AvocadoApp::reader_view_h() const {
    return (reader_orient_ != 0) ? kDisplayWidth : kDisplayHeight;
}

void AvocadoApp::apply_reader_orientation(int orient, bool persist) {
    orient = (orient == 1 || orient == 2) ? orient : 0;
    const bool now_land = (orient != 0);
    if (reader_orient_ == orient && cfg_.landscape_mode == now_land) return;
    if (screen_ == ScreenId::Reader && book_.is_open()) {
        close_reader_modal(false);
    }
    reader_orient_ = orient;
    cfg_.landscape_mode = now_land;
    if (persist) mark_config_dirty();
    hal_.set_display_orient(orient);
    if (screen_ == ScreenId::Reader && book_.is_open()) {
        reader_repaginate_keep_pos(/*force_rebuild=*/true);
    }
}


}  // namespace avocado

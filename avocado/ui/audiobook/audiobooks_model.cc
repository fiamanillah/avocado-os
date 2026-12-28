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

bool AvocadoApp::open_audiobook_path(const std::string& path, const std::string& start_track_path) {
    // If already open on the same book and no explicit track override, just resume showing player
    if (audio_player_.is_open() && audio_player_.state().book_dir == path && start_track_path.empty()) {
        audio_chapters_open_ = false;
        show_screen(ScreenId::AudiobookPlayer);
        return true;
    }
    if (!audio_player_.open_book(path, start_track_path)) return false;
    last_audio_playing_ = audio_player_.state().playing;
    last_audio_track_idx_ = audio_player_.state().track_idx;
    audio_chapters_open_ = false;
    audio_chapters_page_ = audio_player_.state().track_idx / 7;
    show_screen(ScreenId::AudiobookPlayer);
    return true;
}

void AvocadoApp::open_audiobooks_view(bool grid, AudioLibraryTab tab) {
    cfg_.audio_grid_view = grid;
    audio_tab_ = tab;
    active_audio_dir_.clear();
    audio_page_ = 0;
    show_screen(ScreenId::Audiobooks);
}

void AvocadoApp::set_audio_chapters_open(bool open) {
    audio_chapters_open_ = open;
    if (open && audio_player_.is_open()) {
        audio_chapters_page_ = audio_player_.state().track_idx / 7;
    }
    if (screen_ == ScreenId::AudiobookPlayer) {
        show_screen(ScreenId::AudiobookPlayer, -1, false);
    }
}

void AvocadoApp::audio_turn_page(int delta) {
    if (!turn_list_page(audio_page_, audio_total_pages_, delta)) return;
    show_screen(ScreenId::Audiobooks, -1, false);
}

void AvocadoApp::open_audio_search() {
    KeyboardConfig kc;
    kc.title = "Search Audiobooks & Music";
    kc.placeholder = "Album, chapter, or folder...";
    kc.initial_text = audio_search_;
    kc.submit_label = "Search";
    kc.max_length = 64;
    kc.on_submit = [this](const std::string& q) { set_audio_search(q); };
    open_keyboard(kc);
}

void AvocadoApp::set_audio_search(const std::string& q) {
    audio_search_ = q;
    audio_page_ = 0;
    show_screen(ScreenId::Audiobooks, -1, false);
}

void AvocadoApp::update_audio_live_labels() {
    const auto& st = audio_player_.state();
    if (st.elapsed_sec == last_audio_ui_sec_) return;
    last_audio_ui_sec_ = st.elapsed_sec;
    if (audio_time_lbl_) {
        lv_label_set_text(audio_time_lbl_, ui::format_mmss(st.elapsed_sec).c_str());
    }
    if (audio_rem_lbl_) {
        int rem = std::max(0, st.duration_sec - st.elapsed_sec);
        std::string rtxt = "-" + ui::format_mmss(rem) + "  ·  " + ui::format_mmss(st.duration_sec);
        lv_label_set_text(audio_rem_lbl_, rtxt.c_str());
    }
    if (audio_slider_) {
        lv_slider_set_range(audio_slider_, 0, std::max(1, st.duration_sec));
        lv_slider_set_value(audio_slider_, std::clamp(st.elapsed_sec, 0, std::max(1, st.duration_sec)),
                            LV_ANIM_OFF);
    }
}

std::vector<AudioBrowseItem> AvocadoApp::build_audiobooks_browse_items() {
    auto to_lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    auto is_mp3 = [&](const fs::path& p) { return to_lower(p.extension().string()) == ".mp3"; };

    // Summarize a directory's immediate & recursive MP3 layout cleanly
    struct DirInfo {
        int direct_mp3s = 0;
        int total_mp3s = 0;
        int subdirs_with_audio = 0;
        std::string first_mp3;
        std::string cover_path;
    };
    auto is_cover_name = [](const std::string& nm) {
        std::string low;
        low.reserve(nm.size());
        for (unsigned char c : nm) low.push_back(static_cast<char>(std::tolower(c)));
        return low == "cover.jpg" || low == "cover.jpeg" || low == "cover.png" ||
               low == "folder.jpg" || low == "folder.jpeg" || low == "folder.png" ||
               low == "album.jpg" || low == "album.png";
    };
    auto inspect_dir = [&](const fs::path& dir) -> DirInfo {
        DirInfo d;
        std::error_code ec;
        if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return d;
        std::vector<fs::path> subdirs;
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            if (ec) break;
            auto nm = e.path().filename().string();
            if (nm.empty() || nm[0] == '.') continue;
            if (e.is_directory(ec)) {
                subdirs.push_back(e.path());
            } else if (e.is_regular_file(ec)) {
                if (d.cover_path.empty() && is_cover_name(nm)) {
                    d.cover_path = e.path().string();
                } else if (is_mp3(e.path())) {
                    ++d.direct_mp3s;
                    ++d.total_mp3s;
                    if (d.first_mp3.empty() ||
                        AudiobookPlayer::natural_compare(nm, fs::path(d.first_mp3).filename().string()) < 0) {
                        d.first_mp3 = e.path().string();
                    }
                }
            }
        }
        for (const auto& sd : subdirs) {
            int sub_cnt = 0;
            auto it = fs::recursive_directory_iterator(sd, fs::directory_options::skip_permission_denied, ec);
            for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                auto nm = it->path().filename().string();
                if (nm.empty() || nm[0] == '.') {
                    if (it->is_directory(ec)) it.disable_recursion_pending();
                    continue;
                }
                if (it->is_regular_file(ec) && is_mp3(it->path())) {
                    ++sub_cnt;
                    ++d.total_mp3s;
                    if (d.first_mp3.empty()) d.first_mp3 = it->path().string();
                }
            }
            if (sub_cnt > 0) ++d.subdirs_with_audio;
        }
        return d;
    };

    auto make_book_item = [&](const fs::path& p, const DirInfo& di) -> AudioBrowseItem {
        AudioBrowseItem it;
        it.is_playable_book = true;
        it.title = p.filename().string();
        it.full_path = p.string();
        it.track_count = di.total_mp3s;
        it.cover_source_path = !di.cover_path.empty() ? di.cover_path : di.first_mp3;
        auto res = audio_player_.read_resume_summary(it.full_path);
        it.resume_track = res.has_resume ? std::clamp(res.track_idx, 0, std::max(0, di.total_mp3s - 1)) : 0;
        if (di.total_mp3s > 0 && res.has_resume) {
            it.progress_pct = static_cast<uint8_t>(
                std::clamp(((it.resume_track + 1) * 100) / di.total_mp3s, 1, 100));
        }
        it.is_playing_now = audio_player_.is_open() && audio_player_.state().book_dir == it.full_path &&
                            audio_player_.state().playing;
        it.subtitle = std::to_string(di.total_mp3s) + (di.total_mp3s == 1 ? " track" : " chapters");
        if (di.subdirs_with_audio > 0) {
            it.subtitle += " · " + std::to_string(di.subdirs_with_audio) +
                           (di.subdirs_with_audio == 1 ? " folder" : " folders");
        } else if (res.has_resume) {
            it.subtitle += " · Ch " + std::to_string(it.resume_track + 1);
        }
        return it;
    };

    auto make_track_item = [&](const fs::path& mp3_path, const fs::path& parent_dir) -> AudioBrowseItem {
        AudioBrowseItem it;
        it.is_playable_book = false;
        it.title = mp3_path.stem().string();
        it.full_path = mp3_path.string();
        it.parent_book_dir = parent_dir.string();
        it.cover_source_path = mp3_path.string();
        it.track_count = 1;
        it.is_playing_now = audio_player_.is_open() && audio_player_.current_track_path() == it.full_path &&
                            audio_player_.state().playing;
        std::error_code ec;
        uint64_t sz = fs::file_size(mp3_path, ec);
        char sbuf[48];
        if (sz >= 1024ull * 1024ull) {
            std::snprintf(sbuf, sizeof(sbuf), "%.1f MB", static_cast<double>(sz) / (1024.0 * 1024.0));
        } else {
            std::snprintf(sbuf, sizeof(sbuf), "%llu KB", static_cast<unsigned long long>(sz / 1024ull));
        }
        std::string pname = parent_dir.filename().string();
        it.subtitle = (!pname.empty() && pname != "music" && pname != "audiobooks")
                          ? (pname + " · " + sbuf)
                          : (std::string("MP3 · ") + sbuf);
        return it;
    };

    std::vector<AudioBrowseItem> all_items;
    if (audio_cache_valid_ && audio_cache_tab_ == audio_tab_ && audio_cache_dir_ == active_audio_dir_) {
        all_items = audio_cached_items_;
        for (auto& it : all_items) {
            it.is_playing_now = audio_player_.is_open() && audio_player_.state().playing &&
                                (it.is_playable_book ? (audio_player_.state().book_dir == it.full_path)
                                                     : (audio_player_.current_track_path() == it.full_path));
        }
    } else {
    const std::vector<fs::path> roots = {fs::path(paths_.audiobooks_dir()), fs::path(paths_.music_dir())};
    std::error_code ec;

    if (audio_tab_ == AudioLibraryTab::All) {
        for (const auto& r : roots) {
            if (!fs::exists(r, ec) || !fs::is_directory(r, ec)) continue;
            for (const auto& e : fs::directory_iterator(r, ec)) {
                if (ec) break;
                auto nm = e.path().filename().string();
                if (nm.empty() || nm[0] == '.') continue;
                if (e.is_directory(ec)) {
                    DirInfo di = inspect_dir(e.path());
                    if (di.total_mp3s > 0) all_items.push_back(make_book_item(e.path(), di));
                } else if (e.is_regular_file(ec) && is_mp3(e.path())) {
                    all_items.push_back(make_track_item(e.path(), r));
                }
            }
        }
        std::sort(all_items.begin(), all_items.end(), [](const AudioBrowseItem& a, const AudioBrowseItem& b) {
            if (a.is_playable_book != b.is_playable_book) return a.is_playable_book > b.is_playable_book;
            return AudiobookPlayer::natural_compare(a.title, b.title) < 0;
        });
    } else if (audio_tab_ == AudioLibraryTab::Folders) {
        std::vector<fs::path> scan_dirs;
        if (active_audio_dir_.empty()) {
            scan_dirs = roots;
        } else {
            scan_dirs.emplace_back(active_audio_dir_);
        }
        // When inside a folder that has both subfolders and tracks, offer a top "Play All" action
        if (!active_audio_dir_.empty()) {
            DirInfo cur_di = inspect_dir(active_audio_dir_);
            if (cur_di.total_mp3s > 0) {
                AudioBrowseItem play_all = make_book_item(active_audio_dir_, cur_di);
                play_all.title = "Play All (" + std::to_string(cur_di.total_mp3s) + " tracks)";
                all_items.push_back(std::move(play_all));
            }
        }
        for (const auto& sd : scan_dirs) {
            if (!fs::exists(sd, ec) || !fs::is_directory(sd, ec)) continue;
            for (const auto& e : fs::directory_iterator(sd, ec)) {
                if (ec) break;
                auto nm = e.path().filename().string();
                if (nm.empty() || nm[0] == '.') continue;
                if (e.is_directory(ec)) {
                    DirInfo di = inspect_dir(e.path());
                    if (di.total_mp3s == 0) continue;
                    if (di.subdirs_with_audio > 0) {
                        AudioBrowseItem fi;
                        fi.is_container_folder = true;
                        fi.title = nm;
                        fi.full_path = e.path().string();
                        fi.track_count = di.total_mp3s;
                        std::string fcov = AudiobookPlayer::find_folder_cover(fi.full_path);
                        fi.cover_source_path = !fcov.empty() ? fcov : di.first_mp3;
                        fi.subtitle = std::to_string(di.subdirs_with_audio) +
                                      (di.subdirs_with_audio == 1 ? " subfolder · " : " subfolders · ") +
                                      std::to_string(di.total_mp3s) + " tracks";
                        all_items.push_back(std::move(fi));
                    } else {
                        all_items.push_back(make_book_item(e.path(), di));
                    }
                } else if (e.is_regular_file(ec) && is_mp3(e.path())) {
                    all_items.push_back(make_track_item(e.path(), sd));
                }
            }
        }
        size_t sort_start = (!active_audio_dir_.empty() && !all_items.empty() && all_items[0].is_playable_book) ? 1 : 0;
        std::sort(all_items.begin() + static_cast<std::ptrdiff_t>(sort_start), all_items.end(),
                  [](const AudioBrowseItem& a, const AudioBrowseItem& b) {
                      if (a.is_container_folder != b.is_container_folder) return a.is_container_folder > b.is_container_folder;
                      if (a.is_playable_book != b.is_playable_book) return a.is_playable_book > b.is_playable_book;
                      return AudiobookPlayer::natural_compare(a.title, b.title) < 0;
                  });
    } else {
        // Tracks tab: all individual MP3 tracks across /audiobooks/ and /music/
        for (const auto& r : roots) {
            if (!fs::exists(r, ec) || !fs::is_directory(r, ec)) continue;
            auto it = fs::recursive_directory_iterator(r, fs::directory_options::skip_permission_denied, ec);
            for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                auto nm = it->path().filename().string();
                if (nm.empty() || nm[0] == '.') {
                    if (it->is_directory(ec)) it.disable_recursion_pending();
                    continue;
                }
                if (it->is_regular_file(ec) && is_mp3(it->path())) {
                    all_items.push_back(make_track_item(it->path(), it->path().parent_path()));
                }
            }
        }
        std::sort(all_items.begin(), all_items.end(), [](const AudioBrowseItem& a, const AudioBrowseItem& b) {
            int p = AudiobookPlayer::natural_compare(a.parent_book_dir, b.parent_book_dir);
            if (p != 0) return p < 0;
            return AudiobookPlayer::natural_compare(a.title, b.title) < 0;
        });
    }
    audio_cached_items_ = all_items;
    audio_cache_tab_ = audio_tab_;
    audio_cache_dir_ = active_audio_dir_;
    audio_cache_valid_ = true;
    }

    // Apply in-memory case-insensitive search filter
    if (!audio_search_.empty()) {
        std::string ql = to_lower(audio_search_);
        all_items.erase(std::remove_if(all_items.begin(), all_items.end(), [&](const AudioBrowseItem& it) {
            return to_lower(it.title).find(ql) == std::string::npos &&
                   to_lower(it.subtitle).find(ql) == std::string::npos;
        }), all_items.end());
    }

    constexpr int kPerPage = 6;
    const int total_items = static_cast<int>(all_items.size());
    audio_total_pages_ = std::max(1, (total_items + kPerPage - 1) / kPerPage);
    audio_page_ = std::clamp(audio_page_, 0, audio_total_pages_ - 1);
    const size_t p_start = static_cast<size_t>(audio_page_ * kPerPage);
    const size_t p_end = std::min(all_items.size(), p_start + kPerPage);
    audio_page_items_.assign(all_items.begin() + static_cast<std::ptrdiff_t>(p_start),
                             all_items.begin() + static_cast<std::ptrdiff_t>(p_end));

    return all_items;
}

void AvocadoApp::toggle_audio_playback() {
    if (!audio_player_.is_open()) return;
    audio_player_.toggle_play();
    last_audio_playing_ = audio_player_.state().playing;
    refresh_status_bar();
    if (quickbar_open()) open_quickbar();
    else if (screen_ == ScreenId::AudiobookPlayer) show_screen(ScreenId::AudiobookPlayer, -1, false);
    else if (screen_ == ScreenId::Audiobooks) show_screen(ScreenId::Audiobooks, -1, false);
}

void AvocadoApp::stop_background_audio() {
    if (!audio_player_.is_open()) return;
    audio_player_.close();
    last_audio_playing_ = false;
    last_audio_track_idx_ = -1;
    refresh_status_bar();
    if (quickbar_open()) {
        open_quickbar();
    } else if (screen_ == ScreenId::AudiobookPlayer) {
        show_screen(ScreenId::Audiobooks, -1, false);
    } else if (screen_ == ScreenId::Audiobooks || screen_ == ScreenId::Home) {
        show_screen(screen_, -1, false);
    }
}

void AvocadoApp::set_audio_volume(uint8_t pct) {
    cfg_.audio_volume = std::min<uint8_t>(pct, 100);
    hal_.set_audio_volume(cfg_.audio_volume);
    save_config();
}


}  // namespace avocado

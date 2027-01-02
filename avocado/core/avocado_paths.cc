#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#ifdef AVOCADO_TARGET_ESP32S31
#include <esp_vfs_fat.h>
#endif

namespace fs = std::filesystem;

namespace avocado {

namespace {

std::string lower_ext(const fs::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

bool is_book_ext(const std::string& ext) {
    return ext == ".epub" || ext == ".txt";
}

bool is_font_ext(const std::string& ext) {
    return ext == ".ttf";
}

bool is_audio_ext(const std::string& ext) {
    return ext == ".mp3" || ext == ".m3u" || ext == ".m3u8";
}

std::string lexical_rel_path(const fs::path& full, const fs::path& base) {
    std::string b = base.generic_string();
    while (b.size() > 1 && b.back() == '/') b.pop_back();
    std::string f = full.generic_string();
    if (f.size() > b.size() && f.compare(0, b.size(), b) == 0 && f[b.size()] == '/') {
        return f.substr(b.size() + 1);
    }
    fs::path rel = full.lexically_relative(fs::path(b));
    std::string s = rel.generic_string();
    if (s == "." || s.empty()) return full.filename().string();
    return s;
}

void collect_dir(const fs::path& base, const fs::path& current,
                 bool (*pred)(const std::string&), bool include_dirs,
                 std::vector<MediaEntry>& out) {
    std::error_code dir_ec;
    if (!fs::exists(current, dir_ec) || !fs::is_directory(current, dir_ec)) return;

    auto it = fs::directory_iterator(
        current, fs::directory_options::skip_permission_denied, dir_ec);
    for (; !dir_ec && it != fs::directory_iterator(); it.increment(dir_ec)) {
        const auto& entry = *it;
        const auto name = entry.path().filename().string();
        if (name.empty() || name[0] == '.') continue;

        struct stat st{};
        if (::stat(entry.path().c_str(), &st) != 0) continue;
        const bool is_dir = S_ISDIR(st.st_mode);
        const uint64_t mt = (st.st_mtime > 0) ? static_cast<uint64_t>(st.st_mtime) : 0ull;
        if (is_dir) {
            if (include_dirs) {
                MediaEntry m;
                m.name = name;
                m.full_path = entry.path().string();
                m.rel_path = lexical_rel_path(entry.path(), base);
                m.is_dir = true;
                m.mtime_sec = mt;
                out.push_back(std::move(m));
            }
            continue;
        }

        if (!pred(lower_ext(entry.path()))) continue;
        MediaEntry m;
        m.name = name;
        m.full_path = entry.path().string();
        m.rel_path = lexical_rel_path(entry.path(), base);
        m.is_dir = false;
        m.size_bytes = (st.st_size > 0) ? static_cast<uint64_t>(st.st_size) : 0ull;
        m.mtime_sec = mt;
        out.push_back(std::move(m));
    }
}

void collect_recursive(const fs::path& base, bool (*pred)(const std::string&),
                       std::vector<MediaEntry>& out) {
    std::error_code dir_ec;
    if (!fs::exists(base, dir_ec) || !fs::is_directory(base, dir_ec)) return;

    auto it = fs::recursive_directory_iterator(
        base, fs::directory_options::skip_permission_denied, dir_ec);
    for (; !dir_ec && it != fs::recursive_directory_iterator(); it.increment(dir_ec)) {
        const auto name = it->path().filename().string();
        struct stat st{};
        if (::stat(it->path().c_str(), &st) != 0) continue;
        const bool is_dir = S_ISDIR(st.st_mode);
        if (name.empty() || name[0] == '.') {
            if (is_dir) it.disable_recursion_pending();
            continue;
        }
        if (is_dir) continue;
        if (!pred(lower_ext(it->path()))) continue;
        MediaEntry m;
        m.name = name;
        m.full_path = it->path().string();
        m.rel_path = lexical_rel_path(it->path(), base);
        m.is_dir = false;
        m.size_bytes = (st.st_size > 0) ? static_cast<uint64_t>(st.st_size) : 0ull;
        m.mtime_sec = (st.st_mtime > 0) ? static_cast<uint64_t>(st.st_mtime) : 0ull;
        out.push_back(std::move(m));
    }
}

void sort_entries(std::vector<MediaEntry>& items) {
    std::sort(items.begin(), items.end(), [](const MediaEntry& a, const MediaEntry& b) {
        if (a.is_dir != b.is_dir) return a.is_dir > b.is_dir;
        return a.name < b.name;
    });
}

}  // namespace

PathResolver::PathResolver(std::string sd_root) : sd_root_(std::move(sd_root)) {}

std::string PathResolver::books_dir() const { return sd_root_ + "/books"; }
std::string PathResolver::audiobooks_dir() const { return sd_root_ + "/audiobooks"; }
std::string PathResolver::music_dir() const { return sd_root_ + "/music"; }
std::string PathResolver::fonts_dir() const { return sd_root_ + "/fonts"; }
std::string PathResolver::dict_dir() const { return sd_root_ + "/dict"; }
std::string PathResolver::wallpapers_dir() const { return sd_root_ + "/wallpapers"; }
std::string PathResolver::recordings_dir() const { return sd_root_ + "/recordings"; }
std::string PathResolver::apps_dir() const { return sd_root_ + "/apps"; }
std::string PathResolver::cache_dir() const { return sd_root_ + "/metalio/e-ink/temp/books/cache"; }
std::string PathResolver::settings_dir() const { return sd_root_ + "/metalio/e-ink/settings"; }

std::string PathResolver::legacy_books_dir() const { return sd_root_ + "/metalio/e-ink/books"; }
std::string PathResolver::legacy_fonts_dir() const { return sd_root_ + "/metalio/e-ink/fonts_ttf"; }

void PathResolver::ensure_directories() const {
    std::error_code ec;
    for (const auto& d : {books_dir(), audiobooks_dir(), music_dir(), fonts_dir(),
                          dict_dir(), wallpapers_dir(), recordings_dir(), apps_dir(), cache_dir(), settings_dir()}) {
        fs::create_directories(d, ec);
    }
}

std::vector<MediaEntry> PathResolver::list_books(const std::string& sub_dir) const {
    std::vector<MediaEntry> out;
    fs::path primary = books_dir();
    fs::path target = sub_dir.empty() ? primary : (primary / sub_dir);
    collect_dir(primary, target, is_book_ext, true, out);

    // Also surface books/folders stored in legacy CloudZao/Monoleaf path (both root and subfolders)
    fs::path legacy = legacy_books_dir();
    fs::path legacy_target = sub_dir.empty() ? legacy : (legacy / sub_dir);
    collect_dir(legacy, legacy_target, is_book_ext, true, out);
    sort_entries(out);
    return out;
}

std::vector<MediaEntry> PathResolver::list_books_recursive() const {
    std::vector<MediaEntry> out;
    collect_recursive(books_dir(), is_book_ext, out);
    collect_recursive(legacy_books_dir(), is_book_ext, out);
    sort_entries(out);
    return out;
}

std::vector<MediaEntry> PathResolver::list_audiobooks() const {
    std::vector<MediaEntry> out;
    fs::path ab = audiobooks_dir();
    collect_dir(ab, ab, is_audio_ext, true, out);
    fs::path mu = music_dir();
    collect_dir(mu, mu, is_audio_ext, true, out);
    sort_entries(out);
    return out;
}

std::vector<MediaEntry> PathResolver::list_fonts() const {
    std::vector<MediaEntry> out;
    fs::path f1 = fonts_dir();
    collect_dir(f1, f1, is_font_ext, false, out);
    fs::path f2 = legacy_fonts_dir();
    collect_dir(f2, f2, is_font_ext, false, out);
    sort_entries(out);
    return out;
}

std::vector<MediaEntry> PathResolver::list_dictionaries() const {
    std::vector<MediaEntry> out;
    fs::path d = dict_dir();
    auto is_ifo = [](const std::string& ext) { return ext == ".ifo"; };
    collect_dir(d, d, is_ifo, false, out);
    // Prioritize real Unicode English-Bengali dictionary over older/legacy dictionaries
    auto priority = [](const std::string& name) -> int {
        std::string ln = name;
        std::transform(ln.begin(), ln.end(), ln.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ln == "english-bengali.ifo") return 0;
        if (ln.find("unicode") != std::string::npos) return 1;
        if (ln.find("bengali") != std::string::npos || ln.find("bangla") != std::string::npos) {
            return (ln.find("unified") != std::string::npos) ? 3 : 2;
        }
        return 4;
    };
    std::sort(out.begin(), out.end(), [&](const MediaEntry& a, const MediaEntry& b) {
        int pa = priority(a.name), pb = priority(b.name);
        if (pa != pb) return pa < pb;
        return a.name < b.name;
    });
    return out;
}

std::vector<MediaEntry> PathResolver::list_wallpapers() const {
    std::vector<MediaEntry> out;
    auto is_img = [](const std::string& ext) {
        return ext == ".png" || ext == ".jpg" || ext == ".jpeg";
    };
    fs::path w1 = wallpapers_dir();
    collect_dir(w1, w1, is_img, false, out);
    fs::path w2 = sd_root_ + "/wallpaper";
    collect_dir(w2, w2, is_img, false, out);
    sort_entries(out);
    return out;
}

std::vector<MediaEntry> PathResolver::list_recordings() const {
    std::vector<MediaEntry> out;
    auto is_wav = [](const std::string& ext) { return ext == ".wav"; };
    fs::path r = recordings_dir();
    collect_dir(r, r, is_wav, false, out);
    std::sort(out.begin(), out.end(), [](const MediaEntry& a, const MediaEntry& b) {
        if (a.mtime_sec != b.mtime_sec) return a.mtime_sec > b.mtime_sec;
        return a.name > b.name;
    });
    return out;
}

StorageStats PathResolver::compute_storage_stats() const {
    StorageStats s;
#ifdef AVOCADO_TARGET_ESP32S31
    uint64_t total_b = 0;
    uint64_t free_b = 0;
    if (esp_vfs_fat_info(sd_root_.c_str(), &total_b, &free_b) == ESP_OK && total_b > 0) {
        s.total_bytes = total_b;
        s.free_bytes = free_b;
        s.used_bytes = (total_b >= free_b) ? (total_b - free_b) : 0;
    }
#else
    std::error_code ec;
    auto sp = fs::space(sd_root_, ec);
    if (!ec) {
        s.total_bytes = sp.capacity;
        s.free_bytes = sp.available;
        s.used_bytes = (sp.capacity >= sp.free) ? (sp.capacity - sp.free) : 0;
    }
#endif

    auto sum_recursive = [](const fs::path& root, bool (*pred)(const std::string&), FolderUsage& dst) {
        std::error_code lec;
        if (!fs::exists(root, lec) || !fs::is_directory(root, lec)) return;
        auto it = fs::recursive_directory_iterator(
            root, fs::directory_options::skip_permission_denied, lec);
        for (; !lec && it != fs::recursive_directory_iterator(); it.increment(lec)) {
            const auto name = it->path().filename().string();
            struct stat st{};
            if (::stat(it->path().c_str(), &st) != 0) continue;
            const bool is_dir = S_ISDIR(st.st_mode);
            if (name.empty() || name[0] == '.') {
                if (is_dir) it.disable_recursion_pending();
                continue;
            }
            if (is_dir) continue;
            uint64_t sz = (st.st_size > 0) ? static_cast<uint64_t>(st.st_size) : 0ull;
            if (!pred || pred(lower_ext(it->path()))) {
                ++dst.count;
            }
            dst.bytes += sz;
        }
    };

    sum_recursive(books_dir(), is_book_ext, s.books);
    sum_recursive(legacy_books_dir(), is_book_ext, s.books);
    sum_recursive(fonts_dir(), is_font_ext, s.fonts);
    sum_recursive(legacy_fonts_dir(), is_font_ext, s.fonts);

    auto is_ifo = [](const std::string& ext) { return ext == ".ifo"; };
    sum_recursive(dict_dir(), is_ifo, s.dictionaries);

    sum_recursive(music_dir(), is_audio_ext, s.music);
    sum_recursive(audiobooks_dir(), is_audio_ext, s.music);

    auto is_wav = [](const std::string& ext) { return ext == ".wav"; };
    sum_recursive(recordings_dir(), is_wav, s.recordings);

    auto is_img = [](const std::string& ext) {
        return ext == ".png" || ext == ".jpg" || ext == ".jpeg";
    };
    sum_recursive(wallpapers_dir(), is_img, s.wallpapers);

    auto is_athm = [](const std::string& ext) { return ext == ".athm"; };
    sum_recursive(cache_dir(), is_athm, s.cache);

    return s;
}

uint64_t PathResolver::clear_thumbnail_cache() const {
    uint64_t freed = 0;
    std::error_code ec;
    fs::path dir = cache_dir();
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return 0;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        std::error_code item_ec;
        if (!entry.is_regular_file(item_ec) || item_ec) continue;
        const std::string ext = lower_ext(entry.path());
        if (ext != ".athm" && ext != ".nocov") continue;
        uint64_t sz = entry.file_size(item_ec);
        if (!item_ec && fs::remove(entry.path(), item_ec) && !item_ec) freed += sz;
    }
    return freed;
}

bool atomic_replace_file(const std::string& tmp_path, const std::string& dst_path) {
    std::error_code ec;
    const std::string bak_path = dst_path + ".bak";
    if (tmp_path == bak_path) {
        fs::remove(dst_path, ec);
        ec.clear();
        fs::rename(tmp_path, dst_path, ec);
        return !ec;
    }
#ifdef AVOCADO_TARGET_ESP32S31
    // FatFS rename fails when destination exists; move existing file to .bak first so
    // power loss or a rename failure never destroys the previous good copy.
    bool had_bak = false;
    if (fs::exists(dst_path, ec)) {
        ec.clear();
        fs::remove(bak_path, ec);
        ec.clear();
        fs::rename(dst_path, bak_path, ec);
        had_bak = !ec;
        ec.clear();
    }
    fs::rename(tmp_path, dst_path, ec);
    if (!ec) {
        if (had_bak) {
            std::error_code bec;
            fs::remove(bak_path, bec);
        }
        return true;
    }
    if (had_bak) {
        std::error_code rec;
        fs::rename(bak_path, dst_path, rec);
    }
    return false;
#else
    fs::rename(tmp_path, dst_path, ec);
    if (!ec) return true;
    ec.clear();
    fs::remove(bak_path, ec);
    ec.clear();
    bool had_bak = false;
    if (fs::exists(dst_path, ec)) {
        ec.clear();
        fs::rename(dst_path, bak_path, ec);
        had_bak = !ec;
        ec.clear();
    }
    fs::rename(tmp_path, dst_path, ec);
    if (!ec) {
        if (had_bak) {
            std::error_code bec;
            fs::remove(bak_path, bec);
        }
        return true;
    }
    if (had_bak) {
        std::error_code rec;
        fs::rename(bak_path, dst_path, rec);
    }
    return false;
#endif
}

bool file_sig_stat(const std::string& path, uint64_t& out_size, int64_t& out_mtime) {
    out_size = 0;
    out_mtime = 0;
    struct stat st{};
    if (path.empty() || ::stat(path.c_str(), &st) != 0) return false;
    out_size = (st.st_size > 0) ? static_cast<uint64_t>(st.st_size) : 0ull;
    out_mtime = (st.st_mtime > 0) ? static_cast<int64_t>(st.st_mtime) : 0ll;
    return true;
}

bool atomic_write_with(const std::string& dst_path, const std::function<bool(std::FILE*)>& writer) {
    if (dst_path.empty() || !writer) return false;
    std::error_code ec;
    fs::create_directories(fs::path(dst_path).parent_path(), ec);
    const std::string tmp = dst_path + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    const bool body_ok = writer(f);
    bool io_ok = body_ok && !std::ferror(f) && (std::fflush(f) == 0);
    if (io_ok) {
        const int fd = fileno(f);
        if (fd >= 0) ::fsync(fd);
    }
    const bool closed_ok = (std::fclose(f) == 0);
    if (!io_ok || !closed_ok || !atomic_replace_file(tmp, dst_path)) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

bool atomic_write_str(const std::string& dst_path, std::string_view data) {
    return atomic_write_with(dst_path, [&](std::FILE* f) {
        return data.empty() || std::fwrite(data.data(), 1, data.size(), f) == data.size();
    });
}

bool read_file_with_recovery(const std::string& dst_path, std::string& out, size_t max_bytes) {
    out.clear();
    if (dst_path.empty()) return false;
    if (read_file_str(dst_path, out, max_bytes) && !out.empty()) return true;
    const std::string bak = dst_path + ".bak";
    if (read_file_str(bak, out, max_bytes) && !out.empty()) {
        (void)atomic_replace_file(bak, dst_path);
        return true;
    }
    const std::string tmp = dst_path + ".tmp";
    if (read_file_str(tmp, out, max_bytes) && !out.empty()) {
        (void)atomic_replace_file(tmp, dst_path);
        return true;
    }
    out.clear();
    return false;
}

}  // namespace avocado

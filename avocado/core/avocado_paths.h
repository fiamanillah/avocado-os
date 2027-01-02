#pragma once

#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace avocado {

struct MediaEntry {
    std::string name;
    std::string full_path;
    std::string rel_path;
    bool is_dir = false;
    uint64_t size_bytes = 0;
    uint64_t mtime_sec = 0;
};

struct FolderUsage {
    size_t count = 0;
    uint64_t bytes = 0;
};

struct StorageStats {
    uint64_t total_bytes = 0;
    uint64_t free_bytes = 0;
    uint64_t used_bytes = 0;
    FolderUsage books{};
    FolderUsage fonts{};
    FolderUsage dictionaries{};
    FolderUsage music{};
    FolderUsage recordings{};
    FolderUsage wallpapers{};
    FolderUsage cache{};
};

// DuoReader + CloudZao/Monoleaf compatible microSD path resolver.
class PathResolver {
public:
    explicit PathResolver(std::string sd_root);

    std::string sd_root() const { return sd_root_; }

    // Primary directories (DuoReader root style)
    std::string books_dir() const;
    std::string audiobooks_dir() const;
    std::string music_dir() const;
    std::string fonts_dir() const;
    std::string dict_dir() const;
    std::string wallpapers_dir() const;
    std::string recordings_dir() const;
    std::string apps_dir() const;
    std::string cache_dir() const;
    std::string settings_dir() const;

    // Legacy CloudZao/Monoleaf fallback directories
    std::string legacy_books_dir() const;
    std::string legacy_fonts_dir() const;

    // Create standard directory tree if missing
    void ensure_directories() const;

    // Scan books across both DuoReader /books/ and legacy /metalio/e-ink/books/
    std::vector<MediaEntry> list_books(const std::string& sub_dir = "") const;

    // Recursively scan all book files across /books/** and legacy /metalio/e-ink/books/**
    std::vector<MediaEntry> list_books_recursive() const;

    // Scan audiobooks across /audiobooks/ and /music/
    std::vector<MediaEntry> list_audiobooks() const;

    // Scan custom TTF/OTF fonts across /fonts/ and legacy /metalio/e-ink/fonts_ttf/
    std::vector<MediaEntry> list_fonts() const;

    // Scan offline StarDict .ifo dictionaries in /dict/
    std::vector<MediaEntry> list_dictionaries() const;

    // Scan wallpapers (.png/.jpg/.jpeg) in /wallpapers/
    std::vector<MediaEntry> list_wallpapers() const;

    // Scan voice recordings (.wav) in /recordings/ (newest first)
    std::vector<MediaEntry> list_recordings() const;

    // Compute SD space + categorized folder usage (call on screen entry, cache result)
    StorageStats compute_storage_stats() const;

    // Clear .athm thumbnail cache files and return freed bytes
    uint64_t clear_thumbnail_cache() const;

private:
    std::string sd_root_;
};

// Replace dst_path with tmp_path safely across POSIX (atomic rename) and ESP-IDF FatFS
// (where f_rename fails with EEXIST if dst_path already exists).
bool atomic_replace_file(const std::string& tmp_path, const std::string& dst_path);

// Read POSIX file size + mtime consistently across simulator and ESP-IDF FatFS.
bool file_sig_stat(const std::string& path, uint64_t& out_size, int64_t& out_mtime);

// Stage to dst_path + ".tmp", flush/fsync/verify, close, and atomically replace dst_path.
bool atomic_write_with(const std::string& dst_path, const std::function<bool(std::FILE*)>& writer);
bool atomic_write_str(const std::string& dst_path, std::string_view data);
// Read dst_path, recovering from leftover .tmp or .bak after a mid-swap crash.
bool read_file_with_recovery(const std::string& dst_path, std::string& out,
                             size_t max_bytes = 64u * 1024u * 1024u);

}  // namespace avocado

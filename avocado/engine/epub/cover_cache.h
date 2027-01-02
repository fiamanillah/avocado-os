#pragma once

#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "lvgl.h"

namespace avocado {

struct CachedCover {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;  // 16-level Bayer-dithered L8 grayscale
    lv_image_dsc_t dsc{};
};

// Bounded-LRU EPUB cover decoder & persistent .athm thumbnail cache.
// - Fast path: get_cached_only() checks RAM LRU + SD .athm (<0.3 ms, never decodes ZIP/JPEG).
// - Background/lazy path: warm_cover() decodes EPUB cover to disk .athm without bloating RAM.
// - Memory safety: every descriptor returned to UI is pinned until clear_pins() is called
//   after lv_obj_clean(root_), preventing dangling LVGL image pointers on eviction.
class CoverCache {
public:
    explicit CoverCache(std::string cache_dir, size_t max_mem_entries = 48);

    // Fast path ONLY: returns cached descriptor from RAM or SD .athm; nullptr on miss.
    // Pins the returned entry in RAM until clear_pins().
    // When preserve_aspect=true, scales inside (target_w x target_h) without cropping.
    const lv_image_dsc_t* get_cached_only(const std::string& book_path, int target_w, int target_h,
                                          bool preserve_aspect = false);

    // Decodes EPUB/MP3/image cover (if present) and writes .athm to SD disk cache.
    // Does not pin or hold decoded pixels in RAM; returns true if cover exists on disk after call.
    bool warm_cover(const std::string& book_path, int target_w, int target_h,
                    bool preserve_aspect = false);

    // Convenience: fast path + synchronous warm_cover fallback.
    const lv_image_dsc_t* get_cover(const std::string& book_path, int target_w, int target_h,
                                    bool preserve_aspect = false);

    // Returns true if book_path is already known to have no cover for current size/mtime.
    bool is_known_missing(const std::string& book_path) const;

    // Fast O(1) stat-only check: true if .athm thumbnail already exists on SD (no decode/RAM).
    bool has_disk_cache(const std::string& book_path, int target_w, int target_h,
                        bool preserve_aspect = false) const;

    // Fast O(1) signature registration from LibraryIndex / MediaEntry (skips redundant SD stat() calls).
    void register_signature(const std::string& book_path, uint64_t size_bytes, uint64_t mtime_sec);

    // Prune orphaned .athm / .nocov files whose hashed key is not in active_book_hashes.
    size_t prune_orphans(const std::unordered_set<std::string>& active_paths);

    // Release active screen pins (call immediately after lv_obj_clean(root_)) and enforce LRU cap.
    void clear_pins();

    // Invalidate cached entries for a specific book (e.g. after re-upload).
    void invalidate(const std::string& book_path);

    void clear_memory_cache();
    size_t cached_count() const;
    size_t pinned_count() const;
    size_t max_entries() const { return max_mem_entries_; }

    // Adjust Bayer/grayscale contrast curve for covers & wallpapers (0..10, 5=Normal).
    void set_contrast_level(uint8_t level_0_to_10);
    uint8_t contrast_level() const { return contrast_level_; }

    // Pure decoder helper (unit-testable on raw JPEG/PNG buffers).
    static bool decode_to_gray(const std::vector<uint8_t>& encoded,
                               std::vector<uint8_t>& out_gray, int& out_w, int& out_h,
                               int hint_w = 0, int hint_h = 0, bool* out_full_res = nullptr);

    // Bounded stream-skipping ID3v2 APIC/PIC artwork extractor for MP3 files (0 RAM for non-art frames).
    static bool extract_mp3_artwork(const std::string& mp3_path, std::vector<uint8_t>& out_img);

private:
    struct LruEntry {
        std::unique_ptr<CachedCover> cov;
        std::list<std::string>::iterator lru_it;
        bool is_large = false;
    };

    std::string cached_signature_locked(const std::string& book_path) const;
    static std::string file_signature(const std::string& book_path);
    std::string make_mem_key(const std::string& book_path, const std::string& sig, int w, int h,
                             bool preserve_aspect, uint8_t contrast_level) const;
    std::string disk_name(const std::string& book_path, const std::string& sig, int w, int h,
                          bool preserve_aspect, uint8_t contrast_level) const;
    std::string disk_path(const std::string& book_path, const std::string& sig, int w, int h,
                          bool preserve_aspect, uint8_t contrast_level) const;
    std::string nocov_name(const std::string& book_path, const std::string& sig) const;
    void ensure_disk_index_locked() const;
    void record_nocov_locked(const std::string& book_path, const std::string& sig);
    bool is_known_missing_locked(const std::string& book_path, const std::string& sig) const;
    bool load_disk(const std::string& path, CachedCover& out) const;
    bool save_disk(const std::string& path, const CachedCover& cov) const;
    void touch_lru_locked(const std::string& key);
    void evict_if_needed_locked();
    static bool decode_cover_pixels(const std::string& book_path, int target_w, int target_h,
                                    bool preserve_aspect, uint8_t contrast_level, CachedCover& out);

    static void scale_and_dither(const std::vector<uint8_t>& src, int sw, int sh,
                                 int dw, int dh, std::vector<uint8_t>& dst,
                                 uint8_t contrast_level = 5, bool preserve_aspect = false);

    mutable std::mutex mu_;
    std::string cache_dir_;
    size_t max_mem_entries_ = 18;
    uint8_t contrast_level_ = 5;
    std::list<std::string> lru_;
    std::unordered_map<std::string, LruEntry> mem_;
    std::unordered_set<std::string> pinned_;
    size_t large_unpinned_count_ = 0;
    std::unordered_set<std::string> no_cover_;  // keyed by book_path + "|" + sig
    mutable std::unordered_set<std::string> disk_files_;  // cached filenames in cache_dir_ (.athm / .nocov)
    mutable bool disk_indexed_ = false;
    struct FileSig {
        uint64_t size = 0;
        int64_t mtime = 0;
    };
    mutable std::unordered_map<std::string, FileSig> sig_cache_;
};

}  // namespace avocado

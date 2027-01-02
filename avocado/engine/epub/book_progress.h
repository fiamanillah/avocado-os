#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace avocado {

struct Bookmark {
    int chapter_idx = 0;
    int page_idx = 0;
    std::string excerpt;
};

struct Highlight {
    int chapter_idx = 0;
    int page_idx = 0;
    int line_idx = 0;
    std::string text;
    int start_word = -1;  // -1 = legacy full-line highlight; >= 0 = page-local word index range
    int end_word = -1;
    uint64_t created_ts = 0;
    std::string note;
    // Layout-independent chapter text anchor (survives font family/size/margin reflow!)
    int start_para = -1;
    int start_para_word = -1;
    int end_para = -1;
    int end_para_word = -1;
};

struct BookFormatOverride {
    bool enabled = false;
    std::string reading_font;
    uint8_t font_size = 28;
    uint8_t line_spacing_pct = 138;
    uint8_t letter_spacing_px = 0;
    uint8_t word_spacing = 1;
    uint8_t margin_px = 38;
    uint8_t margin_y_px = 22;
    uint8_t weight_boost = 2;
    uint8_t text_align = 1;
    bool first_line_indent = true;
    bool paragraph_spacing = false;
    uint8_t para_spacing_px = 12;
};

struct BookProgress {
    std::string book_path;
    std::string book_title;
    int chapter_idx = 0;
    int page_idx = 0;
    float chapter_frac = -1.0f;  // >= 0 when synced from another renderer; resolved on paginate
    uint8_t progress_pct = 0;
    bool finished = false;
    bool finish_prompted = false;
    uint32_t reading_seconds = 0;
    uint64_t updated_ts = 0;
    BookFormatOverride fmt{};
    std::vector<Bookmark> bookmarks;
    std::vector<Highlight> highlights;
};

struct GlobalHighlight {
    std::string book_path;
    std::string book_title;
    std::string pos_path;
    int chapter_idx = 0;
    int page_idx = 0;
    size_t highlight_idx = 0;
    uint64_t updated_ts = 0;
    uint64_t created_ts = 0;
    std::string text;
    std::string note;
    int start_para = -1;
    int start_para_word = -1;
    int end_para = -1;
    int end_para_word = -1;
};

struct ProgressSummaryInfo {
    std::string book_path;
    std::string book_title;
    uint8_t progress_pct = 0;
    uint32_t reading_seconds = 0;
    uint64_t updated_ts = 0;
    uint16_t bookmark_count = 0;
    uint16_t highlight_count = 0;
    bool finished = false;
};

struct BookPageEstimate {
    int current_page = 1;  // 1-based global page in book
    int total_pages = 1;   // estimated/exact total pages in book
    uint8_t percent = 0;   // 0..100 based on current_page / total_pages
};

// Estimate global page numbers and page-based progress percentage across uneven chapters.
BookPageEstimate estimate_book_page_progress(
    const std::vector<uint32_t>& chapter_bytes,
    const std::vector<int>& known_chapter_pages,
    int cur_chapter, int cur_page, int cur_chapter_pages);

// Map a 0..1 book reading fraction to a byte/page-weighted chapter index + intra-chapter fraction.
void map_percentage_to_chapter_page(
    const std::vector<uint32_t>& chapter_bytes, float frac,
    int& out_chapter, float& out_chapter_frac);

// Lightweight atomic per-book progress + bookmarks store under settings/books/.
class BookProgressStore {
public:
    explicit BookProgressStore(std::string settings_dir);

    bool load(const std::string& book_path, BookProgress& out) const;
    bool save(const std::string& book_path, const BookProgress& prog) const;
    // Fast cached summary for Home/Library sorting without re-opening every .pos file on SD.
    bool get_summary(const std::string& book_path, uint8_t& out_pct, uint64_t& out_ts,
                     uint16_t* out_bookmarks = nullptr, bool* out_started = nullptr,
                     bool* out_finished = nullptr, uint32_t* out_reading_seconds = nullptr,
                     uint16_t* out_highlights = nullptr,
                     int* out_chapter = nullptr, int* out_page = nullptr) const;
    void cache_summary(const std::string& book_path, uint8_t pct, uint64_t ts) const;
    // Scan settings/books/ once into RAM so Library open/paging does zero FatFS fopen() for unread books.
    void preload_dir() const;
    void invalidate_cache() const;

    // Aggregate all highlights across .pos files without opening any EPUB ZIPs.
    // fallback_by_hash maps 16-hex FNV-1a(filename) -> {full_path, title} for legacy .pos files.
    std::vector<GlobalHighlight> list_all_highlights(
        const std::unordered_map<std::string, std::pair<std::string, std::string>>& fallback_by_hash = {}) const;

    bool remove_highlight(const std::string& book_path, size_t highlight_idx, uint64_t now_ts = 0) const;
    bool remove_highlight_match(const std::string& book_path, size_t fallback_idx,
                                int chapter_idx, const std::string& text,
                                const std::string& direct_pos_path = "",
                                uint64_t now_ts = 0) const;
    bool remove_record(const std::string& book_path) const;
    bool remove_record_and_sdr(const std::string& book_path) const;
    bool rename_record(const std::string& old_path, const std::string& new_path) const;

    // Clippings export/import for KOReader & Kindle compatibility
    bool export_my_clippings(const std::string& out_path) const;
    bool sync_book_clippings_files(const std::string& sd_root, const std::string& book_path,
                                   const BookProgress& prog) const;
    static std::string koreader_sdr_metadata_path(const std::string& book_path);
    static bool export_koreader_sdr(const std::string& book_path, const BookProgress& prog);
    static bool import_koreader_sdr(const std::string& book_path, BookProgress& prog);

    static std::string hash_book_filename(const std::string& book_path);

    struct SummaryEntry {
        uint8_t pct = 0;
        uint64_t ts = 0;
        uint16_t bookmark_count = 0;
        uint32_t reading_seconds = 0;
        uint16_t highlight_count = 0;
        bool started = false;
        bool finished = false;
        bool exists = false;
        int chapter_idx = 0;
        int page_idx = 0;
        uint64_t hl_sig = 0;
    };
    std::unordered_map<std::string, SummaryEntry> cached_summaries() const {
        std::lock_guard<std::recursive_mutex> lk(mu_);
        return summary_cache_;
    }
    bool dir_preloaded() const {
        std::lock_guard<std::recursive_mutex> lk(mu_);
        return dir_preloaded_;
    }

private:
    std::string record_path(const std::string& book_path) const;
    bool save_to_path(const std::string& dst, const std::string& book_path,
                      const BookProgress& prog) const;
    std::string settings_dir_;
    mutable std::recursive_mutex mu_;
    mutable std::unordered_map<std::string, SummaryEntry> summary_cache_;
    mutable bool dir_preloaded_ = false;
};

}  // namespace avocado

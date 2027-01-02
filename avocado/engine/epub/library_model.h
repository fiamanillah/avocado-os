#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "avocado/core/avocado_paths.h"
#include "avocado/engine/epub/book_progress.h"
#include "avocado/engine/epub/epub_book.h"

namespace avocado {

enum class LibraryTab : uint8_t {
    Books = 0,
    Categories,
    Folders,
};

enum class LibraryStatusFilter : uint8_t {
    All = 0,
    Unread,
    Reading,
    Finished,
};

enum class LibraryFormatFilter : uint8_t {
    Any = 0,
    Epub,
    Txt,
};

enum class LibrarySort : uint8_t {
    Title = 0,
    Author,
    Recent,
    Progress,
    Size,
};

enum class LibraryItemKind : uint8_t {
    Book = 0,
    Folder,
    CategoryGroup,
};

enum class ReadingStatus : uint8_t {
    Unread = 0,
    Reading,
    Finished,
};

struct LibraryQuery {
    LibraryTab tab = LibraryTab::Books;
    LibraryStatusFilter status = LibraryStatusFilter::All;
    LibraryFormatFilter format = LibraryFormatFilter::Any;
    LibrarySort sort = LibrarySort::Recent;
    bool sort_asc = true;
    std::string active_category;  // Non-empty when drilled into a Category under Categories tab
    std::string active_subdir;    // Non-empty when drilled into a subfolder under Folders tab
    std::string search;           // Case-insensitive search query (Title / Author / Category / Folder)
    int page = 0;
    int page_size = 6;

    bool has_active_filter() const {
        return status != LibraryStatusFilter::All || format != LibraryFormatFilter::Any ||
               sort != LibrarySort::Recent || !sort_asc;
    }
};

struct LibraryItem {
    LibraryItemKind kind = LibraryItemKind::Book;
    MediaEntry entry;
    std::string title;
    std::string author;
    std::string title_lower;
    std::string author_lower;
    std::string meta_lower;
    std::string category;
    std::string series;
    float series_index = 0.0f;
    std::string genres;
    std::string ext_upper;
    std::string cover_book_path;  // For Book: entry.full_path; for CategoryGroup: first book path
    uint8_t progress = 0;
    uint16_t bookmark_count = 0;
    ReadingStatus status = ReadingStatus::Unread;
    uint64_t sort_timestamp = 0;  // last_read_ts or file mtime
    int child_count = 0;          // Book count inside Folder or CategoryGroup
    int reading_count = 0;        // Books currently in progress inside CategoryGroup
};

struct LibraryPageResult {
    std::vector<LibraryItem> items;
    int total_items = 0;
    int page = 0;
    int total_pages = 1;
    bool has_prev = false;
    bool has_next = false;
};

// Persistent TSV metadata index (metalio/e-ink/temp/books/library_index.tsv).
// Avoids re-opening EPUB ZIPs on every Library visit; only probes new/modified files.
class LibraryIndex {
public:
    explicit LibraryIndex(std::string index_file_path);

    // Load index from disk (fast, idempotent).
    void load();

    // Persist index atomically if modified since last save.
    bool save();

    // Get metadata for a book; uses cached entry if (size, mtime) match, else probes EPUB/TXT (if allow_probe).
    BookMeta get_or_probe(const std::string& full_path, uint64_t size_bytes, uint64_t mtime_sec,
                          bool allow_probe = true);
    bool has_cached(const std::string& full_path, uint64_t size_bytes, uint64_t mtime_sec) const;
    void put_probed(const std::string& full_path, uint64_t size_bytes, uint64_t mtime_sec,
                    const BookMeta& meta);

    // Force-refresh a single file (e.g. immediately after Wi-Fi/GDrive transfer).
    BookMeta refresh_file(const std::string& full_path);

    // Remove a single book entry (e.g. after delete or rename) and persist.
    void remove_entry(const std::string& full_path);

    // Incrementally index all books (extracts title + author for new/modified files, 0 probes for unchanged).
    int sync(const PathResolver& paths);
    // Same as sync(), reusing an already-scanned book list (zero duplicate SD walk).
    int sync_from(const std::vector<MediaEntry>& live_books);

    // Remove entries not present in the given live set.
    void prune_missing(const std::vector<MediaEntry>& live_books);

    struct CachedRow {
        uint64_t size_bytes = 0;
        uint64_t mtime_sec = 0;
        std::string title;
        std::string author;
        std::string series;
        float series_index = 0.0f;
        std::string genres;
        uint32_t total_pages = 0;
        uint32_t chapter_count = 0;
    };

    void update_page_info(const std::string& full_path, uint32_t total_pages, uint32_t chapter_count);
    std::string find_next_in_series(const std::string& cur_path) const;

    size_t size() const { return entries_.size(); }
    const std::unordered_map<std::string, CachedRow>& entries() const { return entries_; }
    int last_probe_count() const { return probe_count_; }
    void reset_probe_count() { probe_count_ = 0; }

private:
    std::string index_path_;
    std::unordered_map<std::string, CachedRow> entries_;
    bool loaded_ = false;
    bool dirty_ = false;
    int probe_count_ = 0;
};

// Centralized category & series manifest (metalio/e-ink/settings/categories.tsv),
// shared cleanly between the E-Ink Library and the Android Companion App over Wi-Fi or USB OTG.
class CategoryStore {
public:
    struct Entry {
        std::string rel_path;
        std::string category;
        std::string series;
        float series_index = 0.0f;
        std::string genres;
    };

    explicit CategoryStore(std::string settings_dir);

    void load(bool force = false);
    bool save();
    std::string file_path() const { return file_path_; }

    void set_entry(const Entry& e);
    bool remove_entry(const std::string& rel_path);
    void clear_and_replace(std::vector<Entry> entries);

    // Resolve effective category: explicit categories.tsv -> series -> first genre -> subfolder -> "Uncategorized".
    std::string resolve_category(const std::string& rel_path, const std::string& series,
                                 const std::string& genres) const;
    const Entry* find(const std::string& rel_path) const;
    const std::unordered_map<std::string, Entry>& entries() const { return entries_; }

private:
    std::string file_path_;
    std::unordered_map<std::string, Entry> entries_;
    bool loaded_ = false;
    bool dirty_ = false;
};

// Pure query engine: builds filtered, sorted, grouped items and slices pages in O(1).
std::vector<LibraryItem> build_library_all(const PathResolver& paths,
                                           const BookProgressStore& progress_store,
                                           LibraryIndex& index,
                                           const LibraryQuery& query,
                                           const std::vector<MediaEntry>* pre_scanned_books = nullptr,
                                           const std::vector<MediaEntry>* pre_scanned_root_dirs = nullptr,
                                           const CategoryStore* categories = nullptr,
                                           bool allow_probe = true);

LibraryPageResult slice_library_page(const std::vector<LibraryItem>& all,
                                     int page, int page_size,
                                     std::vector<std::string>* out_next_page_covers = nullptr);

LibraryPageResult build_library_page(const PathResolver& paths,
                                     const BookProgressStore& progress_store,
                                     LibraryIndex& index,
                                     const LibraryQuery& query,
                                     const std::vector<MediaEntry>* pre_scanned_books = nullptr,
                                     std::vector<std::string>* out_next_page_covers = nullptr,
                                     const std::vector<MediaEntry>* pre_scanned_root_dirs = nullptr,
                                     const CategoryStore* categories = nullptr,
                                     bool allow_probe = true);

}  // namespace avocado

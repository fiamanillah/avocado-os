#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "avocado/engine/epub/epub_book.h"
#include "avocado/engine/epub/zip_reader.h"

namespace avocado {

struct EpubIndexData {
    uint64_t file_size = 0;
    int64_t mtime = 0;
    std::string opf_dir;
    std::string title;
    std::string author;
    std::string series;
    float series_index = 0.0f;
    std::string language;
    std::string cover_href;
    std::vector<std::string> spine_hrefs;
    std::vector<uint32_t> chapter_bytes;
    std::vector<TocItem> toc;
    std::vector<std::string> centered_classes;
    std::vector<std::string> right_classes;
    std::vector<std::pair<std::string, ZipEntry>> zip_entries;
};

struct PaginationIndexData {
    uint64_t file_size = 0;
    int64_t mtime = 0;
    uint64_t layout_sig = 0;
    uint32_t chapter_count = 0;
    uint32_t total_pages = 0;
    std::vector<uint16_t> chapter_pages;  // 0 = not yet paginated
};

std::string epub_index_path(const std::string& cache_dir, const std::string& book_path);
std::string pagination_index_path(const std::string& cache_dir, const std::string& book_path);

bool save_epub_index(const std::string& cache_dir, const std::string& book_path, const EpubIndexData& data);
bool load_epub_index(const std::string& cache_dir, const std::string& book_path,
                     uint64_t expected_size, int64_t expected_mtime, EpubIndexData& out);

bool save_pagination_index(const std::string& cache_dir, const std::string& book_path,
                           const PaginationIndexData& data);
bool load_pagination_index(const std::string& cache_dir, const std::string& book_path,
                           uint64_t expected_size, int64_t expected_mtime,
                           uint64_t expected_layout_sig, PaginationIndexData& out);
// Lightweight lookup ignoring layout_sig (for instant Book Detail page-count estimates).
bool peek_pagination_total_pages(const std::string& cache_dir, const std::string& book_path,
                                 uint64_t expected_size, int64_t expected_mtime,
                                 uint32_t& out_total_pages, bool& out_complete);

// Parses simple series patterns from a book title/filename (supports ASCII & Bengali digits).
bool parse_series_from_name(const std::string& name, std::string& out_series, float& out_index);

}  // namespace avocado

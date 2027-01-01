#pragma once

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

#include "avocado/engine/epub/zip_reader.h"

namespace avocado {

struct InlineLink {
    uint16_t start_word = 0;   // 0-based word index in Paragraph::text
    uint16_t end_word = 0;     // inclusive
    std::string target_href;   // normalized zip path ("" = same chapter)
    std::string fragment;      // '#id' without '#', empty if none
    bool is_footnote = false;
};

struct Paragraph {
    std::string text;
    bool is_heading = false;
    bool align_right = false;
    bool is_rtl = false;
    std::string image_href;  // Non-empty for embedded EPUB <img> / SVG <image>
    bool align_center = false;
    bool align_left_explicit = false;
    std::vector<std::string> anchor_ids = {};
    std::vector<InlineLink> links = {};
};

struct TocItem {
    std::string title;
    int chapter_idx = 0;
    std::string fragment;
};

struct BookSearchHit {
    int chapter_idx = 0;
    int para_idx = -1;
    std::string chapter_title;
    std::string snippet;
};

struct BookMeta {
    std::string path;
    std::string title;
    std::string author;
    std::string series;
    float series_index = 0.0f;
    std::string genres;
    std::string language;
    std::string publisher;
    std::string publish_year;
    std::string isbn;
    std::string description;
    std::string cover_href;
    bool is_epub = false;
};

// Unified lazy-loading EPUB 2/3 & TXT reader (inflates one chapter at a time).
class BookDocument {
public:
    bool open(const std::string& path, const std::string& cache_dir = "");
    void close();
    void suspend_for_sleep();
    bool resume_from_sleep();
    bool is_open() const { return open_; }
    bool is_suspended_for_sleep() const { return suspended_for_sleep_; }

    const BookMeta& meta() const { return meta_; }
    int chapter_count() const { return static_cast<int>(spine_hrefs_.size()); }
    const std::vector<uint32_t>& chapter_byte_sizes() const { return chapter_bytes_; }
    uint32_t chapter_byte_size(int chapter_idx) const {
        if (chapter_idx < 0 || chapter_idx >= static_cast<int>(chapter_bytes_.size())) return 0;
        return chapter_bytes_[static_cast<size_t>(chapter_idx)];
    }
    const std::vector<TocItem>& toc() const { return toc_; }

    bool load_chapter(int chapter_idx, std::vector<Paragraph>& out) const;
    int find_chapter_by_href(const std::string& resolved_href) const;
    bool resolve_footnote(int cur_chapter, const std::string& target_href,
                          const std::string& fragment, std::string& out_title,
                          std::string& out_body, int& out_chapter_idx, int& out_para_idx,
                          const std::vector<Paragraph>* cur_chapter_paras = nullptr) const;
    bool read_cover(std::vector<uint8_t>& out_bytes) const;
    bool read_resource(const std::string& zip_path, std::vector<uint8_t>& out_bytes) const;
    bool read_resource_prefix(const std::string& zip_path, std::vector<uint8_t>& out_bytes, size_t max_bytes) const;

    // Streaming in-book full-text search (loads 1 chapter at a time for minimal RAM).
    void search_text(const std::string& query, std::vector<BookSearchHit>& out, int max_hits = 40) const;

    // Lightweight metadata-only probe for Library grid/list
    static BookMeta probe_meta(const std::string& path);
    // Lightweight cover-only extractor (skips CSS, NCX/Nav TOC, and full spine indexing)
    static bool extract_cover_bytes(const std::string& path, std::vector<uint8_t>& out_bytes);

private:
    bool open_epub(const std::string& path, const std::string& cache_dir);
    bool open_txt(const std::string& path);
    void parse_toc(const std::string& ncx_href, const std::string& nav_href);

    bool open_ = false;
    bool suspended_for_sleep_ = false;
    BookMeta meta_;
    ZipReader zip_;
    std::string opf_dir_;
    std::vector<std::string> spine_hrefs_;
    std::vector<uint32_t> chapter_bytes_;
    std::vector<TocItem> toc_;
    std::vector<std::vector<Paragraph>> txt_chapters_;
    std::unordered_set<std::string> centered_classes_;
    std::unordered_set<std::string> right_classes_;
};

}  // namespace avocado

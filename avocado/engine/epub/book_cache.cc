#include "avocado/engine/epub/book_cache.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"

namespace fs = std::filesystem;

namespace avocado {

namespace {

constexpr char kEidxMagic[4] = {'A', 'E', 'I', 'X'};
constexpr char kPidxMagic[4] = {'A', 'P', 'I', 'X'};
constexpr uint16_t kCacheVer = 1;
constexpr uint32_t kMaxVecItems = 8192;
constexpr uint32_t kMaxStrBytes = 4096;

void write_u16(std::FILE* f, uint16_t v) { (void)std::fwrite(&v, 1, 2, f); }
void write_u32(std::FILE* f, uint32_t v) { (void)std::fwrite(&v, 1, 4, f); }
void write_u64(std::FILE* f, uint64_t v) { (void)std::fwrite(&v, 1, 8, f); }
void write_f32(std::FILE* f, float v) { (void)std::fwrite(&v, 1, 4, f); }

void write_str(std::FILE* f, const std::string& s) {
    uint32_t len = static_cast<uint32_t>(std::min<size_t>(s.size(), kMaxStrBytes));
    write_u32(f, len);
    if (len > 0) (void)std::fwrite(s.data(), 1, len, f);
}

bool read_u16(std::FILE* f, uint16_t& v) { return std::fread(&v, 1, 2, f) == 2; }
bool read_u32(std::FILE* f, uint32_t& v) { return std::fread(&v, 1, 4, f) == 4; }
bool read_u64(std::FILE* f, uint64_t& v) { return std::fread(&v, 1, 8, f) == 8; }
bool read_f32(std::FILE* f, float& v) { return std::fread(&v, 1, 4, f) == 4; }

bool read_str(std::FILE* f, std::string& s) {
    uint32_t len = 0;
    if (!read_u32(f, len) || len > kMaxStrBytes) return false;
    s.resize(len);
    if (len > 0 && std::fread(&s[0], 1, len, f) != len) return false;
    return true;
}

std::string cache_key_for_book(const std::string& book_path) {
    return fnv1a_64_hex(media_rel_key(book_path));
}

}  // namespace

std::string epub_index_path(const std::string& cache_dir, const std::string& book_path) {
    return cache_dir + "/" + cache_key_for_book(book_path) + ".eidx";
}

std::string pagination_index_path(const std::string& cache_dir, const std::string& book_path) {
    return cache_dir + "/" + cache_key_for_book(book_path) + ".pidx";
}

bool save_epub_index(const std::string& cache_dir, const std::string& book_path, const EpubIndexData& d) {
    if (cache_dir.empty() || book_path.empty()) return false;
    std::error_code ec;
    fs::create_directories(cache_dir, ec);
    const std::string dst = epub_index_path(cache_dir, book_path);
    const std::string tmp = dst + ".tmp";
    {
        std::FILE* f = std::fopen(tmp.c_str(), "wb");
        if (!f) return false;
        (void)std::fwrite(kEidxMagic, 1, 4, f);
        write_u16(f, kCacheVer);
        write_u16(f, 0);
        write_u64(f, d.file_size);
        write_u64(f, static_cast<uint64_t>(d.mtime));
        write_str(f, d.opf_dir);
        write_str(f, d.title);
        write_str(f, d.author);
        write_str(f, d.series);
        write_f32(f, d.series_index);
        write_str(f, d.language);
        write_str(f, d.cover_href);

        uint32_t sc = static_cast<uint32_t>(std::min<size_t>(d.spine_hrefs.size(), kMaxVecItems));
        write_u32(f, sc);
        for (uint32_t i = 0; i < sc; ++i) {
            write_str(f, d.spine_hrefs[i]);
            write_u32(f, i < d.chapter_bytes.size() ? d.chapter_bytes[i] : 0u);
        }

        uint32_t tc = static_cast<uint32_t>(std::min<size_t>(d.toc.size(), kMaxVecItems));
        write_u32(f, tc);
        for (uint32_t i = 0; i < tc; ++i) {
            write_str(f, d.toc[i].title);
            write_u32(f, static_cast<uint32_t>(std::max(0, d.toc[i].chapter_idx)));
        }

        uint32_t cc = static_cast<uint32_t>(std::min<size_t>(d.centered_classes.size(), kMaxVecItems));
        write_u32(f, cc);
        for (uint32_t i = 0; i < cc; ++i) write_str(f, d.centered_classes[i]);

        uint32_t rc = static_cast<uint32_t>(std::min<size_t>(d.right_classes.size(), kMaxVecItems));
        write_u32(f, rc);
        for (uint32_t i = 0; i < rc; ++i) write_str(f, d.right_classes[i]);

        uint32_t zc = static_cast<uint32_t>(std::min<size_t>(d.zip_entries.size(), kMaxVecItems));
        write_u32(f, zc);
        for (uint32_t i = 0; i < zc; ++i) {
            write_str(f, d.zip_entries[i].first);
            write_u16(f, d.zip_entries[i].second.method);
            write_u16(f, 0);
            write_u32(f, d.zip_entries[i].second.comp_size);
            write_u32(f, d.zip_entries[i].second.uncomp_size);
            write_u32(f, d.zip_entries[i].second.local_hdr_offset);
        }
        const bool ok = !std::ferror(f) && (std::fflush(f) == 0);
        const bool closed = (std::fclose(f) == 0);
        if (!ok || !closed) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    if (!atomic_replace_file(tmp, dst)) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

bool load_epub_index(const std::string& cache_dir, const std::string& book_path,
                     uint64_t expected_size, int64_t expected_mtime, EpubIndexData& out) {
    out = {};
    struct FileCloser { std::FILE* fp; ~FileCloser() { if (fp) std::fclose(fp); } } fc{
        std::fopen(epub_index_path(cache_dir, book_path).c_str(), "rb")};
    std::FILE* f = fc.fp;
    if (!f) return false;
    char magic[4] = {};
    uint16_t ver = 0, pad = 0;
    uint64_t mtime_u = 0;
    if (std::fread(magic, 1, 4, f) != 4 || std::memcmp(magic, kEidxMagic, 4) != 0) return false;
    if (!read_u16(f, ver) || !read_u16(f, pad) || ver != kCacheVer) return false;
    if (!read_u64(f, out.file_size) || !read_u64(f, mtime_u)) return false;
    out.mtime = static_cast<int64_t>(mtime_u);
    if (out.file_size != expected_size || out.mtime != expected_mtime) return false;

    if (!read_str(f, out.opf_dir) || !read_str(f, out.title) || !read_str(f, out.author) ||
        !read_str(f, out.series) || !read_f32(f, out.series_index) ||
        !read_str(f, out.language) || !read_str(f, out.cover_href)) {
        return false;
    }

    uint32_t sc = 0;
    if (!read_u32(f, sc) || sc == 0 || sc > kMaxVecItems) return false;
    out.spine_hrefs.resize(sc);
    out.chapter_bytes.resize(sc);
    for (uint32_t i = 0; i < sc; ++i) {
        if (!read_str(f, out.spine_hrefs[i]) || !read_u32(f, out.chapter_bytes[i])) return false;
    }

    uint32_t tc = 0;
    if (!read_u32(f, tc) || tc > kMaxVecItems) return false;
    out.toc.resize(tc);
    for (uint32_t i = 0; i < tc; ++i) {
        uint32_t ch = 0;
        if (!read_str(f, out.toc[i].title) || !read_u32(f, ch)) return false;
        out.toc[i].chapter_idx = static_cast<int>(ch);
    }

    uint32_t cc = 0;
    if (!read_u32(f, cc) || cc > kMaxVecItems) return false;
    out.centered_classes.resize(cc);
    for (uint32_t i = 0; i < cc; ++i) {
        if (!read_str(f, out.centered_classes[i])) return false;
    }

    uint32_t rc = 0;
    if (!read_u32(f, rc) || rc > kMaxVecItems) return false;
    out.right_classes.resize(rc);
    for (uint32_t i = 0; i < rc; ++i) {
        if (!read_str(f, out.right_classes[i])) return false;
    }

    uint32_t zc = 0;
    if (!read_u32(f, zc) || zc == 0 || zc > kMaxVecItems) return false;
    out.zip_entries.resize(zc);
    for (uint32_t i = 0; i < zc; ++i) {
        uint16_t zpad = 0;
        if (!read_str(f, out.zip_entries[i].first) ||
            !read_u16(f, out.zip_entries[i].second.method) ||
            !read_u16(f, zpad) ||
            !read_u32(f, out.zip_entries[i].second.comp_size) ||
            !read_u32(f, out.zip_entries[i].second.uncomp_size) ||
            !read_u32(f, out.zip_entries[i].second.local_hdr_offset)) {
            return false;
        }
    }
    return true;
}

bool save_pagination_index(const std::string& cache_dir, const std::string& book_path,
                           const PaginationIndexData& d) {
    if (cache_dir.empty() || book_path.empty() || d.chapter_pages.empty()) return false;
    std::error_code ec;
    fs::create_directories(cache_dir, ec);
    const std::string dst = pagination_index_path(cache_dir, book_path);
    const std::string tmp = dst + ".tmp";
    {
        std::FILE* f = std::fopen(tmp.c_str(), "wb");
        if (!f) return false;
        (void)std::fwrite(kPidxMagic, 1, 4, f);
        write_u16(f, kCacheVer);
        write_u16(f, 0);
        write_u64(f, d.file_size);
        write_u64(f, static_cast<uint64_t>(d.mtime));
        write_u64(f, d.layout_sig);
        uint32_t cc = static_cast<uint32_t>(std::min<size_t>(d.chapter_pages.size(), kMaxVecItems));
        write_u32(f, cc);
        write_u32(f, d.total_pages);
        for (uint32_t i = 0; i < cc; ++i) write_u16(f, d.chapter_pages[i]);
        const bool ok = !std::ferror(f) && (std::fflush(f) == 0);
        const bool closed = (std::fclose(f) == 0);
        if (!ok || !closed) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    if (!atomic_replace_file(tmp, dst)) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

bool load_pagination_index(const std::string& cache_dir, const std::string& book_path,
                           uint64_t expected_size, int64_t expected_mtime,
                           uint64_t expected_layout_sig, PaginationIndexData& out) {
    out = {};
    struct FileCloser { std::FILE* fp; ~FileCloser() { if (fp) std::fclose(fp); } } fc{
        std::fopen(pagination_index_path(cache_dir, book_path).c_str(), "rb")};
    std::FILE* f = fc.fp;
    if (!f) return false;
    char magic[4] = {};
    uint16_t ver = 0, pad = 0;
    uint64_t mtime_u = 0;
    if (std::fread(magic, 1, 4, f) != 4 || std::memcmp(magic, kPidxMagic, 4) != 0) return false;
    if (!read_u16(f, ver) || !read_u16(f, pad) || ver != kCacheVer) return false;
    if (!read_u64(f, out.file_size) || !read_u64(f, mtime_u) || !read_u64(f, out.layout_sig)) return false;
    out.mtime = static_cast<int64_t>(mtime_u);
    if (out.file_size != expected_size || out.mtime != expected_mtime) return false;
    if (expected_layout_sig != 0 && out.layout_sig != expected_layout_sig) return false;
    if (!read_u32(f, out.chapter_count) || out.chapter_count == 0 || out.chapter_count > kMaxVecItems) return false;
    if (!read_u32(f, out.total_pages)) return false;
    out.chapter_pages.resize(out.chapter_count);
    for (uint32_t i = 0; i < out.chapter_count; ++i) {
        if (!read_u16(f, out.chapter_pages[i])) return false;
    }
    return true;
}

bool peek_pagination_total_pages(const std::string& cache_dir, const std::string& book_path,
                                 uint64_t expected_size, int64_t expected_mtime,
                                 uint32_t& out_total_pages, bool& out_complete) {
    out_total_pages = 0;
    out_complete = false;
    PaginationIndexData d;
    if (!load_pagination_index(cache_dir, book_path, expected_size, expected_mtime, 0, d)) return false;
    if (d.total_pages == 0) return false;
    out_total_pages = d.total_pages;
    out_complete = true;
    for (uint16_t p : d.chapter_pages) {
        if (p == 0) {
            out_complete = false;
            break;
        }
    }
    return true;
}

static std::string normalize_bengali_digits(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        // UTF-8 for Bengali digits U+09E6..U+09EF is E0 A7 A6..AF
        if (i + 2 < s.size() && static_cast<uint8_t>(s[i]) == 0xE0 &&
            static_cast<uint8_t>(s[i + 1]) == 0xA7 &&
            static_cast<uint8_t>(s[i + 2]) >= 0xA6 && static_cast<uint8_t>(s[i + 2]) <= 0xAF) {
            out.push_back(static_cast<char>('0' + (static_cast<uint8_t>(s[i + 2]) - 0xA6)));
            i += 3;
        } else {
            out.push_back(s[i++]);
        }
    }
    return out;
}

bool parse_series_from_name(const std::string& name, std::string& out_series, float& out_index) {
    out_series.clear();
    out_index = 0.0f;
    std::string norm = normalize_bengali_digits(fs::path(name).stem().string());
    while (!norm.empty() && std::isspace(static_cast<unsigned char>(norm.back()))) norm.pop_back();
    while (!norm.empty() && std::isspace(static_cast<unsigned char>(norm.front()))) norm.erase(norm.begin());
    if (norm.empty()) return false;

    // Pattern 1: "Title Book 2" / "Title Vol 2" / "Title Part 2" / "Title #2"
    std::string low = lower_ascii(norm);
    for (const char* kw : {" book ", " vol ", " vol. ", " volume ", " part ", " #"}) {
        size_t pos = low.rfind(kw);
        if (pos != std::string::npos && pos > 1) {
            size_t num_pos = pos + std::strlen(kw);
            char* end = nullptr;
            float val = std::strtof(norm.c_str() + num_pos, &end);
            if (end != norm.c_str() + num_pos && val > 0.0f && val < 999.0f) {
                out_series = norm.substr(0, pos);
                while (!out_series.empty() && (out_series.back() == ' ' || out_series.back() == '-' || out_series.back() == ':')) {
                    out_series.pop_back();
                }
                out_index = val;
                return !out_series.empty();
            }
        }
    }

    // Pattern 2: Trailing number after space (e.g. "Paradoxical Sajid 2" / "প্যারাডক্সিক্যাল সাজিদ ২")
    size_t sp = norm.rfind(' ');
    if (sp != std::string::npos && sp + 1 < norm.size()) {
        std::string tail = norm.substr(sp + 1);
        bool all_digit = !tail.empty() && tail.size() <= 3;
        for (char c : tail) {
            if (!std::isdigit(static_cast<unsigned char>(c))) { all_digit = false; break; }
        }
        if (all_digit) {
            int val = std::atoi(tail.c_str());
            if (val >= 1 && val <= 99) {
                out_series = norm.substr(0, sp);
                while (!out_series.empty() && (out_series.back() == ' ' || out_series.back() == '-' || out_series.back() == ':')) {
                    out_series.pop_back();
                }
                out_index = static_cast<float>(val);
                return !out_series.empty();
            }
        }
    }
    return false;
}

}  // namespace avocado

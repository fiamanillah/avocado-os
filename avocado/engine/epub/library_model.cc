#include "avocado/engine/epub/library_model.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <unordered_set>

namespace fs = std::filesystem;

namespace avocado {

namespace {

std::string sanitize_tsv(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\t' || c == '\r' || c == '\n') out.push_back(' ');
        else out.push_back(c);
    }
    return out;
}

bool ci_less(const std::string& a, const std::string& b) {
    size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        int ca = std::tolower(static_cast<unsigned char>(a[i]));
        int cb = std::tolower(static_cast<unsigned char>(b[i]));
        if (ca != cb) return ca < cb;
    }
    return a.size() < b.size();
}

std::string ascii_lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool ci_contains_lower(const std::string& haystack, const std::string& needle_lower) {
    if (needle_lower.empty()) return true;
    if (needle_lower.size() > haystack.size()) return false;
    for (size_t i = 0; i + needle_lower.size() <= haystack.size(); ++i) {
        size_t j = 0;
        for (; j < needle_lower.size(); ++j) {
            if (static_cast<char>(std::tolower(static_cast<unsigned char>(haystack[i + j]))) != needle_lower[j]) {
                break;
            }
        }
        if (j == needle_lower.size()) return true;
    }
    return false;
}

std::string upper_ext_no_dot(const std::string& name) {
    std::string ext = fs::path(name).extension().string();
    if (!ext.empty() && ext[0] == '.') ext.erase(0, 1);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return ext;
}

bool matches_filters(const LibraryItem& it, const LibraryQuery& q, const std::string& search_lower) {
    if (it.kind != LibraryItemKind::Book) {
        if (!search_lower.empty()) {
            const bool hit = !it.title_lower.empty()
                                 ? (it.title_lower.find(search_lower) != std::string::npos)
                                 : ci_contains_lower(it.title, search_lower);
            if (!hit) return false;
        }
        return true;
    }
    if (q.status == LibraryStatusFilter::Unread && it.status != ReadingStatus::Unread) return false;
    if (q.status == LibraryStatusFilter::Reading && it.status != ReadingStatus::Reading) return false;
    if (q.status == LibraryStatusFilter::Finished && it.status != ReadingStatus::Finished) return false;
    if (q.format == LibraryFormatFilter::Epub && it.ext_upper != "EPUB") return false;
    if (q.format == LibraryFormatFilter::Txt && it.ext_upper != "TXT") return false;
    if (!search_lower.empty()) {
        const bool title_hit = !it.title_lower.empty()
                                   ? (it.title_lower.find(search_lower) != std::string::npos)
                                   : ci_contains_lower(it.title, search_lower);
        const bool author_hit = !it.author_lower.empty()
                                    ? (it.author_lower.find(search_lower) != std::string::npos)
                                    : ci_contains_lower(it.author, search_lower);
        const bool meta_hit = !it.meta_lower.empty()
                                  ? (it.meta_lower.find(search_lower) != std::string::npos)
                                  : (ci_contains_lower(it.category, search_lower) ||
                                     ci_contains_lower(it.series, search_lower) ||
                                     ci_contains_lower(it.genres, search_lower) ||
                                     ci_contains_lower(it.entry.rel_path, search_lower));
        if (!title_hit && !author_hit && !meta_hit) {
            return false;
        }
    }
    return true;
}

LibraryItem make_book_item(const MediaEntry& e, const BookProgressStore& progress_store,
                           LibraryIndex& index, const CategoryStore* categories, bool allow_probe) {
    LibraryItem it;
    it.kind = LibraryItemKind::Book;
    it.entry = e;
    BookMeta meta = index.get_or_probe(e.full_path, e.size_bytes, e.mtime_sec, allow_probe);
    it.title = meta.title;
    it.author = meta.author.empty() ? "Unknown Author" : meta.author;
    it.title_lower = ascii_lower(it.title);
    it.author_lower = ascii_lower(it.author);
    it.series = meta.series;
    it.series_index = meta.series_index;
    it.genres = meta.genres;
    if (categories) {
        if (const auto* ce = categories->find(e.rel_path)) {
            if (!ce->series.empty()) it.series = ce->series;
            if (ce->series_index > 0.0f) it.series_index = ce->series_index;
            if (!ce->genres.empty()) it.genres = ce->genres;
        }
        it.category = categories->resolve_category(e.rel_path, it.series, it.genres);
    } else {
        static const CategoryStore kEmptyCats("");
        it.category = kEmptyCats.resolve_category(e.rel_path, it.series, it.genres);
    }
    it.ext_upper = upper_ext_no_dot(e.name);
    it.meta_lower = ascii_lower(it.category + "\n" + it.series + "\n" + it.genres + "\n" + e.rel_path);
    it.cover_book_path = e.full_path;

    uint8_t pct = 0;
    uint64_t ts = 0;
    uint16_t bmk = 0;
    bool started = false;
    bool finished = false;
    bool has_prog = progress_store.get_summary(e.full_path, pct, ts, &bmk, &started, &finished);
    if (has_prog) {
        it.progress = pct;
        it.bookmark_count = bmk;
    }
    if (!has_prog) it.status = ReadingStatus::Unread;
    else if (finished || pct >= 100) it.status = ReadingStatus::Finished;
    else if (started || pct > 0) it.status = ReadingStatus::Reading;
    else it.status = ReadingStatus::Unread;
    it.sort_timestamp = std::max<uint64_t>(has_prog ? ts : 0ull, e.mtime_sec);
    return it;
}

void sort_items(std::vector<LibraryItem>& items, const LibraryQuery& q) {
    std::sort(items.begin(), items.end(), [&](const LibraryItem& a, const LibraryItem& b) {
        // Folders always stay above files
        bool a_dir = (a.kind == LibraryItemKind::Folder);
        bool b_dir = (b.kind == LibraryItemKind::Folder);
        if (a_dir != b_dir) return a_dir > b_dir;

        int cmp = 0;
        switch (q.sort) {
            case LibrarySort::Title:
                if (a.title_lower != b.title_lower) cmp = (a.title_lower < b.title_lower) ? -1 : 1;
                break;
            case LibrarySort::Author:
                if (a.author_lower != b.author_lower) cmp = (a.author_lower < b.author_lower) ? -1 : 1;
                else if (a.title_lower != b.title_lower) cmp = (a.title_lower < b.title_lower) ? -1 : 1;
                break;
            case LibrarySort::Recent:
                if (a.sort_timestamp != b.sort_timestamp) {
                    cmp = (a.sort_timestamp < b.sort_timestamp) ? 1 : -1;  // newest first when asc
                } else {
                    auto status_rank = [](ReadingStatus s) {
                        if (s == ReadingStatus::Reading) return 0;
                        if (s == ReadingStatus::Unread) return 1;
                        return 2;
                    };
                    int ra = status_rank(a.status);
                    int rb = status_rank(b.status);
                    if (ra != rb) cmp = (ra < rb) ? -1 : 1;
                }
                break;
            case LibrarySort::Progress:
                if (a.progress != b.progress) {
                    cmp = (a.progress < b.progress) ? 1 : -1;  // highest progress first when asc
                }
                break;
            case LibrarySort::Size:
                if (a.entry.size_bytes != b.entry.size_bytes) {
                    cmp = (a.entry.size_bytes < b.entry.size_bytes) ? 1 : -1;  // largest first when asc
                }
                break;
        }
        if (cmp == 0) {
            if (!a.title_lower.empty() && !b.title_lower.empty()) {
                if (a.title_lower != b.title_lower) cmp = (a.title_lower < b.title_lower) ? -1 : 1;
            } else if (ci_less(a.title, b.title)) cmp = -1;
            else if (ci_less(b.title, a.title)) cmp = 1;
        }
        return q.sort_asc ? (cmp < 0) : (cmp > 0);
    });
}

}  // namespace

LibraryIndex::LibraryIndex(std::string index_file_path)
    : index_path_(std::move(index_file_path)) {}

void LibraryIndex::load() {
    if (loaded_) return;
    loaded_ = true;
    entries_.clear();

    std::string raw;
    if (!read_file_str(index_path_, raw)) return;

    for_each_line(raw, [&](const std::string& line) {
        if (line.empty() || line[0] == '#') return;
        std::string_view sv(line);
        std::string_view f[10]{};
        size_t n_cols = 0;
        size_t start = 0;
        while (n_cols < 10) {
            size_t tab = sv.find('\t', start);
            if (tab == std::string_view::npos) {
                f[n_cols++] = sv.substr(start);
                break;
            }
            f[n_cols++] = sv.substr(start, tab - start);
            start = tab + 1;
        }
        if (n_cols < 5 || f[1].empty() || f[2].empty() || f[1][0] == '-' || f[2][0] == '-') return;
        auto parse_u64 = [](std::string_view s, uint64_t& out) -> bool {
            if (s.empty()) return false;
            uint64_t v = 0;
            for (unsigned char c : s) {
                if (c < '0' || c > '9') return false;
                if (v > (UINT64_MAX - (c - '0')) / 10ull) return false;
                v = v * 10ull + static_cast<uint64_t>(c - '0');
            }
            out = v;
            return true;
        };
        CachedRow row;
        if (!parse_u64(f[1], row.size_bytes) || !parse_u64(f[2], row.mtime_sec)) return;
        row.title.assign(f[3].data(), f[3].size());
        row.author.assign(f[4].data(), f[4].size());
        if (n_cols >= 6) row.series.assign(f[5].data(), f[5].size());
        if (n_cols >= 7 && !f[6].empty()) {
            char fbuf[32];
            size_t fn = std::min(f[6].size(), sizeof(fbuf) - 1);
            std::memcpy(fbuf, f[6].data(), fn);
            fbuf[fn] = '\0';
            row.series_index = std::strtof(fbuf, nullptr);
        }
        if (n_cols >= 8) {
            uint64_t tp = 0;
            if (parse_u64(f[7], tp)) row.total_pages = static_cast<uint32_t>(tp);
        }
        if (n_cols >= 9) {
            uint64_t cc = 0;
            if (parse_u64(f[8], cc)) row.chapter_count = static_cast<uint32_t>(cc);
        }
        if (n_cols >= 10) row.genres.assign(f[9].data(), f[9].size());
        entries_.insert_or_assign(std::string(f[0]), std::move(row));
    });
}

bool LibraryIndex::save() {
    if (!dirty_) return true;
    std::error_code ec;
    fs::path p(index_path_);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::string tmp = index_path_ + ".tmp";
    {
        StrBuf sb;
        sb.add("# avocado library index v3\n");
        for (const auto& kv : entries_) {
            sb.add(sanitize_tsv(kv.first)).ch('\t')
              .fmt("%llu\t%llu\t", static_cast<unsigned long long>(kv.second.size_bytes),
                   static_cast<unsigned long long>(kv.second.mtime_sec))
              .add(sanitize_tsv(kv.second.title)).ch('\t')
              .add(sanitize_tsv(kv.second.author)).ch('\t')
              .add(sanitize_tsv(kv.second.series)).ch('\t')
              .fmt("%g\t%u\t%u\t", static_cast<double>(kv.second.series_index),
                   static_cast<unsigned>(kv.second.total_pages),
                   static_cast<unsigned>(kv.second.chapter_count))
              .add(sanitize_tsv(kv.second.genres)).ch('\n');
        }
        if (!write_file_str(tmp, sb.str())) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    const bool ok = atomic_replace_file(tmp, index_path_);
    if (ok) dirty_ = false;
    return ok;
}

BookMeta LibraryIndex::get_or_probe(const std::string& full_path,
                                    uint64_t size_bytes, uint64_t mtime_sec,
                                    bool allow_probe) {
    load();
    auto it = entries_.find(full_path);
    if (it != entries_.end() &&
        it->second.size_bytes == size_bytes &&
        it->second.mtime_sec == mtime_sec) {
        BookMeta m;
        m.path = full_path;
        m.title = it->second.title;
        m.author = it->second.author;
        m.series = it->second.series;
        m.series_index = it->second.series_index;
        m.genres = it->second.genres;
        return m;
    }

    if (!allow_probe) {
        BookMeta fallback;
        fallback.path = full_path;
        std::string stem = fs::path(full_path).stem().string();
        std::replace(stem.begin(), stem.end(), '_', ' ');
        fallback.title = stem.empty() ? fs::path(full_path).filename().string() : std::move(stem);
        return fallback;
    }

    BookMeta meta = BookDocument::probe_meta(full_path);
    ++probe_count_;
    put_probed(full_path, size_bytes, mtime_sec, meta);
    return meta;
}

bool LibraryIndex::has_cached(const std::string& full_path, uint64_t size_bytes, uint64_t mtime_sec) const {
    auto it = entries_.find(full_path);
    return it != entries_.end() &&
           it->second.size_bytes == size_bytes &&
           it->second.mtime_sec == mtime_sec;
}

void LibraryIndex::put_probed(const std::string& full_path, uint64_t size_bytes, uint64_t mtime_sec,
                              const BookMeta& meta) {
    load();
    CachedRow row;
    row.size_bytes = size_bytes;
    row.mtime_sec = mtime_sec;
    row.title = meta.title;
    row.author = meta.author;
    row.series = meta.series;
    row.series_index = meta.series_index;
    row.genres = meta.genres;
    entries_[full_path] = std::move(row);
    dirty_ = true;
}

void LibraryIndex::update_page_info(const std::string& full_path, uint32_t total_pages, uint32_t chapter_count) {
    load();
    auto it = entries_.find(full_path);
    if (it == entries_.end()) return;
    if (it->second.total_pages == total_pages && it->second.chapter_count == chapter_count) return;
    if (total_pages > 0) it->second.total_pages = total_pages;
    if (chapter_count > 0) it->second.chapter_count = chapter_count;
    dirty_ = true;
}

std::string LibraryIndex::find_next_in_series(const std::string& cur_path) const {
    auto it = entries_.find(cur_path);
    if (it == entries_.end() || it->second.series.empty()) return "";
    const std::string target_series = lower_ascii(it->second.series);
    const float cur_idx = it->second.series_index;
    std::string best_path;
    float best_idx = 1e9f;
    for (const auto& kv : entries_) {
        if (kv.first == cur_path || kv.second.series.empty()) continue;
        if (lower_ascii(kv.second.series) != target_series) continue;
        if (kv.second.series_index > cur_idx && kv.second.series_index < best_idx) {
            best_idx = kv.second.series_index;
            best_path = kv.first;
        }
    }
    return best_path;
}

BookMeta LibraryIndex::refresh_file(const std::string& full_path) {
    load();
    struct stat st{};
    uint64_t sz = 0;
    uint64_t mt = 0;
    if (::stat(full_path.c_str(), &st) == 0) {
        sz = st.st_size > 0 ? static_cast<uint64_t>(st.st_size) : 0;
        mt = st.st_mtime > 0 ? static_cast<uint64_t>(st.st_mtime) : 0;
    }
    entries_.erase(full_path);
    BookMeta m = get_or_probe(full_path, sz, mt);
    save();
    return m;
}

void LibraryIndex::remove_entry(const std::string& full_path) {
    load();
    if (entries_.erase(full_path) > 0) {
        dirty_ = true;
        save();
    }
}

int LibraryIndex::sync(const PathResolver& paths) {
    return sync_from(paths.list_books_recursive());
}

int LibraryIndex::sync_from(const std::vector<MediaEntry>& live_books) {
    load();
    int before = probe_count_;
    prune_missing(live_books);
    for (const auto& f : live_books) {
        if (!f.is_dir) get_or_probe(f.full_path, f.size_bytes, f.mtime_sec);
    }
    save();
    return probe_count_ - before;
}

void LibraryIndex::prune_missing(const std::vector<MediaEntry>& live_books) {
    load();
    std::unordered_set<std::string> live;
    live.reserve(live_books.size());
    for (const auto& b : live_books) {
        if (!b.is_dir) live.insert(b.full_path);
    }
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (live.count(it->first) == 0) {
            it = entries_.erase(it);
            dirty_ = true;
        } else {
            ++it;
        }
    }
}

CategoryStore::CategoryStore(std::string settings_dir)
    : file_path_(settings_dir.empty() ? "" : (std::move(settings_dir) + "/categories.tsv")) {}

void CategoryStore::load(bool force) {
    if (loaded_ && !force) return;
    loaded_ = true;
    entries_.clear();
    if (file_path_.empty()) return;

    std::string raw;
    if (!read_file_with_recovery(file_path_, raw)) return;
    for_each_line(raw, [&](const std::string& line) {
        if (line.empty() || line[0] == '#') return;
        std::vector<std::string> cols;
        size_t start = 0;
        while (true) {
            size_t tab = line.find('\t', start);
            if (tab == std::string::npos) {
                cols.push_back(line.substr(start));
                break;
            }
            cols.push_back(line.substr(start, tab - start));
            start = tab + 1;
        }
        if (cols.size() < 2 || cols[0].empty()) return;
        Entry e;
        e.rel_path = cols[0];
        e.category = cols[1];
        if (cols.size() >= 3) e.series = cols[2];
        if (cols.size() >= 4) e.series_index = std::strtof(cols[3].c_str(), nullptr);
        if (cols.size() >= 5) e.genres = cols[4];
        entries_[e.rel_path] = std::move(e);
    });
    dirty_ = false;
}

bool CategoryStore::save() {
    if (file_path_.empty()) return false;
    if (!dirty_) return true;
    StrBuf sb;
    sb.add("# avocado categories v1\n");
    for (const auto& kv : entries_) {
        sb.add(sanitize_tsv(kv.second.rel_path)).ch('\t')
          .add(sanitize_tsv(kv.second.category)).ch('\t')
          .add(sanitize_tsv(kv.second.series)).ch('\t')
          .fmt("%g\t", static_cast<double>(kv.second.series_index))
          .add(sanitize_tsv(kv.second.genres)).ch('\n');
    }
    const bool ok = atomic_write_str(file_path_, sb.str());
    if (ok) dirty_ = false;
    return ok;
}

void CategoryStore::set_entry(const Entry& e) {
    load();
    if (e.rel_path.empty()) return;
    entries_[e.rel_path] = e;
    dirty_ = true;
}

bool CategoryStore::remove_entry(const std::string& rel_path) {
    load();
    if (entries_.erase(rel_path) > 0) {
        dirty_ = true;
        return true;
    }
    return false;
}

void CategoryStore::clear_and_replace(std::vector<Entry> entries) {
    loaded_ = true;
    entries_.clear();
    for (auto& e : entries) {
        if (!e.rel_path.empty()) {
            entries_[e.rel_path] = std::move(e);
        }
    }
    dirty_ = true;
}

const CategoryStore::Entry* CategoryStore::find(const std::string& rel_path) const {
    auto it = entries_.find(rel_path);
    if (it != entries_.end()) return &it->second;
    std::string fname = fs::path(rel_path).filename().string();
    if (!fname.empty() && fname != rel_path) {
        auto it2 = entries_.find(fname);
        if (it2 != entries_.end()) return &it2->second;
    }
    return nullptr;
}

std::string CategoryStore::resolve_category(const std::string& rel_path, const std::string& series,
                                          const std::string& genres) const {
    if (const Entry* e = find(rel_path)) {
        if (!e->category.empty()) return e->category;
    }
    if (!series.empty()) return series;
    if (!genres.empty()) {
        auto comma = genres.find(',');
        std::string first = (comma == std::string::npos) ? genres : genres.substr(0, comma);
        while (!first.empty() && first.front() == ' ') first.erase(first.begin());
        while (!first.empty() && first.back() == ' ') first.pop_back();
        if (!first.empty()) return first;
    }
    auto slash = rel_path.find('/');
    if (slash != std::string::npos && slash > 0) {
        return rel_path.substr(0, slash);
    }
    return "Uncategorized";
}

std::vector<LibraryItem> build_library_all(const PathResolver& paths,
                                           const BookProgressStore& progress_store,
                                           LibraryIndex& index,
                                           const LibraryQuery& query,
                                           const std::vector<MediaEntry>* pre_scanned_books,
                                           const std::vector<MediaEntry>* pre_scanned_root_dirs,
                                           const CategoryStore* categories,
                                           bool allow_probe) {
    index.load();
    const std::string search_lower = ascii_lower(query.search);
    std::vector<LibraryItem> all;
    std::vector<MediaEntry> owned_files;
    const std::vector<MediaEntry>& files_ref =
        pre_scanned_books ? *pre_scanned_books : (owned_files = paths.list_books_recursive());

    if (query.tab == LibraryTab::Books) {
        if (!pre_scanned_books) index.prune_missing(files_ref);
        all.reserve(files_ref.size());
        for (const auto& f : files_ref) {
            LibraryItem it = make_book_item(f, progress_store, index, categories, allow_probe);
            if (matches_filters(it, query, search_lower)) all.push_back(std::move(it));
        }
        sort_items(all, query);
    } else if (query.tab == LibraryTab::Categories) {
        if (!pre_scanned_books) index.prune_missing(files_ref);

        if (!query.active_category.empty()) {
            for (const auto& f : files_ref) {
                LibraryItem it = make_book_item(f, progress_store, index, categories, allow_probe);
                if (it.category == query.active_category && matches_filters(it, query, search_lower)) {
                    all.push_back(std::move(it));
                }
            }
            if (query.sort == LibrarySort::Title) {
                std::sort(all.begin(), all.end(), [&](const LibraryItem& a, const LibraryItem& b) {
                    if (a.series_index != b.series_index && (a.series_index > 0.0f || b.series_index > 0.0f)) {
                        if (a.series_index <= 0.0f) return false;
                        if (b.series_index <= 0.0f) return true;
                        return query.sort_asc ? (a.series_index < b.series_index)
                                              : (a.series_index > b.series_index);
                    }
                    if (a.title_lower != b.title_lower) return (a.title_lower < b.title_lower) == query.sort_asc;
                    return false;
                });
            } else {
                sort_items(all, query);
            }
        } else {
            // Group filtered books by centralized Category (or series/genre/folder fallback)
            std::unordered_map<std::string, LibraryItem> groups;
            for (const auto& f : files_ref) {
                LibraryItem book = make_book_item(f, progress_store, index, categories, allow_probe);
                if (!matches_filters(book, query, search_lower)) continue;
                auto& g = groups[book.category];
                if (g.child_count == 0) {
                    g.kind = LibraryItemKind::CategoryGroup;
                    g.title = book.category;
                    g.title_lower = ascii_lower(g.title);
                    g.category = book.category;
                    g.author = book.author;
                    g.author_lower = book.author_lower;
                    g.cover_book_path = book.entry.full_path;
                    g.sort_timestamp = book.sort_timestamp;
                    g.entry.size_bytes = book.entry.size_bytes;
                } else {
                    g.sort_timestamp = std::max(g.sort_timestamp, book.sort_timestamp);
                    g.entry.size_bytes += book.entry.size_bytes;
                    if (book.series_index > 0.0f && book.series_index <= 1.5f) {
                        g.cover_book_path = book.entry.full_path;
                    }
                }
                g.child_count++;
                if (book.status == ReadingStatus::Reading) g.reading_count++;
                g.progress = std::max(g.progress, book.progress);
            }
            all.reserve(groups.size());
            for (auto& kv : groups) all.push_back(std::move(kv.second));
            sort_items(all, query);
        }
    } else {  // LibraryTab::Folders
        // Single-pass O(N) scan computes exact recursive book counts per folder
        // AND keeps LibraryIndex (titles + authors) completely synced!
        const std::vector<MediaEntry>& all_files = files_ref;
        if (!pre_scanned_books) index.prune_missing(all_files);

        if (query.active_subdir.empty()) {
            // Root of Folders tab: show ONLY folders (never mix loose book files at root).
            struct FolderStats {
                int books = 0;
                int reading = 0;
                uint64_t latest_ts = 0;
            };
            std::unordered_map<std::string, FolderStats> top_stats;
            FolderStats loose_stats;

            for (const auto& f : all_files) {
                uint8_t pct = 0;
                uint64_t ts = 0;
                bool started = false;
                bool finished = false;
                progress_store.get_summary(f.full_path, pct, ts, nullptr, &started, &finished);
                const bool is_reading = !finished && (pct > 0 || started) && pct < 100;
                const uint64_t sort_ts = ts > 0 ? ts : f.mtime_sec;
                auto slash = f.rel_path.find('/');
                if (slash == std::string::npos) {
                    loose_stats.books++;
                    if (is_reading) loose_stats.reading++;
                    loose_stats.latest_ts = std::max(loose_stats.latest_ts, sort_ts);
                } else {
                    std::string top = f.rel_path.substr(0, slash);
                    auto& st = top_stats[top];
                    st.books++;
                    if (is_reading) st.reading++;
                    st.latest_ts = std::max(st.latest_ts, sort_ts);
                }
            }

            // Collect real top-level directories from /books/ (and legacy path), including empty ones
            std::vector<MediaEntry> owned_root_entries;
            const std::vector<MediaEntry>& root_entries =
                pre_scanned_root_dirs ? *pre_scanned_root_dirs : (owned_root_entries = paths.list_books(""));
            std::unordered_set<std::string> seen_dirs;
            for (const auto& e : root_entries) {
                if (!e.is_dir) continue;
                if (!seen_dirs.insert(e.rel_path).second) continue;
                LibraryItem dir;
                dir.kind = LibraryItemKind::Folder;
                dir.entry = e;
                dir.title = e.name;
                dir.title_lower = ascii_lower(dir.title);
                dir.author = "Folder";
                dir.ext_upper = "FOLDER";
                auto sit = top_stats.find(e.rel_path);
                if (sit != top_stats.end()) {
                    dir.child_count = sit->second.books;
                    dir.reading_count = sit->second.reading;
                    dir.sort_timestamp = std::max(e.mtime_sec, sit->second.latest_ts);
                } else {
                    dir.sort_timestamp = e.mtime_sec;
                }
                if (matches_filters(dir, query, search_lower)) all.push_back(std::move(dir));
            }

            // Defense in depth: synthesize any top-level folder that has books in all_files
            // even if root_entries missed it (e.g. stale/empty pre_scanned_root_dirs).
            for (const auto& kv : top_stats) {
                if (!seen_dirs.insert(kv.first).second) continue;
                LibraryItem dir;
                dir.kind = LibraryItemKind::Folder;
                dir.entry.name = kv.first;
                dir.entry.rel_path = kv.first;
                dir.entry.full_path = paths.books_dir() + "/" + kv.first;
                dir.entry.is_dir = true;
                dir.title = kv.first;
                dir.title_lower = ascii_lower(dir.title);
                dir.author = "Folder";
                dir.ext_upper = "FOLDER";
                dir.child_count = kv.second.books;
                dir.reading_count = kv.second.reading;
                dir.sort_timestamp = kv.second.latest_ts;
                if (matches_filters(dir, query, search_lower)) all.push_back(std::move(dir));
            }

            // If loose root books exist (e.g. direct Wi-Fi Drop uploads), expose them in a virtual folder
            if (loose_stats.books > 0) {
                LibraryItem gen;
                gen.kind = LibraryItemKind::Folder;
                gen.entry.name = "General";
                gen.entry.rel_path = "__root__";
                gen.entry.is_dir = true;
                gen.title = "General";
                gen.title_lower = "general";
                gen.author = "Folder";
                gen.ext_upper = "FOLDER";
                gen.child_count = loose_stats.books;
                gen.reading_count = loose_stats.reading;
                gen.sort_timestamp = loose_stats.latest_ts;
                if (matches_filters(gen, query, search_lower)) all.push_back(std::move(gen));
            }
            sort_items(all, query);
        } else if (query.active_subdir == "__root__") {
            // Virtual "General" folder: show loose books sitting directly at /books/ root
            for (const auto& f : all_files) {
                if (f.rel_path.find('/') != std::string::npos) continue;
                LibraryItem it = make_book_item(f, progress_store, index, categories, allow_probe);
                if (matches_filters(it, query, search_lower)) all.push_back(std::move(it));
            }
            sort_items(all, query);
        } else {
            // Inside a subfolder: derive nested folders & direct books from RAM when pre_scanned_books exists (0 SD I/O!).
            std::string prefix = query.active_subdir + "/";
            std::unordered_map<std::string, int> sub_counts;
            std::unordered_map<std::string, uint64_t> sub_latest;
            std::vector<const MediaEntry*> direct_files;
            for (const auto& f : all_files) {
                if (f.rel_path.rfind(prefix, 0) != 0) continue;
                std::string tail = f.rel_path.substr(prefix.size());
                auto slash = tail.find('/');
                if (slash != std::string::npos) {
                    std::string sub_rel = query.active_subdir + "/" + tail.substr(0, slash);
                    sub_counts[sub_rel]++;
                    sub_latest[sub_rel] = std::max(sub_latest[sub_rel], f.mtime_sec);
                } else if (pre_scanned_books) {
                    direct_files.push_back(&f);
                }
            }

            if (pre_scanned_books) {
                all.reserve(sub_counts.size() + direct_files.size());
                for (const auto& kv : sub_counts) {
                    LibraryItem dir;
                    dir.kind = LibraryItemKind::Folder;
                    dir.entry.name = fs::path(kv.first).filename().string();
                    dir.entry.rel_path = kv.first;
                    dir.entry.full_path = paths.books_dir() + "/" + kv.first;
                    dir.entry.is_dir = true;
                    dir.title = dir.entry.name;
                    dir.title_lower = ascii_lower(dir.title);
                    dir.author = "Folder";
                    dir.ext_upper = "FOLDER";
                    dir.child_count = kv.second;
                    dir.sort_timestamp = sub_latest[kv.first];
                    if (matches_filters(dir, query, search_lower)) all.push_back(std::move(dir));
                }
                for (const MediaEntry* fp : direct_files) {
                    LibraryItem it = make_book_item(*fp, progress_store, index, categories, allow_probe);
                    if (matches_filters(it, query, search_lower)) all.push_back(std::move(it));
                }
            } else {
                auto entries = paths.list_books(query.active_subdir);
                all.reserve(entries.size());
                std::unordered_set<std::string> seen_subdirs;
                for (const auto& e : entries) {
                    if (e.is_dir) {
                        if (!seen_subdirs.insert(e.rel_path).second) continue;
                        LibraryItem dir;
                        dir.kind = LibraryItemKind::Folder;
                        dir.entry = e;
                        dir.title = e.name;
                dir.title_lower = ascii_lower(dir.title);
                        dir.author = "Folder";
                        dir.ext_upper = "FOLDER";
                        auto cit = sub_counts.find(e.rel_path);
                        dir.child_count = (cit != sub_counts.end()) ? cit->second : 0;
                        dir.sort_timestamp = e.mtime_sec;
                        if (matches_filters(dir, query, search_lower)) all.push_back(std::move(dir));
                    } else {
                        LibraryItem it = make_book_item(e, progress_store, index, categories, allow_probe);
                        if (matches_filters(it, query, search_lower)) all.push_back(std::move(it));
                    }
                }
            }
            sort_items(all, query);
        }
    }

    index.save();
    return all;
}

LibraryPageResult slice_library_page(const std::vector<LibraryItem>& all,
                                     int page, int page_size_in,
                                     std::vector<std::string>* out_next_page_covers) {
    LibraryPageResult res;
    res.total_items = static_cast<int>(all.size());
    const int page_size = std::max(1, page_size_in);
    res.total_pages = std::max(1, (res.total_items + page_size - 1) / page_size);
    res.page = std::clamp(page, 0, res.total_pages - 1);
    res.has_prev = (res.page > 0);
    res.has_next = (res.page + 1 < res.total_pages);

    const int start = res.page * page_size;
    const int end = std::min(res.total_items, start + page_size);
    if (start < end) {
        res.items.reserve(static_cast<size_t>(end - start));
        for (int i = start; i < end; ++i) {
            res.items.push_back(all[static_cast<size_t>(i)]);
        }
    }
    if (out_next_page_covers) {
        out_next_page_covers->clear();
        if (res.has_next) {
            const int nend = std::min(res.total_items, end + page_size);
            for (int i = end; i < nend; ++i) {
                if (!all[static_cast<size_t>(i)].cover_book_path.empty()) {
                    out_next_page_covers->push_back(all[static_cast<size_t>(i)].cover_book_path);
                }
            }
        }
    }
    return res;
}

LibraryPageResult build_library_page(const PathResolver& paths,
                                     const BookProgressStore& progress_store,
                                     LibraryIndex& index,
                                     const LibraryQuery& query,
                                     const std::vector<MediaEntry>* pre_scanned_books,
                                     std::vector<std::string>* out_next_page_covers,
                                     const std::vector<MediaEntry>* pre_scanned_root_dirs,
                                     const CategoryStore* categories,
                                     bool allow_probe) {
    auto all = build_library_all(paths, progress_store, index, query,
                                 pre_scanned_books, pre_scanned_root_dirs, categories, allow_probe);
    return slice_library_page(all, query.page, query.page_size, out_next_page_covers);
}

}  // namespace avocado

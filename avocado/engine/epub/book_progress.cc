#include "avocado/engine/epub/book_progress.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>

namespace fs = std::filesystem;

namespace avocado {

BookPageEstimate estimate_book_page_progress(
    const std::vector<uint32_t>& chapter_bytes,
    const std::vector<int>& known_chapter_pages,
    int cur_chapter, int cur_page, int cur_chapter_pages) {
    BookPageEstimate est{};
    const int ch_cnt = static_cast<int>(chapter_bytes.size());
    if (ch_cnt <= 0) {
        const int pg_cnt = std::max(1, cur_chapter_pages);
        const int cp = std::clamp(cur_page + 1, 1, pg_cnt);
        est.current_page = cp;
        est.total_pages = pg_cnt;
        est.percent = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(100.0 * cp / pg_cnt)), 0, 100));
        return est;
    }

    const int safe_ch = std::clamp(cur_chapter, 0, ch_cnt - 1);
    const int safe_cur_pgs = std::max(1, cur_chapter_pages);

    // Derive bytes-per-page from known paginated chapters (excluding tiny frontmatter < 1 KB).
    double known_bytes = 0.0;
    double known_pages = 0.0;
    const int known_cnt = static_cast<int>(known_chapter_pages.size());
    const int lim = std::min(ch_cnt, known_cnt);
    for (int i = 0; i < lim; ++i) {
        const int kp = known_chapter_pages[static_cast<size_t>(i)];
        if (kp > 0 && chapter_bytes[static_cast<size_t>(i)] >= 1024u) {
            known_bytes += static_cast<double>(chapter_bytes[static_cast<size_t>(i)]);
            known_pages += static_cast<double>(kp);
        }
    }
    const int cur_known = (safe_ch < known_cnt) ? known_chapter_pages[static_cast<size_t>(safe_ch)] : 0;
    if (cur_known <= 0 &&
        cur_chapter_pages > 0 && chapter_bytes[static_cast<size_t>(safe_ch)] >= 1024u) {
        known_bytes += static_cast<double>(chapter_bytes[static_cast<size_t>(safe_ch)]);
        known_pages += static_cast<double>(cur_chapter_pages);
    }
    double bytes_per_page = (known_pages >= 1.0) ? (known_bytes / known_pages) : 1800.0;
    bytes_per_page = std::clamp(bytes_per_page, 400.0, 16000.0);

    int pages_before = 0;
    int total_pages = 0;
    for (int i = 0; i < ch_cnt; ++i) {
        int ch_pg = 1;
        if (i == safe_ch && cur_chapter_pages > 0) {
            ch_pg = safe_cur_pgs;
        } else {
            const int kp = (i < known_cnt) ? known_chapter_pages[static_cast<size_t>(i)] : 0;
            if (kp > 0) {
                ch_pg = kp;
            } else {
                ch_pg = std::max(1, static_cast<int>(std::lround(
                    static_cast<double>(std::max<uint32_t>(256u, chapter_bytes[static_cast<size_t>(i)])) / bytes_per_page)));
            }
        }
        if (i < safe_ch) pages_before += ch_pg;
        total_pages += ch_pg;
    }
    total_pages = std::max(1, total_pages);
    const int cur_global = std::clamp(pages_before + std::clamp(cur_page, 0, safe_cur_pgs - 1) + 1, 1, total_pages);
    est.current_page = cur_global;
    est.total_pages = total_pages;
    est.percent = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(100.0 * cur_global / total_pages)), 0, 100));
    return est;
}

void map_percentage_to_chapter_page(
    const std::vector<uint32_t>& chapter_bytes, float frac,
    int& out_chapter, float& out_chapter_frac) {
    out_chapter = 0;
    out_chapter_frac = 0.0f;
    if (chapter_bytes.empty()) return;
    const double clamped = std::clamp(static_cast<double>(frac), 0.0, 1.0);
    double total = 0.0;
    for (uint32_t b : chapter_bytes) total += static_cast<double>(std::max<uint32_t>(256u, b));
    if (total <= 0.0) return;

    const double target = clamped * total;
    double acc = 0.0;
    for (size_t i = 0; i < chapter_bytes.size(); ++i) {
        const double sz = static_cast<double>(std::max<uint32_t>(256u, chapter_bytes[i]));
        if (acc + sz >= target || i + 1 == chapter_bytes.size()) {
            out_chapter = static_cast<int>(i);
            out_chapter_frac = static_cast<float>(std::clamp((target - acc) / sz, 0.0, 1.0));
            return;
        }
        acc += sz;
    }
}

BookProgressStore::BookProgressStore(std::string settings_dir)
    : settings_dir_(std::move(settings_dir)) {}

std::string BookProgressStore::hash_book_filename(const std::string& book_path) {
    return fnv1a_64_hex(media_rel_key(book_path));
}

std::string BookProgressStore::record_path(const std::string& book_path) const {
    return settings_dir_ + "/books/" + hash_book_filename(book_path) + ".pos";
}

namespace {

bool parse_pos_file(const std::string& pos_path, BookProgress& out) {
    out = BookProgress{};
    std::string raw;
    if (!read_file_with_recovery(pos_path, raw)) return false;

    for_each_line(raw, [&](const std::string& line) {
        auto eq = line.find('=');
        if (eq == std::string::npos) return;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (k == "path") out.book_path = v;
        else if (k == "title") out.book_title = v;
        else if (k == "chapter") out.chapter_idx = std::atoi(v.c_str());
        else if (k == "page") out.page_idx = std::atoi(v.c_str());
        else if (k == "cfrac") out.chapter_frac = std::clamp(std::strtof(v.c_str(), nullptr), 0.0f, 1.0f);
        else if (k == "progress") out.progress_pct = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 0, 100));
        else if (k == "finished") out.finished = (std::atoi(v.c_str()) != 0);
        else if (k == "finish_prompted") out.finish_prompted = (std::atoi(v.c_str()) != 0);
        else if (k == "fmt_custom") out.fmt.enabled = (std::atoi(v.c_str()) != 0);
        else if (k == "fmt_font") out.fmt.reading_font = v;
        else if (k == "fmt_size") out.fmt.font_size = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 18, 44));
        else if (k == "fmt_line") out.fmt.line_spacing_pct = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 100, 180));
        else if (k == "fmt_lsp") out.fmt.letter_spacing_px = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 0, 4));
        else if (k == "fmt_wsp") out.fmt.word_spacing = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 0, 2));
        else if (k == "fmt_mx") out.fmt.margin_px = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 12, 68));
        else if (k == "fmt_my") out.fmt.margin_y_px = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 8, 48));
        else if (k == "fmt_weight") out.fmt.weight_boost = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 0, 5));
        else if (k == "fmt_align") out.fmt.text_align = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 0, 3));
        else if (k == "fmt_indent") out.fmt.first_line_indent = (std::atoi(v.c_str()) != 0);
        else if (k == "fmt_pgap") out.fmt.paragraph_spacing = (std::atoi(v.c_str()) != 0);
        else if (k == "fmt_ppx") out.fmt.para_spacing_px = static_cast<uint8_t>(std::clamp(std::atoi(v.c_str()), 0, 36));
        else if (k == "seconds") out.reading_seconds = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10));
        else if (k == "updated_ts") out.updated_ts = static_cast<uint64_t>(std::strtoull(v.c_str(), nullptr, 10));
        else if (k == "bookmark") {
            auto c1 = v.find('|');
            auto c2 = (c1 == std::string::npos) ? std::string::npos : v.find('|', c1 + 1);
            if (c1 != std::string::npos && c2 != std::string::npos) {
                Bookmark bm;
                bm.chapter_idx = std::atoi(v.substr(0, c1).c_str());
                bm.page_idx = std::atoi(v.substr(c1 + 1, c2 - c1 - 1).c_str());
                bm.excerpt = v.substr(c2 + 1);
                out.bookmarks.push_back(std::move(bm));
            }
        } else if (k == "highlight_c") {
            auto c1 = v.find('|');
            auto c2 = (c1 == std::string::npos) ? std::string::npos : v.find('|', c1 + 1);
            auto c3 = (c2 == std::string::npos) ? std::string::npos : v.find('|', c2 + 1);
            auto c4 = (c3 == std::string::npos) ? std::string::npos : v.find('|', c3 + 1);
            auto c5 = (c4 == std::string::npos) ? std::string::npos : v.find('|', c4 + 1);
            auto c6 = (c5 == std::string::npos) ? std::string::npos : v.find('|', c5 + 1);
            if (c6 != std::string::npos) {
                Highlight hl;
                hl.chapter_idx = std::atoi(v.substr(0, c1).c_str());
                hl.page_idx = std::atoi(v.substr(c1 + 1, c2 - c1 - 1).c_str());
                hl.line_idx = std::atoi(v.substr(c2 + 1, c3 - c2 - 1).c_str());
                hl.start_word = std::atoi(v.substr(c3 + 1, c4 - c3 - 1).c_str());
                hl.end_word = std::atoi(v.substr(c4 + 1, c5 - c4 - 1).c_str());
                hl.created_ts = static_cast<uint64_t>(std::strtoull(v.substr(c5 + 1, c6 - c5 - 1).c_str(), nullptr, 10));
                hl.text = v.substr(c6 + 1);
                out.highlights.push_back(std::move(hl));
            }
        } else if (k == "highlight_w") {
            auto c1 = v.find('|');
            auto c2 = (c1 == std::string::npos) ? std::string::npos : v.find('|', c1 + 1);
            auto c3 = (c2 == std::string::npos) ? std::string::npos : v.find('|', c2 + 1);
            auto c4 = (c3 == std::string::npos) ? std::string::npos : v.find('|', c3 + 1);
            auto c5 = (c4 == std::string::npos) ? std::string::npos : v.find('|', c4 + 1);
            if (c5 != std::string::npos) {
                Highlight hl;
                hl.chapter_idx = std::atoi(v.substr(0, c1).c_str());
                hl.page_idx = std::atoi(v.substr(c1 + 1, c2 - c1 - 1).c_str());
                hl.line_idx = std::atoi(v.substr(c2 + 1, c3 - c2 - 1).c_str());
                hl.start_word = std::atoi(v.substr(c3 + 1, c4 - c3 - 1).c_str());
                hl.end_word = std::atoi(v.substr(c4 + 1, c5 - c4 - 1).c_str());
                hl.text = v.substr(c5 + 1);
                out.highlights.push_back(std::move(hl));
            }
        } else if (k == "highlight") {
            auto c1 = v.find('|');
            auto c2 = (c1 == std::string::npos) ? std::string::npos : v.find('|', c1 + 1);
            auto c3 = (c2 == std::string::npos) ? std::string::npos : v.find('|', c2 + 1);
            if (c1 != std::string::npos && c2 != std::string::npos && c3 != std::string::npos) {
                Highlight hl;
                hl.chapter_idx = std::atoi(v.substr(0, c1).c_str());
                hl.page_idx = std::atoi(v.substr(c1 + 1, c2 - c1 - 1).c_str());
                hl.line_idx = std::atoi(v.substr(c2 + 1, c3 - c2 - 1).c_str());
                hl.text = v.substr(c3 + 1);
                out.highlights.push_back(std::move(hl));
            }
        } else if (k == "highlight_note") {
            auto c1 = v.find('|');
            if (c1 != std::string::npos) {
                size_t hi = static_cast<size_t>(std::strtoul(v.substr(0, c1).c_str(), nullptr, 10));
                if (hi < out.highlights.size()) {
                    out.highlights[hi].note = v.substr(c1 + 1);
                }
            }
        } else if (k == "highlight_a") {
            auto c1 = v.find('|');
            auto c2 = (c1 == std::string::npos) ? std::string::npos : v.find('|', c1 + 1);
            auto c3 = (c2 == std::string::npos) ? std::string::npos : v.find('|', c2 + 1);
            auto c4 = (c3 == std::string::npos) ? std::string::npos : v.find('|', c3 + 1);
            if (c4 != std::string::npos) {
                size_t hi = static_cast<size_t>(std::strtoul(v.substr(0, c1).c_str(), nullptr, 10));
                if (hi < out.highlights.size()) {
                    out.highlights[hi].start_para = std::atoi(v.substr(c1 + 1, c2 - c1 - 1).c_str());
                    out.highlights[hi].start_para_word = std::atoi(v.substr(c2 + 1, c3 - c2 - 1).c_str());
                    out.highlights[hi].end_para = std::atoi(v.substr(c3 + 1, c4 - c3 - 1).c_str());
                    out.highlights[hi].end_para_word = std::atoi(v.substr(c4 + 1).c_str());
                }
            }
        }
    });
    return true;
}

std::string sanitize_single_line(std::string s) {
    for (char& c : s) {
        if (c == '\n' || c == '\r') c = ' ';
    }
    return s;
}

uint64_t compute_hl_sig(const BookProgress& bp) {
    uint64_t h = 0x243f6a8885a308d3ULL ^ static_cast<uint64_t>(bp.highlights.size());
    auto mix_u64 = [&](uint64_t v) {
        h ^= v + 0x9e3779b97f4a7c15ULL;
        h *= 1099511628211ULL;
        h ^= (h >> 31);
    };
    for (const auto& hl : bp.highlights) {
        mix_u64(static_cast<uint64_t>(hl.chapter_idx));
        mix_u64(static_cast<uint64_t>(hl.page_idx));
        mix_u64(hl.created_ts);
        for (unsigned char c : hl.text) { h ^= c; h *= 1099511628211ULL; }
        h ^= 0xffULL;
        for (unsigned char c : hl.note) { h ^= c; h *= 1099511628211ULL; }
        h = (h << 13) | (h >> 51);
    }
    return h;
}

bool remove_matching_legacy_pos(const std::string& settings_dir, const std::string& book_path,
                                bool (*parse_fn)(const std::string&, BookProgress&)) {
    if (book_path.empty()) return false;
    const std::string key = BookProgressStore::hash_book_filename(book_path);
    const std::string legacy_key = fnv1a_64_hex(fs::path(book_path).filename().string());
    if (legacy_key == key) return false;
    const std::string legacy_path = settings_dir + "/books/" + legacy_key + ".pos";
    BookProgress legacy_bp;
    if (!parse_fn(legacy_path, legacy_bp)) return false;
    if (!legacy_bp.book_path.empty() && legacy_bp.book_path != book_path) return false;
    std::error_code ec;
    return fs::remove(legacy_path, ec);
}

}  // namespace

bool BookProgressStore::load(const std::string& book_path, BookProgress& out) const {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    const std::string key = hash_book_filename(book_path);
    bool ok = parse_pos_file(record_path(book_path), out);
    if (!ok) {
        // One-time fallback to legacy filename-only hash for books in subfolders
        const std::string legacy_key = fnv1a_64_hex(fs::path(book_path).filename().string());
        if (legacy_key != key) {
            const std::string legacy_path = settings_dir_ + "/books/" + legacy_key + ".pos";
            BookProgress legacy_bp;
            if (parse_pos_file(legacy_path, legacy_bp) &&
                (legacy_bp.book_path.empty() || legacy_bp.book_path == book_path)) {
                out = std::move(legacy_bp);
                ok = true;
                // Migrate legacy basename-hashed .pos to canonical path once so subsequent loads stay single-stat.
                if (!book_path.empty()) {
                    out.book_path = book_path;
                    (void)save(book_path, out);
                }
            }
        }
    }
    const bool started = ok && (out.progress_pct > 0 || out.chapter_idx > 0 || out.page_idx > 0 || out.finished);
    summary_cache_[key] = {ok ? out.progress_pct : static_cast<uint8_t>(0),
                           ok ? out.updated_ts : 0ull,
                           ok ? static_cast<uint16_t>(out.bookmarks.size()) : static_cast<uint16_t>(0),
                           ok ? out.reading_seconds : 0u,
                           ok ? static_cast<uint16_t>(out.highlights.size()) : static_cast<uint16_t>(0),
                           started,
                           ok && out.finished,
                           ok,
                           ok ? out.chapter_idx : 0,
                           ok ? out.page_idx : 0,
                           ok ? compute_hl_sig(out) : 0ull};
    return ok;
}

bool BookProgressStore::get_summary(const std::string& book_path, uint8_t& out_pct, uint64_t& out_ts,
                                    uint16_t* out_bookmarks, bool* out_started,
                                    bool* out_finished, uint32_t* out_reading_seconds,
                                    uint16_t* out_highlights,
                                    int* out_chapter, int* out_page) const {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    const std::string key = hash_book_filename(book_path);
    auto it = summary_cache_.find(key);
    if (it != summary_cache_.end()) {
        if (it->second.exists) {
            out_pct = it->second.pct;
            out_ts = it->second.ts;
            if (out_bookmarks) *out_bookmarks = it->second.bookmark_count;
            if (out_started) *out_started = it->second.started;
            if (out_finished) *out_finished = it->second.finished;
            if (out_reading_seconds) *out_reading_seconds = it->second.reading_seconds;
            if (out_highlights) *out_highlights = it->second.highlight_count;
            if (out_chapter) *out_chapter = it->second.chapter_idx;
            if (out_page) *out_page = it->second.page_idx;
        }
        return it->second.exists;
    }
    if (dir_preloaded_) return false;
    BookProgress bp;
    if (!load(book_path, bp)) return false;
    out_pct = bp.progress_pct;
    out_ts = bp.updated_ts;
    if (out_bookmarks) *out_bookmarks = static_cast<uint16_t>(bp.bookmarks.size());
    if (out_started) *out_started = (bp.progress_pct > 0 || bp.chapter_idx > 0 || bp.page_idx > 0 || bp.finished);
    if (out_finished) *out_finished = bp.finished;
    if (out_reading_seconds) *out_reading_seconds = bp.reading_seconds;
    if (out_highlights) *out_highlights = static_cast<uint16_t>(bp.highlights.size());
    if (out_chapter) *out_chapter = bp.chapter_idx;
    if (out_page) *out_page = bp.page_idx;
    return true;
}

void BookProgressStore::cache_summary(const std::string& book_path, uint8_t pct, uint64_t ts) const {
    if (book_path.empty()) return;
    std::lock_guard<std::recursive_mutex> lk(mu_);
    const std::string key = hash_book_filename(book_path);
    auto it = summary_cache_.find(key);
    uint16_t bm = (it != summary_cache_.end()) ? it->second.bookmark_count : 0;
    uint32_t rsec = (it != summary_cache_.end()) ? it->second.reading_seconds : 0;
    uint16_t hcnt = (it != summary_cache_.end()) ? it->second.highlight_count : 0;
    bool fin = (it != summary_cache_.end()) ? it->second.finished : (pct >= 100);
    int ch = (it != summary_cache_.end()) ? it->second.chapter_idx : 0;
    int pg = (it != summary_cache_.end()) ? it->second.page_idx : 0;
    uint64_t prev_hsig = (it != summary_cache_.end()) ? it->second.hl_sig : 0ull;
    summary_cache_[key] = {pct, ts, bm, rsec, hcnt, pct > 0 || fin, fin, true, ch, pg, prev_hsig};
}

void BookProgressStore::preload_dir() const {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    summary_cache_.clear();
    dir_preloaded_ = true;
    std::error_code ec;
    fs::path dir = settings_dir_ + "/books";
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return;

    constexpr uintmax_t kMaxPosBytes = 256u * 1024u;
    std::error_code it_ec;
    auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, it_ec);
    for (; !it_ec && it != fs::directory_iterator(); it.increment(it_ec)) {
        std::error_code eec;
        if (it->is_symlink(eec) || eec || !it->is_regular_file(eec) || eec) continue;
        if (it->path().extension() != ".pos") continue;
        auto fsz = it->file_size(eec);
        if (eec || fsz == 0 || fsz > kMaxPosBytes) continue;

        BookProgress bp;
        if (!parse_pos_file(it->path().string(), bp)) continue;
        const uint64_t hsig = compute_hl_sig(bp);
        const bool started = (bp.progress_pct > 0 || bp.chapter_idx > 0 || bp.page_idx > 0 || bp.finished);
        const BookProgressStore::SummaryEntry se{
            bp.progress_pct, bp.updated_ts, static_cast<uint16_t>(bp.bookmarks.size()),
            bp.reading_seconds, static_cast<uint16_t>(bp.highlights.size()),
            started, bp.finished, true, bp.chapter_idx, bp.page_idx, hsig};
        if (!bp.book_path.empty()) {
            summary_cache_[hash_book_filename(bp.book_path)] = se;
        } else {
            summary_cache_[it->path().stem().string()] = se;
        }
    }
}

void BookProgressStore::invalidate_cache() const {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    summary_cache_.clear();
    dir_preloaded_ = false;
}

bool BookProgressStore::save(const std::string& book_path, const BookProgress& prog) const {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    if (!save_to_path(record_path(book_path), book_path, prog)) return false;
    (void)remove_matching_legacy_pos(settings_dir_, book_path, parse_pos_file);
    return true;
}

bool BookProgressStore::save_to_path(const std::string& dst, const std::string& book_path,
                                     const BookProgress& prog) const {
    if (dst.empty()) return false;
    std::error_code ec;
    fs::create_directories(fs::path(dst).parent_path(), ec);
    std::string tmp = dst + ".tmp";

    {
        StrBuf f;
        f.add("version=1\n");
        std::string saved_path = prog.book_path.empty() ? book_path : prog.book_path;
        std::string saved_title = prog.book_title.empty() ? fs::path(saved_path).stem().string() : prog.book_title;
        f.add("path=").add(sanitize_single_line(saved_path)).ch('\n')
         .add("title=").add(sanitize_single_line(saved_title)).ch('\n')
         .fmt("chapter=%d\npage=%d\n", prog.chapter_idx, prog.page_idx);
        if (prog.chapter_frac >= 0.0f) {
            f.fmt("cfrac=%g\n", static_cast<double>(prog.chapter_frac));
        }
        f.fmt("progress=%d\n", static_cast<int>(prog.progress_pct));
        if (prog.finished) f.add("finished=1\n");
        if (prog.finish_prompted) f.add("finish_prompted=1\n");
        if (prog.fmt.enabled) {
            f.add("fmt_custom=1\n");
            if (!prog.fmt.reading_font.empty()) {
                f.add("fmt_font=").add(sanitize_single_line(prog.fmt.reading_font)).ch('\n');
            }
            f.fmt("fmt_size=%d\nfmt_line=%d\nfmt_lsp=%d\nfmt_wsp=%d\nfmt_mx=%d\nfmt_my=%d\nfmt_weight=%d\nfmt_align=%d\n"
                  "fmt_indent=%d\nfmt_pgap=%d\nfmt_ppx=%d\n",
                  static_cast<int>(prog.fmt.font_size), static_cast<int>(prog.fmt.line_spacing_pct),
                  static_cast<int>(prog.fmt.letter_spacing_px), static_cast<int>(prog.fmt.word_spacing),
                  static_cast<int>(prog.fmt.margin_px), static_cast<int>(prog.fmt.margin_y_px),
                  static_cast<int>(prog.fmt.weight_boost), static_cast<int>(prog.fmt.text_align),
                  prog.fmt.first_line_indent ? 1 : 0, prog.fmt.paragraph_spacing ? 1 : 0,
                  static_cast<int>(prog.fmt.para_spacing_px));
        }
        const bool started = (prog.progress_pct > 0 || prog.chapter_idx > 0 || prog.page_idx > 0 || prog.finished);
        uint64_t ts = prog.updated_ts;
        if (ts == 0 && started) {
            ts = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
                     std::chrono::system_clock::now().time_since_epoch())
                     .count());
        }
        f.fmt("seconds=%u\nupdated_ts=%llu\n", static_cast<unsigned>(prog.reading_seconds),
              static_cast<unsigned long long>(ts));
        for (const auto& bm : prog.bookmarks) {
            std::string ex = bm.excerpt;
            for (char& c : ex) {
                if (c == '\n' || c == '\r' || c == '|') c = ' ';
            }
            f.fmt("bookmark=%d|%d|", bm.chapter_idx, bm.page_idx).add(ex).ch('\n');
        }
        for (size_t hi = 0; hi < prog.highlights.size(); ++hi) {
            const auto& hl = prog.highlights[hi];
            std::string tx = hl.text;
            for (char& c : tx) {
                if (c == '\n' || c == '\r' || c == '|') c = ' ';
            }
            if (hl.created_ts > 0 && hl.start_word >= 0 && hl.end_word >= 0) {
                f.fmt("highlight_c=%d|%d|%d|%d|%d|%llu|", hl.chapter_idx, hl.page_idx, hl.line_idx,
                      hl.start_word, hl.end_word, static_cast<unsigned long long>(hl.created_ts))
                 .add(tx).ch('\n');
            } else if (hl.start_word >= 0 && hl.end_word >= 0) {
                f.fmt("highlight_w=%d|%d|%d|%d|%d|", hl.chapter_idx, hl.page_idx, hl.line_idx,
                      hl.start_word, hl.end_word).add(tx).ch('\n');
            } else {
                f.fmt("highlight=%d|%d|%d|", hl.chapter_idx, hl.page_idx, hl.line_idx).add(tx).ch('\n');
            }
            if (hl.start_para >= 0 && hl.end_para >= 0) {
                f.fmt("highlight_a=%zu|%d|%d|%d|%d\n", hi, hl.start_para, hl.start_para_word,
                      hl.end_para, hl.end_para_word);
            }
            if (!hl.note.empty()) {
                f.fmt("highlight_note=%zu|", hi).add(sanitize_single_line(hl.note)).ch('\n');
            }
        }
        if (!atomic_write_str(dst, f.str())) return false;
    }
    const bool ok = true;
    if (ok) {
        const bool started = (prog.progress_pct > 0 || prog.chapter_idx > 0 || prog.page_idx > 0 || prog.finished);
        uint64_t ts = prog.updated_ts;
        if (ts == 0 && started) {
            ts = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
                     std::chrono::system_clock::now().time_since_epoch())
                     .count());
        }
        uint64_t hsig = compute_hl_sig(prog);
        SummaryEntry se{
            prog.progress_pct, ts, static_cast<uint16_t>(prog.bookmarks.size()),
            prog.reading_seconds, static_cast<uint16_t>(prog.highlights.size()),
            started, prog.finished, true, prog.chapter_idx, prog.page_idx, hsig};
        if (!book_path.empty()) summary_cache_[hash_book_filename(book_path)] = se;
        const std::string stem = fs::path(dst).stem().string();
        if (!stem.empty()) summary_cache_[stem] = se;
    }
    return ok;
}

std::vector<GlobalHighlight> BookProgressStore::list_all_highlights(
    const std::unordered_map<std::string, std::pair<std::string, std::string>>& fallback_by_hash) const {
    std::vector<GlobalHighlight> out;
    std::error_code ec;
    fs::path dir = settings_dir_ + "/books";
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return out;

    std::error_code it_ec;
    auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, it_ec);
    for (; !it_ec && it != fs::directory_iterator(); it.increment(it_ec)) {
        std::error_code eec;
        if (!it->is_regular_file(eec) || eec) continue;
        if (it->path().extension() != ".pos") continue;

        BookProgress bp;
        if (!parse_pos_file(it->path().string(), bp) || bp.highlights.empty()) continue;

        std::string bpath = bp.book_path;
        std::string btitle = bp.book_title;
        if (bpath.empty() || btitle.empty()) {
            std::string stem = it->path().stem().string();
            auto it = fallback_by_hash.find(stem);
            if (it != fallback_by_hash.end()) {
                if (bpath.empty()) bpath = it->second.first;
                if (btitle.empty()) btitle = it->second.second;
            }
        }
        if (btitle.empty()) {
            btitle = bpath.empty() ? "Book" : fs::path(bpath).stem().string();
        }
        for (size_t i = 0; i < bp.highlights.size(); ++i) {
            GlobalHighlight gh;
            gh.book_path = bpath;
            gh.book_title = btitle;
            gh.pos_path = it->path().string();
            gh.chapter_idx = bp.highlights[i].chapter_idx;
            gh.page_idx = bp.highlights[i].page_idx;
            gh.highlight_idx = i;
            gh.updated_ts = bp.highlights[i].created_ts > 0 ? bp.highlights[i].created_ts : bp.updated_ts;
            gh.created_ts = bp.highlights[i].created_ts > 0 ? bp.highlights[i].created_ts : bp.updated_ts;
            gh.text = bp.highlights[i].text;
            gh.note = bp.highlights[i].note;
            gh.start_para = bp.highlights[i].start_para;
            gh.start_para_word = bp.highlights[i].start_para_word;
            gh.end_para = bp.highlights[i].end_para;
            gh.end_para_word = bp.highlights[i].end_para_word;
            out.push_back(std::move(gh));
        }
    }

    std::sort(out.begin(), out.end(), [](const GlobalHighlight& a, const GlobalHighlight& b) {
        if (a.updated_ts != b.updated_ts) return a.updated_ts > b.updated_ts;
        if (a.book_title != b.book_title) return a.book_title < b.book_title;
        return a.chapter_idx < b.chapter_idx;
    });
    return out;
}

bool BookProgressStore::remove_highlight(const std::string& book_path, size_t highlight_idx,
                                         uint64_t now_ts) const {
    if (book_path.empty()) return false;
    BookProgress bp;
    if (!load(book_path, bp) || highlight_idx >= bp.highlights.size()) return false;
    bp.highlights.erase(bp.highlights.begin() + static_cast<ptrdiff_t>(highlight_idx));
    const uint64_t fallback_ts = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
    bp.updated_ts = std::max(bp.updated_ts, now_ts > 0 ? now_ts : fallback_ts);
    return save(book_path, bp);
}

bool BookProgressStore::remove_highlight_match(const std::string& book_path, size_t fallback_idx,
                                               int chapter_idx, const std::string& text,
                                               const std::string& direct_pos_path,
                                               uint64_t now_ts) const {
    BookProgress bp;
    std::string target_pos;
    if (!direct_pos_path.empty() && parse_pos_file(direct_pos_path, bp)) {
        target_pos = direct_pos_path;
    } else if (!book_path.empty()) {
        std::string rec = record_path(book_path);
        if (parse_pos_file(rec, bp)) {
            target_pos = std::move(rec);
        } else {
            const std::string key = hash_book_filename(book_path);
            const std::string legacy_key = fnv1a_64_hex(fs::path(book_path).filename().string());
            if (legacy_key != key) {
                std::string legacy_path = settings_dir_ + "/books/" + legacy_key + ".pos";
                BookProgress legacy_bp;
                if (parse_pos_file(legacy_path, legacy_bp) &&
                    (legacy_bp.book_path.empty() || legacy_bp.book_path == book_path)) {
                    bp = std::move(legacy_bp);
                    target_pos = std::move(legacy_path);
                }
            }
        }
    }
    if (target_pos.empty()) return false;

    auto trim_ws = [](std::string s) {
        for (char& c : s) {
            if (c == '\n' || c == '\r' || c == '|') c = ' ';
        }
        while (!s.empty() && s.front() == ' ') s.erase(s.begin());
        while (!s.empty() && s.back() == ' ') s.pop_back();
        return s;
    };
    const std::string target = trim_ws(text);
    const std::string save_book_key = !book_path.empty() ? book_path : bp.book_path;
    bool modified = false;
    if (!target.empty()) {
        for (size_t i = 0; i < bp.highlights.size(); ++i) {
            if (chapter_idx >= 0 && bp.highlights[i].chapter_idx != chapter_idx) continue;
            if (trim_ws(bp.highlights[i].text) == target) {
                bp.highlights.erase(bp.highlights.begin() + static_cast<ptrdiff_t>(i));
                modified = true;
                break;
            }
        }
        if (!modified && target.size() >= 48) {
            const std::string pref = target.substr(0, 48);
            for (size_t i = 0; i < bp.highlights.size(); ++i) {
                if (chapter_idx >= 0 && bp.highlights[i].chapter_idx != chapter_idx) continue;
                const std::string cand = trim_ws(bp.highlights[i].text);
                if (cand.size() >= 48 &&
                    (cand.rfind(pref, 0) == 0 || target.rfind(cand.substr(0, 48), 0) == 0)) {
                    bp.highlights.erase(bp.highlights.begin() + static_cast<ptrdiff_t>(i));
                    modified = true;
                    break;
                }
            }
        }
        if (!modified) return false;
    } else {
        if (fallback_idx >= bp.highlights.size()) return false;
        bp.highlights.erase(bp.highlights.begin() + static_cast<ptrdiff_t>(fallback_idx));
    }
    const uint64_t fallback_ts = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
    bp.updated_ts = std::max(bp.updated_ts, now_ts > 0 ? now_ts : fallback_ts);
    const std::string canonical_pos = !save_book_key.empty() ? record_path(save_book_key) : target_pos;
    if (!save_to_path(canonical_pos, save_book_key, bp)) return false;
    if (canonical_pos != target_pos) {
        std::error_code ec;
        fs::remove(target_pos, ec);
    }
    if (!save_book_key.empty()) {
        (void)remove_matching_legacy_pos(settings_dir_, save_book_key, parse_pos_file);
    }
    return true;
}

bool BookProgressStore::remove_record(const std::string& book_path) const {
    if (book_path.empty()) return false;
    std::lock_guard<std::recursive_mutex> lk(mu_);
    summary_cache_[hash_book_filename(book_path)] = {0, 0, 0, 0, 0, false, false, false};
    std::error_code ec;
    bool removed = fs::remove(record_path(book_path), ec);
    if (remove_matching_legacy_pos(settings_dir_, book_path, parse_pos_file)) removed = true;
    return removed;
}

bool BookProgressStore::remove_record_and_sdr(const std::string& book_path) const {
    if (book_path.empty()) return false;
    bool removed = remove_record(book_path);
    std::error_code ec;
    std::string sdr_lua = koreader_sdr_metadata_path(book_path);
    fs::path sdr_dir = fs::path(sdr_lua).parent_path();
    if (!sdr_dir.empty() && sdr_dir.extension() == ".sdr" && fs::exists(sdr_dir, ec)) {
        if (fs::remove_all(sdr_dir, ec) > 0) removed = true;
    } else if (fs::exists(sdr_lua, ec)) {
        if (fs::remove(sdr_lua, ec)) removed = true;
    }
    return removed;
}

bool BookProgressStore::rename_record(const std::string& old_path, const std::string& new_path) const {
    if (old_path.empty() || new_path.empty() || old_path == new_path) return false;
    std::lock_guard<std::recursive_mutex> lk(mu_);
    BookProgress bp;
    if (!load(old_path, bp)) return false;
    bp.book_path = new_path;
    if (!save(new_path, bp)) return false;
    if (record_path(old_path) != record_path(new_path)) {
        summary_cache_[hash_book_filename(old_path)] = {0, 0, 0, 0, 0, false, false, false};
        std::error_code ec;
        fs::remove(record_path(old_path), ec);
    }
    return true;
}

bool BookProgressStore::export_my_clippings(const std::string& out_path) const {
    if (out_path.empty()) return false;
    std::error_code ec;
    fs::path p(out_path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::string tmp = out_path + ".tmp";
    size_t count = 0;
    {
        StrBuf out;
        fs::path dir = settings_dir_ + "/books";
        if (fs::exists(dir, ec) && fs::is_directory(dir, ec)) {
            std::error_code it_ec;
            auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, it_ec);
            for (; !it_ec && it != fs::directory_iterator(); it.increment(it_ec)) {
                std::error_code eec;
                if (!it->is_regular_file(eec) || eec || it->path().extension() != ".pos") continue;
                BookProgress bp;
                if (!parse_pos_file(it->path().string(), bp)) continue;
                std::string title = bp.book_title.empty() ? fs::path(bp.book_path).stem().string() : bp.book_title;
                if (title.empty()) title = "Book";
                for (const auto& hl : bp.highlights) {
                    out.add(title)
                       .fmt("\r\n- Your Highlight on Chapter %d | Page %d\r\n\r\n", hl.chapter_idx + 1, hl.page_idx + 1)
                       .add(hl.text).ch('\r').ch('\n');
                    if (!hl.note.empty()) {
                        out.add("Note: ").add(sanitize_single_line(hl.note)).add("\r\n");
                    }
                    out.add("==========\r\n");
                    ++count;
                }
                for (const auto& bm : bp.bookmarks) {
                    out.add(title)
                       .fmt("\r\n- Your Bookmark on Chapter %d | Page %d\r\n\r\n", bm.chapter_idx + 1, bm.page_idx + 1);
                    if (!bm.excerpt.empty()) out.add(bm.excerpt).add("\r\n");
                    out.add("==========\r\n");
                    ++count;
                }
            }
        }
        if (count == 0) {
            out.add("# No highlights or bookmarks yet.\r\n");
        }
        if (!write_file_str(tmp, out.str())) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    if (!atomic_replace_file(tmp, out_path)) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

bool BookProgressStore::sync_book_clippings_files(const std::string& sd_root, const std::string& book_path,
                                                  const BookProgress& prog) const {
    bool ok_txt = !sd_root.empty() && export_my_clippings(sd_root + "/My Clippings.txt");
    bool ok_sdr = !book_path.empty() && export_koreader_sdr(book_path, prog);
    return ok_txt || ok_sdr;
}

std::string BookProgressStore::koreader_sdr_metadata_path(const std::string& book_path) {
    fs::path bp(book_path);
    std::string ext = lower_ext(book_path);
    if (!ext.empty() && ext[0] == '.') ext = ext.substr(1);
    if (ext.empty()) ext = "epub";
    return (bp.parent_path() / (bp.stem().string() + ".sdr") / ("metadata." + ext + ".lua")).string();
}

static std::string lua_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '\\' || c == '"') { out.push_back('\\'); out.push_back(c); }
        else if (c == '\n') out += "\\n";
        else if (c != '\r') out.push_back(c);
    }
    return out;
}

static std::mutex& koreader_sdr_mutex() {
    static std::mutex s_mu;
    return s_mu;
}

bool BookProgressStore::export_koreader_sdr(const std::string& book_path, const BookProgress& prog) {
    if (book_path.empty()) return false;
    std::lock_guard<std::mutex> lock(koreader_sdr_mutex());
    std::string lua_path = koreader_sdr_metadata_path(book_path);
    std::error_code ec;
    fs::create_directories(fs::path(lua_path).parent_path(), ec);
    std::string tmp = lua_path + ".tmp";
    {
        StrBuf f;
        f.fmt("return {\n    [\"percent_finished\"] = %g,\n    [\"avocado_chapter\"] = %d,\n    [\"avocado_page\"] = %d,\n    [\"bookmarks\"] = {\n",
              static_cast<double>(prog.progress_pct) / 100.0, prog.chapter_idx, prog.page_idx);
        for (size_t i = 0; i < prog.bookmarks.size(); ++i) {
            const auto& bm = prog.bookmarks[i];
            f.fmt("        [%zu] = {\n            [\"chapter\"] = %d,\n            [\"page\"] = %d,\n            [\"text\"] = \"",
                  i + 1, bm.chapter_idx, bm.page_idx)
             .add(lua_escape(bm.excerpt)).add("\",\n        },\n");
        }
        f.add("    },\n    [\"highlight\"] = {\n");
        for (size_t i = 0; i < prog.highlights.size(); ++i) {
            const auto& hl = prog.highlights[i];
            f.fmt("        [%zu] = {\n            [\"chapter\"] = %d,\n            [\"page\"] = %d,\n            [\"text\"] = \"",
                  i + 1, hl.chapter_idx, hl.page_idx)
             .add(lua_escape(hl.text)).fmt("\",\n            [\"pos0\"] = \"ch%dp%d\",\n",
                                           hl.chapter_idx, hl.page_idx);
            if (!hl.note.empty()) {
                f.add("            [\"note\"] = \"").add(lua_escape(hl.note)).add("\",\n");
            }
            if (hl.start_para >= 0 && hl.end_para >= 0) {
                f.fmt("            [\"start_para\"] = %d,\n            [\"start_word\"] = %d,\n"
                      "            [\"end_para\"] = %d,\n            [\"end_word\"] = %d,\n",
                      hl.start_para, hl.start_para_word, hl.end_para, hl.end_para_word);
            }
            f.add("        },\n");
        }
        f.add("    },\n}\n");
        if (!write_file_str(tmp, f.str())) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    return atomic_replace_file(tmp, lua_path);
}

bool BookProgressStore::import_koreader_sdr(const std::string& book_path, BookProgress& prog) {
    if (book_path.empty()) return false;
    std::lock_guard<std::mutex> lock(koreader_sdr_mutex());
    std::string raw;
    if (!read_file_str(koreader_sdr_metadata_path(book_path), raw)) return false;
    bool in_hl = false;
    bool in_bm = false;
    Highlight cur_hl{};
    Bookmark cur_bm{};
    bool changed = false;

    auto extract_lua_str = [](const std::string& l, const char* key, std::string& out) -> bool {
        auto kp = l.find(key);
        if (kp == std::string::npos) return false;
        auto eq = l.find('=', kp + std::strlen(key));
        if (eq == std::string::npos) return false;
        auto q1 = l.find('"', eq + 1);
        if (q1 == std::string::npos) return false;
        out.clear();
        for (size_t i = q1 + 1; i < l.size(); ++i) {
            if (l[i] == '\\' && i + 1 < l.size()) {
                char n = l[++i];
                out.push_back(n == 'n' ? '\n' : n);
            } else if (l[i] == '"') {
                return true;
            } else {
                out.push_back(l[i]);
            }
        }
        return false;
    };
    auto extract_lua_int = [](const std::string& l, const char* key, int& out) -> bool {
        auto kp = l.find(key);
        if (kp == std::string::npos) return false;
        auto eq = l.find('=', kp);
        if (eq == std::string::npos) return false;
        out = std::atoi(l.c_str() + eq + 1);
        return true;
    };

    for_each_line(raw, [&](const std::string& line) {
        if (line.find("[\"highlight\"]") != std::string::npos) { in_hl = true; in_bm = false; return; }
        if (line.find("[\"bookmarks\"]") != std::string::npos) { in_bm = true; in_hl = false; return; }
        size_t a = 0;
        while (a < line.size() && (line[a] == ' ' || line[a] == '\t')) ++a;
        size_t b = line.size();
        while (b > a && (line[b - 1] == ' ' || line[b - 1] == '\t' || line[b - 1] == '\r')) --b;
        const std::string_view tline(line.data() + a, b - a);
        const bool is_entry_end = (tline == "}," || tline == "}");
        if (in_hl) {
            extract_lua_int(line, "[\"chapter\"]", cur_hl.chapter_idx);
            extract_lua_int(line, "[\"page\"]", cur_hl.page_idx);
            extract_lua_int(line, "[\"start_para\"]", cur_hl.start_para);
            extract_lua_int(line, "[\"start_word\"]", cur_hl.start_para_word);
            extract_lua_int(line, "[\"end_para\"]", cur_hl.end_para);
            extract_lua_int(line, "[\"end_word\"]", cur_hl.end_para_word);
            extract_lua_str(line, "[\"note\"]", cur_hl.note);
            std::string tx;
            if (extract_lua_str(line, "[\"text\"]", tx) && !tx.empty()) {
                cur_hl.text = tx;
            }
            if (is_entry_end) {
                if (!cur_hl.text.empty()) {
                    bool dup = false;
                    for (auto& existing : prog.highlights) {
                        if (existing.chapter_idx == cur_hl.chapter_idx && existing.text == cur_hl.text) {
                            if (existing.note.empty() && !cur_hl.note.empty()) {
                                existing.note = cur_hl.note;
                                changed = true;
                            }
                            if (existing.start_para < 0 && cur_hl.start_para >= 0) {
                                existing.start_para = cur_hl.start_para;
                                existing.start_para_word = cur_hl.start_para_word;
                                existing.end_para = cur_hl.end_para;
                                existing.end_para_word = cur_hl.end_para_word;
                                changed = true;
                            }
                            dup = true;
                            break;
                        }
                    }
                    if (!dup) { prog.highlights.push_back(cur_hl); changed = true; }
                    cur_hl = Highlight{};
                } else if (a <= 4) {
                    in_hl = false;
                }
            }
        } else if (in_bm) {
            extract_lua_int(line, "[\"chapter\"]", cur_bm.chapter_idx);
            extract_lua_int(line, "[\"page\"]", cur_bm.page_idx);
            std::string tx;
            if (extract_lua_str(line, "[\"text\"]", tx) && !tx.empty()) {
                cur_bm.excerpt = tx;
                bool dup = false;
                for (const auto& existing : prog.bookmarks) {
                    if (existing.chapter_idx == cur_bm.chapter_idx && existing.page_idx == cur_bm.page_idx) {
                        dup = true; break;
                    }
                }
                if (!dup) { prog.bookmarks.push_back(cur_bm); changed = true; }
                cur_bm = Bookmark{};
            }
        }
    });
    return changed;
}

}  // namespace avocado

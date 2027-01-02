#include "avocado/engine/epub/epub_book.h"
#include "avocado/engine/epub/epub_internal.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/book_cache.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <string_view>
#include <unordered_map>

namespace fs = std::filesystem;

namespace avocado {

using namespace epub_internal;

void BookDocument::close() {
    zip_.close();
    open_ = false;
    suspended_for_sleep_ = false;
    meta_ = BookMeta{};
    opf_dir_.clear();
    spine_hrefs_.clear();
    chapter_bytes_.clear();
    toc_.clear();
    txt_chapters_.clear();
    centered_classes_.clear();
    right_classes_.clear();
}

void BookDocument::suspend_for_sleep() {
    if (!open_) return;
    if (meta_.is_epub) zip_.close_file_only();
    suspended_for_sleep_ = true;
}

bool BookDocument::resume_from_sleep() {
    if (!open_) return false;
    if (!suspended_for_sleep_) return true;
    suspended_for_sleep_ = false;
    if (meta_.is_epub && !zip_.reopen_file_only(meta_.path)) {
        return false;
    }
    return true;
}

void extract_series_meta(const std::string& opf, BookMeta& meta, const std::string& path) {
    std::string_view sv(opf);
    std::string epub3_series;
    std::string epub3_pos;
    size_t pos = 0;
    while ((pos = sv.find('<', pos)) != std::string_view::npos) {
        size_t gt = sv.find('>', pos + 1);
        if (gt == std::string_view::npos) break;
        std::string_view tag = trim_sv(sv.substr(pos + 1, gt - pos - 1));
        pos = gt + 1;
        if (!iequals_ascii(tag.substr(0, std::min<size_t>(4, tag.size())), "meta")) continue;
        std::string_view mname = get_attr_sv(tag, "name");
        if (iequals_ascii(mname, "calibre:series")) {
            meta.series = trim(get_attr(tag, "content"));
        } else if (iequals_ascii(mname, "calibre:series_index")) {
            meta.series_index = std::strtof(get_attr(tag, "content").c_str(), nullptr);
        } else {
            std::string_view prop = get_attr_sv(tag, "property");
            if (iequals_ascii(prop, "belongs-to-collection") || iequals_ascii(prop, "group-position")) {
                size_t close = sv.find("</", pos);
                if (close != std::string_view::npos) {
                    std::string val = trim(decode_entities(sv.substr(pos, close - pos)));
                    if (iequals_ascii(prop, "belongs-to-collection") && epub3_series.empty()) {
                        epub3_series = std::move(val);
                    } else if (iequals_ascii(prop, "group-position") && epub3_pos.empty()) {
                        epub3_pos = std::move(val);
                    }
                }
            }
        }
    }
    if (meta.series.empty() && !epub3_series.empty()) {
        meta.series = std::move(epub3_series);
        if (!epub3_pos.empty()) meta.series_index = std::strtof(epub3_pos.c_str(), nullptr);
    }
    if (meta.series.empty()) {
        std::string fs_s;
        float fs_i = 0.0f;
        if (parse_series_from_name(meta.title, fs_s, fs_i) || parse_series_from_name(path, fs_s, fs_i)) {
            meta.series = std::move(fs_s);
            meta.series_index = fs_i;
        }
    }
}

bool BookDocument::open(const std::string& path, const std::string& cache_dir) {
    close();
    meta_.path = path;
    std::string ext = lower_ascii(fs::path(path).extension().string());
    if (ext == ".epub") return open_epub(path, cache_dir);
    return open_txt(path);
}

bool BookDocument::open_txt(const std::string& path) {
    std::string raw;
    if (!read_file_str(path, raw)) return false;
    meta_.is_epub = false;
    fallback_title_from_filename(meta_, path);

    std::vector<Paragraph> paras;
    std::string buf;
    auto push_buf = [&]() {
        std::string t = trim(buf);
        if (!t.empty()) {
            Paragraph p;
            p.text = std::move(t);
            paras.push_back(std::move(p));
        }
        buf.clear();
    };
    for_each_line(raw, [&](const std::string& line) {
        if (trim(line).empty()) {
            push_buf();
        } else {
            if (!buf.empty()) buf.push_back(' ');
            buf += trim(line);
        }
    });
    push_buf();
    if (paras.empty()) {
        Paragraph p;
        p.text = "(Empty document)";
        paras.push_back(std::move(p));
    }
    uint32_t txt_bytes = 0;
    for (const auto& p : paras) txt_bytes += static_cast<uint32_t>(p.text.size());
    txt_chapters_.push_back(std::move(paras));
    spine_hrefs_.push_back("chapter_0");
    chapter_bytes_.push_back(std::max<uint32_t>(256u, txt_bytes));
    toc_.push_back({meta_.title, 0, ""});
    open_ = true;
    return true;
}

void populate_opf_meta(const std::string& opf, const std::string& path, BookMeta& meta) {
    meta.title = strip_inner_tags(extract_xml_tag_text(opf, "dc:title"));
    meta.author = extract_primary_author(opf);
    meta.genres = extract_subjects(opf);
    meta.language = extract_xml_tag_text(opf, "dc:language");
    meta.publisher = strip_inner_tags(extract_xml_tag_text(opf, "dc:publisher"));
    std::string dt = strip_inner_tags(extract_xml_tag_text(opf, "dc:date"));
    if (dt.size() >= 4 && std::isdigit(static_cast<unsigned char>(dt[0]))) meta.publish_year = dt.substr(0, 4);
    std::string id = strip_inner_tags(extract_xml_tag_text(opf, "dc:identifier"));
    if (id.rfind("urn:isbn:", 0) == 0) id = id.substr(9);
    if (id.rfind("isbn:", 0) == 0) id = id.substr(5);
    meta.isbn = id;
    std::string desc = strip_inner_tags(extract_xml_tag_text(opf, "dc:description"));
    if (desc.size() > 1400) desc.resize(1400);
    meta.description = std::move(desc);
    fallback_title_from_filename(meta, path);
    extract_series_meta(opf, meta, path);
}

bool BookDocument::open_epub(const std::string& path, const std::string& cache_dir) {
    uint64_t fsize = 0;
    int64_t fmtime = 0;
    if (!cache_dir.empty()) {
        (void)file_sig_stat(path, fsize, fmtime);
        EpubIndexData idx;
        if (fsize > 0 && load_epub_index(cache_dir, path, fsize, fmtime, idx) &&
            zip_.open_indexed(path, idx.zip_entries)) {
            meta_.is_epub = true;
            meta_.title = std::move(idx.title);
            meta_.author = std::move(idx.author);
            meta_.series = std::move(idx.series);
            meta_.series_index = idx.series_index;
            meta_.language = std::move(idx.language);
            meta_.cover_href = std::move(idx.cover_href);
            opf_dir_ = std::move(idx.opf_dir);
            spine_hrefs_ = std::move(idx.spine_hrefs);
            chapter_bytes_ = std::move(idx.chapter_bytes);
            toc_ = std::move(idx.toc);
            centered_classes_.insert(idx.centered_classes.begin(), idx.centered_classes.end());
            right_classes_.insert(idx.right_classes.begin(), idx.right_classes.end());
            open_ = true;
            return true;
        }
    }

    if (!zip_.open(path)) return false;
    meta_.is_epub = true;

    std::string opf_path = find_opf_path_in_zip(zip_);
    std::string opf;
    if (opf_path.empty() || !zip_.read_entry(opf_path, opf)) {
        close();
        return false;
    }

    opf_dir_ = dir_of(opf_path);
    populate_opf_meta(opf, path, meta_);

    // Parse manifest items, cover id, and spine order
    std::unordered_map<std::string, std::string> id_to_href;
    std::string cover_id;
    std::string ncx_href;
    std::string nav_href;
    std::vector<std::string> css_hrefs;

    std::string_view opf_sv(opf);
    size_t pos = 0;
    while ((pos = opf_sv.find('<', pos)) != std::string_view::npos) {
        size_t gt = opf_sv.find('>', pos + 1);
        if (gt == std::string_view::npos) break;
        std::string_view tag = trim_sv(opf_sv.substr(pos + 1, gt - pos - 1));
        pos = gt + 1;
        if (tag.empty() || tag[0] == '/' || tag[0] == '!' || tag[0] == '?') continue;

        size_t ne = 0;
        while (ne < tag.size() && !is_ascii_space(static_cast<unsigned char>(tag[ne])) && tag[ne] != '/') ++ne;
        std::string_view tname = tag.substr(0, ne);

        if (iequals_ascii(tname, "meta") && iequals_ascii(get_attr_sv(tag, "name"), "cover")) {
            cover_id = get_attr(tag, "content");
        } else if (iequals_ascii(tname, "item")) {
            std::string id = get_attr(tag, "id");
            std::string href = get_attr(tag, "href");
            std::string_view props = get_attr_sv(tag, "properties");
            std::string_view media = get_attr_sv(tag, "media-type");
            if (!id.empty() && !href.empty()) {
                std::string full = normalize_zip_path(opf_dir_, href);
                id_to_href.emplace(std::move(id), full);
                if (contains_ci(props, "cover-image")) meta_.cover_href = full;
                if (contains_ci(props, "nav")) nav_href = full;
                if (iequals_ascii(media, "application/x-dtbncx+xml")) ncx_href = std::move(full);
                else if (iequals_ascii(media, "text/css") ||
                         (full.size() > 4 && iequals_ascii(std::string_view(full).substr(full.size() - 4), ".css"))) {
                    css_hrefs.push_back(full);
                }
            }
        } else if (iequals_ascii(tname, "itemref")) {
            std::string idref = get_attr(tag, "idref");
            auto it = id_to_href.find(idref);
            if (it != id_to_href.end()) spine_hrefs_.push_back(it->second);
        }
    }

    if (meta_.cover_href.empty() && !cover_id.empty()) {
        auto it = id_to_href.find(cover_id);
        if (it != id_to_href.end()) meta_.cover_href = it->second;
    }
    // Fallback 1: any image in manifest/zip whose path contains "cover"
    if (meta_.cover_href.empty()) {
        for (const auto& kv : id_to_href) {
            std::string lp = lower_ascii(kv.second);
            if ((lp.find("cover") != std::string::npos || lower_ascii(kv.first).find("cover") != std::string::npos) &&
                (lp.size() > 4 && (lp.rfind(".jpg") == lp.size() - 4 || lp.rfind(".png") == lp.size() - 4 ||
                                   (lp.size() > 5 && lp.rfind(".jpeg") == lp.size() - 5)))) {
                meta_.cover_href = kv.second;
                break;
            }
        }
    }
    // Fallback 2: check first spine page for an <img> / <image> cover reference
    if (meta_.cover_href.empty() && !spine_hrefs_.empty()) {
        std::string first_html;
        if (zip_.read_entry(spine_hrefs_[0], first_html)) {
            std::string_view fh(first_html);
            size_t ipos = find_ci(fh, "<img");
            if (ipos == std::string_view::npos) ipos = find_ci(fh, "<image");
            if (ipos != std::string_view::npos) {
                size_t gt = fh.find('>', ipos);
                if (gt != std::string_view::npos) {
                    std::string_view tag = fh.substr(ipos, gt - ipos);
                    std::string src = get_attr(tag, "src");
                    if (src.empty()) src = get_attr(tag, "xlink:href");
                    if (src.empty()) src = get_attr(tag, "href");
                    if (!src.empty()) {
                        std::string cand = normalize_zip_path(dir_of(spine_hrefs_[0]), src);
                        if (zip_.has_entry(cand)) meta_.cover_href = cand;
                    }
                }
            }
        }
    }

    if (spine_hrefs_.empty()) {
        close();
        return false;
    }

    chapter_bytes_.clear();
    chapter_bytes_.reserve(spine_hrefs_.size());
    for (const auto& href : spine_hrefs_) {
        chapter_bytes_.push_back(std::max<uint32_t>(256u, zip_.entry_uncomp_size(href)));
    }

    // Extract text-align: center/right CSS classes (capped at 256 KB total)
    size_t css_bytes = 0;
    for (const auto& chref : css_hrefs) {
        if (css_bytes >= 256 * 1024) break;
        std::string css;
        if (zip_.read_entry(chref, css)) {
            css_bytes += css.size();
            if (css_bytes <= 256 * 1024) {
                parse_css_alignments(css, centered_classes_, right_classes_);
            }
        }
    }

    parse_toc(ncx_href, nav_href);
    if (!cache_dir.empty() && fsize > 0) {
        EpubIndexData idx;
        idx.file_size = fsize;
        idx.mtime = fmtime;
        idx.opf_dir = opf_dir_;
        idx.title = meta_.title;
        idx.author = meta_.author;
        idx.series = meta_.series;
        idx.series_index = meta_.series_index;
        idx.language = meta_.language;
        idx.cover_href = meta_.cover_href;
        idx.spine_hrefs = spine_hrefs_;
        idx.chapter_bytes = chapter_bytes_;
        idx.toc = toc_;
        idx.centered_classes.assign(centered_classes_.begin(), centered_classes_.end());
        idx.right_classes.assign(right_classes_.begin(), right_classes_.end());
        auto names = zip_.list_entries();
        idx.zip_entries.reserve(names.size());
        for (const auto& n : names) {
            ZipEntry ze{};
            if (zip_.get_entry(n, ze)) idx.zip_entries.emplace_back(n, ze);
        }
        save_epub_index(cache_dir, path, idx);
    }
    open_ = true;
    return true;
}

void BookDocument::parse_toc(const std::string& ncx_href, const std::string& nav_href) {
    std::unordered_map<std::string, int> href_to_idx;
    for (int i = 0; i < static_cast<int>(spine_hrefs_.size()); ++i) {
        href_to_idx[spine_hrefs_[i]] = i;
    }

    // Prefer EPUB 2 toc.ncx if present (zero-copy string_view scan)
    std::string ncx;
    if (!ncx_href.empty() && zip_.read_entry(ncx_href, ncx)) {
        std::string ncx_dir = dir_of(ncx_href);
        std::string_view nsv(ncx);
        size_t pos = 0;
        while ((pos = find_ci(nsv, "<navpoint", pos)) != std::string_view::npos) {
            size_t next_np = find_ci(nsv, "<navpoint", pos + 9);
            size_t close_np = find_ci(nsv, "</navpoint>", pos);
            size_t end_slice = std::min(next_np, close_np);
            if (end_slice == std::string_view::npos) end_slice = nsv.size();
            std::string_view chunk = nsv.substr(pos, end_slice - pos);

            std::string label = extract_xml_tag_text(chunk, "text");
            size_t cpos = find_ci(chunk, "<content");
            if (!label.empty() && cpos != std::string_view::npos) {
                size_t cgt = chunk.find('>', cpos);
                if (cgt != std::string_view::npos) {
                    std::string src = get_attr(chunk.substr(cpos, cgt - cpos), "src");
                    std::string full, frag;
                    split_href_and_fragment(ncx_dir, src, full, frag);
                    auto it = href_to_idx.find(full);
                    if (it != href_to_idx.end()) {
                        toc_.push_back({std::move(label), it->second, std::move(frag)});
                    }
                }
            }
            pos += 9;
        }
    }

    // Fallback to EPUB 3 nav.xhtml if toc.ncx yielded nothing
    std::string nav;
    if (toc_.empty() && !nav_href.empty() && zip_.read_entry(nav_href, nav)) {
        std::string nav_dir = dir_of(nav_href);
        std::string_view nsv(nav);
        size_t pos = 0;
        while ((pos = find_ci(nsv, "<a", pos)) != std::string_view::npos) {
            if (pos + 2 >= nsv.size() || !is_ascii_space(static_cast<unsigned char>(nsv[pos + 2]))) {
                pos += 2;
                continue;
            }
            size_t gt = nsv.find('>', pos);
            size_t end = (gt != std::string_view::npos) ? find_ci(nsv, "</a>", gt) : std::string_view::npos;
            if (gt == std::string_view::npos || end == std::string_view::npos) break;
            std::string href = get_attr(nsv.substr(pos, gt - pos), "href");
            std::string label = std::string(trim_sv(decode_entities(nsv.substr(gt + 1, end - gt - 1))));
            std::string full, frag;
            split_href_and_fragment(nav_dir, href, full, frag);
            auto it = href_to_idx.find(full);
            if (!label.empty() && it != href_to_idx.end()) {
                toc_.push_back({std::move(label), it->second, std::move(frag)});
            }
            pos = end + 4;
        }
    }

    if (toc_.empty()) {
        const int lim = std::min<int>(static_cast<int>(spine_hrefs_.size()), 1024);
        for (int i = 0; i < lim; ++i) {
            toc_.push_back({"Section " + std::to_string(i + 1), i, ""});
        }
    }
}

bool BookDocument::load_chapter(int chapter_idx, std::vector<Paragraph>& out) const {
    out.clear();
    if (!open_ || chapter_idx < 0 || chapter_idx >= chapter_count()) return false;
    if (!meta_.is_epub) {
        out = txt_chapters_[static_cast<size_t>(chapter_idx)];
        return true;
    }
    const std::string& ch_href = spine_hrefs_[static_cast<size_t>(chapter_idx)];
    std::string html;
    if (!zip_.read_entry(ch_href, html)) return false;
    parse_xhtml_to_paragraphs(html, dir_of(ch_href), centered_classes_, right_classes_, out);
    if (out.empty()) {
        Paragraph p;
        p.text = "(Cover / Image Section)";
        p.is_heading = true;
        out.push_back(std::move(p));
    }
    return true;
}

int BookDocument::find_chapter_by_href(const std::string& resolved_href) const {
    if (!open_ || resolved_href.empty()) return -1;
    for (int i = 0; i < static_cast<int>(spine_hrefs_.size()); ++i) {
        if (spine_hrefs_[static_cast<size_t>(i)] == resolved_href) return i;
    }
    for (int i = 0; i < static_cast<int>(spine_hrefs_.size()); ++i) {
        if (iequals_ascii(spine_hrefs_[static_cast<size_t>(i)], resolved_href)) return i;
    }
    return -1;
}

bool BookDocument::resolve_footnote(int cur_chapter, const std::string& target_href,
                                    const std::string& fragment, std::string& out_title,
                                    std::string& out_body, int& out_chapter_idx,
                                    int& out_para_idx,
                                    const std::vector<Paragraph>* cur_chapter_paras) const {
    out_title.clear();
    out_body.clear();
    out_chapter_idx = -1;
    out_para_idx = -1;
    if (!open_ || fragment.empty()) return false;

    int target_ch = target_href.empty() ? cur_chapter : find_chapter_by_href(target_href);
    if (target_ch < 0 || target_ch >= chapter_count()) return false;

    std::vector<Paragraph> loaded;
    const std::vector<Paragraph>* paras_ptr = nullptr;
    if (target_ch == cur_chapter && cur_chapter_paras && !cur_chapter_paras->empty()) {
        paras_ptr = cur_chapter_paras;
    } else {
        if (!load_chapter(target_ch, loaded)) return false;
        paras_ptr = &loaded;
    }

    const auto& paras = *paras_ptr;
    int found = -1;
    for (int i = 0; i < static_cast<int>(paras.size()); ++i) {
        for (const auto& aid : paras[static_cast<size_t>(i)].anchor_ids) {
            if (aid == fragment) { found = i; break; }
        }
        if (found >= 0) break;
    }
    if (found < 0) {
        for (int i = 0; i < static_cast<int>(paras.size()); ++i) {
            for (const auto& aid : paras[static_cast<size_t>(i)].anchor_ids) {
                if (iequals_ascii(aid, fragment)) { found = i; break; }
            }
            if (found >= 0) break;
        }
    }
    if (found < 0) return false;

    std::string body = paras[static_cast<size_t>(found)].text;
    // Append up to 2 short continuation paragraphs that don't start a new footnote anchor
    for (int k = 1; k <= 2 && found + k < static_cast<int>(paras.size()); ++k) {
        const auto& next_p = paras[static_cast<size_t>(found + k)];
        if (next_p.text.empty() || !next_p.anchor_ids.empty()) break;
        if (body.size() >= 180) break;
        if (!body.empty()) body.push_back('\n');
        body += next_p.text;
    }
    if (body.size() > 900) {
        size_t cut = 897;
        while (cut > 0 && (static_cast<unsigned char>(body[cut]) & 0xC0) == 0x80) --cut;
        body.resize(cut);
        body += "\xe2\x80\xa6";
    }
    out_title = "Footnote";
    out_body = std::move(body);
    out_chapter_idx = target_ch;
    out_para_idx = found;
    return !out_body.empty();
}

bool BookDocument::read_cover(std::vector<uint8_t>& out_bytes) const {
    out_bytes.clear();
    if (!open_ || !meta_.is_epub || meta_.cover_href.empty()) return false;
    return zip_.read_entry(meta_.cover_href, out_bytes);
}

bool BookDocument::read_resource(const std::string& zip_path, std::vector<uint8_t>& out_bytes) const {
    out_bytes.clear();
    if (!open_ || !meta_.is_epub || zip_path.empty()) return false;
    return zip_.read_entry(zip_path, out_bytes);
}

bool BookDocument::read_resource_prefix(const std::string& zip_path, std::vector<uint8_t>& out_bytes, size_t max_bytes) const {
    out_bytes.clear();
    if (!open_ || !meta_.is_epub || zip_path.empty()) return false;
    return zip_.read_entry_prefix(zip_path, out_bytes, max_bytes);
}

void BookDocument::search_text(const std::string& query, std::vector<BookSearchHit>& out,
                               int max_hits) const {
    out.clear();
    if (!open_ || query.empty() || max_hits <= 0) return;
    std::string lq = lower_ascii(trim(query));
    if (lq.empty()) return;

    // Pick longest contiguous ASCII alphanumeric word (>=4 chars) as safe raw XHTML pre-filter.
    // Using tok.substr(1) when >=5 chars still matches drop-cap tags like <span>H</span>ello.
    std::string_view probe_tok;
    if (meta_.is_epub && lq.find('&') == std::string::npos) {
        size_t i = 0;
        while (i < lq.size()) {
            while (i < lq.size() && lq[i] == ' ') ++i;
            size_t st = i;
            bool pure_alnum = true;
            while (i < lq.size() && lq[i] != ' ') {
                unsigned char c = static_cast<unsigned char>(lq[i]);
                if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) pure_alnum = false;
                ++i;
            }
            if (pure_alnum && (i - st) >= 4) {
                std::string_view tok(lq.data() + st, i - st);
                if (tok.size() > probe_tok.size()) probe_tok = tok;
            }
        }
        if (probe_tok.size() >= 5) probe_tok.remove_prefix(1);
    }

    // Build quick chapter index -> TOC title lookup
    std::unordered_map<int, std::string> ch_titles;
    for (const auto& t : toc_) {
        if (ch_titles.find(t.chapter_idx) == ch_titles.end()) ch_titles[t.chapter_idx] = t.title;
    }

    std::vector<Paragraph> paras;
    std::string raw_html;
    const int n_ch = chapter_count();
    for (int ch = 0; ch < n_ch && static_cast<int>(out.size()) < max_hits; ++ch) {
        const std::vector<Paragraph>* paras_ptr = nullptr;
        if (!meta_.is_epub) {
            paras_ptr = &txt_chapters_[static_cast<size_t>(ch)];
        } else {
            const std::string& ch_href = spine_hrefs_[static_cast<size_t>(ch)];
            if (!zip_.read_entry(ch_href, raw_html)) continue;
            if (!probe_tok.empty() && find_ci(raw_html, probe_tok) == std::string_view::npos) {
                continue;
            }
            paras.clear();
            parse_xhtml_to_paragraphs(raw_html, dir_of(ch_href), centered_classes_, right_classes_, paras);
            if (paras.empty()) continue;
            paras_ptr = &paras;
        }
        const auto& ch_paras = *paras_ptr;
        for (int pi = 0; pi < static_cast<int>(ch_paras.size()) && static_cast<int>(out.size()) < max_hits; ++pi) {
            const auto& p = ch_paras[static_cast<size_t>(pi)];
            size_t pos = find_ci(p.text, lq);
            if (pos == std::string_view::npos) continue;

            // Extract clean UTF-8-safe snippet around match
            size_t start = (pos > 28) ? (pos - 28) : 0;
            while (start > 0 && (static_cast<unsigned char>(p.text[start]) & 0xC0) == 0x80) --start;
            size_t end = std::min(p.text.size(), pos + lq.size() + 68);
            while (end < p.text.size() && (static_cast<unsigned char>(p.text[end]) & 0xC0) == 0x80) ++end;

            BookSearchHit hit;
            hit.chapter_idx = ch;
            hit.para_idx = pi;
            auto tit = ch_titles.find(ch);
            hit.chapter_title = (tit != ch_titles.end()) ? tit->second : ("Chapter " + std::to_string(ch + 1));
            hit.snippet = (start > 0 ? "…" : "") + p.text.substr(start, end - start) +
                          (end < p.text.size() ? "…" : "");
            out.push_back(std::move(hit));
        }
    }
}

// Fast metadata-only probe: reads ONLY container.xml + OPF <metadata> for EPUBs
// (skips manifest/spine/NCX/nav) and filename + 6-line header peek for TXT.
BookMeta BookDocument::probe_meta(const std::string& path) {
    BookMeta m;
    m.path = path;
    std::string ext = lower_ascii(fs::path(path).extension().string());
    if (ext == ".epub") {
        m.is_epub = true;
        ZipReader z;
        if (z.open(path)) {
            std::string opf_path = find_opf_path_in_zip(z);
            std::string opf;
            if (!opf_path.empty() && z.read_entry(opf_path, opf)) {
                populate_opf_meta(opf, path, m);
                return m;
            }
        }
        fallback_title_from_filename(m, path);
        parse_series_from_name(m.title, m.series, m.series_index);
        return m;
    }

    m.is_epub = false;
    fallback_title_from_filename(m, path);
    if (m.author == "Unknown Author") {
        std::string hint = peek_txt_author_hint(path);
        if (!hint.empty()) m.author = std::move(hint);
    }
    parse_series_from_name(m.title, m.series, m.series_index);
    return m;
}

bool BookDocument::extract_cover_bytes(const std::string& path, std::vector<uint8_t>& out_bytes) {
    out_bytes.clear();
    const std::string ext = lower_ascii(fs::path(path).extension().string());
    if (ext != ".epub") return false;
    ZipReader z;
    if (!z.open(path)) return false;
    const std::string opf_path = find_opf_path_in_zip(z);
    std::string opf;
    if (opf_path.empty() || !z.read_entry(opf_path, opf)) return false;

    const std::string opf_dir = dir_of(opf_path);
    std::unordered_map<std::string, std::string> id_to_href;
    std::string cover_id;
    std::string cover_href;
    std::string first_spine_href;

    std::string_view opf_sv(opf);
    size_t pos = 0;
    while ((pos = opf_sv.find('<', pos)) != std::string_view::npos) {
        size_t gt = opf_sv.find('>', pos + 1);
        if (gt == std::string_view::npos) break;
        std::string_view tag = trim_sv(opf_sv.substr(pos + 1, gt - pos - 1));
        pos = gt + 1;
        if (tag.empty() || tag[0] == '/' || tag[0] == '!' || tag[0] == '?') continue;
        size_t ne = 0;
        while (ne < tag.size() && !is_ascii_space(static_cast<unsigned char>(tag[ne])) && tag[ne] != '/') ++ne;
        std::string_view tname = tag.substr(0, ne);
        if (iequals_ascii(tname, "meta") && iequals_ascii(get_attr_sv(tag, "name"), "cover")) {
            cover_id = get_attr(tag, "content");
        } else if (iequals_ascii(tname, "item")) {
            std::string id = get_attr(tag, "id");
            std::string href = get_attr(tag, "href");
            if (!id.empty() && !href.empty()) {
                std::string full = normalize_zip_path(opf_dir, href);
                if (cover_href.empty() && contains_ci(get_attr_sv(tag, "properties"), "cover-image")) {
                    cover_href = full;
                }
                id_to_href.emplace(std::move(id), std::move(full));
            }
        } else if (first_spine_href.empty() && iequals_ascii(tname, "itemref")) {
            auto it = id_to_href.find(get_attr(tag, "idref"));
            if (it != id_to_href.end()) first_spine_href = it->second;
        }
    }

    if (cover_href.empty() && !cover_id.empty()) {
        auto it = id_to_href.find(cover_id);
        if (it != id_to_href.end()) cover_href = it->second;
    }
    if (cover_href.empty()) {
        for (const auto& kv : id_to_href) {
            std::string lp = lower_ascii(kv.second);
            if ((lp.find("cover") != std::string::npos || lower_ascii(kv.first).find("cover") != std::string::npos) &&
                (lp.size() > 4 && (lp.rfind(".jpg") == lp.size() - 4 || lp.rfind(".png") == lp.size() - 4 ||
                                   (lp.size() > 5 && lp.rfind(".jpeg") == lp.size() - 5)))) {
                cover_href = kv.second;
                break;
            }
        }
    }
    if (cover_href.empty() && !first_spine_href.empty()) {
        std::string first_html;
        if (z.read_entry(first_spine_href, first_html)) {
            std::string_view fh(first_html);
            size_t ipos = find_ci(fh, "<img");
            if (ipos == std::string_view::npos) ipos = find_ci(fh, "<image");
            if (ipos != std::string_view::npos) {
                size_t gt = fh.find('>', ipos);
                if (gt != std::string_view::npos) {
                    std::string_view tag = fh.substr(ipos, gt - ipos);
                    std::string src = get_attr(tag, "src");
                    if (src.empty()) src = get_attr(tag, "xlink:href");
                    if (src.empty()) src = get_attr(tag, "href");
                    if (!src.empty()) {
                        std::string cand = normalize_zip_path(dir_of(first_spine_href), src);
                        if (z.has_entry(cand)) cover_href = std::move(cand);
                    }
                }
            }
        }
    }
    if (cover_href.empty()) return false;
    return z.read_entry(cover_href, out_bytes);
}

}  // namespace avocado

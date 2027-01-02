#include "avocado/engine/epub/epub_internal.h"
#include "avocado/core/avocado_util.h"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace avocado::epub_internal {

std::string url_decode_sv(std::string_view s) {
    return url_decode(s, false);
}

bool is_external_href(std::string_view href) {
    static constexpr std::string_view kSchemes[] = {
        "http:", "https:", "mailto:", "tel:", "javascript:"
    };
    std::string_view t = trim_sv(href);
    for (auto sc : kSchemes) {
        if (t.size() >= sc.size() && iequals_ascii(t.substr(0, sc.size()), sc)) return true;
    }
    return false;
}

void split_href_and_fragment(const std::string& chapter_dir, std::string_view raw_href,
                             std::string& out_href, std::string& out_frag) {
    out_href.clear();
    out_frag.clear();
    std::string_view t = trim_sv(raw_href);
    if (t.empty() || is_external_href(t)) return;
    size_t hash = t.find('#');
    std::string_view file_part = (hash == std::string_view::npos) ? t : t.substr(0, hash);
    if (hash != std::string_view::npos) {
        out_frag = url_decode_sv(t.substr(hash + 1));
    }
    std::string_view clean_file = trim_sv(file_part);
    if (!clean_file.empty()) {
        size_t q = clean_file.find('?');
        if (q != std::string_view::npos) clean_file = clean_file.substr(0, q);
        if (!clean_file.empty()) out_href = normalize_zip_path(chapter_dir, std::string(clean_file));
    }
}

void add_unique_anchor(std::vector<std::string>& vec, const std::string& id) {
    if (id.empty()) return;
    if (std::find(vec.begin(), vec.end(), id) == vec.end()) vec.push_back(id);
}

size_t count_space_words(std::string_view s) {
    size_t count = 0;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && s[i] == ' ') ++i;
        if (i >= s.size()) break;
        ++count;
        while (i < s.size() && s[i] != ' ') ++i;
    }
    return count;
}

bool is_footnote_marker_text(std::string_view txt, bool& out_bracketed_digits) {
    out_bracketed_digits = false;
    std::string_view t = trim_sv(txt);
    if (t.empty() || t.size() > 10) return false;
    if (t == "*" || t == "**" || t == "\xe2\x80\xa0" || t == "\xe2\x80\xa1") return true;
    bool open_b = (t.front() == '[' && t.back() == ']');
    bool open_p = (t.front() == '(' && t.back() == ')');
    std::string_view inner = (open_b || open_p) ? trim_sv(t.substr(1, t.size() - 2)) : t;
    if (inner.empty() || inner.size() > 4) return false;
    for (unsigned char c : inner) {
        if (!std::isdigit(c)) return false;
    }
    if (open_b) out_bracketed_digits = true;
    return true;
}

bool classify_footnote_link(std::string_view link_text, std::string_view epub_type,
                            std::string_view role, std::string_view cls,
                            std::string_view target_href, std::string_view fragment,
                            bool inside_sup) {
    if (fragment.empty()) return false;
    if (contains_ci(epub_type, "noteref") || contains_ci(role, "noteref") ||
        contains_ci(cls, "noteref") || contains_ci(cls, "footnote") ||
        contains_ci(cls, "endnote")) {
        return true;
    }
    std::string_view t = trim_sv(link_text);
    if (inside_sup && !t.empty() && t.size() <= 10) return true;
    bool bracketed_digits = false;
    if (is_footnote_marker_text(t, bracketed_digits)) {
        if (bracketed_digits) return true;
        if (contains_ci(fragment, "fn") || contains_ci(fragment, "note") ||
            contains_ci(fragment, "en") || contains_ci(fragment, "ftn") ||
            contains_ci(target_href, "note") || contains_ci(target_href, "fn")) {
            return true;
        }
    }
    return false;
}

struct RawLinkSpan {
    size_t start_byte = 0;
    size_t end_byte = 0;
    std::string target_href;
    std::string fragment;
    std::string epub_type;
    std::string role;
    std::string cls;
    bool inside_sup = false;
};

void parse_xhtml_to_paragraphs(const std::string& html, const std::string& chapter_dir,
                               const std::unordered_set<std::string>& global_centered,
                               const std::unordered_set<std::string>& global_right,
                               std::vector<Paragraph>& out) {
    out.clear();
    std::string_view hview(html);

    // Parse inline <style> blocks if present in this chapter
    std::unordered_set<std::string> local_centered;
    std::unordered_set<std::string> local_right;
    const std::unordered_set<std::string>* centered_ptr = &global_centered;
    const std::unordered_set<std::string>* right_ptr = &global_right;
    size_t spos = find_ci(hview, "<style");
    if (spos != std::string_view::npos) {
        local_centered = global_centered;
        local_right = global_right;
        while (spos != std::string_view::npos) {
            size_t sgt = hview.find('>', spos);
            if (sgt == std::string_view::npos) break;
            size_t send = find_ci(hview, "</style>", sgt + 1);
            if (send == std::string_view::npos) break;
            parse_css_alignments(hview.substr(sgt + 1, send - sgt - 1), local_centered, local_right);
            spos = find_ci(hview, "<style", send + 8);
        }
        centered_ptr = &local_centered;
        right_ptr = &local_right;
    }

    // Advance past comments, <head>, <script>, and <style> before locating real <body>
    size_t pos = 0;
    {
        size_t p = 0;
        while (p < hview.size()) {
            size_t lt = hview.find('<', p);
            if (lt == std::string_view::npos) break;
            if (hview.compare(lt, 4, "<!--") == 0) {
                size_t ce = hview.find("-->", lt + 4);
                p = (ce == std::string_view::npos) ? hview.size() : (ce + 3);
                continue;
            }
            size_t gt = hview.find('>', lt + 1);
            if (gt == std::string_view::npos) break;
            std::string_view rt = trim_sv(hview.substr(lt + 1, gt - lt - 1));
            if (!rt.empty() && rt[0] != '!' && rt[0] != '?' && rt[0] != '/') {
                size_t ne = 0;
                while (ne < rt.size() && !is_ascii_space(static_cast<unsigned char>(rt[ne])) && rt[ne] != '/') {
                    ++ne;
                }
                std::string_view nm = rt.substr(0, ne);
                if (iequals_ascii(nm, "body")) {
                    pos = gt + 1;
                    break;
                }
                if (rt.back() != '/' &&
                    (iequals_ascii(nm, "head") || iequals_ascii(nm, "script") || iequals_ascii(nm, "style"))) {
                    std::string close_pat = "</" + std::string(nm);
                    size_t cpos = find_ci(hview, close_pat, gt + 1);
                    if (cpos != std::string_view::npos) {
                        size_t cgt = hview.find('>', cpos + close_pat.size());
                        if (cgt != std::string_view::npos) {
                            p = cgt + 1;
                            continue;
                        }
                    }
                }
            }
            p = gt + 1;
        }
    }

    Paragraph cur;
    cur.text.reserve(256);
    std::vector<std::string> pending_anchor_ids;
    std::vector<RawLinkSpan> raw_links;
    bool in_link = false;
    RawLinkSpan active_link;
    int sup_depth = 0;
    bool in_skip = false;
    std::string_view skip_tag;
    bool last_space = true;
    int center_depth = 0;
    // Inherited alignment stack for nested <div> / <blockquote>: 0=inherit, 1=center, 2=right, 3=left
    std::vector<uint8_t> container_align;
    auto inherited_align = [&]() -> uint8_t {
        if (center_depth > 0) return 1;
        for (auto it = container_align.rbegin(); it != container_align.rend(); ++it) {
            if (*it != 0) return *it;
        }
        return 0;
    };

    auto apply_inherited = [&]() {
        uint8_t ia = inherited_align();
        if (ia == 1) cur.align_center = true;
        else if (ia == 2) cur.align_right = true;
        else if (ia == 3) cur.align_left_explicit = true;
    };

    auto flush = [&]() {
        if (in_link) {
            if (cur.text.size() > active_link.start_byte) {
                RawLinkSpan piece = active_link;
                piece.end_byte = cur.text.size();
                raw_links.push_back(std::move(piece));
            }
            active_link.start_byte = 0;
        }
        std::string_view tv = trim_sv(cur.text);
        if (tv.empty()) {
            // Preserve empty anchor ids (e.g. <p id="filepos10016"></p><p>Chapter 1</p>)
            for (const auto& aid : cur.anchor_ids) add_unique_anchor(pending_anchor_ids, aid);
            cur.text.clear();
            cur.anchor_ids.clear();
            cur.links.clear();
            cur.is_heading = false;
            cur.is_rtl = false;
            cur.align_right = false;
            cur.align_center = false;
            cur.align_left_explicit = false;
            raw_links.clear();
            last_space = true;
            return;
        }
        // Attach any carried-over empty-block anchors ahead of this paragraph's own anchors
        if (!pending_anchor_ids.empty()) {
            std::vector<std::string> merged;
            merged.reserve(pending_anchor_ids.size() + cur.anchor_ids.size());
            for (const auto& aid : pending_anchor_ids) add_unique_anchor(merged, aid);
            for (const auto& aid : cur.anchor_ids) add_unique_anchor(merged, aid);
            cur.anchor_ids.swap(merged);
            pending_anchor_ids.clear();
        }
        std::string raw_text = std::move(cur.text);
        size_t lead = 0;
        while (lead < raw_text.size() && is_ascii_space(static_cast<unsigned char>(raw_text[lead]))) ++lead;
        size_t tail = raw_text.size();
        while (tail > lead && is_ascii_space(static_cast<unsigned char>(raw_text[tail - 1]))) --tail;

        const bool has_amp = (std::string_view(raw_text).substr(lead, tail - lead).find('&') != std::string_view::npos);
        if (has_amp) {
            cur.text = std::string(trim_sv(decode_entities(std::string_view(raw_text).substr(lead, tail - lead))));
        } else {
            cur.text = raw_text.substr(lead, tail - lead);
        }

        if (!cur.text.empty() && !raw_links.empty()) {
            const size_t total_words = count_space_words(cur.text);
            if (total_words > 0) {
                // Sort by start_byte and scan prefix once in O(N) total instead of O(links * len).
                if (raw_links.size() > 1) {
                    std::stable_sort(raw_links.begin(), raw_links.end(), [](const RawLinkSpan& a, const RawLinkSpan& b) {
                        return a.start_byte < b.start_byte;
                    });
                }
                size_t scan_pos = lead;
                size_t cur_words = 0;
                bool prev_was_space = true;
                auto advance_to = [&](size_t target) {
                    if (target <= scan_pos) return;
                    std::string_view slice(raw_text.data() + scan_pos, target - scan_pos);
                    std::string decoded = has_amp ? decode_entities(slice) : std::string();
                    std::string_view eff = has_amp ? std::string_view(decoded) : slice;
                    for (unsigned char c : eff) {
                        if (is_ascii_space(c)) {
                            prev_was_space = true;
                        } else if (prev_was_space) {
                            ++cur_words;
                            prev_was_space = false;
                        }
                    }
                    scan_pos = target;
                };
                for (const auto& rl : raw_links) {
                    size_t sb = std::clamp(rl.start_byte, lead, tail);
                    size_t eb = std::clamp(rl.end_byte, lead, tail);
                    while (sb < eb && is_ascii_space(static_cast<unsigned char>(raw_text[sb]))) ++sb;
                    while (eb > sb && is_ascii_space(static_cast<unsigned char>(raw_text[eb - 1]))) --eb;
                    if (sb >= eb) continue;

                    advance_to(sb);
                    size_t sw = cur_words;
                    if (!prev_was_space && sw > 0) --sw;

                    std::string_view lnk_raw(raw_text.data() + sb, eb - sb);
                    std::string lnk_dec = has_amp ? decode_entities(lnk_raw) : std::string(lnk_raw);
                    size_t lw = count_space_words(lnk_dec);
                    if (lw == 0 || sw >= total_words) continue;
                    size_t ew = std::min(total_words - 1, sw + lw - 1);

                    InlineLink il;
                    il.start_word = static_cast<uint16_t>(std::min<size_t>(sw, 65535));
                    il.end_word = static_cast<uint16_t>(std::min<size_t>(ew, 65535));
                    il.target_href = rl.target_href;
                    il.fragment = rl.fragment;
                    il.is_footnote = classify_footnote_link(
                        lnk_dec, rl.epub_type, rl.role, rl.cls,
                        rl.target_href, rl.fragment, rl.inside_sup);
                    cur.links.push_back(std::move(il));
                }
            }
        }
        if (!cur.text.empty()) out.push_back(std::move(cur));
        cur.text.clear();
        cur.anchor_ids.clear();
        cur.links.clear();
        cur.is_heading = false;
        cur.is_rtl = false;
        cur.align_right = false;
        cur.align_center = false;
        cur.align_left_explicit = false;
        raw_links.clear();
        last_space = true;
    };

    while (pos < hview.size()) {
        if (in_skip) {
            size_t lt = hview.find("</", pos);
            if (lt == std::string_view::npos) break;
            size_t gt = hview.find('>', lt + 2);
            if (gt == std::string_view::npos) break;
            std::string_view cname = trim_sv(hview.substr(lt + 2, gt - lt - 2));
            if (iequals_ascii(cname, skip_tag)) {
                in_skip = false;
                pos = gt + 1;
            } else {
                pos = lt + 2;
            }
            continue;
        }
        if (hview[pos] == '<') {
            if (hview.compare(pos, 4, "<!--") == 0) {
                size_t cend = hview.find("-->", pos + 4);
                if (cend == std::string_view::npos) break;
                pos = cend + 3;
                continue;
            }
            size_t gt = hview.find('>', pos + 1);
            if (gt == std::string_view::npos) break;
            std::string_view raw_tag = trim_sv(hview.substr(pos + 1, gt - pos - 1));
            pos = gt + 1;

            if (raw_tag.empty() || raw_tag[0] == '!' || raw_tag[0] == '?') continue;

            bool closing = (raw_tag[0] == '/');
            bool self_closing = (!closing && raw_tag.back() == '/');
            size_t ns = closing ? 1 : 0;
            size_t ne = ns;
            while (ne < raw_tag.size() && !is_ascii_space(static_cast<unsigned char>(raw_tag[ne])) &&
                   raw_tag[ne] != '/') {
                ++ne;
            }
            std::string_view name = raw_tag.substr(ns, ne - ns);

            if (!closing && !self_closing &&
                (iequals_ascii(name, "script") || iequals_ascii(name, "style") ||
                 iequals_ascii(name, "head") || iequals_ascii(name, "title"))) {
                in_skip = true;
                skip_tag = name;
                continue;
            }

            if (!closing && (iequals_ascii(name, "img") || iequals_ascii(name, "image"))) {
                std::string src = get_attr(raw_tag, "src");
                if (src.empty()) src = get_attr(raw_tag, "xlink:href");
                if (src.empty()) src = get_attr(raw_tag, "href");
                if (!src.empty()) {
                    std::string resolved = normalize_zip_path(chapter_dir, src);
                    if (!resolved.empty()) {
                        bool keep_center = cur.align_center;
                        bool keep_right = cur.align_right;
                        bool keep_left = cur.align_left_explicit;
                        bool keep_rtl = cur.is_rtl;
                        bool keep_head = cur.is_heading;
                        flush();
                        Paragraph img_p;
                        img_p.image_href = std::move(resolved);
                        out.push_back(std::move(img_p));
                        cur.align_center = keep_center;
                        cur.align_right = keep_right;
                        cur.align_left_explicit = keep_left;
                        cur.is_rtl = keep_rtl;
                        cur.is_heading = keep_head;
                    }
                }
                continue;
            }
            if (iequals_ascii(name, "br")) {
                bool keep_center = cur.align_center;
                bool keep_right = cur.align_right;
                bool keep_left = cur.align_left_explicit;
                bool keep_rtl = cur.is_rtl;
                bool keep_head = cur.is_heading;
                flush();
                cur.align_center = keep_center;
                cur.align_right = keep_right;
                cur.align_left_explicit = keep_left;
                cur.is_rtl = keep_rtl;
                cur.is_heading = keep_head;
                continue;
            }
            if (iequals_ascii(name, "center")) {
                flush();
                if (!closing) ++center_depth;
                else if (center_depth > 0) --center_depth;
                apply_inherited();
                continue;
            }
            if (iequals_ascii(name, "sup")) {
                if (!closing) {
                    if (!self_closing) {
                        ++sup_depth;
                        if (in_link) active_link.inside_sup = true;
                    }
                    std::string id = get_attr(raw_tag, "id");
                    if (!id.empty()) add_unique_anchor(cur.anchor_ids, id);
                } else if (sup_depth > 0) {
                    --sup_depth;
                }
                continue;
            }
            if (iequals_ascii(name, "a")) {
                if (!closing) {
                    std::string id = get_attr(raw_tag, "id");
                    if (id.empty()) id = get_attr(raw_tag, "name");
                    if (!id.empty()) add_unique_anchor(cur.anchor_ids, id);

                    if (!self_closing) {
                        std::string raw_href = get_attr(raw_tag, "href");
                        if (!raw_href.empty()) {
                            std::string th, frag;
                            split_href_and_fragment(chapter_dir, raw_href, th, frag);
                            if (!th.empty() || !frag.empty()) {
                                in_link = true;
                                active_link = RawLinkSpan{};
                                active_link.start_byte = cur.text.size();
                                active_link.target_href = std::move(th);
                                active_link.fragment = std::move(frag);
                                active_link.epub_type = get_attr(raw_tag, "epub:type");
                                active_link.role = get_attr(raw_tag, "role");
                                active_link.cls = get_attr(raw_tag, "class");
                                active_link.inside_sup = (sup_depth > 0);
                            }
                        }
                    }
                } else if (in_link) {
                    if (cur.text.size() > active_link.start_byte) {
                        active_link.end_byte = cur.text.size();
                        raw_links.push_back(std::move(active_link));
                    }
                    active_link = RawLinkSpan{};
                    in_link = false;
                }
                continue;
            }
            if (iequals_ascii(name, "span")) {
                if (!closing) {
                    std::string id = get_attr(raw_tag, "id");
                    if (!id.empty()) add_unique_anchor(cur.anchor_ids, id);
                }
                continue;
            }
            // Fast skip for remaining inline tags — zero allocs!
            if (iequals_ascii(name, "em") || iequals_ascii(name, "i") ||
                iequals_ascii(name, "b") || iequals_ascii(name, "strong") ||
                iequals_ascii(name, "sub")) {
                continue;
            }
            bool is_heading = (iequals_ascii(name, "h1") || iequals_ascii(name, "h2") ||
                               iequals_ascii(name, "h3") || iequals_ascii(name, "h4") ||
                               iequals_ascii(name, "h5") || iequals_ascii(name, "h6"));
            bool is_container = iequals_ascii(name, "div") || iequals_ascii(name, "blockquote") ||
                                iequals_ascii(name, "aside") || iequals_ascii(name, "section") ||
                                iequals_ascii(name, "article") || iequals_ascii(name, "header") ||
                                iequals_ascii(name, "footer") || iequals_ascii(name, "figure") ||
                                iequals_ascii(name, "dl") || iequals_ascii(name, "dd");
            bool is_block = is_heading || is_container || iequals_ascii(name, "p") ||
                            iequals_ascii(name, "pre") || iequals_ascii(name, "figcaption") ||
                            iequals_ascii(name, "li") || iequals_ascii(name, "tr") ||
                            iequals_ascii(name, "dt");
            if (is_block) {
                flush();
                if (closing) {
                    if (is_container && !container_align.empty()) container_align.pop_back();
                    apply_inherited();
                } else {
                    std::string id = get_attr(raw_tag, "id");
                    if (!id.empty()) add_unique_anchor(cur.anchor_ids, id);

                    cur.is_heading = is_heading;
                    std::string_view dir = get_attr_sv(raw_tag, "dir");
                    std::string_view style = get_attr_sv(raw_tag, "style");
                    std::string_view align_attr = get_attr_sv(raw_tag, "align");
                    std::string_view cls_attr = get_attr_sv(raw_tag, "class");

                    bool style_right = false, style_center = false, style_left = false;
                    if (!style.empty()) {
                        size_t tp = 0;
                        while ((tp = find_ci(style, "text-align", tp)) != std::string_view::npos) {
                            tp += 10;
                            while (tp < style.size() && is_ascii_space(static_cast<unsigned char>(style[tp]))) ++tp;
                            if (tp < style.size() && style[tp] == ':') {
                                ++tp;
                                while (tp < style.size() && is_ascii_space(static_cast<unsigned char>(style[tp]))) ++tp;
                                std::string_view rest = style.substr(tp);
                                style_right = rest.size() >= 5 && iequals_ascii(rest.substr(0, 5), "right");
                                style_center = !style_right && rest.size() >= 6 && iequals_ascii(rest.substr(0, 6), "center");
                                style_left = !style_right && !style_center && rest.size() >= 4 &&
                                             iequals_ascii(rest.substr(0, 4), "left");
                            }
                        }
                    }
                    bool exp_right = style_right ||
                                     iequals_ascii(align_attr, "right") ||
                                     match_class_attr(cls_attr, *right_ptr, false);
                    bool exp_center = style_center ||
                                      iequals_ascii(align_attr, "center") ||
                                      match_class_attr(cls_attr, *centered_ptr, true);
                    bool exp_left = style_left || iequals_ascii(align_attr, "left");

                    cur.is_rtl = iequals_ascii(dir, "rtl");
                    uint8_t self_align = 0;
                    if (cur.is_rtl || exp_right) {
                        cur.align_right = true;
                        self_align = 2;
                    } else if (exp_left) {
                        cur.align_left_explicit = true;
                        self_align = 3;
                    } else if (exp_center) {
                        cur.align_center = true;
                        self_align = 1;
                    } else {
                        uint8_t ia = inherited_align();
                        if (ia == 1) cur.align_center = true;
                        else if (ia == 2) cur.align_right = true;
                        else if (ia == 3) cur.align_left_explicit = true;
                        else if (is_heading) cur.align_center = true;
                    }
                    if (is_container && !self_closing) container_align.push_back(self_align);
                    if (self_closing) {
                        cur.is_heading = false;
                        cur.is_rtl = false;
                        cur.align_center = false;
                        cur.align_right = false;
                        cur.align_left_explicit = false;
                        apply_inherited();
                    }
                }
            }
            continue;
        }

        char ch = hview[pos++];
        if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
            if (!last_space) {
                cur.text.push_back(' ');
                last_space = true;
            }
        } else {
            cur.text.push_back(ch);
            last_space = false;
        }
    }
    flush();
}

}  // namespace avocado::epub_internal

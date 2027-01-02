#include "avocado/engine/epub/epub_internal.h"
#include "avocado/core/avocado_util.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <string_view>
#include <unordered_map>

namespace fs = std::filesystem;

namespace avocado::epub_internal {
unsigned char ascii_lower(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c + 32) : c;
}

bool is_ascii_space(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

std::string_view trim_sv(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && is_ascii_space(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && is_ascii_space(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool iequals_ascii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (ascii_lower(static_cast<unsigned char>(a[i])) !=
            ascii_lower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

size_t find_ci(std::string_view hay, std::string_view needle, size_t start) {
    if (needle.empty()) return start;
    if (start >= hay.size() || needle.size() > hay.size() - start) return std::string_view::npos;
    const unsigned char first = ascii_lower(static_cast<unsigned char>(needle[0]));
    const size_t limit = hay.size() - needle.size();
    for (size_t i = start; i <= limit; ++i) {
        if (ascii_lower(static_cast<unsigned char>(hay[i])) != first) continue;
        bool match = true;
        for (size_t j = 1; j < needle.size(); ++j) {
            if (ascii_lower(static_cast<unsigned char>(hay[i + j])) !=
                ascii_lower(static_cast<unsigned char>(needle[j]))) {
                match = false;
                break;
            }
        }
        if (match) return i;
    }
    return std::string_view::npos;
}

bool contains_ci(std::string_view hay, std::string_view needle) {
    return find_ci(hay, needle) != std::string_view::npos;
}

std::string trim(const std::string& s) {
    return std::string(trim_sv(s));
}

std::string normalize_zip_path(const std::string& base_dir, const std::string& href) {
    std::string clean = href;
    auto hash = clean.find('#');
    if (hash != std::string::npos) clean.resize(hash);
    auto q = clean.find('?');
    if (q != std::string::npos) clean.resize(q);

    // URL-decode %XX (preserve literal '+' in ZIP entry names)
    std::string dec = url_decode(clean, false);

    std::string joined = (!base_dir.empty() && !dec.empty() && dec[0] != '/')
                             ? (base_dir + "/" + dec)
                             : dec;
    // Resolve "." and ".." segments
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= joined.size()) {
        size_t slash = joined.find('/', start);
        std::string seg = (slash == std::string::npos) ? joined.substr(start)
                                                       : joined.substr(start, slash - start);
        if (seg == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!seg.empty() && seg != ".") {
            parts.push_back(std::move(seg));
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    std::string res;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) res.push_back('/');
        res += parts[i];
    }
    return res;
}

std::string dir_of(const std::string& p) {
    auto slash = p.rfind('/');
    return (slash == std::string::npos) ? "" : p.substr(0, slash);
}

void append_utf8(std::string& out, uint32_t cp) {
    append_utf8_cp(out, cp);
}

std::string decode_entities(std::string_view in) {
    // Fast path: zero extra allocations when no '&' entity exists
    if (in.find('&') == std::string_view::npos) return std::string(in);
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '&') {
            auto semi = in.find(';', i + 1);
            if (semi != std::string_view::npos && semi - i <= 12) {
                std::string_view ent = in.substr(i + 1, semi - i - 1);
                if (ent == "amp") out.push_back('&');
                else if (ent == "lt") out.push_back('<');
                else if (ent == "gt") out.push_back('>');
                else if (ent == "quot") out.push_back('"');
                else if (ent == "apos") out.push_back('\'');
                else if (ent == "nbsp" || ent == "ensp" || ent == "emsp") out.push_back(' ');
                else if (ent == "mdash") append_utf8(out, 0x2014);
                else if (ent == "ndash") append_utf8(out, 0x2013);
                else if (ent == "rsquo" || ent == "lsquo") out.push_back('\'');
                else if (ent == "rdquo" || ent == "ldquo") out.push_back('"');
                else if (ent == "hellip") out += "...";
                else if (ent == "zwj") append_utf8(out, 0x200D);
                else if (ent == "zwnj") append_utf8(out, 0x200C);
                else if (!ent.empty() && ent[0] == '#') {
                    char num_buf[16];
                    size_t nlen = std::min(ent.size() - 1, sizeof(num_buf) - 1);
                    ent.copy(num_buf, nlen, 1);
                    num_buf[nlen] = '\0';
                    uint32_t cp = 0;
                    if (nlen > 1 && (num_buf[0] == 'x' || num_buf[0] == 'X')) {
                        cp = static_cast<uint32_t>(std::strtoul(num_buf + 1, nullptr, 16));
                    } else {
                        cp = static_cast<uint32_t>(std::strtoul(num_buf, nullptr, 10));
                    }
                    if (cp == 160) out.push_back(' ');
                    else if (cp > 0) append_utf8(out, cp);
                } else {
                    out.append(in.data() + i, semi - i + 1);
                }
                i = semi;
                continue;
            }
        }
        out.push_back(in[i]);
    }
    return out;
}

std::string_view get_attr_sv(std::string_view tag, std::string_view attr_name) {
    // Walk attributes left-to-right so quoted values cannot mimic separate attr= pairs.
    size_t i = 0;
    while (i < tag.size() && !is_ascii_space(static_cast<unsigned char>(tag[i]))) ++i;
    while (i < tag.size()) {
        while (i < tag.size() && (is_ascii_space(static_cast<unsigned char>(tag[i])) || tag[i] == '/')) ++i;
        if (i >= tag.size()) break;
        size_t ns = i;
        while (i < tag.size() && tag[i] != '=' && !is_ascii_space(static_cast<unsigned char>(tag[i])) && tag[i] != '/') {
            ++i;
        }
        std::string_view aname = tag.substr(ns, i - ns);
        while (i < tag.size() && is_ascii_space(static_cast<unsigned char>(tag[i]))) ++i;
        if (i >= tag.size() || tag[i] != '=') continue;
        ++i;
        while (i < tag.size() && is_ascii_space(static_cast<unsigned char>(tag[i]))) ++i;
        if (i >= tag.size()) break;
        std::string_view val;
        char q = tag[i];
        if (q == '"' || q == '\'') {
            size_t end = tag.find(q, i + 1);
            if (end == std::string_view::npos) break;
            val = tag.substr(i + 1, end - i - 1);
            i = end + 1;
        } else {
            size_t vs = i;
            while (i < tag.size() && !is_ascii_space(static_cast<unsigned char>(tag[i]))) ++i;
            val = tag.substr(vs, i - vs);
        }
        if (iequals_ascii(aname, attr_name)) return val;
    }
    return {};
}

std::string get_attr(std::string_view tag, std::string_view attr_name) {
    std::string_view v = get_attr_sv(tag, attr_name);
    return v.empty() ? std::string() : decode_entities(v);
}

std::string extract_xml_tag_text(std::string_view xml, std::string_view tag_name) {
    char open_buf[48];
    char close_buf[48];
    if (tag_name.size() + 4 >= sizeof(open_buf)) return "";
    open_buf[0] = '<';
    tag_name.copy(open_buf + 1, tag_name.size());
    std::string_view open_pat(open_buf, tag_name.size() + 1);

    close_buf[0] = '<';
    close_buf[1] = '/';
    tag_name.copy(close_buf + 2, tag_name.size());
    close_buf[tag_name.size() + 2] = '>';
    std::string_view close_pat(close_buf, tag_name.size() + 3);

    size_t pos = 0;
    while ((pos = find_ci(xml, open_pat, pos)) != std::string_view::npos) {
        size_t after = pos + open_pat.size();
        if (after < xml.size() && xml[after] != '>' && xml[after] != '/' &&
            !is_ascii_space(static_cast<unsigned char>(xml[after]))) {
            pos = after;
            continue;
        }
        size_t gt = xml.find('>', pos);
        if (gt == std::string_view::npos) return "";
        if (gt > pos && xml[gt - 1] == '/') return "";
        size_t end = find_ci(xml, close_pat, gt + 1);
        if (end == std::string_view::npos) return "";
        return std::string(trim_sv(decode_entities(xml.substr(gt + 1, end - gt - 1))));
    }
    return "";
}

void parse_css_alignments(std::string_view css,
                          std::unordered_set<std::string>& centered,
                          std::unordered_set<std::string>& right) {
    // Strip /* ... */ comments while handling @media/{...} wrapper braces cleanly.
    std::string clean;
    clean.reserve(css.size());
    for (size_t i = 0; i < css.size(); ++i) {
        if (css[i] == '/' && i + 1 < css.size() && css[i + 1] == '*') {
            size_t cend = css.find("*/", i + 2);
            if (cend == std::string_view::npos) break;
            i = cend + 1;
            clean.push_back(' ');
        } else {
            clean.push_back(css[i]);
        }
    }

    size_t pos = 0;
    while (pos < clean.size()) {
        size_t open = clean.find('{', pos);
        size_t close_outer = clean.find('}', pos);
        if (close_outer != std::string_view::npos && (open == std::string_view::npos || close_outer < open)) {
            pos = close_outer + 1;
            continue;
        }
        if (open == std::string_view::npos) break;

        std::string_view sel = trim_sv(std::string_view(clean).substr(pos, open - pos));
        // Conditional / wrapper at-rules (@media, @supports, @layer, @document): step into inner rules.
        if (!sel.empty() && sel[0] == '@' && find_ci(sel, "@page") != 0) {
            pos = open + 1;
            continue;
        }

        // Find matching closing '}' respecting nested braces.
        int depth = 1;
        size_t end = open + 1;
        while (end < clean.size() && depth > 0) {
            if (clean[end] == '{') ++depth;
            else if (clean[end] == '}') --depth;
            if (depth > 0) ++end;
        }
        if (depth != 0) break;

        std::string_view body = std::string_view(clean).substr(open + 1, end - open - 1);
        pos = end + 1;

        size_t ta = find_ci(body, "text-align");
        if (ta == std::string_view::npos) continue;
        size_t colon = body.find(':', ta + 10);
        if (colon == std::string_view::npos) continue;
        size_t semi = body.find(';', colon + 1);
        std::string_view val = trim_sv(body.substr(colon + 1,
            (semi == std::string_view::npos) ? (body.size() - colon - 1) : (semi - colon - 1)));
        bool is_center = (find_ci(val, "center") == 0);
        bool is_right = (find_ci(val, "right") == 0);
        if (!is_center && !is_right) continue;

        // Extract .classname tokens
        for (size_t i = 0; i < sel.size(); ++i) {
            if (sel[i] != '.') continue;
            size_t j = i + 1;
            while (j < sel.size()) {
                unsigned char c = static_cast<unsigned char>(sel[j]);
                if (std::isalnum(c) || c == '-' || c == '_') ++j;
                else break;
            }
            if (j > i + 1) {
                std::string cls = lower_ascii(sel.substr(i + 1, j - i - 1));
                if (is_center) centered.insert(std::move(cls));
                else right.insert(std::move(cls));
            }
            i = j;
        }
    }
}

bool is_builtin_center_class(std::string_view cls) {
    static constexpr std::string_view kCenterTokens[] = {
        "center", "centered", "title", "chapter", "chapter-title", "chaptitle",
        "subtitle", "cn", "ct", "heading", "epigraph"
    };
    for (auto tok : kCenterTokens) {
        if (iequals_ascii(cls, tok)) return true;
    }
    return false;
}

bool match_class_attr(std::string_view class_attr,
                      const std::unordered_set<std::string>& set,
                      bool check_builtin_center) {
    if (class_attr.empty() || (!check_builtin_center && set.empty())) return false;
    std::string low;
    size_t i = 0;
    while (i < class_attr.size()) {
        while (i < class_attr.size() && is_ascii_space(static_cast<unsigned char>(class_attr[i]))) ++i;
        size_t j = i;
        while (j < class_attr.size() && !is_ascii_space(static_cast<unsigned char>(class_attr[j]))) ++j;
        if (j > i) {
            std::string_view tok = class_attr.substr(i, j - i);
            if (check_builtin_center && is_builtin_center_class(tok)) return true;
            if (!set.empty()) {
                low.resize(tok.size());
                for (size_t k = 0; k < tok.size(); ++k) {
                    unsigned char uc = static_cast<unsigned char>(tok[k]);
                    low[k] = static_cast<char>((uc >= 'A' && uc <= 'Z') ? (uc + 32) : uc);
                }
                if (set.count(low) > 0) return true;
            }
        }
        i = j;
    }
    return false;
}

std::string normalize_space(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    bool in_ws = true;
    for (unsigned char c : s) {
        if (std::isspace(c)) {
            if (!in_ws) {
                out.push_back(' ');
                in_ws = true;
            }
        } else {
            out.push_back(static_cast<char>(c));
            in_ws = false;
        }
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::string strip_inner_tags(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    bool in_tag = false;
    for (char c : s) {
        if (c == '<') in_tag = true;
        else if (c == '>') in_tag = false;
        else if (!in_tag) out.push_back(c);
    }
    return normalize_space(decode_entities(out));
}

// Extract clean primary author from OPF <metadata> (handles multiple <dc:creator>,
// opf:role="aut", namespace-less <creator>, and entity/whitespace normalization).
std::string extract_primary_author(const std::string& opf) {
    const std::string_view opf_sv(opf);
    size_t meta_s = find_ci(opf_sv, "<metadata");
    size_t meta_e = (meta_s != std::string_view::npos) ? find_ci(opf_sv, "</metadata>", meta_s) : std::string_view::npos;
    const std::string_view scope = (meta_s != std::string_view::npos && meta_e != std::string_view::npos)
                                       ? opf_sv.substr(meta_s, meta_e - meta_s)
                                       : opf_sv;

    std::string first_any;
    std::string explicit_aut;

    static constexpr struct { std::string_view open; std::string_view close; } kTags[] = {
        {"<dc:creator", "</dc:creator>"},
        {"<creator", "</creator>"},
    };
    for (const auto& t : kTags) {
        size_t pos = 0;
        while ((pos = find_ci(scope, t.open, pos)) != std::string_view::npos) {
            size_t after = pos + t.open.size();
            if (after < scope.size() && scope[after] != '>' && !is_ascii_space(static_cast<unsigned char>(scope[after]))) {
                pos = after;
                continue;
            }
            size_t gt = scope.find('>', pos);
            if (gt == std::string_view::npos) break;
            size_t end = find_ci(scope, t.close, gt + 1);
            if (end == std::string_view::npos) break;

            std::string_view open_tag = scope.substr(pos, gt - pos);
            std::string val = strip_inner_tags(std::string(scope.substr(gt + 1, end - gt - 1)));
            if (!val.empty()) {
                if (first_any.empty()) first_any = val;
                std::string_view role = get_attr_sv(open_tag, "opf:role");
                if (role.empty()) role = get_attr_sv(open_tag, "role");
                if (iequals_ascii(role, "aut") && explicit_aut.empty()) explicit_aut = val;
            }
            pos = end + t.close.size();
        }
        if (!explicit_aut.empty() || !first_any.empty()) break;
    }
    return !explicit_aut.empty() ? explicit_aut : first_any;
}

std::string extract_subjects(const std::string& opf) {
    const std::string_view opf_sv(opf);
    size_t meta_s = find_ci(opf_sv, "<metadata");
    size_t meta_e = (meta_s != std::string_view::npos) ? find_ci(opf_sv, "</metadata>", meta_s) : std::string_view::npos;
    const std::string_view scope = (meta_s != std::string_view::npos && meta_e != std::string_view::npos)
                                       ? opf_sv.substr(meta_s, meta_e - meta_s)
                                       : opf_sv;
    std::string out;
    std::unordered_set<std::string> seen;
    static constexpr struct { std::string_view open; std::string_view close; } kTags[] = {
        {"<dc:subject", "</dc:subject>"},
        {"<subject", "</subject>"},
    };
    for (const auto& t : kTags) {
        size_t pos = 0;
        while ((pos = find_ci(scope, t.open, pos)) != std::string_view::npos) {
            size_t after = pos + t.open.size();
            if (after < scope.size() && scope[after] != '>' &&
                !is_ascii_space(static_cast<unsigned char>(scope[after]))) {
                pos = after;
                continue;
            }
            size_t gt = scope.find('>', pos);
            if (gt == std::string_view::npos) break;
            size_t end = find_ci(scope, t.close, gt + 1);
            if (end == std::string_view::npos) break;
            std::string val = strip_inner_tags(std::string(scope.substr(gt + 1, end - gt - 1)));
            for (char& ch : val) {
                if (ch == ',' || ch == '\t') ch = ' ';
            }
            val = normalize_space(val);
            if (!val.empty() && val.size() <= 40 && seen.insert(lower_ascii(val)).second) {
                if (!out.empty()) out += ", ";
                out += val;
                if (out.size() >= 120) {
                    size_t cut = 120;
                    while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0u) == 0x80u) {
                        --cut;
                    }
                    return out.substr(0, cut);
                }
            }
            pos = end + t.close.size();
        }
        if (!out.empty()) break;
    }
    return out;
}

std::string find_opf_path_in_zip(const ZipReader& zip) {
    std::string container;
    if (zip.read_entry("META-INF/container.xml", container)) {
        auto rf = container.find("full-path=");
        if (rf != std::string::npos) {
            size_t tag_start = container.rfind('<', rf);
            size_t tag_end = container.find('>', rf);
            if (tag_start != std::string::npos && tag_end != std::string::npos) {
                std::string p = get_attr(container.substr(tag_start, tag_end - tag_start), "full-path");
                if (!p.empty()) return p;
            }
        }
    }
    for (const auto& e : zip.list_entries()) {
        if (lower_ascii(fs::path(e).extension().string()) == ".opf") return e;
    }
    return "";
}

std::string peek_txt_author_hint(const std::string& path) {
    std::FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return "";
    char buf[1024];
    const size_t n = std::fread(buf, 1, sizeof(buf), fp);
    std::fclose(fp);
    std::string res;
    int lines_checked = 0;
    for_each_line(std::string_view(buf, n), [&](const std::string& line) {
        if (!res.empty() || lines_checked >= 6) return;
        ++lines_checked;
        std::string t = trim(line);
        std::string lt = lower_ascii(t);
        if (lt.rfind("author:", 0) == 0) {
            std::string a = normalize_space(t.substr(7));
            if (!a.empty() && a.size() <= 80) res = a;
        } else if (lt.rfind("by ", 0) == 0 && t.size() <= 64) {
            std::string a = normalize_space(t.substr(3));
            if (!a.empty()) res = a;
        }
    });
    return res;
}

void fallback_title_from_filename(BookMeta& meta, const std::string& path) {
    if (!meta.title.empty()) return;
    std::string stem = fs::path(path).stem().string();
    auto sep = stem.find(" - ");
    if (sep != std::string::npos) {
        meta.title = trim(stem.substr(0, sep));
        if (meta.author.empty()) meta.author = trim(stem.substr(sep + 3));
    } else {
        meta.title = stem;
    }
    if (meta.author.empty()) meta.author = "Unknown Author";
}


}  // namespace avocado::epub_internal

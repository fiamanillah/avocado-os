#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/epub_book.h"
#include "avocado/engine/epub/zip_reader.h"

namespace avocado::epub_internal {

unsigned char ascii_lower(unsigned char c);
bool is_ascii_space(unsigned char c);
std::string_view trim_sv(std::string_view s);
bool iequals_ascii(std::string_view a, std::string_view b);
size_t find_ci(std::string_view hay, std::string_view needle, size_t start = 0);
bool contains_ci(std::string_view hay, std::string_view needle);
std::string trim(const std::string& s);
std::string normalize_zip_path(const std::string& base_dir, const std::string& href);
std::string dir_of(const std::string& p);
void append_utf8(std::string& out, uint32_t cp);
std::string decode_entities(std::string_view in);
std::string_view get_attr_sv(std::string_view tag, std::string_view attr_name);
std::string get_attr(std::string_view tag, std::string_view attr_name);
std::string extract_xml_tag_text(std::string_view xml, std::string_view tag_name);
void parse_css_alignments(std::string_view css,
                          std::unordered_set<std::string>& centered,
                          std::unordered_set<std::string>& right);
bool match_class_attr(std::string_view class_attr,
                      const std::unordered_set<std::string>& set,
                      bool check_builtin_center);
std::string url_decode_sv(std::string_view s);
void split_href_and_fragment(const std::string& chapter_dir, std::string_view raw_href,
                             std::string& out_href, std::string& out_frag);
void parse_xhtml_to_paragraphs(const std::string& html, const std::string& chapter_dir,
                               const std::unordered_set<std::string>& global_centered,
                               const std::unordered_set<std::string>& global_right,
                               std::vector<Paragraph>& out);
std::string normalize_space(const std::string& s);
std::string strip_inner_tags(const std::string& s);
std::string extract_primary_author(const std::string& opf);
std::string extract_subjects(const std::string& opf);
std::string find_opf_path_in_zip(const ZipReader& zip);
std::string peek_txt_author_hint(const std::string& path);
void fallback_title_from_filename(BookMeta& meta, const std::string& path);

}  // namespace avocado::epub_internal

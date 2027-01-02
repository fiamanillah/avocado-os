#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

#include "lvgl.h"
#include "avocado/engine/epub/epub_book.h"

namespace avocado {

struct RenderStyle {
    std::string primary_font_path;
    std::vector<std::string> fallback_font_paths;
    int width = 684;
    int height = 1000;
    int margin_x = 38;
    int margin_y = 22;
    int font_size = 28;
    int line_spacing_pct = 138;   // 100..180
    int letter_spacing_px = 0;    // 0..4 (applied to Latin runs)
    uint8_t word_spacing = 1;     // 0=Tight, 1=Normal, 2=Wide
    int weight_level = 2;         // 0..5 (0=Light, 1=Regular, 2=Medium..5=Heavy via FT_Outline_Embolden)
    bool anti_aliasing = true;    // true=16-level AA, false=1-bit crisp mono
    uint8_t contrast = 1;         // 0=Soft, 1=Normal, 2=Crisp, 3=Ultra
    uint8_t image_contrast = 5;   // 0..10 (5=Normal) for embedded EPUB images
    uint8_t text_align = 1;       // 0=Left, 1=Justified, 2=Center, 3=Right
    bool first_line_indent = false;
    bool paragraph_spacing = true;
    int para_spacing_px = 14;     // 0..36 px (active when paragraph_spacing is true)
    bool dark_mode = false;       // false=Light paper, true=Dark mode
    uint8_t ruled_lines = 0;      // 0=No, 1=Solid, 2=Dither
    uint8_t page_frame = 0;       // 0=No, 1=Thin, 2=Double
};

struct WordBox {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    int line_idx = 0;
    std::string word;
    int16_t link_idx = -1;
    int para_idx = -1;
    int para_word_idx = -1;
};

struct PageLink {
    std::string target_href;
    std::string fragment;
    std::string label;
    bool is_footnote = false;
};

struct PageLayoutLine {
    int y = 0;
    int x_start = 0;
    int avail_width = 0;
    bool is_heading = false;
    bool align_center = false;
    bool align_right = false;
    bool is_rtl_line = false;
    bool justify = false;
    bool is_image = false;
    std::string image_href;
    int image_w = 0;
    int image_h = 0;
    std::vector<std::string> words;
    std::vector<int> word_widths;
    int total_width = 0;
    int para_idx = -1;
    int para_word_offset = 0;
    std::vector<int> word_para_indices;  // Optional: populated only if a single word was split across wraps
    std::vector<int16_t> word_link_idx;  // Empty when line has no links

    int word_para_idx(size_t wi) const {
        if (wi < word_para_indices.size()) return word_para_indices[wi];
        return para_word_offset + static_cast<int>(wi);
    }
};

struct RenderedPage {
    std::vector<PageLayoutLine> lines;
    std::string first_excerpt;
    std::vector<PageLink> links;
};

// Exact pixel-accurate FreeType + HarfBuzz grayscale e-ink page layout & rasterizer.
// Caches loaded FT_Face instances across style tweaks, uses a bounded embedded image cache,
// real FT_Outline_Embolden font weight, and a 256-byte E-Ink gamma contrast LUT.
class PageRenderer {
public:
    using ImageLoader = std::function<bool(const std::string& href, std::vector<uint8_t>& out_bytes)>;
    using ImagePrefixLoader = std::function<bool(const std::string& href, std::vector<uint8_t>& out_bytes, size_t max_bytes)>;

    PageRenderer();
    ~PageRenderer();

    PageRenderer(const PageRenderer&) = delete;
    PageRenderer& operator=(const PageRenderer&) = delete;

    bool configure(const RenderStyle& style);
    void set_image_loader(ImageLoader loader);
    void set_image_prefix_loader(ImagePrefixLoader loader);
    void clear_image_cache();
    // Free L8 pixel buffer when off-screen (call only after LVGL widgets referencing it are cleaned).
    void release_buffer();
    // Close all FT_Face / HarfBuzz handles so /sdcard has zero open FatFS files (required for USB MSC).
    void release_fonts();

    void paginate(const std::vector<Paragraph>& paragraphs, std::vector<RenderedPage>& out_pages);

    // Incremental pagination: paginate immediately up to target_page + 2 so Page 1 opens fast,
    // then advance remaining pages on idle ticks with paginate_step().
    void paginate_begin(const std::vector<Paragraph>& paragraphs,
                        std::vector<RenderedPage>& out_pages,
                        int target_page = 0);
    bool paginate_step(std::vector<RenderedPage>& out_pages, int max_pages = 2,
                       bool (*should_yield)(void*) = nullptr, void* yield_ctx = nullptr);
    void paginate_to_end(std::vector<RenderedPage>& out_pages);
    bool pagination_complete() const;
    // Pre-paginates the opening page(s) of an upcoming chapter without disturbing active chapter pagination.
    bool preload_chapter_first_page(const std::vector<Paragraph>& paragraphs,
                                    std::vector<RenderedPage>& out_pages);
    // O(1) handoff into a chapter preloaded by preload_chapter_first_page().
    bool adopt_preloaded_chapter(const std::vector<Paragraph>& new_paragraphs,
                                 std::vector<RenderedPage>& out_pages,
                                 std::vector<RenderedPage>&& preloaded_pages);
    void clear_preloaded_chapter();
    void mark_pagination_complete();
    static int find_page_for_para(const std::vector<RenderedPage>& pages, int para_idx);

    // Renders page into internal L8 buffer and populates LVGL image descriptor + word hitboxes.
    // highlighted_lines: legacy full-line highlights; highlighted_word_ranges: word-exact saved highlights;
    // sel_start..sel_end: active interactive word selection with start/end cursor ticks.
    const lv_image_dsc_t* render_page(const RenderedPage& page, std::vector<WordBox>& out_words,
                                      const std::unordered_set<int>* highlighted_lines = nullptr,
                                      int sel_start_word = -1, int sel_end_word = -1,
                                      const std::vector<std::pair<int, int>>* highlighted_word_ranges = nullptr);
    bool render_page_to_buffer(const RenderedPage& page, std::vector<uint8_t>& dst_pixels,
                               std::vector<WordBox>& out_words,
                               const std::unordered_set<int>* highlighted_lines = nullptr,
                               const std::vector<std::pair<int, int>>* highlighted_word_ranges = nullptr);
    const lv_image_dsc_t* swap_prerendered_buffer(std::vector<uint8_t>& src_pixels);

    int width() const { return style_.width; }
    int height() const { return style_.height; }
    bool has_fonts() const;
    int face_reload_count() const { return face_reloads_; }
    size_t image_cache_count() const;

    // Effective content margins accounting for optional Page Frame inset (prevents frame overlap).
    static int frame_inset_px(uint8_t page_frame);
    int effective_margin_x() const;
    int effective_margin_y() const;

private:
    struct Impl;
    Impl* impl_ = nullptr;
    RenderStyle style_;
    std::vector<std::string> loaded_font_paths_;
    int face_reloads_ = 0;
    std::vector<uint8_t> pixels_;
    lv_image_dsc_t img_dsc_{};
};

}  // namespace avocado

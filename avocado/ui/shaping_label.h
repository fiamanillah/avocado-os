#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "lvgl.h"

namespace avocado {

// Returns true if UTF-8 text contains complex Indic (Bengali/Devanagari/etc.) or Arabic/Hebrew
// codepoints that require OpenType HarfBuzz shaping (conjuncts, pre-base matras, ligatures, RTL).
bool needs_complex_shaping(std::string_view utf8);

struct ShapedAlphaBitmap {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> alpha;  // width * height, 0=transparent .. 255=ink
};

// Lightweight HarfBuzz + FreeType UI text shaper for LVGL widgets.
// Reuses cached FT_Face + hb_font_t handles across redraws; produces tiny 1-byte/px A8 images
// that automatically tint to any LVGL ink/paper color and free themselves on LV_EVENT_DELETE.
class UiShaper {
public:
    UiShaper();
    ~UiShaper();

    UiShaper(const UiShaper&) = delete;
    UiShaper& operator=(const UiShaper&) = delete;

    void configure(const std::string& latin_path,
                   const std::string& latin_bold_path,
                   const std::string& bengali_path,
                   const std::string& arabic_path,
                   const std::string& fallback_path);

    void release();
    void set_monochrome(bool on);
    bool monochrome() const;

    // Pure bitmap render (also used by unit tests to verify Bengali/Arabic shaping).
    bool render_alpha(const std::string& utf8, int px_size, bool bold,
                      int max_w, int max_lines, lv_text_align_t align,
                      ShapedAlphaBitmap& out);

    // Creates a shaped LVGL image widget (LV_COLOR_FORMAT_A8 + recolor) owned by parent.
    // Returns nullptr if rendering fails (caller can fall back to standard lv_label).
    lv_obj_t* create_widget(lv_obj_t* parent, const std::string& utf8,
                            int px_size, bool bold, int max_w, int max_lines,
                            lv_color_t color, lv_text_align_t align = LV_TEXT_ALIGN_LEFT);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

}  // namespace avocado

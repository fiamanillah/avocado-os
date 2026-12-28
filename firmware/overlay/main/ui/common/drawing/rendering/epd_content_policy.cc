/**
 * @file epd_content_policy.cc
 * @brief Avocado OS native 16-level E-Ink grayscale policy.
 *        Replaces CloudZao's lum>16 binary threshold that erased muted UI labels
 *        (0x555555 / 0x777777) and crushed 8-bit grayscale covers to 1-bit dots.
 */
#include "ui/common/drawing/rendering/epd_content_policy.h"

void EpdSetContentRole(lv_obj_t* object, EpdContentRole /*role*/) {
    if (object) {
        lv_obj_invalidate(object);
    }
}

bool EpdVisibleContentNeedsGray(lv_display_t* /*display*/) {
    // Render Avocado OS natively in LV_COLOR_FORMAT_L8 so muted labels, hairline borders,
    // anti-aliased Noto FreeType glyphs, book covers, and EPUB photos all preserve full 16-level E-Ink grayscale.
    // EPDiy's epd_refresh.cc automatically chooses fast DU for pure B&W updates and GL16 when gray pixels change.
    return true;
}

bool EpdContentBlendInit() {
    // Use LVGL 9.5's native -O2 L8/ARGB/I1 software blend kernels directly without CloudZao's lum>16 distortion.
    return true;
}

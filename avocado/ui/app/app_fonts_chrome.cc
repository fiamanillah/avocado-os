#include "avocado/ui/avocado_app.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/book_cache.h"
#include "avocado/ui/avocado_ui_helpers.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <sys/stat.h>
#include <vector>

#include "avocado/ui/theme/avocado_icons.h"

namespace fs = std::filesystem;

namespace avocado {

namespace {

// Wrap LVGL FreeType A8 glyph bitmaps into a non-destructive 1-bit thresholded scratch buffer
// when monochrome mode is active (keeps FreeType's cached A8 bitmaps intact for instant AA toggles).
std::atomic<bool> s_lvgl_glyphs_mono{false};
const void* (*s_ft_orig_get_glyph_bitmap)(lv_font_glyph_dsc_t*, lv_draw_buf_t*) = nullptr;
lv_draw_buf_t s_mono_buf[4]{};
std::vector<uint8_t> s_mono_pixels[4];
size_t s_mono_slot = 0;

void release_mono_glyph_scratch() {
    for (auto& buf : s_mono_pixels) {
        std::vector<uint8_t>().swap(buf);
    }
    for (auto& d : s_mono_buf) d = {};
    s_mono_slot = 0;
}

const void* avocado_ft_get_glyph_bitmap_cb(lv_font_glyph_dsc_t* g_dsc, lv_draw_buf_t* draw_buf) {
    if (!s_ft_orig_get_glyph_bitmap) return nullptr;
    const auto* src = static_cast<const lv_draw_buf_t*>(s_ft_orig_get_glyph_bitmap(g_dsc, draw_buf));
    if (!src || !s_lvgl_glyphs_mono.load(std::memory_order_relaxed) ||
        src->header.cf != LV_COLOR_FORMAT_A8 || !src->data ||
        src->header.h == 0 || src->header.stride == 0) {
        return src;
    }
    const size_t slot = s_mono_slot;
    s_mono_slot = (s_mono_slot + 1u) & 3u;
    const size_t total = static_cast<size_t>(src->header.h) * static_cast<size_t>(src->header.stride);
    if (s_mono_pixels[slot].size() < total) s_mono_pixels[slot].resize(total);
    const uint8_t* sp = src->data;
    uint8_t* dp = s_mono_pixels[slot].data();
    for (size_t i = 0; i < total; ++i) {
        dp[i] = (sp[i] >= 104) ? 255u : 0u;
    }
    s_mono_buf[slot] = *src;
    s_mono_buf[slot].data = dp;
    return &s_mono_buf[slot];
}

void wrap_ft_glyph_bitmap(lv_font_t* font) {
    if (!font || !font->get_glyph_bitmap) return;
    if (font->get_glyph_bitmap == avocado_ft_get_glyph_bitmap_cb) return;
    if (!s_ft_orig_get_glyph_bitmap) {
        s_ft_orig_get_glyph_bitmap = font->get_glyph_bitmap;
    }
    if (font->get_glyph_bitmap == s_ft_orig_get_glyph_bitmap) {
        font->get_glyph_bitmap = avocado_ft_get_glyph_bitmap_cb;
    }
}

bool regular_file_exists(const std::string& p) {
    if (p.empty()) return false;
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

}  // namespace

void AvocadoApp::init_styles() {
    // Clear any default LVGL theme (removes focus square outlines & finger-down redraws on E-Ink)
    if (lv_display_t* d = lv_display_get_default()) {
        lv_display_set_theme(d, nullptr);
    }
    lv_style_init(&st_flat_);
    lv_style_set_bg_color(&st_flat_, ui::paper());
    lv_style_set_bg_opa(&st_flat_, LV_OPA_COVER);
    lv_style_set_border_width(&st_flat_, 0);
    lv_style_set_pad_all(&st_flat_, 0);
    lv_style_set_radius(&st_flat_, 0);
    lv_style_set_shadow_width(&st_flat_, 0);

    lv_style_init(&st_card_);
    lv_style_set_bg_color(&st_card_, ui::card());
    lv_style_set_bg_opa(&st_card_, LV_OPA_COVER);
    lv_style_set_border_color(&st_card_, ui::ink());
    lv_style_set_border_width(&st_card_, 2);
    lv_style_set_radius(&st_card_, 12);
    lv_style_set_shadow_width(&st_card_, 0);

    lv_style_init(&st_row_);
    lv_style_set_bg_color(&st_row_, ui::paper());
    lv_style_set_bg_opa(&st_row_, LV_OPA_COVER);
    lv_style_set_border_color(&st_row_, ui::rule());
    lv_style_set_border_width(&st_row_, 2);
    lv_style_set_radius(&st_row_, 10);
    lv_style_set_shadow_width(&st_row_, 0);
    lv_style_set_pad_hor(&st_row_, 20);

    lv_style_init(&st_btn_);
    lv_style_set_bg_color(&st_btn_, ui::paper());
    lv_style_set_bg_opa(&st_btn_, LV_OPA_COVER);
    lv_style_set_border_color(&st_btn_, ui::ink());
    lv_style_set_border_width(&st_btn_, 2);
    lv_style_set_radius(&st_btn_, 10);
    lv_style_set_pad_hor(&st_btn_, 18);
    lv_style_set_pad_ver(&st_btn_, 12);
    lv_style_set_shadow_width(&st_btn_, 0);

    lv_style_init(&st_btn_solid_);
    lv_style_set_bg_color(&st_btn_solid_, ui::ink());
    lv_style_set_bg_opa(&st_btn_solid_, LV_OPA_COVER);
    lv_style_set_border_color(&st_btn_solid_, ui::ink());
    lv_style_set_border_width(&st_btn_solid_, 2);
    lv_style_set_radius(&st_btn_solid_, 10);
    lv_style_set_pad_hor(&st_btn_solid_, 18);
    lv_style_set_pad_ver(&st_btn_solid_, 12);
    lv_style_set_shadow_width(&st_btn_solid_, 0);
}

void AvocadoApp::detach_all_ui_for_font_swap() {
    keyboard_.close();
    close_kosync_resume_dialog();
    close_apps_menu(false);
    close_quickbar(false);
    close_library_sheet(false);
    close_reader_modal(false);
    if (vol_toast_) {
        lv_obj_delete(vol_toast_);
        vol_toast_ = nullptr;
    }
    if (root_) {
        pending_covers_.clear();
        ++library_render_gen_;
        audio_time_lbl_ = nullptr;
        audio_rem_lbl_ = nullptr;
        audio_slider_ = nullptr;
        rec_time_lbl_ = nullptr;
        for (auto*& b : rec_vu_bars_) b = nullptr;
        gdrive_dl_banner_lbl_ = nullptr;
        gdrive_dl_banner_bar_ = nullptr;
        gdrive_dl_pill_lbl_ = nullptr;
        gdrive_dl_sub_lbl_ = nullptr;
        gdrive_dl_row_bar_ = nullptr;
        reader_page_img_ = nullptr;
        reader_top_bar_ = nullptr;
        reader_foot_bar_ = nullptr;
        reader_prog_bar_ = nullptr;
        reader_bmk_icon_ = nullptr;
        reset_reader_zone_widgets();
        reset_home_hero_widgets();
        if (screen_ == ScreenId::Calculator) hal_.close_plugin();
        hal_.set_plugin_fonts(nullptr, nullptr, nullptr, nullptr, nullptr);
        lv_obj_clean(root_);
        cover_cache_.clear_pins();
    }
    if (status_left_badges_) lv_obj_clean(status_left_badges_);
    if (status_right_) lv_obj_clean(status_right_);
    status_fl_lbl_ = nullptr;
    status_bat_lbl_ = nullptr;
    last_status_layout_sig_ = 0xFFFFFFFFu;
    if (clock_label_) lv_obj_set_style_text_font(clock_label_, fallback_sm(), 0);
}

void AvocadoApp::free_ui_fonts() {
    auto del = [](lv_font_t*& f) {
        if (f) {
            lv_freetype_font_delete(f);
            f = nullptr;
        }
    };
    del(font_ui_xs_);
    del(font_ui_sm_);
    del(font_ui_md_);
    del(font_ui_lg_);
    del(font_serif_title_);
    del(font_count_big_);
    for (auto*& fb : ui_fallback_fonts_) del(fb);
    ui_fallback_fonts_.clear();
    release_mono_glyph_scratch();
}

void AvocadoApp::free_icon_fonts() {
    auto del = [](lv_font_t*& f) {
        if (f) {
            lv_freetype_font_delete(f);
            f = nullptr;
        }
    };
    del(font_icon_xs_);
    del(font_icon_sm_);
    del(font_icon_md_);
    del(font_icon_lg_);
    del(font_icon_back_);
    del(font_icon_xl_);
}

void AvocadoApp::reload_icon_fonts() {
    free_icon_fonts();
    if (is_usb_msc_active()) return;
    if (resolved_icon_font_.empty()) {
        std::string p = hal_.sd_root() + "/metalio/e-ink/system/avocado_icons.ttf";
        if (!regular_file_exists(p)) p = "assets/icons/avocado_icons.ttf";
        if (!regular_file_exists(p)) p = "assets/icons/lucide.ttf";
        if (regular_file_exists(p)) resolved_icon_font_ = std::move(p);
    }
    if (resolved_icon_font_.empty()) return;
    auto load_icon = [&](uint32_t size) -> lv_font_t* {
        lv_font_t* f = lv_freetype_font_create(resolved_icon_font_.c_str(), LV_FREETYPE_FONT_RENDER_MODE_BITMAP,
                                               size, LV_FREETYPE_FONT_STYLE_NORMAL);
        if (!f) {
            resolved_icon_font_.clear();
            return nullptr;
        }
        wrap_ft_glyph_bitmap(f);
        return f;
    };
    font_icon_xs_ = load_icon(22);
    font_icon_sm_ = load_icon(28);
    font_icon_md_ = load_icon(34);
    font_icon_lg_ = load_icon(40);
    font_icon_back_ = load_icon(44);
    font_icon_xl_ = load_icon(58);
}

std::string AvocadoApp::resolve_font_file(const std::string& filename) const {
    if (filename.empty()) return "";
    std::string p = paths_.fonts_dir() + "/" + filename;
    if (regular_file_exists(p)) return p;
    p = hal_.sd_root() + "/metalio/e-ink/system/" + filename;
    if (regular_file_exists(p)) return p;
    p = "assets/fonts/" + filename;
    if (regular_file_exists(p)) return p;
    return "";
}

std::vector<std::string> AvocadoApp::build_script_fallback_fonts(const std::string& exclude_path) const {
    std::vector<std::string> out;
    auto push_unique = [&](const std::string& fp) {
        if (fp.empty() || fp == exclude_path) return;
        for (const auto& existing : out) {
            if (existing == fp) return;
        }
        out.push_back(fp);
    };
    const std::string* cached_fbs[] = {
        &resolved_serif_bn_font_,
        &resolved_bn_font_,
        &resolved_ar_font_,
        &resolved_unified_font_,
        &resolved_noto_serif_font_,
        &resolved_noto_sans_font_,
    };
    bool have_bn = false;
    bool have_ar = false;
    for (const std::string* fp : cached_fbs) {
        if (fp == &resolved_serif_bn_font_ || fp == &resolved_bn_font_) {
            if (!fp->empty()) have_bn = true;
        }
        if (fp == &resolved_ar_font_ && !fp->empty()) have_ar = true;
        push_unique(*fp);
    }
    if (!have_bn) {
        const char* names[] = {"NotoSerifBengali-Regular.ttf", "NotoSansBengali-Regular.ttf"};
        for (const char* nm : names) {
            std::string p = resolve_font_file(nm);
            if (!p.empty()) {
                push_unique(p);
                have_bn = true;
            }
        }
    }
    if (!have_ar) {
        std::string p = resolve_font_file("NotoNaskhArabic-Regular.ttf");
        if (!p.empty()) push_unique(p);
#ifndef ESP_PLATFORM
        else if (regular_file_exists("/usr/share/fonts/noto/NotoNaskhArabic-Regular.ttf"))
            push_unique("/usr/share/fonts/noto/NotoNaskhArabic-Regular.ttf");
#endif
    }
    return out;
}

const std::vector<MediaEntry>& AvocadoApp::get_font_entries() {
    if (!font_entries_valid_) {
        cached_font_entries_ = paths_.list_fonts();
        font_entries_valid_ = true;
    }
    return cached_font_entries_;
}

void AvocadoApp::reload_ui_fonts() {
    if (is_usb_msc_active()) {
        detach_all_ui_for_font_swap();
        free_ui_fonts();
        status_fl_lbl_ = nullptr;
    status_bat_lbl_ = nullptr;
    last_status_layout_sig_ = 0xFFFFFFFFu;
    refresh_status_bar();
        return;
    }
    auto load_ttf_path = [&](const std::string& full_path, uint32_t size) -> lv_font_t* {
        if (full_path.empty()) return nullptr;
        lv_font_t* f = lv_freetype_font_create(full_path.c_str(), LV_FREETYPE_FONT_RENDER_MODE_BITMAP,
                                               size, LV_FREETYPE_FONT_STYLE_NORMAL);
        wrap_ft_glyph_bitmap(f);
        return f;
    };

    // Save old handles first; delete them ONLY AFTER all widgets are cleaned or rebound
    lv_font_t* old_xs = font_ui_xs_;
    lv_font_t* old_sm = font_ui_sm_;
    lv_font_t* old_md = font_ui_md_;
    lv_font_t* old_lg = font_ui_lg_;
    lv_font_t* old_title = font_serif_title_;
    lv_font_t* old_big = font_count_big_;
    std::vector<lv_font_t*> old_fallbacks = std::move(ui_fallback_fonts_);
    ui_fallback_fonts_.clear();

    // Prefer UnifiedReader-AllInOne.ttf from SD card (cached path avoids ~25 FatFS opens on every sleep wake)
    if (resolved_ui_primary_cfg_ != cfg_.ui_font || resolved_ui_primary_path_.empty()) {
        resolved_ui_primary_cfg_ = cfg_.ui_font;
        std::string p = resolve_font_file(cfg_.ui_font);
        if (p.empty()) p = resolve_font_file("UnifiedReader-AllInOne.ttf");
        if (p.empty()) p = resolve_font_file("NotoSans-Regular.ttf");
        if (p.empty()) {
            const auto& avail = get_font_entries();
            if (!avail.empty()) p = avail[0].full_path;
        }
        resolved_ui_primary_path_ = std::move(p);
    }
    if (resolved_ui_bold_path_.empty()) {
        resolved_ui_bold_path_ = resolve_font_file("NotoSerif-Bold.ttf");
        if (resolved_ui_bold_path_.empty()) resolved_ui_bold_path_ = resolved_ui_primary_path_;
    }
    const std::string primary_path = resolved_ui_primary_path_;
    font_ui_xs_ = load_ttf_path(primary_path, 16);
    if (!font_ui_xs_) {
        // Primary TTF missing or corrupt on SD: fall back to a working bundled/SD font instead of failing 5 more times.
        const std::string failed = primary_path;
        auto try_alt = [&](const std::string& alt) -> bool {
            if (alt.empty() || alt == failed) return false;
            lv_font_t* probe = load_ttf_path(alt, 16);
            if (!probe) return false;
            font_ui_xs_ = probe;
            resolved_ui_primary_path_ = alt;
            return true;
        };
        if (!try_alt(resolve_font_file("UnifiedReader-AllInOne.ttf")) &&
            !try_alt(resolve_font_file("NotoSans-Regular.ttf"))) {
            for (const auto& entry : get_font_entries()) {
                if (try_alt(entry.full_path)) break;
            }
        }
        if (resolved_ui_bold_path_ == failed && font_ui_xs_) {
            resolved_ui_bold_path_ = resolved_ui_primary_path_;
        }
    }
    if (font_ui_xs_) {
        font_ui_sm_ = load_ttf_path(resolved_ui_primary_path_, 20);
        font_ui_md_ = load_ttf_path(resolved_ui_primary_path_, 24);
        font_ui_lg_ = load_ttf_path(resolved_ui_primary_path_, 30);
    } else {
        font_ui_sm_ = nullptr;
        font_ui_md_ = nullptr;
        font_ui_lg_ = nullptr;
    }
    const std::string& eff_primary = font_ui_xs_ ? resolved_ui_primary_path_ : std::string();
    const bool bold_same = (resolved_ui_bold_path_ == primary_path || resolved_ui_bold_path_ == eff_primary);
    if (!resolved_ui_bold_path_.empty() && (!bold_same || font_ui_xs_)) {
        font_serif_title_ = load_ttf_path(resolved_ui_bold_path_, 38);
        if (!font_serif_title_ && !eff_primary.empty() && resolved_ui_bold_path_ != eff_primary) {
            resolved_ui_bold_path_ = eff_primary;
            font_serif_title_ = load_ttf_path(resolved_ui_bold_path_, 38);
        }
        font_count_big_ = font_serif_title_ ? load_ttf_path(resolved_ui_bold_path_, 54) : nullptr;
    } else {
        font_serif_title_ = nullptr;
        font_count_big_ = nullptr;
    }

    // Only chain extra fallback fonts when primary is NOT UnifiedReader-AllInOne (except ALWAYS chain real OpenType Bengali/Arabic!)
    static bool (*s_ft_orig_get_glyph_dsc)(const lv_font_t*, lv_font_glyph_dsc_t*, uint32_t, uint32_t) = nullptr;
    auto ft_fallback_cb = +[](const lv_font_t* font, lv_font_glyph_dsc_t* dsc,
                              uint32_t letter, uint32_t letter_next) -> bool {
        if (!s_ft_orig_get_glyph_dsc || !s_ft_orig_get_glyph_dsc(font, dsc, letter, letter_next)) return false;
        if (letter >= 0x20 && dsc->gid.index == 0 && font->fallback != nullptr) return false;
        return true;
    };
    if (!script_fonts_probed_) {
        script_fonts_probed_ = true;
        resolved_bn_font_ = resolve_font_file("NotoSansBengali-Regular.ttf");
        resolved_serif_bn_font_ = resolve_font_file("NotoSerifBengali-Regular.ttf");
        resolved_ar_font_ = resolve_font_file("NotoNaskhArabic-Regular.ttf");
        resolved_unified_font_ = resolve_font_file("UnifiedReader-AllInOne.ttf");
        resolved_noto_sans_font_ = resolve_font_file("NotoSans-Regular.ttf");
        resolved_noto_serif_font_ = resolve_font_file("NotoSerif-Regular.ttf");
    }

    auto attach_script_fallbacks = [&](lv_font_t* base, uint32_t sz, bool is_bold) {
        if (!base) return;
        if (!s_ft_orig_get_glyph_dsc && base->get_glyph_dsc != ft_fallback_cb) {
            s_ft_orig_get_glyph_dsc = base->get_glyph_dsc;
        }
        // English-only fallback for LVGL UI chrome (cuts up to 15 extra open FreeType handles).
        // Shaped Bangla/Arabic/English book text & titles still resolve custom SD fonts via HarfBuzz.
        const std::string& own = is_bold ? resolved_ui_bold_path_ : resolved_ui_primary_path_;
        // Skip redundant NotoSans fallback when primary already is UnifiedReader-AllInOne.
        if (!resolved_noto_sans_font_.empty() && resolved_noto_sans_font_ != own &&
            own != resolved_unified_font_) {
            lv_font_t* fb = load_ttf_path(resolved_noto_sans_font_, sz);
            if (fb) {
                base->get_glyph_dsc = ft_fallback_cb;
                base->fallback = fb;
                ui_fallback_fonts_.push_back(fb);
                return;
            }
        }
        base->get_glyph_dsc = ft_fallback_cb;
        base->fallback = const_cast<lv_font_t*>(lv_font_get_default());
    };
    attach_script_fallbacks(font_ui_xs_, 16, false);
    attach_script_fallbacks(font_ui_sm_, 20, false);
    attach_script_fallbacks(font_ui_md_, 24, false);
    attach_script_fallbacks(font_ui_lg_, 30, false);
    attach_script_fallbacks(font_serif_title_, 38, resolved_ui_bold_path_ != resolved_ui_primary_path_);

    // Configure HarfBuzz UI shaper (strictly prefer real OpenType Noto Bengali over cmap-only UnifiedReader)
    std::string p_lat = resolved_ui_primary_path_;
    std::string p_bold = resolved_ui_bold_path_;
    std::string p_bn = !resolved_bn_font_.empty() ? resolved_bn_font_
                       : (!resolved_serif_bn_font_.empty() ? resolved_serif_bn_font_ : resolved_unified_font_);
    std::string p_ar = !resolved_ar_font_.empty() ? resolved_ar_font_ : resolved_unified_font_;
    std::string p_fb = resolved_unified_font_;
    ui_shaper_.configure(p_lat, p_bold, p_bn, p_ar, p_fb);

    // Detach any live widgets from old font pointers before freeing them (zero UAF)
    detach_all_ui_for_font_swap();
    if (clock_label_) lv_obj_set_style_text_font(clock_label_, f_sm(), 0);
    if (screen_ != ScreenId::Sleep) refresh_status_bar();

    auto del = [](lv_font_t* f) {
        if (f) lv_freetype_font_delete(f);
    };
    del(old_xs);
    del(old_sm);
    del(old_md);
    del(old_lg);
    del(old_title);
    del(old_big);
    for (lv_font_t* fb : old_fallbacks) del(fb);
}

void AvocadoApp::load_fonts() {
    reload_ui_fonts();
    reload_icon_fonts();

    hal_.log("ui", std::string(font_ui_md_ ? "FreeType TTF active" : "Fallback Montserrat fonts") +
                       (font_icon_md_ ? " + Lucide icons active" : ""));
}

void AvocadoApp::sync_glyph_aa_mode() {
    const bool bare_reader = (screen_ == ScreenId::Reader &&
                              reader_modal_ == ReaderModal::None &&
                              !quickbar_open() &&
                              !keyboard_.is_open());
    const bool mono = bare_reader ? !reader_aa_enabled() : !ui_aa_enabled();
    s_lvgl_glyphs_mono.store(mono, std::memory_order_relaxed);
    ui_shaper_.set_monochrome(mono);
}

void AvocadoApp::set_aa_scope(uint8_t scope) {
    scope = std::min<uint8_t>(scope, 3);
    const bool old_ui_aa = ui_aa_enabled();
    const bool old_reader_aa = reader_aa_enabled();
    cfg_.aa_scope = scope;
    cfg_.anti_aliasing = (scope == 0 || scope == 2);
    hal_.set_reader_aa_mode(cfg_.anti_aliasing);
    sync_glyph_aa_mode();
    if (old_reader_aa != reader_aa_enabled()) {
        clear_page_cache(false);
        configure_page_renderer();
    }
    if (old_ui_aa != ui_aa_enabled()) {
        if (lv_obj_t* scr = lv_screen_active()) lv_obj_invalidate(scr);
        if (lv_obj_t* top = lv_layer_top()) lv_obj_invalidate(top);
    }
    mark_config_dirty();
}

void AvocadoApp::set_reader_aa(bool on) {
    // Preserve current UI AA bit while toggling Reader AA bit.
    const bool ui_on = ui_aa_enabled();
    uint8_t scope = on ? (ui_on ? 0 : 2) : (ui_on ? 1 : 3);
    set_aa_scope(scope);
}

void AvocadoApp::configure_page_renderer() {
    const bool use_pb = use_per_book_fmt();
    RenderStyle rs;
    rs.width = reader_view_w();
    rs.height = std::max(320, reader_view_h() - reader_top_bar_h() - reader_footer_bar_h());
    rs.margin_x = use_pb ? book_prog_.fmt.margin_px : cfg_.margin_px;
    rs.margin_y = use_pb ? book_prog_.fmt.margin_y_px : cfg_.margin_y_px;
    rs.font_size = active_reading_font_size();
    rs.line_spacing_pct = use_pb ? book_prog_.fmt.line_spacing_pct : cfg_.line_spacing_pct;
    rs.letter_spacing_px = active_letter_spacing_px();
    rs.word_spacing = active_word_spacing();
    rs.weight_level = use_pb ? book_prog_.fmt.weight_boost : cfg_.weight_boost;
    rs.anti_aliasing = reader_aa_enabled();
    rs.contrast = cfg_.contrast;
    rs.image_contrast = cfg_.image_contrast;
    rs.text_align = use_pb ? book_prog_.fmt.text_align : cfg_.text_align;
    rs.first_line_indent = active_first_line_indent();
    rs.paragraph_spacing = active_paragraph_spacing();
    rs.para_spacing_px = active_para_spacing_px();
    rs.dark_mode = cfg_.dark_mode;
    rs.ruled_lines = cfg_.ruled_lines;
    rs.page_frame = cfg_.page_frame;

    const std::string want_font = (use_pb && !book_prog_.fmt.reading_font.empty())
                                      ? book_prog_.fmt.reading_font
                                      : cfg_.reading_font;
    rs.primary_font_path = resolve_font_file(want_font);
    if (!regular_file_exists(rs.primary_font_path)) rs.primary_font_path = resolved_unified_font_;
    if (!regular_file_exists(rs.primary_font_path)) rs.primary_font_path = resolved_noto_serif_font_;
    if (!regular_file_exists(rs.primary_font_path)) rs.primary_font_path = resolved_noto_sans_font_;
    if (!regular_file_exists(rs.primary_font_path)) {
        invalidate_font_cache();
        script_fonts_probed_ = false;
        const auto& avail = get_font_entries();
        if (!avail.empty() && regular_file_exists(avail[0].full_path)) {
            rs.primary_font_path = avail[0].full_path;
        }
    }

    // Centralized OpenType multi-script fallback chain (avoid eagerly loading every user font in /fonts/)
    rs.fallback_font_paths = build_script_fallback_fonts(rs.primary_font_path);

    if (!renderer_.configure(rs)) {
        // Primary font failed FreeType load; try script fallback / user fonts directly as primary.
        bool ok = false;
        for (const auto& fb : rs.fallback_font_paths) {
            if (!regular_file_exists(fb)) continue;
            rs.primary_font_path = fb;
            if (renderer_.configure(rs)) { ok = true; break; }
        }
        if (!ok) {
            for (const auto& fe : get_font_entries()) {
                if (fe.full_path == rs.primary_font_path || !regular_file_exists(fe.full_path)) continue;
                rs.primary_font_path = fe.full_path;
                if (renderer_.configure(rs)) break;
            }
        }
    }
}

void AvocadoApp::init_global_chrome() {
    lv_obj_t* top = lv_layer_top();
    lv_obj_clear_flag(top, LV_OBJ_FLAG_SCROLLABLE);

    status_bar_ = lv_obj_create(top);
    lv_obj_set_size(status_bar_, LV_PCT(100), ui::kShellStatusH);
    lv_obj_align(status_bar_, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_add_style(status_bar_, &st_flat_, 0);
    lv_obj_clear_flag(status_bar_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_side(status_bar_, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(status_bar_, 1, 0);
    lv_obj_set_style_border_color(status_bar_, ui::rule(), 0);
    lv_obj_set_style_pad_hor(status_bar_, 28, 0);
    lv_obj_add_flag(status_bar_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(status_bar_, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->toggle_quickbar();
    }, LV_EVENT_CLICKED, this);

    status_left_ = lv_obj_create(status_bar_);
    lv_obj_set_size(status_left_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(status_left_, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_clear_flag(status_left_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(status_left_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(status_left_, 0, 0);
    lv_obj_set_style_pad_all(status_left_, 0, 0);
    lv_obj_set_flex_flow(status_left_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status_left_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status_left_, 10, 0);

    clock_label_ = ui::label(status_left_, format_clock().c_str(), f_sm(), ui::ink());

    status_left_badges_ = lv_obj_create(status_left_);
    lv_obj_set_size(status_left_badges_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_clear_flag(status_left_badges_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(status_left_badges_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(status_left_badges_, 0, 0);
    lv_obj_set_style_pad_all(status_left_badges_, 0, 0);
    lv_obj_set_flex_flow(status_left_badges_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status_left_badges_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status_left_badges_, 10, 0);

    lv_obj_t* pill = lv_obj_create(status_bar_);
    lv_obj_set_size(pill, 48, 4);
    lv_obj_set_style_bg_color(pill, ui::muted(), 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pill, 0, 0);
    lv_obj_set_style_radius(pill, 2, 0);
    lv_obj_align(pill, LV_ALIGN_CENTER, 0, 0);

    status_right_ = lv_obj_create(status_bar_);
    lv_obj_set_size(status_right_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(status_right_, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_clear_flag(status_right_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(status_right_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(status_right_, 0, 0);
    lv_obj_set_style_pad_all(status_right_, 0, 0);
    lv_obj_set_flex_flow(status_right_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status_right_, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(status_right_, 10, 0);

    // Global LVGL pointer tuning: low min-velocity avoids resetting slow E-Ink swipes.
    // Fire Tap haptic immediately on finger PRESS (zero delay before EPD refresh!).
    for (lv_indev_t* ind = lv_indev_get_next(nullptr); ind != nullptr; ind = lv_indev_get_next(ind)) {
        if (lv_indev_get_type(ind) == LV_INDEV_TYPE_POINTER) {
            lv_indev_set_scroll_limit(ind, 24);
            lv_indev_set_gesture_min_distance(ind, 72);
            lv_indev_set_gesture_min_velocity(ind, 2);
            lv_indev_set_long_press_time(ind, 450);
            lv_indev_add_event_cb(ind, [](lv_event_t* e) {
                auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                const lv_event_code_t code = lv_event_get_code(e);
                if (code == LV_EVENT_PRESSED || code == LV_EVENT_RELEASED ||
                    code == LV_EVENT_LONG_PRESSED || code == LV_EVENT_GESTURE ||
                    code == LV_EVENT_KEY) {
                    app->notify_user_activity(app->last_tick_ms_);
                }
                if (app->screen_ == ScreenId::Boot ||
                    (app->screen_ == ScreenId::Sleep && !app->sleep_is_preview_)) {
                    return;
                }
                if (code == LV_EVENT_PRESSED) {
                    // LVGL passes indev_obj_act in lv_event_get_param(e) for indev events.
                    lv_obj_t* act = static_cast<lv_obj_t*>(lv_event_get_param(e));
                    if (!act) act = lv_indev_get_active_obj();
                    if (act && act != app->root_ && lv_obj_has_flag(act, LV_OBJ_FLAG_CLICKABLE)) {
                        app->pending_haptic_ = static_cast<int8_t>(HapticEvent::Tap);
                        app->pending_haptic_source_ = HapticSource::Touch;
                    }
                } else if (code == LV_EVENT_LONG_PRESSED) {
                    lv_obj_t* act = static_cast<lv_obj_t*>(lv_event_get_param(e));
                    if (!act) act = lv_indev_get_active_obj();
                    if (act && act != app->root_ && lv_obj_has_flag(act, LV_OBJ_FLAG_CLICKABLE)) {
                        app->pending_haptic_ = static_cast<int8_t>(HapticEvent::LongPress);
                        app->pending_haptic_source_ = HapticSource::Touch;
                    }
                } else if (code == LV_EVENT_GESTURE) {
                    lv_indev_t* indev = static_cast<lv_indev_t*>(lv_event_get_target(e));
                    if (!indev) return;
                    const lv_dir_t dir = lv_indev_get_gesture_dir(indev);
                    if (dir == LV_DIR_TOP || dir == LV_DIR_BOTTOM) {
                        app->handle_vertical_swipe(dir == LV_DIR_TOP);
                        lv_indev_wait_release(indev);
                    }
                }
            }, LV_EVENT_ALL, this);
        }
    }

    lv_obj_add_event_cb(root_, [](lv_event_t* e) {
        auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (app->screen_ == ScreenId::Boot || app->screen_ == ScreenId::Sleep) return;
        lv_indev_t* indev = lv_indev_active();
        if (!indev) return;
        lv_dir_t dir = lv_indev_get_gesture_dir(indev);
        if (app->cfg_.swipe_gestures && !app->quickbar_open() && !app->apps_drawer_open() &&
            !app->keyboard_.is_open() && !app->library_sheet_open() && app->screen_ != ScreenId::Reader &&
            (dir == LV_DIR_LEFT || dir == LV_DIR_RIGHT)) {
            app->execute_key_action(dir == LV_DIR_LEFT ? KeyAction::NextPage : KeyAction::PrevPage);
        }
    }, LV_EVENT_GESTURE, this);

    status_fl_lbl_ = nullptr;
    status_bat_lbl_ = nullptr;
    last_status_layout_sig_ = 0xFFFFFFFFu;
    refresh_status_bar();
}

void AvocadoApp::handle_vertical_swipe(bool swipe_up) {
    if (screen_ == ScreenId::Boot || screen_ == ScreenId::Sleep) return;
    if (keyboard_.is_open() || library_sheet_open() || reader_modal_ != ReaderModal::None) return;
    if (swipe_up) {
        if (quickbar_open()) close_quickbar();
        else if (!apps_drawer_open()) open_apps_menu();
    } else {
        if (apps_drawer_open()) close_apps_menu();
        else if (!quickbar_open()) open_quickbar();
    }
}

void AvocadoApp::refresh_status_bar() {
    if (!status_bar_) return;
    bool visible = (screen_ != ScreenId::Boot && screen_ != ScreenId::Sleep &&
                    screen_ != ScreenId::Reader && screen_ != ScreenId::BookLoading);
    if (visible) lv_obj_clear_flag(status_bar_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(status_bar_, LV_OBJ_FLAG_HIDDEN);
    if (!visible) return;

    last_clock_str_ = format_clock();
    const char* cur_clk = lv_label_get_text(clock_label_);
    if (!cur_clk || last_clock_str_ != cur_clk) {
        lv_label_set_text(clock_label_, last_clock_str_.c_str());
    }

    BatteryState bat{};
    bat.percent = (last_bat_pct_ <= 100) ? last_bat_pct_ : 84;
    bat.charging = last_bat_charging_;
    auto fl = hal_.get_frontlight();
    const bool fl_on = (fl.enabled && fl.brightness > 0);
    const bool audio_open = (audio_player_.is_open() && font_icon_xs_ != nullptr);
    const bool audio_playing = audio_player_.state().playing;
    const bool ap_on = hal_.wifi_hotspot_active();
    const bool wifi_on = hal_.wifi_enabled();
    const bool wifi_conn = wifi_on && (!hal_.local_ip().empty() || !hal_.wifi_ssid().empty());
    const uint32_t wifi_code = ap_on ? 3u : (wifi_conn ? 2u : (wifi_on ? 1u : 0u));
    const bool bt_tx = (hal_.bt_audio_mode() == BtAudioMode::HeadphonesTx);
    const bool ble_on = hal_.ble_pager_enabled();
    const bool tlock = hal_.touch_locked();
    const uint32_t layout_sig =
        (fl_on ? 1u : 0u) | ((audio_open ? 1u : 0u) << 1) | ((audio_playing ? 1u : 0u) << 2) |
        (wifi_code << 3) | ((bt_tx ? 1u : 0u) << 5) | ((ble_on ? 1u : 0u) << 6) |
        ((tlock ? 1u : 0u) << 7) | ((bat.charging ? 1u : 0u) << 8) |
        ((font_icon_sm_ ? 1u : 0u) << 9) | ((font_icon_xs_ ? 1u : 0u) << 10);

    if (layout_sig == last_status_layout_sig_) {
        auto set_pct_lbl = [](lv_obj_t* lbl, uint8_t pct) {
            if (!lbl) return;
            char buf[8];
            std::snprintf(buf, sizeof(buf), "%u%%", pct);
            const char* cur = lv_label_get_text(lbl);
            if (!cur || std::strcmp(cur, buf) != 0) lv_label_set_text(lbl, buf);
        };
        set_pct_lbl(status_fl_lbl_, fl.brightness);
        set_pct_lbl(status_bat_lbl_, bat.percent);
        return;
    }
    last_status_layout_sig_ = layout_sig;
    status_fl_lbl_ = nullptr;
    status_bat_lbl_ = nullptr;
    lv_obj_clean(status_left_badges_);
    lv_obj_clean(status_right_);

    // Balanced LEFT side: Clock + Frontlight% (if on) + Audio mini-pill (if open)
    if (fl_on) {
        if (font_icon_sm_) ui::icon(status_left_badges_, icons::ICON_SUN, font_icon_sm_, ui::ink());
        status_fl_lbl_ = ui::label(status_left_badges_, "", f_sm(), ui::ink());
        lv_obj_add_event_cb(status_fl_lbl_, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (a->status_fl_lbl_ == static_cast<lv_obj_t*>(lv_event_get_target(e))) {
                a->status_fl_lbl_ = nullptr;
                a->last_status_layout_sig_ = 0xFFFFFFFFu;
            }
        }, LV_EVENT_DELETE, this);
        lv_label_set_text_fmt(status_fl_lbl_, "%u%%", fl.brightness);
    }
    if (audio_open) {
        lv_obj_t* apill = lv_obj_create(status_left_badges_);
        lv_obj_set_size(apill, LV_SIZE_CONTENT, 34);
        lv_obj_clear_flag(apill, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(apill, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_add_flag(apill, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_set_style_bg_color(apill, audio_playing ? ui::ink() : ui::paper(), 0);
        lv_obj_set_style_bg_opa(apill, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(apill, ui::ink(), 0);
        lv_obj_set_style_border_width(apill, 2, 0);
        lv_obj_set_style_radius(apill, 10, 0);
        lv_obj_set_style_pad_hor(apill, 4, 0);
        lv_obj_set_style_pad_ver(apill, 0, 0);
        lv_obj_set_flex_flow(apill, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(apill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(apill, 2, 0);

        lv_color_t fg = audio_playing ? ui::paper() : ui::ink();

        lv_obj_t* open_b = lv_button_create(apill);
        lv_obj_set_size(open_b, 32, 30);
        lv_obj_clear_flag(open_b, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_clear_flag(open_b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(open_b, 8);
        lv_obj_set_style_bg_opa(open_b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(open_b, 0, 0);
        lv_obj_set_style_shadow_width(open_b, 0, 0);
        lv_obj_set_style_pad_all(open_b, 0, 0);
        lv_obj_center(ui::icon(open_b, audio_playing ? icons::ICON_AUDIO_LINES : icons::ICON_HEADPHONES,
                                font_icon_xs_, fg));
        lv_obj_add_event_cb(open_b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->close_quickbar(false);
            a->show_screen(ScreenId::AudiobookPlayer);
        }, LV_EVENT_CLICKED, this);

        lv_obj_t* kill_b = lv_button_create(apill);
        lv_obj_set_size(kill_b, 32, 30);
        lv_obj_clear_flag(kill_b, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_clear_flag(kill_b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(kill_b, 8);
        lv_obj_set_style_bg_opa(kill_b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(kill_b, 0, 0);
        lv_obj_set_style_shadow_width(kill_b, 0, 0);
        lv_obj_set_style_pad_all(kill_b, 0, 0);
        lv_obj_center(ui::icon(kill_b, icons::ICON_CLOSE, font_icon_xs_, fg));
        lv_obj_add_event_cb(kill_b, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->stop_background_audio();
        }, LV_EVENT_CLICKED, this);
    }

    // Balanced RIGHT side: Radios (Wi-Fi/AP, BT Audio, BLE) + Battery / Charging indicator
    if (ap_on && font_icon_sm_) {
        ui::icon(status_right_, icons::ICON_RADIO, font_icon_sm_, ui::ink());
    } else if (font_icon_sm_) {
        if (wifi_conn) {
            ui::icon(status_right_, icons::ICON_WIFI, font_icon_sm_, ui::ink());
        } else if (wifi_on) {
            ui::icon(status_right_, icons::ICON_WIFI_LOW, font_icon_sm_, ui::muted());
        } else {
            ui::icon(status_right_, icons::ICON_WIFI_OFF, font_icon_sm_, ui::muted());
        }
    }
    if (bt_tx && font_icon_sm_) {
        ui::icon(status_right_, icons::ICON_HEADPHONES, font_icon_sm_, ui::ink());
    }
    if (ble_on && font_icon_sm_) {
        ui::icon(status_right_, icons::ICON_BLUETOOTH, font_icon_sm_, ui::ink());
    }
    if (tlock && font_icon_sm_) {
        ui::icon(status_right_, icons::ICON_LOCK, font_icon_sm_, ui::ink());
    }
    if (bat.charging) {
        lv_obj_t* cpill = lv_obj_create(status_right_);
        lv_obj_set_size(cpill, LV_SIZE_CONTENT, 32);
        lv_obj_clear_flag(cpill, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(cpill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(cpill, ui::ink(), 0);
        lv_obj_set_style_bg_opa(cpill, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(cpill, 0, 0);
        lv_obj_set_style_radius(cpill, 10, 0);
        lv_obj_set_style_pad_hor(cpill, 8, 0);
        lv_obj_set_style_pad_ver(cpill, 0, 0);
        lv_obj_set_flex_flow(cpill, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(cpill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(cpill, 4, 0);
        if (font_icon_sm_) ui::icon(cpill, icons::ICON_BATTERY_CHARGING, font_icon_sm_, ui::paper());
        status_bat_lbl_ = ui::label(cpill, "", f_sm(), ui::paper());
        lv_obj_add_event_cb(status_bat_lbl_, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (a->status_bat_lbl_ == static_cast<lv_obj_t*>(lv_event_get_target(e))) {
                a->status_bat_lbl_ = nullptr;
                a->last_status_layout_sig_ = 0xFFFFFFFFu;
            }
        }, LV_EVENT_DELETE, this);
        lv_label_set_text_fmt(status_bat_lbl_, "%u%%", bat.percent);
    } else {
        if (font_icon_sm_) ui::icon(status_right_, icons::ICON_BATTERY, font_icon_sm_, ui::ink());
        status_bat_lbl_ = ui::label(status_right_, "", f_sm(), ui::ink());
        lv_obj_add_event_cb(status_bat_lbl_, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (a->status_bat_lbl_ == static_cast<lv_obj_t*>(lv_event_get_target(e))) {
                a->status_bat_lbl_ = nullptr;
                a->last_status_layout_sig_ = 0xFFFFFFFFu;
            }
        }, LV_EVENT_DELETE, this);
        lv_label_set_text_fmt(status_bat_lbl_, "%u%%", bat.percent);
    }
}

void AvocadoApp::show_volume_toast() {
    if (vol_toast_) {
        lv_obj_delete(vol_toast_);
        vol_toast_ = nullptr;
    }
    vol_toast_ = lv_obj_create(lv_layer_top());
    lv_obj_set_size(vol_toast_, LV_SIZE_CONTENT, 46);
    lv_obj_align(vol_toast_, LV_ALIGN_TOP_MID, 0, ui::kShellStatusH + 16);
    lv_obj_clear_flag(vol_toast_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(vol_toast_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(vol_toast_, ui::ink(), 0);
    lv_obj_set_style_bg_opa(vol_toast_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(vol_toast_, 2, 0);
    lv_obj_set_style_border_color(vol_toast_, ui::paper(), 0);
    lv_obj_set_style_radius(vol_toast_, 23, 0);
    lv_obj_set_style_pad_hor(vol_toast_, 18, 0);
    lv_obj_set_style_pad_ver(vol_toast_, 0, 0);
    lv_obj_set_flex_flow(vol_toast_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vol_toast_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(vol_toast_, 8, 0);
    if (font_icon_sm_) ui::icon(vol_toast_, icons::ICON_VOLUME, font_icon_sm_, ui::paper());
    char vbuf[32];
    if (cfg_.audio_volume == 0) std::snprintf(vbuf, sizeof(vbuf), "Muted");
    else std::snprintf(vbuf, sizeof(vbuf), "Volume %u%%", cfg_.audio_volume);
    ui::label(vol_toast_, vbuf, f_sm(), ui::paper());
    vol_toast_hide_ms_ = last_tick_ms_ + 1500u;
}

lv_obj_t* AvocadoApp::make_ui_text(lv_obj_t* parent, const char* txt, const lv_font_t* font,
                                  lv_color_t color, int max_w, int max_lines,
                                  lv_text_align_t align) {
    int px = 20;
    bool bold = false;
    if (font == f_xs()) px = 16;
    else if (font == f_sm()) px = 20;
    else if (font == f_md()) px = 24;
    else if (font == f_lg()) px = 30;
    else if (font == f_title()) { px = 34; bold = true; }
    else if (font == f_count_big()) { px = 48; bold = true; }

    const char* s = txt ? txt : "";
    if (s[0] != '\0' && needs_complex_shaping(s)) {
        lv_obj_t* img = ui_shaper_.create_widget(parent, std::string(s), px, bold, max_w, max_lines, color, align);
        if (img) return img;
    }
    lv_obj_t* lbl = ui::label(parent, s, font, color);
    if (max_w > 0) lv_obj_set_width(lbl, max_w);
    const int32_t lh = font ? lv_font_get_line_height(font) : (px + 8);
    const int32_t ls = lv_obj_get_style_text_line_space(lbl, LV_PART_MAIN);
    if (max_lines <= 1) {
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_height(lbl, lh + 4);
    } else {
        lv_point_t sz{};
        lv_text_get_size(&sz, s, font ? font : lv_font_get_default(),
                         lv_obj_get_style_text_letter_space(lbl, LV_PART_MAIN), ls,
                         max_w > 0 ? max_w : LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        const int32_t max_h = max_lines * lh + (max_lines - 1) * ls + 2;
        if (sz.y > max_h) {
            lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
            lv_obj_set_height(lbl, max_h);
        } else {
            lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
        }
    }
    if (align != LV_TEXT_ALIGN_LEFT) lv_obj_set_style_text_align(lbl, align, 0);
    return lbl;
}

void AvocadoApp::build_title_bar(lv_obj_t* parent, const char* title, const char* right_meta,
                                const char* right_btn_icon, lv_event_cb_t right_cb,
                                const char* subtitle, const char* right_big_num) {
    lv_obj_t* bar = lv_obj_create(parent);
    lv_obj_set_size(bar, LV_PCT(100), ui::kShellTitleBarH);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, ui::kShellStatusH);
    lv_obj_add_style(bar, &st_flat_, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, ui::rule(), 0);

    // Clean borderless Back button across all screens (crisp 34px chevron-left)
    lv_obj_t* back = lv_button_create(bar);
    lv_obj_set_size(back, 52, 52);
    lv_obj_align(back, LV_ALIGN_LEFT_MID, 16, 0);
    lv_obj_set_style_bg_opa(back, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(back, 0, 0);
    lv_obj_set_style_shadow_width(back, 0, 0);
    lv_obj_set_style_radius(back, 12, 0);
    lv_obj_set_style_pad_all(back, 0, 0);
    lv_obj_set_ext_click_area(back, 12);
    lv_obj_clear_flag(back, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_center(ui::icon(back, icons::ICON_CHEVRON_LEFT,
                            font_icon_back_ ? font_icon_back_ : font_icon_lg_, ui::ink()));
    lv_obj_add_event_cb(back, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->go_back();
    }, LV_EVENT_CLICKED, this);

    int title_w = 548;
    if (right_btn_icon) title_w -= 72;
    if ((right_meta && right_meta[0]) || (right_big_num && right_big_num[0])) title_w -= 180;

    const bool has_sub = (subtitle && subtitle[0]);
    lv_obj_t* t = make_ui_text(bar, title, f_lg(), ui::ink(), title_w, 1, LV_TEXT_ALIGN_LEFT);
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 76, has_sub ? -10 : 0);

    if (has_sub) {
        lv_obj_t* sub = make_ui_text(bar, subtitle, f_xs(), ui::muted(), title_w, 1, LV_TEXT_ALIGN_LEFT);
        lv_obj_align(sub, LV_ALIGN_LEFT_MID, 76, 20);
    }

    if (right_big_num && right_big_num[0]) {
        lv_obj_t* cbox = lv_obj_create(bar);
        lv_obj_set_size(cbox, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_align(cbox, LV_ALIGN_RIGHT_MID, right_btn_icon ? -88 : -26, 0);
        lv_obj_add_style(cbox, &st_flat_, 0);
        lv_obj_set_style_bg_opa(cbox, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(cbox, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(cbox, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(cbox, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        lv_obj_set_style_pad_column(cbox, 7, 0);
        ui::label(cbox, right_big_num, f_count_big(), ui::ink());
        if (right_meta && right_meta[0]) {
            lv_obj_t* ul = ui::label(cbox, right_meta, f_xs(), ui::muted());
            lv_obj_set_style_pad_bottom(ul, 10, 0);
        }
    } else if (right_meta && right_meta[0]) {
        lv_obj_t* rm = ui::label(bar, right_meta, f_md(), ui::ink());
        lv_obj_align(rm, LV_ALIGN_RIGHT_MID, right_btn_icon ? -88 : -28, 0);
    }
    if (right_btn_icon && right_cb) {
        lv_obj_t* rb = lv_button_create(bar);
        lv_obj_set_size(rb, 54, 54);
        lv_obj_align(rb, LV_ALIGN_RIGHT_MID, -24, 0);
        lv_obj_add_style(rb, &st_row_, 0);
        lv_obj_set_style_border_color(rb, ui::ink(), 0);
        lv_obj_set_style_radius(rb, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_all(rb, 0, 0);
        lv_obj_set_ext_click_area(rb, 10);
        lv_obj_clear_flag(rb, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_center(ui::icon(rb, right_btn_icon, font_icon_md_, ui::ink()));
        lv_obj_add_event_cb(rb, right_cb, LV_EVENT_CLICKED, this);
    }
}

void AvocadoApp::build_home_dock(lv_obj_t* parent) {
    lv_obj_t* bar = lv_obj_create(parent);
    lv_obj_set_size(bar, LV_PCT(100), 96);
    lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_style(bar, &st_flat_, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, ui::rule(), 0);

    struct Slot { const char* icon; const char* txt; lv_align_t align; int x; int target; };
    const Slot slots[] = {
        {icons::ICON_LIBRARY, "Library", LV_ALIGN_LEFT_MID, 16, 0},
        {icons::ICON_GRID, "Apps", LV_ALIGN_CENTER, 0, 1},
        {icons::ICON_SETTINGS, "Settings", LV_ALIGN_RIGHT_MID, -16, 2},
    };
    for (const auto& s : slots) {
        lv_obj_t* b = lv_button_create(bar);
        lv_obj_set_size(b, 204, 86);
        lv_obj_align(b, s.align, s.x, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(b, 3, 0);
        if (font_icon_md_) ui::icon(b, s.icon, font_icon_md_, ui::ink());
        ui::label(b, s.txt, f_sm(), ui::ink());
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(s.target)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            int dst = static_cast<int>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            if (dst == 0) app->request_open_library();
            else if (dst == 1) app->open_apps_menu();
            else app->show_screen(ScreenId::Settings);
        }, LV_EVENT_CLICKED, this);
    }
}

lv_obj_t* AvocadoApp::render_loading_content(lv_obj_t* parent, const char* icon_glyph,
                                             const std::string& title, const std::string& subtitle,
                                             const std::string& status_note, int max_w) {
    lv_obj_t* wrap = lv_obj_create(parent);
    lv_obj_set_size(wrap, max_w, LV_SIZE_CONTENT);
    lv_obj_add_style(wrap, &st_flat_, 0);
    lv_obj_clear_flag(wrap, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(wrap, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(wrap, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(wrap, 16, 0);

    const char* glyph = icon_glyph ? icon_glyph : icons::ICON_BOOK_OPEN;
    if (font_icon_lg_) {
        ui::icon(wrap, glyph, font_icon_lg_, ui::ink());
    } else if (font_icon_md_) {
        ui::icon(wrap, glyph, font_icon_md_, ui::ink());
    }

    make_ui_text(wrap, title.empty() ? "Loading…" : title.c_str(), f_title(), ui::ink(),
                 std::max(120, max_w - 48), 2, LV_TEXT_ALIGN_CENTER);

    if (!subtitle.empty()) {
        make_ui_text(wrap, subtitle.c_str(), f_sm(), ui::muted(),
                     std::max(120, max_w - 80), 2, LV_TEXT_ALIGN_CENTER);
    }

    lv_obj_t* bar = lv_obj_create(wrap);
    lv_obj_set_size(bar, 72, 2);
    lv_obj_set_style_bg_color(bar, ui::ink(), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_radius(bar, 1, 0);

    if (!status_note.empty()) {
        ui::label(wrap, status_note.c_str(), f_xs(), ui::muted());
    }
    return wrap;
}

void AvocadoApp::show_loading_screen(const char* icon_glyph, const std::string& title,
                                     const std::string& subtitle, std::function<void()> task) {
    loading_icon_ = icon_glyph;
    loading_title_ = title;
    loading_subtitle_ = subtitle;
    loading_task_ = std::move(task);
    loading_started_ms_ = 0;
    show_screen(ScreenId::Loading, -1, false);
}

void AvocadoApp::render_loading_screen() {
    lv_obj_t* wrap = render_loading_content(
        root_, loading_icon_ ? loading_icon_ : icons::ICON_BOOK_OPEN,
        loading_title_.empty() ? "Loading…" : loading_title_,
        loading_subtitle_, "Please wait…", ui::kShellContentW);
    lv_obj_align(wrap, LV_ALIGN_CENTER, 0, -12);
}


}  // namespace avocado

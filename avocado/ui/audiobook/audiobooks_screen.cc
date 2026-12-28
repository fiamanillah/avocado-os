#include "avocado/ui/avocado_app.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/book_cache.h"
#include "avocado/ui/avocado_ui_helpers.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "avocado/ui/theme/avocado_icons.h"

namespace fs = std::filesystem;

namespace avocado {

void AvocadoApp::render_audiobooks() {
    std::vector<AudioBrowseItem> all_items = build_audiobooks_browse_items();
    const int total_items = static_cast<int>(all_items.size());

    // Title Bar (matches Book Library: big count + optional folder breadcrumb)
    std::string title = "Audiobooks";
    std::string subtitle;
    const char* unit_sing = "Album";
    const char* unit_plur = "Albums";
    if (audio_tab_ == AudioLibraryTab::Folders) {
        unit_sing = "Item";
        unit_plur = "Items";
        if (!active_audio_dir_.empty()) {
            title = fs::path(active_audio_dir_).filename().string();
            subtitle = "Folders › " + title;
        }
    } else if (audio_tab_ == AudioLibraryTab::Tracks) {
        unit_sing = "Track";
        unit_plur = "Tracks";
    }
    char num_buf[16];
    std::snprintf(num_buf, sizeof(num_buf), "%d", total_items);
    build_title_bar(root_, title.c_str(), total_items == 1 ? unit_sing : unit_plur, nullptr, nullptr,
                    subtitle.empty() ? nullptr : subtitle.c_str(), num_buf);

    // Sub-Toolbar (64px): [All | Folders | Tracks]  |  [Search] [Grid/List]
    constexpr int kToolbarH = 64;
    constexpr int kPagBarH = 76;
    lv_obj_t* tbar = lv_obj_create(root_);
    lv_obj_set_size(tbar, LV_PCT(100), kToolbarH);
    lv_obj_align(tbar, LV_ALIGN_TOP_MID, 0, ui::kShellStatusH + ui::kShellTitleBarH);
    lv_obj_add_style(tbar, &st_flat_, 0);
    lv_obj_clear_flag(tbar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(tbar, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(tbar, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_style_border_side(tbar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(tbar, 1, 0);
    lv_obj_set_style_border_color(tbar, ui::rule(), 0);
    lv_obj_set_style_pad_hor(tbar, 20, 0);

    lv_obj_t* tabs = lv_obj_create(tbar);
    lv_obj_set_size(tabs, LV_SIZE_CONTENT, kToolbarH);
    lv_obj_align(tabs, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_style(tabs, &st_flat_, 0);
    lv_obj_clear_flag(tabs, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(tabs, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(tabs, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_flex_flow(tabs, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tabs, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(tabs, 8, 0);

    struct ATabDef { const char* icon; const char* label; AudioLibraryTab tab; };
    const ATabDef atabs[] = {
        {icons::ICON_HEADPHONES, "All", AudioLibraryTab::All},
        {icons::ICON_FOLDER, "Folders", AudioLibraryTab::Folders},
        {icons::ICON_AUDIO_LINES, "Tracks", AudioLibraryTab::Tracks},
    };
    for (const auto& td : atabs) {
        bool act = (audio_tab_ == td.tab);
        lv_obj_t* b = lv_button_create(tabs);
        lv_obj_set_height(b, 44);
        lv_obj_add_style(b, act ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_color(b, act ? ui::ink() : ui::rule(), 0);
        lv_obj_set_style_radius(b, 22, 0);
        lv_obj_set_style_pad_hor(b, 14, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_set_ext_click_area(b, 8);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 5, 0);
        lv_color_t fg = act ? ui::paper() : ui::ink();
        if (font_icon_xs_) ui::icon(b, td.icon, font_icon_xs_, fg);
        ui::label(b, td.label, f_sm(), fg);
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(td.tab)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->audio_tab_ = static_cast<AudioLibraryTab>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            a->active_audio_dir_.clear();
            a->audio_page_ = 0;
            a->show_screen(ScreenId::Audiobooks, -1, false);
        }, LV_EVENT_CLICKED, this);
    }

    // Right controls: Search + Segmented Grid/List Toggle
    lv_obj_t* rctrl = lv_obj_create(tbar);
    lv_obj_set_size(rctrl, LV_SIZE_CONTENT, kToolbarH);
    lv_obj_align(rctrl, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_style(rctrl, &st_flat_, 0);
    lv_obj_clear_flag(rctrl, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(rctrl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(rctrl, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_flex_flow(rctrl, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(rctrl, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(rctrl, 8, 0);

    const bool search_active = !audio_search_.empty();
    lv_obj_t* sbtn = lv_button_create(rctrl);
    lv_obj_set_size(sbtn, 46, 46);
    lv_obj_add_style(sbtn, search_active ? &st_btn_solid_ : &st_row_, 0);
    lv_obj_set_style_border_color(sbtn, ui::ink(), 0);
    lv_obj_set_style_radius(sbtn, 23, 0);
    lv_obj_set_style_pad_all(sbtn, 0, 0);
    lv_obj_set_ext_click_area(sbtn, 8);
    lv_obj_clear_flag(sbtn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    if (font_icon_sm_) {
        lv_obj_center(ui::icon(sbtn, icons::ICON_SEARCH, font_icon_sm_, search_active ? ui::paper() : ui::ink()));
    }
    lv_obj_add_event_cb(sbtn, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_audio_search();
    }, LV_EVENT_CLICKED, this);

    lv_obj_t* view_seg = lv_obj_create(rctrl);
    lv_obj_set_size(view_seg, 94, 46);
    lv_obj_add_style(view_seg, &st_row_, 0);
    lv_obj_set_style_border_color(view_seg, ui::ink(), 0);
    lv_obj_set_style_radius(view_seg, 23, 0);
    lv_obj_set_style_pad_all(view_seg, 3, 0);
    lv_obj_clear_flag(view_seg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(view_seg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(view_seg, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_flex_flow(view_seg, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(view_seg, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto add_aview_btn = [&](const char* ic, bool is_grid, bool act) {
        lv_obj_t* vb = lv_button_create(view_seg);
        lv_obj_set_size(vb, 43, 38);
        lv_obj_set_style_bg_color(vb, act ? ui::ink() : ui::paper(), 0);
        lv_obj_set_style_bg_opa(vb, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(vb, 0, 0);
        lv_obj_set_style_shadow_width(vb, 0, 0);
        lv_obj_set_style_radius(vb, 19, 0);
        lv_obj_set_style_pad_all(vb, 0, 0);
        lv_obj_set_ext_click_area(vb, 6);
        lv_obj_clear_flag(vb, LV_OBJ_FLAG_GESTURE_BUBBLE);
        if (font_icon_sm_) lv_obj_center(ui::icon(vb, ic, font_icon_sm_, act ? ui::paper() : ui::ink()));
        lv_obj_set_user_data(vb, reinterpret_cast<void*>(static_cast<uintptr_t>(is_grid ? 1 : 0)));
        lv_obj_add_event_cb(vb, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            bool want_grid = reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))) != 0;
            if (a->cfg_.audio_grid_view != want_grid) {
                a->cfg_.audio_grid_view = want_grid;
                a->mark_config_dirty();
                a->show_screen(ScreenId::Audiobooks, -1, false);
            }
        }, LV_EVENT_CLICKED, this);
    };
    add_aview_btn(icons::ICON_GRID, true, cfg_.audio_grid_view);
    add_aview_btn(icons::ICON_LIST, false, !cfg_.audio_grid_view);

    // Optional Active Search Chip Bar
    int search_bar_h = 0;
    if (search_active) {
        search_bar_h = 54;
        lv_obj_t* sbar = lv_obj_create(root_);
        lv_obj_set_size(sbar, LV_PCT(100), search_bar_h);
        lv_obj_align(sbar, LV_ALIGN_TOP_MID, 0, ui::kShellStatusH + ui::kShellTitleBarH + kToolbarH);
        lv_obj_add_style(sbar, &st_flat_, 0);
        lv_obj_set_style_bg_color(sbar, ui::card(), 0);
        lv_obj_set_style_border_side(sbar, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(sbar, 1, 0);
        lv_obj_set_style_border_color(sbar, ui::rule(), 0);
        lv_obj_set_style_pad_hor(sbar, 20, 0);
        lv_obj_clear_flag(sbar, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(sbar, LV_OBJ_FLAG_GESTURE_BUBBLE);

        std::string sdesc = "Search: \"" + audio_search_ + "\"  ·  " + std::to_string(total_items) +
                            (total_items == 1 ? " match" : " matches");
        lv_obj_t* slbl = ui::label(sbar, sdesc.c_str(), f_xs(), ui::ink());
        lv_label_set_long_mode(slbl, LV_LABEL_LONG_DOT);
        lv_obj_set_width(slbl, 460);
        lv_obj_align(slbl, LV_ALIGN_LEFT_MID, 0, 0);

        lv_obj_t* clr = lv_button_create(sbar);
        lv_obj_set_size(clr, 116, 40);
        lv_obj_align(clr, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_style(clr, &st_row_, 0);
        lv_obj_set_style_border_width(clr, 2, 0);
        lv_obj_set_style_border_color(clr, ui::ink(), 0);
        lv_obj_set_style_radius(clr, 20, 0);
        lv_obj_set_style_pad_all(clr, 0, 0);
        lv_obj_set_ext_click_area(clr, 12);
        lv_obj_center(ui::label(clr, "Clear ×", f_sm(), ui::ink()));
        lv_obj_add_event_cb(clr, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->set_audio_search("");
        }, LV_EVENT_CLICKED, this);
    }

    const int np_bar_h = audio_player_.is_open() ? 76 : 0;
    const int content_top = ui::kShellStatusH + ui::kShellTitleBarH + kToolbarH + search_bar_h + 12;
    const int content_h = kDisplayHeight - content_top - kPagBarH - np_bar_h - 8;

    lv_obj_t* container = lv_obj_create(root_);
    lv_obj_set_size(container, ui::kShellContentW, content_h);
    lv_obj_align(container, LV_ALIGN_TOP_MID, 0, content_top);
    lv_obj_add_style(container, &st_flat_, 0);
    lv_obj_clear_flag(container, LV_OBJ_FLAG_SCROLLABLE);

    auto add_pill = [&](lv_obj_t* parent, const char* txt, bool solid, const char* icon = nullptr) -> lv_obj_t* {
        lv_obj_t* p = lv_obj_create(parent);
        lv_obj_set_size(p, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(p, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(p, solid ? ui::ink() : ui::paper(), 0);
        lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(p, ui::ink(), 0);
        lv_obj_set_style_border_width(p, 2, 0);
        lv_obj_set_style_radius(p, 6, 0);
        lv_obj_set_style_pad_hor(p, 7, 0);
        lv_obj_set_style_pad_ver(p, 2, 0);
        lv_obj_set_flex_flow(p, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(p, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(p, 4, 0);
        lv_color_t fg = solid ? ui::paper() : ui::ink();
        if (icon && font_icon_xs_) ui::icon(p, icon, font_icon_xs_, fg);
        if (txt && txt[0]) ui::label(p, txt, f_xs(), fg);
        return p;
    };

    auto open_audio_cb = [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        size_t idx = reinterpret_cast<size_t>(
            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
        if (idx >= a->audio_page_items_.size()) return;
        const auto item = a->audio_page_items_[idx];
        if (item.is_container_folder) {
            a->active_audio_dir_ = item.full_path;
            a->audio_page_ = 0;
            a->show_screen(ScreenId::Audiobooks, -1, false);
        } else if (item.is_playable_book) {
            a->open_audiobook_path(item.full_path);
        } else if (!item.parent_book_dir.empty()) {
            a->open_audiobook_path(item.parent_book_dir, item.full_path);
        } else {
            a->open_audiobook_path(item.full_path);
        }
    };

    if (audio_page_items_.empty()) {
        lv_obj_t* empty_box = lv_obj_create(container);
        lv_obj_set_size(empty_box, ui::kShellContentW, 180);
        lv_obj_align(empty_box, LV_ALIGN_CENTER, 0, -40);
        lv_obj_add_style(empty_box, &st_flat_, 0);
        lv_obj_clear_flag(empty_box, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(empty_box, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(empty_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(empty_box, 12, 0);
        if (font_icon_lg_) ui::icon(empty_box, icons::ICON_HEADPHONES, font_icon_lg_, ui::muted());
        ui::label(empty_box, "No audiobooks or music found", f_md(), ui::ink());
        ui::label(empty_box, "Drop MP3 folders into /audiobooks/ or /music/.", f_xs(), ui::muted());
    } else if (cfg_.audio_grid_view) {
        // 3x2 Paginated Album Art Grid (192x192 square cached MP3 thumbnails, lazy 1/tick)
        lv_obj_set_flex_flow(container, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(container, 18, 0);
        lv_obj_set_style_pad_column(container, 15, 0);

        for (size_t i = 0; i < audio_page_items_.size(); ++i) {
            const auto& it = audio_page_items_[i];
            lv_obj_t* tile = lv_button_create(container);
            lv_obj_set_size(tile, 194, 336);
            lv_obj_add_style(tile, &st_row_, 0);
            lv_obj_set_style_border_color(tile, ui::ink(), 0);
            lv_obj_set_style_pad_all(tile, 0, 0);
            lv_obj_set_style_radius(tile, 10, 0);
            lv_obj_set_style_clip_corner(tile, true, 0);
            lv_obj_clear_flag(tile, LV_OBJ_FLAG_SCROLLABLE);

            lv_obj_t* cov_box = lv_obj_create(tile);
            lv_obj_set_size(cov_box, 192, 192);
            lv_obj_align(cov_box, LV_ALIGN_TOP_MID, 0, 0);
            lv_obj_add_style(cov_box, &st_flat_, 0);
            lv_obj_set_style_bg_color(cov_box, ui::card(), 0);
            lv_obj_set_style_border_side(cov_box, LV_BORDER_SIDE_BOTTOM, 0);
            lv_obj_set_style_border_width(cov_box, 1, 0);
            lv_obj_set_style_border_color(cov_box, ui::rule(), 0);
            lv_obj_clear_flag(cov_box, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(cov_box, LV_OBJ_FLAG_CLICKABLE);

            lv_obj_t* art_slot = lv_obj_create(cov_box);
            lv_obj_set_size(art_slot, 192, 192);
            lv_obj_center(art_slot);
            lv_obj_add_style(art_slot, &st_flat_, 0);
            lv_obj_set_style_bg_opa(art_slot, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(art_slot, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(art_slot, LV_OBJ_FLAG_CLICKABLE);

            const lv_image_dsc_t* cov =
                it.cover_source_path.empty() ? nullptr
                                             : cover_cache_.get_cached_only(it.cover_source_path, 192, 192, true);
            if (cov) {
                lv_obj_t* img = lv_image_create(art_slot);
                lv_image_set_src(img, cov);
                lv_obj_center(img);
            } else {
                const char* ph_ic = it.is_container_folder ? icons::ICON_FOLDER : icons::ICON_HEADPHONES;
                if (font_icon_lg_) lv_obj_align(ui::icon(art_slot, ph_ic, font_icon_lg_, ui::ink()), LV_ALIGN_CENTER, 0, -20);
                lv_obj_t* ft = make_ui_text(art_slot, it.title.c_str(), f_xs(), ui::muted(), 160, 2, LV_TEXT_ALIGN_CENTER);
                lv_obj_align(ft, LV_ALIGN_CENTER, 0, 34);

                if (!it.cover_source_path.empty() && !cover_cache_.is_known_missing(it.cover_source_path)) {
                    pending_covers_.push_back(
                        PendingCoverSlot{it.cover_source_path, 192, 192, art_slot, library_render_gen_, true, nullptr});
                }
            }

            // Corner status / chapter count badge
            if (it.is_playing_now) {
                lv_obj_align(add_pill(cov_box, "PLAY", true, icons::ICON_AUDIO_LINES), LV_ALIGN_TOP_RIGHT, -8, 8);
            } else if (it.is_container_folder) {
                char cb[20];
                std::snprintf(cb, sizeof(cb), "%d", it.track_count);
                lv_obj_align(add_pill(cov_box, cb, true, icons::ICON_FOLDER), LV_ALIGN_TOP_RIGHT, -8, 8);
            } else if (it.track_count > 1) {
                char cb[20];
                std::snprintf(cb, sizeof(cb), "%d ch", it.track_count);
                lv_obj_align(add_pill(cov_box, cb, true), LV_ALIGN_TOP_RIGHT, -8, 8);
            } else {
                lv_obj_align(add_pill(cov_box, "MP3", false), LV_ALIGN_TOP_RIGHT, -8, 8);
            }

            lv_obj_t* ttl = make_ui_text(tile, it.title.c_str(), f_sm(), ui::ink(), 174, 2, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(ttl, LV_ALIGN_TOP_LEFT, 10, 198);

            lv_obj_t* sub = make_ui_text(tile, it.subtitle.c_str(), f_xs(), ui::muted(), 174, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(sub, LV_ALIGN_TOP_LEFT, 10, 264);

            lv_obj_t* pbar = lv_bar_create(tile);
            lv_obj_set_size(pbar, 174, 8);
            lv_bar_set_range(pbar, 0, 100);
            lv_bar_set_value(pbar, it.progress_pct, LV_ANIM_OFF);
            lv_obj_align(pbar, LV_ALIGN_BOTTOM_MID, 0, -12);
            lv_obj_set_style_bg_color(pbar, lv_color_hex(0xDCDCDC), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(pbar, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_border_width(pbar, 1, LV_PART_MAIN);
            lv_obj_set_style_border_color(pbar, lv_color_hex(0x888888), LV_PART_MAIN);
            lv_obj_set_style_border_opa(pbar, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_bg_color(pbar, ui::ink(), LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(pbar, LV_OPA_COVER, LV_PART_INDICATOR);
            lv_obj_set_style_radius(pbar, 3, LV_PART_MAIN);
            lv_obj_set_style_radius(pbar, 3, LV_PART_INDICATOR);

            lv_obj_set_user_data(tile, reinterpret_cast<void*>(i));
            lv_obj_add_event_cb(tile, open_audio_cb, LV_EVENT_CLICKED, this);
        }
    } else {
        // Editorial Paginated List View (6/page, 88x88 square cached MP3 thumbnails)
        lv_obj_set_flex_flow(container, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(container, 12, 0);

        for (size_t i = 0; i < audio_page_items_.size(); ++i) {
            const auto& it = audio_page_items_[i];
            lv_obj_t* row = lv_button_create(container);
            lv_obj_set_size(row, ui::kShellContentW, 118);
            lv_obj_add_style(row, &st_row_, 0);
            lv_obj_set_style_border_color(row, ui::ink(), 0);
            lv_obj_set_style_pad_all(row, 10, 0);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

            lv_obj_t* thumb = lv_obj_create(row);
            lv_obj_set_size(thumb, 92, 92);
            lv_obj_align(thumb, LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_add_style(thumb, &st_row_, 0);
            lv_obj_set_style_bg_color(thumb, ui::card(), 0);
            lv_obj_set_style_pad_all(thumb, 0, 0);
            lv_obj_set_style_radius(thumb, 8, 0);
            lv_obj_set_style_clip_corner(thumb, true, 0);
            lv_obj_clear_flag(thumb, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(thumb, LV_OBJ_FLAG_CLICKABLE);

            const lv_image_dsc_t* cov =
                it.cover_source_path.empty() ? nullptr
                                             : cover_cache_.get_cached_only(it.cover_source_path, 88, 88, true);
            if (cov) {
                lv_obj_t* img = lv_image_create(thumb);
                lv_image_set_src(img, cov);
                lv_obj_center(img);
            } else {
                const char* ic = it.is_container_folder ? icons::ICON_FOLDER : icons::ICON_HEADPHONES;
                if (font_icon_md_) lv_obj_center(ui::icon(thumb, ic, font_icon_md_, ui::ink()));
                if (!it.cover_source_path.empty() && !cover_cache_.is_known_missing(it.cover_source_path)) {
                    pending_covers_.push_back(
                        PendingCoverSlot{it.cover_source_path, 88, 88, thumb, library_render_gen_, true, nullptr});
                }
            }

            lv_obj_t* name = make_ui_text(row, it.title.c_str(), f_md(), ui::ink(), 444, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(name, LV_ALIGN_TOP_LEFT, 108, 2);

            lv_obj_t* sub = make_ui_text(row, it.subtitle.c_str(), f_xs(), ui::muted(), 444, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(sub, LV_ALIGN_TOP_LEFT, 108, 36);

            lv_obj_t* tags = lv_obj_create(row);
            lv_obj_set_size(tags, 444, 32);
            lv_obj_align(tags, LV_ALIGN_BOTTOM_LEFT, 108, 0);
            lv_obj_add_style(tags, &st_flat_, 0);
            lv_obj_set_style_bg_opa(tags, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(tags, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(tags, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_flex_flow(tags, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(tags, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(tags, 8, 0);

            if (it.is_playing_now) {
                add_pill(tags, "Playing", true, icons::ICON_AUDIO_LINES);
            } else if (it.is_container_folder) {
                add_pill(tags, "FOLDER", false, icons::ICON_FOLDER_OPEN);
            } else if (it.is_playable_book) {
                add_pill(tags, "Audiobook", it.progress_pct > 0, icons::ICON_HEADPHONES);
            } else {
                add_pill(tags, "MP3 Track", false);
            }
            if (it.progress_pct > 0) {
                char pb[16];
                std::snprintf(pb, sizeof(pb), "%u%%", it.progress_pct);
                add_pill(tags, pb, false);
            }

            if (font_icon_sm_) {
                lv_obj_align(ui::icon(row, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, ui::muted()),
                             LV_ALIGN_RIGHT_MID, -6, 0);
            }
            lv_obj_set_user_data(row, reinterpret_cast<void*>(i));
            lv_obj_add_event_cb(row, open_audio_cb, LV_EVENT_CLICKED, this);
        }
    }

    // Optional Now-Playing Mini-Strip right above Pagination Bar
    if (audio_player_.is_open()) {
        const auto& ast = audio_player_.state();
        const std::string tname = (ast.track_idx >= 0 && ast.track_idx < static_cast<int>(ast.tracks.size()))
                                      ? ast.tracks[static_cast<size_t>(ast.track_idx)].title
                                      : ast.book_name;
        lv_obj_t* np = lv_obj_create(root_);
        lv_obj_set_size(np, ui::kShellContentW, 64);
        lv_obj_align(np, LV_ALIGN_BOTTOM_MID, 0, -(kPagBarH + 8));
        lv_obj_add_style(np, &st_btn_solid_, 0);
        lv_obj_set_style_pad_hor(np, 14, 0);
        lv_obj_set_style_pad_ver(np, 0, 0);
        lv_obj_clear_flag(np, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t* go_p = lv_button_create(np);
        lv_obj_set_size(go_p, ui::kShellContentW - 92, 56);
        lv_obj_align(go_p, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_set_style_bg_opa(go_p, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(go_p, 0, 0);
        lv_obj_set_style_shadow_width(go_p, 0, 0);
        lv_obj_set_style_pad_all(go_p, 0, 0);
        lv_obj_clear_flag(go_p, LV_OBJ_FLAG_SCROLLABLE);
        if (font_icon_sm_) {
            lv_obj_align(ui::icon(go_p, ast.playing ? icons::ICON_AUDIO_LINES : icons::ICON_HEADPHONES,
                                   font_icon_sm_, ui::paper()),
                         LV_ALIGN_LEFT_MID, 0, 0);
        }
        lv_obj_t* npt = make_ui_text(go_p, tname.c_str(), f_sm(), ui::paper(), ui::kShellContentW - 140, 1, LV_TEXT_ALIGN_LEFT);
        lv_obj_align(npt, LV_ALIGN_TOP_LEFT, 34, 6);

        std::string nps = std::string(ast.playing ? "Playing · " : "Paused · ") + ast.book_name;
        lv_obj_t* nps_l = make_ui_text(go_p, nps.c_str(), f_xs(), lv_color_hex(0xDCDCDC), ui::kShellContentW - 140, 1, LV_TEXT_ALIGN_LEFT);
        lv_obj_align(nps_l, LV_ALIGN_BOTTOM_LEFT, 34, -6);
        lv_obj_add_event_cb(go_p, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->show_screen(ScreenId::AudiobookPlayer);
        }, LV_EVENT_CLICKED, this);

        lv_obj_t* ppb = lv_button_create(np);
        lv_obj_set_size(ppb, 46, 46);
        lv_obj_align(ppb, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_set_style_bg_color(ppb, ui::paper(), 0);
        lv_obj_set_style_bg_opa(ppb, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(ppb, 0, 0);
        lv_obj_set_style_radius(ppb, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_all(ppb, 0, 0);
        if (font_icon_sm_) {
            lv_obj_center(ui::icon(ppb, ast.playing ? icons::ICON_PAUSE : icons::ICON_PLAY,
                                    font_icon_sm_, ui::ink()));
        }
        lv_obj_add_event_cb(ppb, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->toggle_audio_playback();
        }, LV_EVENT_CLICKED, this);
    }

    // Bottom Pagination Bar (76px): [ < Prev ]  Page X / Y  [ Next > ]
    lv_obj_t* pfoot = lv_obj_create(root_);
    lv_obj_set_size(pfoot, kDisplayWidth, kPagBarH);
    lv_obj_align(pfoot, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_style(pfoot, &st_flat_, 0);
    lv_obj_clear_flag(pfoot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_side(pfoot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(pfoot, 1, 0);
    lv_obj_set_style_border_color(pfoot, ui::rule(), 0);
    lv_obj_set_style_pad_hor(pfoot, 28, 0);

    auto make_apage_btn = [&](const char* txt, const char* ic, bool icon_left, bool enabled,
                              lv_align_t align, int delta) {
        lv_obj_t* b = lv_button_create(pfoot);
        lv_obj_set_size(b, 152, 50);
        lv_obj_align(b, align, 0, 0);
        lv_obj_add_style(b, enabled ? &st_btn_ : &st_row_, 0);
        if (!enabled) {
            lv_obj_set_style_bg_color(b, lv_color_hex(0xEBEBEB), 0);
            lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(b, 1, 0);
            lv_obj_set_style_border_color(b, lv_color_hex(0xC2C2C2), 0);
        } else {
            lv_obj_set_style_border_color(b, ui::ink(), 0);
        }
        lv_obj_set_style_radius(b, 25, 0);
        lv_obj_set_style_pad_hor(b, 14, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 8, 0);
        lv_color_t fg = enabled ? ui::ink() : lv_color_hex(0x969696);
        if (icon_left && font_icon_sm_) ui::icon(b, ic, font_icon_sm_, fg);
        ui::label(b, txt, f_sm(), fg);
        if (!icon_left && font_icon_sm_) ui::icon(b, ic, font_icon_sm_, fg);
        if (enabled) {
            lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
            lv_obj_add_event_cb(b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int d = static_cast<int>(reinterpret_cast<intptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->audio_turn_page(d);
            }, LV_EVENT_CLICKED, this);
        } else {
            lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
        }
    };

    make_apage_btn("Prev", icons::ICON_CHEVRON_LEFT, true, audio_page_ > 0, LV_ALIGN_LEFT_MID, -1);
    char pbuf[32];
    std::snprintf(pbuf, sizeof(pbuf), "Page %d / %d", audio_page_ + 1, audio_total_pages_);
    lv_obj_align(ui::label(pfoot, pbuf, f_md(), ui::ink()), LV_ALIGN_CENTER, 0, 0);
    make_apage_btn("Next", icons::ICON_CHEVRON_RIGHT, false, audio_page_ + 1 < audio_total_pages_, LV_ALIGN_RIGHT_MID, +1);
}

}  // namespace avocado

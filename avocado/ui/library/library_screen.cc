#include "avocado/ui/avocado_app.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/book_cache.h"
#include "avocado/ui/avocado_ui_helpers.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <sys/stat.h>

#include "avocado/ui/theme/avocado_icons.h"

namespace fs = std::filesystem;

namespace avocado {

bool AvocadoApp::library_query_matches_cache(const LibraryQuery& q) const {
    return library_sorted_query_.tab == q.tab &&
           library_sorted_query_.status == q.status &&
           library_sorted_query_.format == q.format &&
           library_sorted_query_.sort == q.sort &&
           library_sorted_query_.sort_asc == q.sort_asc &&
           library_sorted_query_.active_category == q.active_category &&
           library_sorted_query_.active_subdir == q.active_subdir &&
           library_sorted_query_.search == q.search;
}

void AvocadoApp::render_library() {
    library_query_.page_size = 6;
    std::vector<std::string> next_page_covers;
    LibraryPageResult page_res;
    bool got_lock = false;
    {
        std::unique_lock<std::mutex> lk(companion_mu_, std::try_to_lock);
        if (lk.owns_lock()) {
            got_lock = true;
            if (!library_cache_valid_) {
                refresh_library_cache_unlocked(false);
            }
            if (!library_sorted_valid_ || !library_query_matches_cache(library_query_)) {
                library_sorted_items_ = build_library_all(
                    paths_, progress_store_, library_index_, library_query_,
                    &cached_library_books_, &cached_library_root_dirs_, &category_store_,
                    /*allow_probe=*/false);
                library_sorted_query_ = library_query_;
                library_sorted_valid_ = true;
            }
            page_res = slice_library_page(library_sorted_items_, library_query_.page, 6, &next_page_covers);
        }
    }
    if (got_lock && !library_probe_job_.active.load(std::memory_order_relaxed)) {
        start_library_probe_async(/*refresh_dir_scan=*/false, /*open_library_on_done=*/false);
    }
    if (got_lock) {
        library_retry_render_ = false;
        library_query_.page = page_res.page;
        library_total_items_ = page_res.total_items;
        library_total_pages_ = page_res.total_pages;
        library_page_items_ = std::move(page_res.items);
    } else {
        library_retry_render_ = true;
        page_res.total_pages = library_total_pages_;
        page_res.page = library_query_.page;
        page_res.total_items = library_total_items_;
        page_res.has_prev = (page_res.page > 0);
        page_res.has_next = (page_res.page + 1 < page_res.total_pages);
    }

    // Title Bar: Circular Back + Title (+ breadcrumb subtitle) + Bigger Count (NO view toggle here!)
    std::string title = "Library";
    std::string subtitle;
    const char* unit_sing = "Book";
    const char* unit_plur = "Books";
    if (library_query_.tab == LibraryTab::Categories) {
        if (!library_query_.active_category.empty()) {
            title = library_query_.active_category;
            subtitle = "Categories › " + library_query_.active_category;
        } else {
            unit_sing = "Category";
            unit_plur = "Categories";
        }
    } else if (library_query_.tab == LibraryTab::Folders) {
        if (library_query_.active_subdir.empty()) {
            unit_sing = "Folder";
            unit_plur = "Folders";
        } else if (library_query_.active_subdir == "__root__") {
            title = "General";
            subtitle = "Folders › General";
        } else {
            title = fs::path(library_query_.active_subdir).filename().string();
            subtitle = "Folders › " + library_query_.active_subdir;
        }
    }

    char num_buf[16];
    std::snprintf(num_buf, sizeof(num_buf), "%d", page_res.total_items);
    const char* unit_lbl = (page_res.total_items == 1) ? unit_sing : unit_plur;
    build_title_bar(root_, title.c_str(), unit_lbl, nullptr, nullptr,
                    subtitle.empty() ? nullptr : subtitle.c_str(), num_buf);

    // Sub-Toolbar (64px) below Title Bar: [Books | Authors | Folders]  |  [Search] [Grid/List] [Filter&Sort]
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

    // Left: Browse Mode tabs (Books | Categories | Folders)
    lv_obj_t* tabs = lv_obj_create(tbar);
    lv_obj_set_size(tabs, LV_SIZE_CONTENT, kToolbarH);
    lv_obj_align(tabs, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_style(tabs, &st_flat_, 0);
    lv_obj_clear_flag(tabs, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(tabs, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(tabs, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_flex_flow(tabs, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tabs, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(tabs, 6, 0);

    struct TabDef { const char* icon; const char* label; LibraryTab tab; };
    const TabDef tab_defs[] = {
        {icons::ICON_BOOK, "Books", LibraryTab::Books},
        {icons::ICON_LIBRARY, "Categories", LibraryTab::Categories},
        {icons::ICON_FOLDER, "Folders", LibraryTab::Folders},
    };
    for (const auto& td : tab_defs) {
        bool active = (library_query_.tab == td.tab);
        lv_obj_t* b = lv_button_create(tabs);
        lv_obj_set_height(b, 44);
        lv_obj_add_style(b, active ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_color(b, active ? ui::ink() : ui::rule(), 0);
        lv_obj_set_style_radius(b, 22, 0);
        lv_obj_set_style_pad_hor(b, 12, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_set_ext_click_area(b, 8);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 5, 0);
        lv_color_t fg = active ? ui::paper() : ui::ink();
        if (font_icon_xs_) ui::icon(b, td.icon, font_icon_xs_, fg);
        ui::label(b, td.label, f_sm(), fg);
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(td.tab)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            auto next_tab = static_cast<LibraryTab>(reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            a->library_query_.tab = next_tab;
            a->library_query_.active_category.clear();
            a->library_query_.active_subdir.clear();
            a->library_query_.page = 0;
            a->show_screen(ScreenId::Library);
        }, LV_EVENT_CLICKED, this);
    }

    // Right: Search + Segmented Grid/List Toggler + Filter & Sort Sheet button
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

    // Search button (opens fast E-Ink on-screen keyboard)
    const bool search_active = !library_query_.search.empty();
    lv_obj_t* sbtn = lv_button_create(rctrl);
    lv_obj_set_size(sbtn, 46, 46);
    lv_obj_add_style(sbtn, search_active ? &st_btn_solid_ : &st_row_, 0);
    lv_obj_set_style_border_color(sbtn, ui::ink(), 0);
    lv_obj_set_style_radius(sbtn, 23, 0);
    lv_obj_set_style_pad_all(sbtn, 0, 0);
    lv_obj_set_ext_click_area(sbtn, 8);
    lv_obj_clear_flag(sbtn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    if (font_icon_sm_) {
        lv_obj_center(ui::icon(sbtn, icons::ICON_SEARCH, font_icon_sm_,
                                search_active ? ui::paper() : ui::ink()));
    }
    lv_obj_add_event_cb(sbtn, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_library_search();
    }, LV_EVENT_CLICKED, this);

    // Segmented Grid / List toggle capsule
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

    auto add_view_btn = [&](const char* ic, bool is_grid, bool active) {
        lv_obj_t* vb = lv_button_create(view_seg);
        lv_obj_set_size(vb, 43, 38);
        lv_obj_set_style_bg_color(vb, active ? ui::ink() : ui::paper(), 0);
        lv_obj_set_style_bg_opa(vb, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(vb, 0, 0);
        lv_obj_set_style_shadow_width(vb, 0, 0);
        lv_obj_set_style_radius(vb, 19, 0);
        lv_obj_set_style_pad_all(vb, 0, 0);
        lv_obj_set_ext_click_area(vb, 6);
        lv_obj_clear_flag(vb, LV_OBJ_FLAG_GESTURE_BUBBLE);
        if (font_icon_sm_) lv_obj_center(ui::icon(vb, ic, font_icon_sm_, active ? ui::paper() : ui::ink()));
        lv_obj_set_user_data(vb, reinterpret_cast<void*>(static_cast<uintptr_t>(is_grid ? 1 : 0)));
        lv_obj_add_event_cb(vb, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            bool want_grid = reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))) != 0;
            if (a->cfg_.library_grid_view != want_grid) {
                a->cfg_.library_grid_view = want_grid;
                a->mark_config_dirty();
                a->show_screen(ScreenId::Library);
            }
        }, LV_EVENT_CLICKED, this);
    };
    add_view_btn(icons::ICON_GRID, true, cfg_.library_grid_view);
    add_view_btn(icons::ICON_LIST, false, !cfg_.library_grid_view);

    // Filter & Sort Bottom Sheet button
    bool filt_active = library_query_.has_active_filter();
    lv_obj_t* fbtn = lv_button_create(rctrl);
    lv_obj_set_size(fbtn, 46, 46);
    lv_obj_add_style(fbtn, filt_active ? &st_btn_solid_ : &st_row_, 0);
    lv_obj_set_style_border_color(fbtn, ui::ink(), 0);
    lv_obj_set_style_radius(fbtn, 23, 0);
    lv_obj_set_style_pad_all(fbtn, 0, 0);
    lv_obj_set_ext_click_area(fbtn, 8);
    lv_obj_clear_flag(fbtn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    if (font_icon_sm_) {
        lv_obj_center(ui::icon(fbtn, icons::ICON_SLIDERS, font_icon_sm_,
                                filt_active ? ui::paper() : ui::ink()));
    }
    lv_obj_add_event_cb(fbtn, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->open_library_sheet();
    }, LV_EVENT_CLICKED, this);

    // Optional Active Search Chip Bar (only shown while a search query is active)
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

        lv_obj_t* sleft = lv_obj_create(sbar);
        lv_obj_set_size(sleft, 468, 36);
        lv_obj_align(sleft, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_add_style(sleft, &st_flat_, 0);
        lv_obj_set_style_bg_opa(sleft, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(sleft, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(sleft, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(sleft, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(sleft, 8, 0);
        if (font_icon_xs_) ui::icon(sleft, icons::ICON_SEARCH, font_icon_xs_, ui::ink());
        std::string sdesc = "Search: \"" + library_query_.search + "\"  ·  " +
                            std::to_string(page_res.total_items) +
                            (page_res.total_items == 1 ? " match" : " matches");
        lv_obj_t* slbl = ui::label(sleft, sdesc.c_str(), f_xs(), ui::ink());
        lv_label_set_long_mode(slbl, LV_LABEL_LONG_DOT);
        lv_obj_set_width(slbl, 434);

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
            a->set_library_search("");
        }, LV_EVENT_CLICKED, this);
    }

    // Paginated Content Area (non-scrolling — crisp e-ink pagination!)
    const int content_top = ui::kShellStatusH + ui::kShellTitleBarH + kToolbarH + search_bar_h + 12;
    const int content_h = kDisplayHeight - content_top - kPagBarH - 8;
    lv_obj_t* container = lv_obj_create(root_);
    lv_obj_set_size(container, ui::kShellContentW, content_h);
    lv_obj_align(container, LV_ALIGN_TOP_MID, 0, content_top);
    lv_obj_add_style(container, &st_flat_, 0);
    lv_obj_clear_flag(container, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(container, LV_SCROLLBAR_MODE_OFF);
    library_cards_wrap_ = container;
    lv_obj_add_event_cb(container, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (a->library_cards_wrap_ == static_cast<lv_obj_t*>(lv_event_get_target(e))) {
            a->library_cards_wrap_ = nullptr;
        }
    }, LV_EVENT_DELETE, this);

    render_library_cards_content(container, cfg_.library_grid_view);

    // Bottom Pagination Bar (76px): [ ← Prev ]   Page 1 / 2   [ Next → ]
    lv_obj_t* pfoot = lv_obj_create(root_);
    lv_obj_set_size(pfoot, LV_PCT(100), kPagBarH);
    lv_obj_align(pfoot, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_style(pfoot, &st_flat_, 0);
    lv_obj_clear_flag(pfoot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(pfoot, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(pfoot, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_style_border_side(pfoot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(pfoot, 1, 0);
    lv_obj_set_style_border_color(pfoot, ui::rule(), 0);
    lv_obj_set_style_pad_hor(pfoot, 28, 0);

    auto make_page_btn = [&](const char* txt, const char* ic, bool icon_left, lv_align_t align,
                             int delta, lv_obj_t*& out_btn) {
        lv_obj_t* b = lv_button_create(pfoot);
        lv_obj_set_size(b, 152, 50);
        lv_obj_align(b, align, 0, 0);
        lv_obj_add_style(b, &st_btn_, 0);
        lv_obj_set_style_radius(b, 25, 0);
        lv_obj_set_style_pad_hor(b, 14, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_set_ext_click_area(b, 10);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 8, 0);
        if (icon_left && font_icon_sm_) ui::icon(b, ic, font_icon_sm_, ui::ink());
        ui::label(b, txt, f_sm(), ui::ink());
        if (!icon_left && font_icon_sm_) ui::icon(b, ic, font_icon_sm_, ui::ink());
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            int d = static_cast<int>(reinterpret_cast<intptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
            a->library_turn_page(d);
        }, LV_EVENT_CLICKED, this);
        out_btn = b;
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            auto* tgt = static_cast<lv_obj_t*>(lv_event_get_target(e));
            if (a->library_prev_btn_ == tgt) a->library_prev_btn_ = nullptr;
            if (a->library_next_btn_ == tgt) a->library_next_btn_ = nullptr;
        }, LV_EVENT_DELETE, this);
    };

    make_page_btn("Prev", icons::ICON_CHEVRON_LEFT, true, LV_ALIGN_LEFT_MID, -1, library_prev_btn_);

    library_page_lbl_ = ui::label(pfoot, "", f_md(), ui::ink());
    lv_obj_align(library_page_lbl_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(library_page_lbl_, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (a->library_page_lbl_ == static_cast<lv_obj_t*>(lv_event_get_target(e))) {
            a->library_page_lbl_ = nullptr;
        }
    }, LV_EVENT_DELETE, this);

    make_page_btn("Next", icons::ICON_CHEVRON_RIGHT, false, LV_ALIGN_RIGHT_MID, +1, library_next_btn_);
    update_library_footer_ui(page_res);

    queue_next_page_covers(next_page_covers);
}

void AvocadoApp::update_library_footer_ui(const LibraryPageResult& page_res) {
    if (library_page_lbl_) {
        char pbuf[32];
        std::snprintf(pbuf, sizeof(pbuf), "Page %d / %d", page_res.page + 1, page_res.total_pages);
        lv_label_set_text(library_page_lbl_, pbuf);
    }
    auto style_btn = [](lv_obj_t* b, bool enabled) {
        if (!b) return;
        if (enabled) {
            lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(b, ui::paper(), 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_border_color(b, ui::ink(), 0);
        } else {
            lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(b, lv_color_hex(0xEBEBEB), 0);
            lv_obj_set_style_border_width(b, 1, 0);
            lv_obj_set_style_border_color(b, lv_color_hex(0xC2C2C2), 0);
        }
        const lv_color_t fg = enabled ? ui::ink() : lv_color_hex(0x969696);
        const uint32_t cn = lv_obj_get_child_count(b);
        for (uint32_t ci = 0; ci < cn; ++ci) {
            lv_obj_set_style_text_color(lv_obj_get_child(b, ci), fg, 0);
        }
    };
    style_btn(library_prev_btn_, page_res.has_prev);
    style_btn(library_next_btn_, page_res.has_next);
}

bool AvocadoApp::refresh_library_page_in_place() {
    if (!library_cards_wrap_ || !library_sorted_valid_ || !library_query_matches_cache(library_query_)) {
        return false;
    }
    std::vector<std::string> next_page_covers;
    LibraryPageResult page_res = slice_library_page(library_sorted_items_, library_query_.page, 6, &next_page_covers);
    library_query_.page = page_res.page;
    library_total_items_ = page_res.total_items;
    library_total_pages_ = page_res.total_pages;
    library_page_items_ = std::move(page_res.items);

    pending_covers_.clear();
    ++library_render_gen_;
    lv_obj_clean(library_cards_wrap_);
    cover_cache_.clear_pins();
    render_library_cards_content(library_cards_wrap_, cfg_.library_grid_view);
    update_library_footer_ui(page_res);
    queue_next_page_covers(next_page_covers);
    return true;
}

void AvocadoApp::render_library_cards_content(lv_obj_t* container, bool grid_view) {
    if (!container) return;

    // Helper: tiny crisp badge pill for format/status tags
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

    auto open_cb = [](lv_event_t* e) {
        auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        size_t idx = reinterpret_cast<size_t>(
            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
        if (idx >= app->library_page_items_.size()) return;
        const auto& item = app->library_page_items_[idx];
        if (item.kind == LibraryItemKind::Folder) {
            app->library_query_.active_subdir = item.entry.rel_path;
            app->library_query_.page = 0;
            app->show_screen(ScreenId::Library);
        } else if (item.kind == LibraryItemKind::CategoryGroup) {
            app->library_query_.active_category = item.category;
            app->library_query_.page = 0;
            app->show_screen(ScreenId::Library);
        } else {
            app->request_open_book(item.entry.full_path, item.title, item.author);
        }
    };

    auto hold_cb = [](lv_event_t* e) {
        auto* app = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        size_t idx = reinterpret_cast<size_t>(
            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
        if (idx >= app->library_page_items_.size()) return;
        const auto& item = app->library_page_items_[idx];
        if (item.kind == LibraryItemKind::Book) {
            app->open_book_detail(item.entry.full_path);
        }
    };

    if (library_page_items_.empty()) {
        lv_obj_t* empty_box = lv_obj_create(container);
        lv_obj_set_size(empty_box, ui::kShellContentW, 180);
        lv_obj_align(empty_box, LV_ALIGN_CENTER, 0, -40);
        lv_obj_add_style(empty_box, &st_flat_, 0);
        lv_obj_clear_flag(empty_box, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(empty_box, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(empty_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(empty_box, 12, 0);
        if (font_icon_lg_) ui::icon(empty_box, icons::ICON_BOOK_OPEN, font_icon_lg_, ui::muted());
        ui::label(empty_box, "No matching items", f_md(), ui::ink());
        ui::label(empty_box, "Try resetting filters or transferring new books.", f_xs(), ui::muted());
    } else if (grid_view) {
        // 3x2 Paginated Cover Grid (6 books/page, true 2:3 192x288 covers, zero scroll)
        lv_obj_set_flex_flow(container, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(container, 22, 0);
        lv_obj_set_style_pad_column(container, 15, 0);

        for (size_t i = 0; i < library_page_items_.size(); ++i) {
            const auto& it = library_page_items_[i];
            lv_obj_t* tile = lv_button_create(container);
            lv_obj_set_size(tile, 194, 412);
            lv_obj_add_style(tile, &st_row_, 0);
            lv_obj_set_style_border_color(tile, ui::ink(), 0);
            lv_obj_set_style_pad_all(tile, 0, 0);
            lv_obj_set_style_radius(tile, 10, 0);
            lv_obj_set_style_clip_corner(tile, true, 0);
            lv_obj_clear_flag(tile, LV_OBJ_FLAG_SCROLLABLE);

            // Top cover frame (192x288 — exact 2:3 book cover ratio)
            lv_obj_t* cov_box = lv_obj_create(tile);
            lv_obj_set_size(cov_box, 192, 288);
            lv_obj_align(cov_box, LV_ALIGN_TOP_MID, 0, 0);
            lv_obj_add_style(cov_box, &st_flat_, 0);
            lv_obj_set_style_bg_color(cov_box, ui::card(), 0);
            lv_obj_set_style_border_side(cov_box, LV_BORDER_SIDE_BOTTOM, 0);
            lv_obj_set_style_border_width(cov_box, 1, 0);
            lv_obj_set_style_border_color(cov_box, ui::rule(), 0);
            lv_obj_clear_flag(cov_box, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(cov_box, LV_OBJ_FLAG_CLICKABLE);

            // Dedicated art slot so lazy cover swap never disturbs corner badges
            lv_obj_t* art_slot = lv_obj_create(cov_box);
            lv_obj_set_size(art_slot, 192, 288);
            lv_obj_center(art_slot);
            lv_obj_add_style(art_slot, &st_flat_, 0);
            lv_obj_set_style_bg_opa(art_slot, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(art_slot, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(art_slot, LV_OBJ_FLAG_CLICKABLE);

            const lv_image_dsc_t* cov =
                it.cover_book_path.empty() ? nullptr
                                           : cover_cache_.get_cached_only(it.cover_book_path, 192, 288);
            if (cov) {
                lv_obj_t* img = lv_image_create(art_slot);
                lv_image_set_src(img, cov);
                lv_obj_center(img);
            } else {
                // Instant placeholder (minimalist book/folder/author art)
                lv_obj_t* sp = lv_obj_create(art_slot);
                lv_obj_set_size(sp, 10, 288);
                lv_obj_align(sp, LV_ALIGN_LEFT_MID, 0, 0);
                lv_obj_set_style_bg_color(sp, ui::ink(), 0);
                lv_obj_set_style_bg_opa(sp, LV_OPA_COVER, 0);
                lv_obj_set_style_border_width(sp, 0, 0);
                lv_obj_set_style_radius(sp, 0, 0);

                const char* ph_ic = icons::ICON_BOOK_OPEN;
                if (it.kind == LibraryItemKind::Folder) ph_ic = icons::ICON_FOLDER;
                else if (it.kind == LibraryItemKind::CategoryGroup) ph_ic = icons::ICON_LIBRARY;
                if (font_icon_lg_) lv_obj_align(ui::icon(art_slot, ph_ic, font_icon_lg_, ui::muted()), LV_ALIGN_CENTER, 4, -36);

                lv_obj_t* ft = make_ui_text(art_slot, it.title.c_str(), f_sm(), ui::ink(), 152, 3, LV_TEXT_ALIGN_CENTER);
                lv_obj_align(ft, LV_ALIGN_CENTER, 4, 42);

                // Queue non-blocking lazy cover decode if book may have an uncached EPUB cover
                if (!it.cover_book_path.empty() && !cover_cache_.is_known_missing(it.cover_book_path)) {
                    pending_covers_.push_back(
                        PendingCoverSlot{it.cover_book_path, 192, 288, art_slot, library_render_gen_});
                }
            }

            // Corner reading status badge (no EPUB/TXT clutter)
            if (it.kind == LibraryItemKind::Book) {
                if (it.status == ReadingStatus::Finished) {
                    lv_obj_align(add_pill(cov_box, "DONE", true, icons::ICON_CIRCLE_CHECK),
                                 LV_ALIGN_TOP_RIGHT, -8, 8);
                } else if (it.status == ReadingStatus::Reading) {
                    char pb[16];
                    std::snprintf(pb, sizeof(pb), "%u%%", it.progress);
                    lv_obj_align(add_pill(cov_box, pb, true), LV_ALIGN_TOP_RIGHT, -8, 8);
                } else {
                    lv_obj_align(add_pill(cov_box, "NEW", false), LV_ALIGN_TOP_RIGHT, -8, 8);
                }
            } else if (it.kind == LibraryItemKind::Folder) {
                char cb[24];
                std::snprintf(cb, sizeof(cb), "%d", it.child_count);
                lv_obj_align(add_pill(cov_box, cb, true, icons::ICON_FOLDER), LV_ALIGN_TOP_RIGHT, -8, 8);
            } else if (it.kind == LibraryItemKind::CategoryGroup) {
                char cb[24];
                std::snprintf(cb, sizeof(cb), "%d book%s", it.child_count, it.child_count == 1 ? "" : "s");
                lv_obj_align(add_pill(cov_box, cb, true), LV_ALIGN_TOP_RIGHT, -8, 8);
            }

            // Metadata footer: 2-line title (20px, clamped cleanly), smaller 1-line subtitle (16px)
            lv_obj_t* ttl = make_ui_text(tile, it.title.c_str(), f_sm(), ui::ink(), 174, 2, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(ttl, LV_ALIGN_TOP_LEFT, 10, 293);

            std::string sub_txt;
            if (it.kind == LibraryItemKind::Folder) {
                sub_txt = std::to_string(it.child_count) + (it.child_count == 1 ? " book" : " books");
            } else if (it.kind == LibraryItemKind::CategoryGroup) {
                sub_txt = it.reading_count > 0 ? (std::to_string(it.reading_count) + " reading") : "Tap to browse";
            } else {
                sub_txt = it.author;
            }
            lv_obj_t* aut = make_ui_text(tile, sub_txt.c_str(), f_xs(), ui::muted(),
                                         it.bookmark_count > 0 ? 132 : 174, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(aut, LV_ALIGN_TOP_LEFT, 10, 356);

            if (it.kind == LibraryItemKind::Book && it.bookmark_count > 0 && font_icon_xs_) {
                lv_obj_t* bm = lv_obj_create(tile);
                lv_obj_set_size(bm, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
                lv_obj_align(bm, LV_ALIGN_TOP_RIGHT, -10, 356);
                lv_obj_add_style(bm, &st_flat_, 0);
                lv_obj_set_style_bg_opa(bm, LV_OPA_TRANSP, 0);
                lv_obj_clear_flag(bm, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_clear_flag(bm, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_flex_flow(bm, LV_FLEX_FLOW_ROW);
                lv_obj_set_style_pad_column(bm, 3, 0);
                ui::icon(bm, icons::ICON_BOOKMARK, font_icon_xs_, ui::ink());
                char bmb[12];
                std::snprintf(bmb, sizeof(bmb), "%u", it.bookmark_count);
                ui::label(bm, bmb, f_xs(), ui::ink());
            }

            lv_obj_t* pbar = lv_bar_create(tile);
            lv_obj_set_size(pbar, 174, 8);
            lv_bar_set_range(pbar, 0, 100);
            lv_bar_set_value(pbar, it.progress, LV_ANIM_OFF);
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
            lv_obj_add_event_cb(tile, open_cb, LV_EVENT_SHORT_CLICKED, this);
            if (it.kind == LibraryItemKind::Book) {
                lv_obj_add_event_cb(tile, hold_cb, LV_EVENT_LONG_PRESSED, this);
            }
        }
    } else {
        // Editorial Paginated List View (6/page, 76x114 covers, smaller 16px author, rich status tags)
        lv_obj_set_flex_flow(container, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(container, 12, 0);

        for (size_t i = 0; i < library_page_items_.size(); ++i) {
            const auto& it = library_page_items_[i];
            lv_obj_t* row = lv_button_create(container);
            lv_obj_set_size(row, ui::kShellContentW, 136);
            lv_obj_add_style(row, &st_row_, 0);
            lv_obj_set_style_border_color(row, ui::ink(), 0);
            lv_obj_set_style_pad_all(row, 10, 0);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

            // Left exact 2:3 cover thumbnail (76x114)
            lv_obj_t* thumb = lv_obj_create(row);
            lv_obj_set_size(thumb, 78, 116);
            lv_obj_align(thumb, LV_ALIGN_LEFT_MID, 2, 0);
            lv_obj_add_style(thumb, &st_row_, 0);
            lv_obj_set_style_bg_color(thumb, ui::card(), 0);
            lv_obj_set_style_pad_all(thumb, 0, 0);
            lv_obj_set_style_radius(thumb, 6, 0);
            lv_obj_set_style_clip_corner(thumb, true, 0);
            lv_obj_clear_flag(thumb, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(thumb, LV_OBJ_FLAG_CLICKABLE);

            const lv_image_dsc_t* cov =
                it.cover_book_path.empty() ? nullptr
                                           : cover_cache_.get_cached_only(it.cover_book_path, 76, 114);
            if (cov) {
                lv_obj_t* img = lv_image_create(thumb);
                lv_image_set_src(img, cov);
                lv_obj_center(img);
            } else {
                const char* ic = icons::ICON_BOOK_OPEN;
                if (it.kind == LibraryItemKind::Folder) ic = icons::ICON_FOLDER;
                else if (it.kind == LibraryItemKind::CategoryGroup) ic = icons::ICON_LIBRARY;
                if (font_icon_md_) lv_obj_center(ui::icon(thumb, ic, font_icon_md_, ui::ink()));
                if (!it.cover_book_path.empty() && !cover_cache_.is_known_missing(it.cover_book_path)) {
                    pending_covers_.push_back(
                        PendingCoverSlot{it.cover_book_path, 76, 114, thumb, library_render_gen_});
                }
            }

            // Title (24px)
            lv_obj_t* name = make_ui_text(row, it.title.c_str(), f_md(), ui::ink(), 462, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(name, LV_ALIGN_TOP_LEFT, 94, 2);

            // Smaller Author / subtitle (16px muted)
            std::string sub_line;
            if (it.kind == LibraryItemKind::Folder) {
                sub_line = "Folder · " + std::to_string(it.child_count) +
                           (it.child_count == 1 ? " book" : " books");
            } else if (it.kind == LibraryItemKind::CategoryGroup) {
                sub_line = std::to_string(it.child_count) + (it.child_count == 1 ? " book" : " books");
                if (it.reading_count > 0) sub_line += " · " + std::to_string(it.reading_count) + " reading";
            } else {
                sub_line = it.author;
            }
            lv_obj_t* aut = make_ui_text(row, sub_line.c_str(), f_xs(), ui::muted(), 462, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(aut, LV_ALIGN_TOP_LEFT, 94, 36);

            // Rich Status & Metadata Tag Row
            lv_obj_t* tags = lv_obj_create(row);
            lv_obj_set_size(tags, 462, 32);
            lv_obj_align(tags, LV_ALIGN_TOP_LEFT, 94, 66);
            lv_obj_add_style(tags, &st_flat_, 0);
            lv_obj_set_style_bg_opa(tags, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(tags, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(tags, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_flex_flow(tags, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(tags, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(tags, 8, 0);

            if (it.kind == LibraryItemKind::Book) {
                if (it.status == ReadingStatus::Finished) {
                    add_pill(tags, "Finished", true, icons::ICON_CIRCLE_CHECK);
                } else if (it.status == ReadingStatus::Reading) {
                    char pb[24];
                    std::snprintf(pb, sizeof(pb), "Reading · %u%%", it.progress);
                    add_pill(tags, pb, true, icons::ICON_BOOK_OPEN);
                } else {
                    add_pill(tags, "Unread", false);
                }
                if (it.bookmark_count > 0) {
                    char bmb[16];
                    std::snprintf(bmb, sizeof(bmb), "%u", it.bookmark_count);
                    add_pill(tags, bmb, false, icons::ICON_BOOKMARK);
                }
            } else if (it.kind == LibraryItemKind::Folder) {
                add_pill(tags, "FOLDER", false, icons::ICON_FOLDER_OPEN);
            } else {
                add_pill(tags, "CATEGORY", false, icons::ICON_LIBRARY);
            }

            if (it.kind != LibraryItemKind::Folder) {
                lv_obj_t* pbar = lv_bar_create(row);
                lv_obj_set_size(pbar, 462, 7);
                lv_bar_set_range(pbar, 0, 100);
                lv_bar_set_value(pbar, it.progress, LV_ANIM_OFF);
                lv_obj_align(pbar, LV_ALIGN_BOTTOM_LEFT, 94, -2);
                lv_obj_set_style_bg_color(pbar, lv_color_hex(0xDCDCDC), LV_PART_MAIN);
                lv_obj_set_style_bg_opa(pbar, LV_OPA_COVER, LV_PART_MAIN);
                lv_obj_set_style_border_width(pbar, 1, LV_PART_MAIN);
                lv_obj_set_style_border_color(pbar, lv_color_hex(0x888888), LV_PART_MAIN);
                lv_obj_set_style_border_opa(pbar, LV_OPA_COVER, LV_PART_MAIN);
                lv_obj_set_style_bg_color(pbar, ui::ink(), LV_PART_INDICATOR);
                lv_obj_set_style_bg_opa(pbar, LV_OPA_COVER, LV_PART_INDICATOR);
                lv_obj_set_style_radius(pbar, 3, LV_PART_MAIN);
                lv_obj_set_style_radius(pbar, 3, LV_PART_INDICATOR);
            }

            if (font_icon_sm_) {
                lv_obj_align(ui::icon(row, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, ui::muted()),
                             LV_ALIGN_RIGHT_MID, -6, 0);
            }
            lv_obj_set_user_data(row, reinterpret_cast<void*>(i));
            lv_obj_add_event_cb(row, open_cb, LV_EVENT_SHORT_CLICKED, this);
            if (it.kind == LibraryItemKind::Book) {
                lv_obj_add_event_cb(row, hold_cb, LV_EVENT_LONG_PRESSED, this);
            }
        }
    }
}

void AvocadoApp::request_open_book(const std::string& path, const std::string& title_hint,
                                   const std::string& author_hint) {
    if (path.empty()) return;
    // Instant open if this exact book is already parsed, up-to-date, & paginated in RAM!
    if (book_.is_open() && book_.meta().path == path && !cur_pages_.empty() &&
        renderer_.has_fonts() && book_.resume_from_sleep()) {
        BookProgress latest;
        bool disk_newer = false;
        {
            std::lock_guard<std::mutex> clk(companion_mu_);
            if (progress_store_.load(path, latest)) {
                disk_newer = (latest.updated_ts > book_prog_.updated_ts) ||
                             (latest.highlights.size() != book_prog_.highlights.size());
            }
        }
        if (!disk_newer) {
            const int target_ori = cfg_.landscape_mode ? 1 : 0;
            if (reader_orient_ != target_ori) {
                reader_orient_ = target_ori;
                hal_.set_display_orient(target_ori);
            }
            const int want_h = std::max(320, reader_view_h() - reader_top_bar_h() - reader_footer_bar_h());
            if (renderer_.width() != reader_view_w() || renderer_.height() != want_h) {
                reader_repaginate_keep_pos(/*force_rebuild=*/true);
            }
            show_screen(ScreenId::Reader);
            return;
        }
    }
    pending_open_book_path_ = path;
    pending_open_book_title_ = title_hint;
    pending_open_book_author_ = author_hint;
    if (pending_open_book_title_.empty()) {
        struct stat st{};
        const bool ok_st = (::stat(path.c_str(), &st) == 0);
        const uint64_t sz = (ok_st && st.st_size > 0) ? static_cast<uint64_t>(st.st_size) : 0ull;
        const uint64_t mt = (ok_st && st.st_mtime > 0) ? static_cast<uint64_t>(st.st_mtime) : 0ull;
        BookMeta meta;
        {
            std::lock_guard<std::mutex> clk(companion_mu_);
            meta = library_index_.get_or_probe(path, sz, mt);
        }
        pending_open_book_title_ = meta.title.empty() ? fs::path(path).stem().string() : meta.title;
        if (pending_open_book_author_.empty()) pending_open_book_author_ = meta.author;
    }
    pending_open_book_active_ = true;
    pending_open_book_started_ms_ = 0;
    show_screen(ScreenId::BookLoading, -1, /*record_history=*/true);
}

void AvocadoApp::render_book_loading() {
    std::string ttl = pending_open_book_title_.empty()
                          ? fs::path(pending_open_book_path_).stem().string()
                          : pending_open_book_title_;
    std::string author = (!pending_open_book_author_.empty() && pending_open_book_author_ != "Unknown Author")
                             ? pending_open_book_author_
                             : "";
    lv_obj_t* wrap = render_loading_content(root_, icons::ICON_BOOK_OPEN, ttl, author, "Opening…", ui::kShellContentW);
    lv_obj_align(wrap, LV_ALIGN_CENTER, 0, -12);
}


}  // namespace avocado

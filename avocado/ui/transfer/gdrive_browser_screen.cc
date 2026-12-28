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

void AvocadoApp::render_gdrive_transfer() {
    auto fmt_gsize = [](uint64_t bytes) -> std::string {
        char b[32];
        if (bytes >= 1024ull * 1024ull) {
            std::snprintf(b, sizeof(b), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        } else if (bytes >= 1024ull) {
            std::snprintf(b, sizeof(b), "%llu KB", static_cast<unsigned long long>((bytes + 1023ull) / 1024ull));
        } else if (bytes > 0) {
            std::snprintf(b, sizeof(b), "%llu B", static_cast<unsigned long long>(bytes));
        } else {
            return "";
        }
        return b;
    };
    auto file_icon_for = [](const std::string& name) -> const char* {
        std::string sub = GDriveClient::target_subdir_for_file(name);
        if (sub == "audiobooks") return icons::ICON_HEADPHONES;
        if (sub == "fonts") return icons::ICON_TYPE;
        if (sub == "wallpapers") return icons::ICON_SUN;
        if (sub == "dict") return icons::ICON_BOOK_A;
        return icons::ICON_BOOK;
    };

    // Case A: No folders configured yet -> Clean Setup Card + Add Folder button
    if (cfg_.gdrive_folders.empty() && gdrive_stack_.empty()) {
        build_title_bar(root_, "Google Drive", "Setup");
        lv_obj_t* box = lv_obj_create(root_);
        lv_obj_set_size(box, ui::kShellContentW, kDisplayHeight - ui::kShellBodyTop - 20);
        lv_obj_align(box, LV_ALIGN_TOP_MID, 0, ui::kShellBodyTop);
        lv_obj_add_style(box, &st_flat_, 0);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(box, 16, 0);

        lv_obj_t* sc = lv_obj_create(box);
        lv_obj_set_size(sc, ui::kShellContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(sc, &st_card_, 0);
        lv_obj_clear_flag(sc, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(sc, 24, 0);
        lv_obj_set_flex_flow(sc, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(sc, 12, 0);
        if (font_icon_lg_) ui::icon(sc, icons::ICON_CLOUD, font_icon_lg_, ui::ink());
        ui::label(sc, "Link Google Drive Folders", f_md(), ui::ink());
        lv_obj_t* msg = ui::label(
            sc,
            "Fastest zero-typing setup from your phone:\n"
            "1. Open 'Same-Wi-Fi Transfer' on the previous screen.\n"
            "2. In Cloud & Sync, paste one or more Google Drive folder links + API Key.\n"
            "3. Return here to browse folders & download books.",
            f_sm(), ui::muted());
        lv_label_set_long_mode(msg, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(msg, ui::kShellContentW - 52);

        lv_obj_t* add_b = lv_button_create(box);
        lv_obj_set_size(add_b, ui::kShellContentW, 56);
        lv_obj_add_style(add_b, &st_btn_solid_, 0);
        lv_obj_set_style_pad_ver(add_b, 0, 0);
        lv_obj_center(ui::label(add_b, "+ Add Folder Link / ID", f_sm(), ui::paper()));
        lv_obj_add_event_cb(add_b, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->gdrive_open_add_folder_prompt();
        }, LV_EVENT_CLICKED, this);
        return;
    }

    // Case B: Multiple Saved Folders Picker (when at root and >1 folder saved)
    if (gdrive_stack_.empty()) {
        char fmeta[32];
        std::snprintf(fmeta, sizeof(fmeta), "%zu folders", cfg_.gdrive_folders.size());
        build_title_bar(root_, "Google Drive", fmeta, icons::ICON_PLUS, [](lv_event_t* e) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->gdrive_open_add_folder_prompt();
        });

        lv_obj_t* body = lv_obj_create(root_);
        lv_obj_set_size(body, ui::kShellContentW, kDisplayHeight - ui::kShellBodyTop - 92);
        lv_obj_align(body, LV_ALIGN_TOP_MID, 0, ui::kShellBodyTop + 4);
        lv_obj_add_style(body, &st_flat_, 0);
        lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(body, 12, 0);

        ui::label(body, "SAVED GOOGLE DRIVE FOLDERS", f_xs(), ui::muted());
        if (!transfer_status_.empty()) {
            ui::label(body, transfer_status_.c_str(), f_xs(), ui::ink());
        }

        constexpr int kPerPage = 6;
        gdrive_total_pages_ = std::max(1, static_cast<int>((cfg_.gdrive_folders.size() + kPerPage - 1) / kPerPage));
        gdrive_page_ = std::clamp(gdrive_page_, 0, gdrive_total_pages_ - 1);
        size_t st_i = static_cast<size_t>(gdrive_page_ * kPerPage);
        size_t en_i = std::min(cfg_.gdrive_folders.size(), st_i + kPerPage);

        for (size_t i = st_i; i < en_i; ++i) {
            const auto& fe = cfg_.gdrive_folders[i];
            lv_obj_t* row = lv_button_create(body);
            lv_obj_set_size(row, ui::kShellContentW, 96);
            lv_obj_add_style(row, &st_row_, 0);
            lv_obj_set_style_border_color(row, ui::ink(), 0);
            lv_obj_set_style_radius(row, 12, 0);
            lv_obj_set_style_pad_hor(row, 18, 0);
            lv_obj_set_style_pad_ver(row, 0, 0);

            if (font_icon_md_) lv_obj_align(ui::icon(row, icons::ICON_FOLDER, font_icon_md_, ui::ink()), LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_t* nl = make_ui_text(row, fe.name.c_str(), f_md(), ui::ink(), ui::kShellContentW - 160, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(nl, LV_ALIGN_TOP_LEFT, 44, 16);

            std::string id_sub = "ID: " + (fe.id.size() > 26 ? (fe.id.substr(0, 26) + "...") : fe.id);
            lv_obj_align(ui::label(row, id_sub.c_str(), f_xs(), ui::muted()), LV_ALIGN_BOTTOM_LEFT, 44, -14);

            // Delete saved folder button
            lv_obj_t* del_b = lv_button_create(row);
            lv_obj_set_size(del_b, 44, 44);
            lv_obj_align(del_b, LV_ALIGN_RIGHT_MID, -30, 0);
            lv_obj_add_style(del_b, &st_row_, 0);
            lv_obj_set_style_border_color(del_b, ui::rule(), 0);
            lv_obj_set_style_radius(del_b, 10, 0);
            lv_obj_set_style_pad_all(del_b, 0, 0);
            lv_obj_set_ext_click_area(del_b, 10);
            lv_obj_clear_flag(del_b, LV_OBJ_FLAG_GESTURE_BUBBLE);
            if (font_icon_xs_) lv_obj_center(ui::icon(del_b, icons::ICON_TRASH, font_icon_xs_, ui::muted()));
            lv_obj_set_user_data(del_b, reinterpret_cast<void*>(i));
            lv_obj_add_event_cb(del_b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                size_t idx = reinterpret_cast<size_t>(lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                if (idx < a->cfg_.gdrive_folders.size()) {
                    a->cfg_.remove_gdrive_folder(a->cfg_.gdrive_folders[idx].id);
                    a->save_config();
                    a->transfer_status_ = "Removed Drive folder.";
                    a->show_screen(ScreenId::Transfer, -1, false);
                }
            }, LV_EVENT_CLICKED, this);

            if (font_icon_sm_) lv_obj_align(ui::icon(row, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, ui::muted()), LV_ALIGN_RIGHT_MID, 0, 0);

            lv_obj_set_user_data(row, reinterpret_cast<void*>(i));
            lv_obj_add_event_cb(row, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                size_t idx = reinterpret_cast<size_t>(lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                if (idx < a->cfg_.gdrive_folders.size()) {
                    auto f = a->cfg_.gdrive_folders[idx];
                    a->gdrive_enter_folder(f.name, f.id);
                }
            }, LV_EVENT_CLICKED, this);
        }

        // Bottom Pagination Footer
        lv_obj_t* pfoot = lv_obj_create(root_);
        lv_obj_set_size(pfoot, kDisplayWidth, 76);
        lv_obj_align(pfoot, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_style(pfoot, &st_flat_, 0);
        lv_obj_clear_flag(pfoot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_border_side(pfoot, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(pfoot, 1, 0);
        lv_obj_set_style_border_color(pfoot, ui::rule(), 0);
        lv_obj_set_style_pad_hor(pfoot, ui::kShellMarginX, 0);

        lv_obj_t* prev_b = lv_button_create(pfoot);
        lv_obj_set_size(prev_b, 152, 48);
        lv_obj_align(prev_b, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_add_style(prev_b, &st_row_, 0);
        lv_obj_set_style_border_color(prev_b, gdrive_page_ > 0 ? ui::ink() : ui::rule(), 0);
        lv_obj_set_style_radius(prev_b, 24, 0);
        lv_obj_set_style_pad_all(prev_b, 0, 0);
        lv_obj_center(ui::label(prev_b, "< Prev", f_sm(), gdrive_page_ > 0 ? ui::ink() : ui::rule()));
        if (gdrive_page_ > 0) {
            lv_obj_add_event_cb(prev_b, [](lv_event_t* e) {
                static_cast<AvocadoApp*>(lv_event_get_user_data(e))->gdrive_turn_page(-1);
            }, LV_EVENT_CLICKED, this);
        } else {
            lv_obj_clear_flag(prev_b, LV_OBJ_FLAG_CLICKABLE);
        }

        char pbuf[32];
        std::snprintf(pbuf, sizeof(pbuf), "Page %d / %d", gdrive_page_ + 1, gdrive_total_pages_);
        lv_obj_align(ui::label(pfoot, pbuf, f_md(), ui::ink()), LV_ALIGN_CENTER, 0, 0);

        lv_obj_t* next_b = lv_button_create(pfoot);
        lv_obj_set_size(next_b, 152, 48);
        lv_obj_align(next_b, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_style(next_b, &st_row_, 0);
        lv_obj_set_style_border_color(next_b, (gdrive_page_ + 1 < gdrive_total_pages_) ? ui::ink() : ui::rule(), 0);
        lv_obj_set_style_radius(next_b, 24, 0);
        lv_obj_set_style_pad_all(next_b, 0, 0);
        lv_obj_center(ui::label(next_b, "Next >", f_sm(), (gdrive_page_ + 1 < gdrive_total_pages_) ? ui::ink() : ui::rule()));
        if (gdrive_page_ + 1 < gdrive_total_pages_) {
            lv_obj_add_event_cb(next_b, [](lv_event_t* e) {
                static_cast<AvocadoApp*>(lv_event_get_user_data(e))->gdrive_turn_page(+1);
            }, LV_EVENT_CLICKED, this);
        } else {
            lv_obj_clear_flag(next_b, LV_OBJ_FLAG_CLICKABLE);
        }
        return;
    }

    // Case C: Active Google Drive Folder Browser (Nested Subfolders + Pagination + Downloaded/Not-Downloaded)
    std::string crumb;
    for (size_t i = 0; i < gdrive_stack_.size(); ++i) {
        if (i > 0) crumb += " / ";
        crumb += gdrive_stack_[i].name;
    }
    const std::string cur_title = gdrive_stack_.back().name;
    build_title_bar(root_, cur_title.c_str(), nullptr, icons::ICON_REFRESH,
                    [](lv_event_t* e) {
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        a->gdrive_refresh_current();
                        a->show_screen(ScreenId::Transfer, -1, false);
                    },
                    gdrive_stack_.size() > 1 ? crumb.c_str() : "Google Drive Cloud");

    // Count downloaded vs non-downloaded items
    int cnt_all = 0, cnt_not_dl = 0, cnt_dl = 0;
    std::vector<GDriveFile> filtered;
    filtered.reserve(gdrive_files_.size());
    for (const auto& gf : gdrive_files_) {
        ++cnt_all;
        bool on_sd = !gf.is_folder() && GDriveClient::is_file_on_sd(hal_.sd_root(), gf.name);
        if (on_sd) ++cnt_dl;
        else ++cnt_not_dl;
        if (gdrive_hide_downloaded_ && on_sd) continue;
        filtered.push_back(gf);
    }

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, ui::kShellContentW, kDisplayHeight - ui::kShellBodyTop - 90);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, ui::kShellBodyTop + 2);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 10, 0);

    // Top Filter & Folder Switcher Bar
    lv_obj_t* fbar = lv_obj_create(body);
    lv_obj_set_size(fbar, ui::kShellContentW, 46);
    lv_obj_add_style(fbar, &st_flat_, 0);
    lv_obj_clear_flag(fbar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(fbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(fbar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto mk_gfilt = [&](const std::string& lbl, bool active, bool hide_dl, int w) {
        lv_obj_t* b = lv_button_create(fbar);
        lv_obj_set_size(b, w, 42);
        lv_obj_add_style(b, active ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_color(b, ui::ink(), 0);
        lv_obj_set_style_radius(b, 21, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_center(ui::label(b, lbl.c_str(), f_xs(), active ? ui::paper() : ui::ink()));
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<uintptr_t>(hide_dl ? 1 : 0)));
        lv_obj_add_event_cb(b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->gdrive_hide_downloaded_ = (reinterpret_cast<uintptr_t>(
                lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))) != 0);
            a->gdrive_page_ = 0;
            a->show_screen(ScreenId::Transfer, -1, false);
        }, LV_EVENT_CLICKED, this);
    };
    mk_gfilt("All (" + std::to_string(cnt_all) + ")", !gdrive_hide_downloaded_, false, 154);
    mk_gfilt("Not Downloaded (" + std::to_string(cnt_not_dl) + ")", gdrive_hide_downloaded_, true, 246);

    // Right utility pill: Saved Folders picker (if >1) or + Add Folder
    lv_obj_t* fb_btn = lv_button_create(fbar);
    lv_obj_set_size(fb_btn, 186, 42);
    lv_obj_add_style(fb_btn, &st_row_, 0);
    lv_obj_set_style_border_color(fb_btn, ui::ink(), 0);
    lv_obj_set_style_radius(fb_btn, 21, 0);
    lv_obj_set_style_pad_hor(fb_btn, 10, 0);
    lv_obj_set_style_pad_ver(fb_btn, 0, 0);
    lv_obj_set_flex_flow(fb_btn, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(fb_btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(fb_btn, 6, 0);
    const bool multi_f = (cfg_.gdrive_folders.size() > 1);
    if (font_icon_xs_) ui::icon(fb_btn, multi_f ? icons::ICON_FOLDER : icons::ICON_PLUS, font_icon_xs_, ui::ink());
    ui::label(fb_btn, multi_f ? "All Folders" : "Add Folder", f_xs(), ui::ink());
    lv_obj_add_event_cb(fb_btn, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (a->cfg_.gdrive_folders.size() > 1) {
            a->gdrive_stack_.clear();
            a->gdrive_files_.clear();
            a->gdrive_page_ = 0;
            a->show_screen(ScreenId::Transfer, -1, false);
        } else {
            a->gdrive_open_add_folder_prompt();
        }
    }, LV_EVENT_CLICKED, this);

    // Live Downloading Banner with Real-Time Graphical Progress Bar + Cancel Button
    const bool is_dl_now = !gdrive_downloading_id_.empty();
    if (!transfer_status_.empty()) {
        lv_obj_t* sban = lv_obj_create(body);
        lv_obj_set_size(sban, ui::kShellContentW, is_dl_now ? 82 : 44);
        lv_obj_add_style(sban, &st_row_, 0);
        lv_obj_set_style_bg_color(sban, is_dl_now ? ui::card() : ui::paper(), 0);
        lv_obj_set_style_bg_opa(sban, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(sban, ui::ink(), 0);
        lv_obj_set_style_border_width(sban, 2, 0);
        lv_obj_set_style_radius(sban, 12, 0);
        lv_obj_set_style_pad_hor(sban, 14, 0);
        lv_obj_set_style_pad_ver(sban, 0, 0);
        lv_obj_clear_flag(sban, LV_OBJ_FLAG_SCROLLABLE);
        if (is_dl_now) {
            std::string dl_name = "Downloading: " + transfer_status_;
            lv_obj_t* nl = make_ui_text(sban, dl_name.c_str(), f_xs(), ui::ink(),
                                        ui::kShellContentW - 235, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(nl, LV_ALIGN_TOP_LEFT, 0, 12);

            std::string bpct = std::to_string(gdrive_download_pct_) + "%";
            if (gdrive_dl_bytes_ > 0) {
                bpct += " · " + fmt_gsize(gdrive_dl_bytes_);
                if (gdrive_dl_total_ > 0) bpct += " / " + fmt_gsize(gdrive_dl_total_);
            } else if (gdrive_dl_total_ > 0) {
                bpct += " · " + fmt_gsize(gdrive_dl_total_);
            }
            lv_obj_t* pl = ui::label(sban, bpct.c_str(), f_xs(), ui::ink());
            lv_obj_align(pl, LV_ALIGN_TOP_RIGHT, -46, 12);
            gdrive_dl_banner_lbl_ = pl;

            // Cancel Download button
            lv_obj_t* cb = lv_button_create(sban);
            lv_obj_set_size(cb, 40, 40);
            lv_obj_align(cb, LV_ALIGN_TOP_RIGHT, 0, 4);
            lv_obj_add_style(cb, &st_row_, 0);
            lv_obj_set_style_border_color(cb, ui::ink(), 0);
            lv_obj_set_style_border_width(cb, 2, 0);
            lv_obj_set_style_radius(cb, 20, 0);
            lv_obj_set_style_pad_all(cb, 0, 0);
            lv_obj_set_ext_click_area(cb, 10);
            lv_obj_clear_flag(cb, LV_OBJ_FLAG_GESTURE_BUBBLE);
            if (font_icon_xs_) lv_obj_center(ui::icon(cb, icons::ICON_CLOSE, font_icon_xs_, ui::ink()));
            else lv_obj_center(ui::label(cb, "X", f_xs(), ui::ink()));
            lv_obj_add_event_cb(cb, [](lv_event_t* e) {
                static_cast<AvocadoApp*>(lv_event_get_user_data(e))->gdrive_cancel_download();
            }, LV_EVENT_CLICKED, this);

            // Crisp High-Contrast E-Ink Graphical Progress Bar
            lv_obj_t* bar = lv_bar_create(sban);
            lv_obj_set_size(bar, ui::kShellContentW - 32, 16);
            lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, -14);
            lv_bar_set_range(bar, 0, 100);
            lv_bar_set_value(bar, gdrive_download_pct_, LV_ANIM_OFF);
            lv_obj_set_style_bg_color(bar, ui::paper(), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_border_color(bar, ui::ink(), LV_PART_MAIN);
            lv_obj_set_style_border_width(bar, 2, LV_PART_MAIN);
            lv_obj_set_style_radius(bar, 8, LV_PART_MAIN);
            lv_obj_set_style_bg_color(bar, ui::ink(), LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
            lv_obj_set_style_radius(bar, 6, LV_PART_INDICATOR);
            gdrive_dl_banner_bar_ = bar;
        } else {
            lv_obj_t* sl = make_ui_text(sban, transfer_status_.c_str(), f_xs(), ui::ink(),
                                        ui::kShellContentW - 32, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(sl, LV_ALIGN_LEFT_MID, 0, 0);
        }
    }

    // Paginated List (6 items while downloading banner is active, 7 with status, 8 idle)
    const int kPerPage = is_dl_now ? 6 : (transfer_status_.empty() ? 8 : 7);
    gdrive_total_pages_ = std::max(1, static_cast<int>((filtered.size() + kPerPage - 1) / kPerPage));
    gdrive_page_ = std::clamp(gdrive_page_, 0, gdrive_total_pages_ - 1);
    size_t st_i = static_cast<size_t>(gdrive_page_ * kPerPage);
    size_t en_i = std::min(filtered.size(), st_i + kPerPage);
    gdrive_page_files_.assign(filtered.begin() + static_cast<std::ptrdiff_t>(st_i),
                              filtered.begin() + static_cast<std::ptrdiff_t>(en_i));

    if (gdrive_page_files_.empty()) {
        lv_obj_t* em = lv_obj_create(body);
        lv_obj_set_size(em, ui::kShellContentW, 180);
        lv_obj_add_style(em, &st_card_, 0);
        lv_obj_clear_flag(em, LV_OBJ_FLAG_SCROLLABLE);
        const char* em_txt = gdrive_hide_downloaded_ && cnt_dl > 0
                                 ? "All files in this folder are already on SD!\nTap 'All' above to view downloaded files."
                                 : "No files in this folder yet.\nTap Refresh (top-right) to reload.";
        lv_obj_t* el = ui::label(em, em_txt, f_sm(), ui::muted());
        lv_obj_set_style_text_align(el, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(el);
    } else {
        for (size_t i = 0; i < gdrive_page_files_.size(); ++i) {
            const auto& gf = gdrive_page_files_[i];
            const bool is_dir = gf.is_folder();
            const bool is_downloading = (!is_dir && !gdrive_downloading_id_.empty() && gf.id == gdrive_downloading_id_);
            const bool is_on_sd = (!is_dir && !is_downloading && GDriveClient::is_file_on_sd(hal_.sd_root(), gf.name));
            const bool solid_black = (is_on_sd || is_downloading);

            lv_obj_t* r = lv_button_create(body);
            lv_obj_set_size(r, ui::kShellContentW, is_downloading ? 114 : 102);
            lv_obj_add_style(r, solid_black ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_color(r, ui::ink(), 0);
            lv_obj_set_style_radius(r, 12, 0);
            lv_obj_set_style_pad_hor(r, 16, 0);
            lv_obj_set_style_pad_ver(r, 0, 0);
            lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);

            lv_color_t fg = solid_black ? ui::paper() : ui::ink();
            lv_color_t sub_fg = solid_black ? lv_color_hex(0xDCDCDC) : ui::muted();

            const char* ic = is_dir ? icons::ICON_FOLDER
                                    : (is_downloading ? icons::ICON_DOWNLOAD
                                                      : (is_on_sd ? icons::ICON_CHECK : file_icon_for(gf.name)));
            if (font_icon_md_) lv_obj_align(ui::icon(r, ic, font_icon_md_, fg), LV_ALIGN_LEFT_MID, 0, is_downloading ? -8 : 0);

            lv_obj_t* nl = make_ui_text(r, gf.name.c_str(), f_sm(), fg, ui::kShellContentW - 210, 1, LV_TEXT_ALIGN_LEFT);
            lv_obj_align(nl, LV_ALIGN_TOP_LEFT, 42, is_downloading ? 12 : 16);

            std::string sub_str;
            if (is_dir) {
                sub_str = "Google Drive Folder · Tap to browse";
            } else {
                std::string sz = fmt_gsize(gf.size_bytes);
                std::string dst_dir = "/" + GDriveClient::target_subdir_for_file(gf.name) + "/";
                sub_str = sz.empty() ? dst_dir : (sz + "  ·  " + dst_dir);
                if (is_on_sd) sub_str += "  ·  Saved on SD";
                else if (is_downloading) {
                    sub_str = "Downloading · " + std::to_string(gdrive_download_pct_) + "%";
                    if (gdrive_dl_bytes_ > 0) {
                        sub_str += "  (" + fmt_gsize(gdrive_dl_bytes_);
                        if (gdrive_dl_total_ > 0) sub_str += " / " + fmt_gsize(gdrive_dl_total_);
                        sub_str += ")";
                    } else if (!sz.empty()) {
                        sub_str += "  (" + sz + ")";
                    }
                }
            }
            lv_obj_t* sl = ui::label(r, sub_str.c_str(), f_xs(), sub_fg);
            lv_label_set_long_mode(sl, LV_LABEL_LONG_DOT);
            lv_obj_set_size(sl, ui::kShellContentW - 210, 22);
            lv_obj_align(sl, LV_ALIGN_BOTTOM_LEFT, 42, is_downloading ? -32 : -16);
            if (is_downloading) {
                gdrive_dl_sub_lbl_ = sl;
                lv_obj_t* rbar = lv_bar_create(r);
                lv_obj_set_size(rbar, ui::kShellContentW - 76, 10);
                lv_obj_align(rbar, LV_ALIGN_BOTTOM_LEFT, 42, -12);
                lv_bar_set_range(rbar, 0, 100);
                lv_bar_set_value(rbar, gdrive_download_pct_, LV_ANIM_OFF);
                lv_obj_set_style_bg_color(rbar, ui::ink(), LV_PART_MAIN);
                lv_obj_set_style_bg_opa(rbar, LV_OPA_COVER, LV_PART_MAIN);
                lv_obj_set_style_border_color(rbar, ui::paper(), LV_PART_MAIN);
                lv_obj_set_style_border_width(rbar, 2, LV_PART_MAIN);
                lv_obj_set_style_radius(rbar, 5, LV_PART_MAIN);
                lv_obj_set_style_bg_color(rbar, ui::paper(), LV_PART_INDICATOR);
                lv_obj_set_style_bg_opa(rbar, LV_OPA_COVER, LV_PART_INDICATOR);
                lv_obj_set_style_radius(rbar, 3, LV_PART_INDICATOR);
                gdrive_dl_row_bar_ = rbar;
            }

            // Right status pill / chevron
            if (is_dir) {
                if (font_icon_sm_) lv_obj_align(ui::icon(r, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, ui::muted()), LV_ALIGN_RIGHT_MID, 0, 0);
            } else {
                lv_obj_t* pill = lv_obj_create(r);
                lv_obj_set_size(pill, LV_SIZE_CONTENT, 34);
                lv_obj_align(pill, LV_ALIGN_RIGHT_MID, 0, is_downloading ? -12 : 0);
                lv_obj_clear_flag(pill, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_clear_flag(pill, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(pill, ui::paper(), 0);
                lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
                lv_obj_set_style_border_color(pill, solid_black ? ui::paper() : ui::ink(), 0);
                lv_obj_set_style_border_width(pill, 2, 0);
                lv_obj_set_style_radius(pill, 17, 0);
                lv_obj_set_style_pad_hor(pill, 12, 0);
                lv_obj_set_style_pad_ver(pill, 0, 0);
                char dl_pbuf[24];
                const char* ptxt = is_on_sd ? "Downloaded" : "Download";
                if (is_downloading) {
                    std::snprintf(dl_pbuf, sizeof(dl_pbuf), "%u%%", gdrive_download_pct_);
                    ptxt = dl_pbuf;
                }
                lv_obj_t* pl = ui::label(pill, ptxt, f_xs(), ui::ink());
                lv_obj_center(pl);
                if (is_downloading) gdrive_dl_pill_lbl_ = pl;
            }

            lv_obj_set_user_data(r, reinterpret_cast<void*>(i));
            lv_obj_add_event_cb(r, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                size_t idx = reinterpret_cast<size_t>(lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                if (idx >= a->gdrive_page_files_.size()) return;
                GDriveFile gf = a->gdrive_page_files_[idx];
                if (gf.is_folder()) {
                    a->gdrive_enter_folder(gf.name, gf.id);
                } else if (GDriveClient::is_file_on_sd(a->hal_.sd_root(), gf.name)) {
                    std::string local = GDriveClient::local_path_for_file(a->hal_.sd_root(), gf.name);
                    std::string sub = GDriveClient::target_subdir_for_file(gf.name);
                    if (sub == "books" && a->open_book_path(local)) return;
                    a->transfer_status_ = "Already saved on SD: " + gf.name;
                    a->show_screen(ScreenId::Transfer, -1, false);
                } else {
                    a->gdrive_download_file(gf);
                }
            }, LV_EVENT_CLICKED, this);
        }
    }

    // Bottom Pagination Bar (76px): [ < Prev ]  Page X / Y  [ Next > ]
    lv_obj_t* pfoot = lv_obj_create(root_);
    lv_obj_set_size(pfoot, kDisplayWidth, 76);
    lv_obj_align(pfoot, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_style(pfoot, &st_flat_, 0);
    lv_obj_clear_flag(pfoot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_side(pfoot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(pfoot, 1, 0);
    lv_obj_set_style_border_color(pfoot, ui::rule(), 0);
    lv_obj_set_style_pad_hor(pfoot, ui::kShellMarginX, 0);

    auto mk_gp = [&](const char* txt, const char* ic, bool left_ic, bool enabled, lv_align_t al, int delta) {
        lv_obj_t* b = lv_button_create(pfoot);
        lv_obj_set_size(b, 152, 48);
        lv_obj_align(b, al, 0, 0);
        lv_obj_add_style(b, enabled ? &st_btn_ : &st_row_, 0);
        if (!enabled) {
            lv_obj_set_style_bg_color(b, lv_color_hex(0xEBEBEB), 0);
            lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(b, 1, 0);
            lv_obj_set_style_border_color(b, lv_color_hex(0xC2C2C2), 0);
        } else {
            lv_obj_set_style_border_color(b, ui::ink(), 0);
        }
        lv_obj_set_style_radius(b, 24, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 6, 0);
        lv_color_t fg = enabled ? ui::ink() : lv_color_hex(0x969696);
        if (left_ic && font_icon_xs_) ui::icon(b, ic, font_icon_xs_, fg);
        ui::label(b, txt, f_sm(), fg);
        if (!left_ic && font_icon_xs_) ui::icon(b, ic, font_icon_xs_, fg);
        if (enabled) {
            lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
            lv_obj_add_event_cb(b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int d = static_cast<int>(reinterpret_cast<intptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->gdrive_turn_page(d);
            }, LV_EVENT_CLICKED, this);
        } else {
            lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
        }
    };
    mk_gp("Prev", icons::ICON_CHEVRON_LEFT, true, gdrive_page_ > 0, LV_ALIGN_LEFT_MID, -1);
    char gpbuf[32];
    std::snprintf(gpbuf, sizeof(gpbuf), "Page %d / %d", gdrive_page_ + 1, gdrive_total_pages_);
    lv_obj_align(ui::label(pfoot, gpbuf, f_md(), ui::ink()), LV_ALIGN_CENTER, 0, 0);
    mk_gp("Next", icons::ICON_CHEVRON_RIGHT, false, gdrive_page_ + 1 < gdrive_total_pages_, LV_ALIGN_RIGHT_MID, +1);
    return;
}

}  // namespace avocado

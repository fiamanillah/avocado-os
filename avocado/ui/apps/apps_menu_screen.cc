#include "avocado/ui/apps/apps_internal.h"

namespace avocado {

namespace {

struct DrawerItemSpec {
    std::string key;
    std::string icon;
    std::string title;
    int id = 0;
    bool hidden = false;
};

bool is_drawer_key_hidden(const DeviceConfig& cfg, const std::string& key) {
    return std::find(cfg.drawer_hidden.begin(), cfg.drawer_hidden.end(), key) != cfg.drawer_hidden.end();
}

std::vector<DrawerItemSpec> build_drawer_items(const DeviceConfig& cfg,
                                               const std::vector<PluginInfo>& plugins,
                                               bool include_hidden) {
    std::vector<DrawerItemSpec> raw = {
        {"library", icons::ICON_LIBRARY, "Library", 0, false},
        {"dict", icons::ICON_BOOK_A, "Dictionary", 1, false},
        {"highlights", icons::ICON_HIGHLIGHTER, "Highlights", 3, false},
        {"flashcards", icons::ICON_LAYERS, "Flashcards", 9, false},
        {"stats", icons::ICON_STATS_CHART, "Stats", 8, false},
        {"transfer", icons::ICON_SYNC_ARROWS, "Transfer", 4, false},
        {"audio", icons::ICON_HEADPHONES, "Audiobooks", 2, false},
        {"sync", icons::ICON_REFRESH, "Sync", 5, false},
        {"recorder", icons::ICON_AUDIO_LINES, "Recorder", 6, false},
        {"plugins", icons::ICON_BLOCKS, "Plugins", 10, false},
        {"settings", icons::ICON_SETTINGS, "Settings", 7, false},
    };
    for (size_t pi = 0; pi < plugins.size(); ++pi) {
        const auto& p = plugins[pi];
        raw.push_back({"p:" + p.id, plugin_icon_glyph(p.id, p.icon), p.name, 1000 + static_cast<int>(pi), false});
    }
    std::vector<bool> used(raw.size(), false);
    std::vector<DrawerItemSpec> ordered;
    ordered.reserve(raw.size());
    for (const auto& k : cfg.drawer_order) {
        for (size_t i = 0; i < raw.size(); ++i) {
            if (!used[i] && raw[i].key == k) {
                used[i] = true;
                ordered.push_back(std::move(raw[i]));
                break;
            }
        }
    }
    for (size_t i = 0; i < raw.size(); ++i) {
        if (!used[i]) ordered.push_back(std::move(raw[i]));
    }
    std::vector<DrawerItemSpec> out;
    out.reserve(ordered.size());
    for (auto& it : ordered) {
        it.hidden = is_drawer_key_hidden(cfg, it.key);
        if (include_hidden || !it.hidden) out.push_back(std::move(it));
    }
    return out;
}

}  // namespace

void AvocadoApp::ensure_installed_plugins(bool force_reload) {
    std::error_code ec;
    const auto ft = fs::last_write_time(paths_.apps_dir(), ec);
    auto ft_u64 = [](const fs::file_time_type& t) -> uint64_t {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count());
    };
    auto compute_sig = [&](const std::vector<PluginInfo>& list) -> int64_t {
        uint64_t h = ec ? 0x9E3779B97F4A7C15ULL : ft_u64(ft);
        for (const auto& ip : list) {
            std::error_code mec;
            const auto mft = fs::last_write_time(ip.dir_path + "/manifest.json", mec);
            const auto eft = fs::last_write_time(ip.elf_path, mec);
            if (mec) {
                h ^= 0xBF58476D1CE4E5B9ULL;
            } else {
                h ^= ft_u64(mft);
                h ^= ft_u64(eft) * 31ULL;
            }
        }
        return static_cast<int64_t>(h);
    };
    const int64_t sig = plugins_cache_valid_ && !force_reload ? compute_sig(installed_plugins_) : 0;
    if (force_reload || !plugins_cache_valid_ || sig != plugins_dir_mtime_) {
        installed_plugins_ = PluginManager::list_installed(paths_.apps_dir());
        plugins_cache_valid_ = true;
        plugins_dir_mtime_ = compute_sig(installed_plugins_);
    }
}

void AvocadoApp::rebuild_apps_drawer() {
    if (apps_drawer_body_) {
        lv_obj_clean(apps_drawer_body_);
        render_apps_drawer_body();
    } else {
        refresh_drawer_header();
    }
}

void AvocadoApp::toggle_drawer_item_hidden(const std::string& key) {
    auto it = std::find(cfg_.drawer_hidden.begin(), cfg_.drawer_hidden.end(), key);
    if (it != cfg_.drawer_hidden.end()) cfg_.drawer_hidden.erase(it);
    else cfg_.drawer_hidden.push_back(key);
    mark_config_dirty();
    rebuild_apps_drawer();
}

void AvocadoApp::move_drawer_item_to(const std::string& src_key, const std::string& dst_key) {
    if (src_key.empty() || dst_key.empty() || src_key == dst_key) return;
    const auto full = build_drawer_items(cfg_, installed_plugins_, true);
    cfg_.drawer_order.clear();
    cfg_.drawer_order.reserve(full.size());
    for (const auto& it : full) cfg_.drawer_order.push_back(it.key);

    auto src_it = std::find(cfg_.drawer_order.begin(), cfg_.drawer_order.end(), src_key);
    auto dst_it = std::find(cfg_.drawer_order.begin(), cfg_.drawer_order.end(), dst_key);
    if (src_it != cfg_.drawer_order.end() && dst_it != cfg_.drawer_order.end() && src_it != dst_it) {
        if (src_it < dst_it) std::rotate(src_it, src_it + 1, dst_it + 1);
        else std::rotate(dst_it, src_it, src_it + 1);
        mark_config_dirty();
    }
    apps_drawer_selected_key_.clear();
    rebuild_apps_drawer();
}

std::vector<std::string> AvocadoApp::drawer_visible_keys() const {
    const auto items = build_drawer_items(cfg_, installed_plugins_, false);
    std::vector<std::string> keys;
    keys.reserve(items.size());
    for (const auto& it : items) keys.push_back(it.key);
    return keys;
}

void AvocadoApp::refresh_drawer_header(int visible_count) {
    const int8_t edit_state = apps_drawer_editing_ ? 1 : 0;
    if (apps_drawer_edit_btn_ && apps_drawer_edit_rendered_ != edit_state) {
        apps_drawer_edit_rendered_ = edit_state;
        lv_obj_remove_style(apps_drawer_edit_btn_, &st_btn_, 0);
        lv_obj_remove_style(apps_drawer_edit_btn_, &st_btn_solid_, 0);
        lv_obj_add_style(apps_drawer_edit_btn_, apps_drawer_editing_ ? &st_btn_solid_ : &st_btn_, 0);
        lv_obj_set_style_border_width(apps_drawer_edit_btn_, 2, 0);
        lv_obj_set_style_border_color(apps_drawer_edit_btn_, ac_ink(), 0);
        lv_obj_set_style_radius(apps_drawer_edit_btn_, 16, 0);
        if (!apps_drawer_edit_icon_ && font_icon_md_) {
            apps_drawer_edit_icon_ = a_icon(apps_drawer_edit_btn_, icons::ICON_SLIDERS, font_icon_md_, ac_ink());
            lv_obj_center(apps_drawer_edit_icon_);
        }
        if (apps_drawer_edit_icon_) {
            lv_label_set_text(apps_drawer_edit_icon_,
                              apps_drawer_editing_ ? icons::ICON_CHECK : icons::ICON_SLIDERS);
            lv_obj_set_style_text_color(apps_drawer_edit_icon_,
                                        apps_drawer_editing_ ? ac_paper() : ac_ink(), 0);
        }
    }
    if (apps_drawer_sub_lbl_) {
        const char* want_sub = nullptr;
        char cnt_buf[32];
        if (apps_drawer_editing_) {
            want_sub = apps_drawer_selected_key_.empty()
                           ? "Tap tile to move · Tap badge to hide"
                           : "Tap destination tile to place here";
        } else {
            const size_t vis = (visible_count >= 0)
                                   ? static_cast<size_t>(visible_count)
                                   : build_drawer_items(cfg_, installed_plugins_, false).size();
            std::snprintf(cnt_buf, sizeof(cnt_buf), "%zu tools", vis);
            want_sub = cnt_buf;
        }
        const char* cur = lv_label_get_text(apps_drawer_sub_lbl_);
        if (!cur || std::strcmp(cur, want_sub) != 0) {
            lv_label_set_text(apps_drawer_sub_lbl_, want_sub);
        }
    }
}

void AvocadoApp::toggle_drawer_edit_mode() {
    apps_drawer_editing_ = !apps_drawer_editing_;
    apps_drawer_selected_key_.clear();
    apps_drawer_confirm_plugin_ = -1;
    apps_page_ = 0;
    rebuild_apps_drawer();
}

void AvocadoApp::reset_drawer_customization() {
    cfg_.drawer_order.clear();
    cfg_.drawer_hidden.clear();
    apps_drawer_selected_key_.clear();
    apps_page_ = 0;
    mark_config_dirty();
    rebuild_apps_drawer();
}

void AvocadoApp::apps_turn_page(int delta) {
    if (!turn_list_page(apps_page_, apps_total_pages_, delta)) return;
    if (apps_drawer_body_) {
        lv_obj_clean(apps_drawer_body_);
        render_apps_drawer_body();
    } else if (screen_ == ScreenId::AppsMenu) {
        show_screen(ScreenId::AppsMenu, -1, false);
    }
}

void AvocadoApp::close_apps_menu(bool full_refresh) {
    apps_drawer_confirm_plugin_ = -1;
    apps_drawer_editing_ = false;
    apps_drawer_selected_key_.clear();
    std::vector<std::string>().swap(apps_drawer_keys_);
    apps_drawer_edit_btn_ = nullptr;
    apps_drawer_edit_icon_ = nullptr;
    apps_drawer_edit_rendered_ = -1;
    apps_drawer_sub_lbl_ = nullptr;
    apps_drawer_body_ = nullptr;
    apps_drawer_sheet_ = nullptr;
    if (apps_drawer_backdrop_) {
        lv_obj_delete(apps_drawer_backdrop_);
        apps_drawer_backdrop_ = nullptr;
        if (config_dirty_) flush_pending_saves(true);
        if (full_refresh) hal_.request_full_refresh();
    }
}

void AvocadoApp::open_apps_menu(int page) {
    if (screen_ == ScreenId::Sleep) return;
    keyboard_.close();
    close_quickbar(false);
    close_library_sheet(false);
    close_reader_modal(false);
    if (apps_drawer_backdrop_) {
        lv_obj_delete(apps_drawer_backdrop_);
        apps_drawer_backdrop_ = nullptr;
    }
    apps_drawer_sheet_ = nullptr;
    apps_drawer_body_ = nullptr;
    apps_drawer_edit_btn_ = nullptr;
    apps_drawer_edit_icon_ = nullptr;
    apps_drawer_edit_rendered_ = -1;
    apps_drawer_sub_lbl_ = nullptr;
    apps_drawer_editing_ = false;
    apps_drawer_selected_key_.clear();
    apps_page_ = std::max(0, page);
    apps_drawer_confirm_plugin_ = -1;
    ensure_installed_plugins(false);

    apps_drawer_backdrop_ = lv_obj_create(lv_layer_top());
    lv_obj_set_size(apps_drawer_backdrop_, kDisplayWidth, kDisplayHeight - kStatusH);
    lv_obj_align(apps_drawer_backdrop_, LV_ALIGN_TOP_MID, 0, kStatusH);
    lv_obj_clear_flag(apps_drawer_backdrop_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(apps_drawer_backdrop_, ac_ink(), 0);
    lv_obj_set_style_bg_opa(apps_drawer_backdrop_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(apps_drawer_backdrop_, 0, 0);
    lv_obj_set_style_pad_all(apps_drawer_backdrop_, 0, 0);
    lv_obj_set_style_radius(apps_drawer_backdrop_, 0, 0);
    lv_obj_add_event_cb(apps_drawer_backdrop_, [](lv_event_t* e) {
        if (lv_event_get_target(e) == lv_event_get_current_target(e)) {
            static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_apps_menu();
        }
    }, LV_EVENT_CLICKED, this);
    lv_obj_add_event_cb(apps_drawer_backdrop_, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (a->apps_drawer_backdrop_ == static_cast<lv_obj_t*>(lv_event_get_target(e))) {
            a->apps_drawer_backdrop_ = nullptr;
            a->apps_drawer_sheet_ = nullptr;
            a->apps_drawer_body_ = nullptr;
            a->apps_drawer_edit_btn_ = nullptr;
            a->apps_drawer_edit_icon_ = nullptr;
            a->apps_drawer_edit_rendered_ = -1;
            a->apps_drawer_sub_lbl_ = nullptr;
        }
    }, LV_EVENT_DELETE, this);

    apps_drawer_sheet_ = lv_obj_create(apps_drawer_backdrop_);
    lv_obj_set_size(apps_drawer_sheet_, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_align(apps_drawer_sheet_, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_style(apps_drawer_sheet_, &st_flat_, 0);
    lv_obj_clear_flag(apps_drawer_sheet_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(apps_drawer_sheet_, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(apps_drawer_sheet_, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_style_border_side(apps_drawer_sheet_, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(apps_drawer_sheet_, 3, 0);
    lv_obj_set_style_border_color(apps_drawer_sheet_, ac_ink(), 0);
    lv_obj_set_style_radius(apps_drawer_sheet_, 20, 0);
    lv_obj_set_style_pad_hor(apps_drawer_sheet_, 24, 0);
    lv_obj_set_style_pad_top(apps_drawer_sheet_, 14, 0);
    lv_obj_set_style_pad_bottom(apps_drawer_sheet_, 24, 0);
    lv_obj_set_flex_flow(apps_drawer_sheet_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(apps_drawer_sheet_, 10, 0);

    // Subtle handle pill
    lv_obj_t* handle = lv_obj_create(apps_drawer_sheet_);
    lv_obj_set_size(handle, 68, 5);
    lv_obj_set_style_bg_color(handle, ac_rule(), 0);
    lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(handle, 0, 0);
    lv_obj_set_style_radius(handle, 3, 0);
    lv_obj_set_style_margin_left(handle, (kDisplayWidth - 48 - 68) / 2, 0);

    // Header: Title + subtitle on left; Customize (left) + Close [X] (right) buttons
    lv_obj_t* hdr = lv_obj_create(apps_drawer_sheet_);
    lv_obj_set_size(hdr, LV_PCT(100), 66);
    lv_obj_add_style(hdr, &st_flat_, 0);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(hdr, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

    lv_obj_t* title_col = lv_obj_create(hdr);
    lv_obj_set_size(title_col, kDisplayWidth - 216, LV_SIZE_CONTENT);
    lv_obj_align(title_col, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_style(title_col, &st_flat_, 0);
    lv_obj_clear_flag(title_col, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(title_col, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(title_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(title_col, 2, 0);
    a_label(title_col, "App Drawer", f_lg(), ac_ink());

    apps_drawer_sub_lbl_ = a_label(title_col, "", f_sm(), ac_ink());

    apps_drawer_edit_btn_ = lv_button_create(hdr);
    lv_obj_set_size(apps_drawer_edit_btn_, 56, 56);
    lv_obj_align(apps_drawer_edit_btn_, LV_ALIGN_RIGHT_MID, -78, 0);
    lv_obj_set_style_pad_all(apps_drawer_edit_btn_, 0, 0);
    lv_obj_set_ext_click_area(apps_drawer_edit_btn_, 6);
    lv_obj_add_event_cb(apps_drawer_edit_btn_, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->toggle_drawer_edit_mode();
    }, LV_EVENT_CLICKED, this);

    lv_obj_t* xbtn = lv_button_create(hdr);
    lv_obj_set_size(xbtn, 56, 56);
    lv_obj_align(xbtn, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_style(xbtn, &st_btn_, 0);
    lv_obj_set_style_border_width(xbtn, 2, 0);
    lv_obj_set_style_border_color(xbtn, ac_ink(), 0);
    lv_obj_set_style_radius(xbtn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_all(xbtn, 0, 0);
    lv_obj_set_ext_click_area(xbtn, 6);
    if (font_icon_md_) lv_obj_center(a_icon(xbtn, icons::ICON_CLOSE, font_icon_md_, ac_ink()));
    lv_obj_add_event_cb(xbtn, [](lv_event_t* e) {
        static_cast<AvocadoApp*>(lv_event_get_user_data(e))->close_apps_menu();
    }, LV_EVENT_CLICKED, this);

    apps_drawer_body_ = lv_obj_create(apps_drawer_sheet_);
    lv_obj_set_size(apps_drawer_body_, kDisplayWidth - 48, LV_SIZE_CONTENT);
    lv_obj_add_style(apps_drawer_body_, &st_flat_, 0);
    lv_obj_clear_flag(apps_drawer_body_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(apps_drawer_body_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(apps_drawer_body_, 10, 0);
    render_apps_drawer_body();
}

bool AvocadoApp::perform_dict_lookup(const std::string& raw_word) {
    dict_query_ = StarDict::clean_word(raw_word);
    if (dict_query_.empty()) dict_query_ = raw_word;
    dict_def_page_ = 0;
    dict_def_total_pages_ = 1;
    dict_result_ = DictEntry{};
    dict_found_ = ensure_dict_open() && dict_.lookup(raw_word, dict_result_);
    if (!dict_query_.empty()) {
        auto it = std::find(dict_recent_.begin(), dict_recent_.end(), dict_query_);
        if (it != dict_recent_.end()) dict_recent_.erase(it);
        dict_recent_.insert(dict_recent_.begin(), dict_query_);
        if (dict_recent_.size() > 12) dict_recent_.resize(12);
    }
    hal_.log("dict", "Lookup '" + dict_query_ + "' -> " + (dict_found_ ? "FOUND" : "MISS"));
    return dict_found_;
}

void AvocadoApp::open_dictionary_app(const std::string& word) {
    if (!word.empty()) perform_dict_lookup(word);
    show_screen(ScreenId::DictionaryApp);
}

void AvocadoApp::render_shaped_text_canvas(lv_obj_t* parent, const std::string& raw_text,
                                           int canvas_w, int canvas_h, int font_size,
                                           int page_idx, int* out_total_pages) {
    RenderStyle ds;
    ds.width = std::max(64, canvas_w);
    ds.height = std::max(48, canvas_h);
    ds.margin_x = 2;
    ds.margin_y = 6;
    ds.font_size = font_size;
    ds.line_spacing_pct = 140;
    ds.weight_level = 2;
    ds.text_align = 0;
    ds.paragraph_spacing = true;

    ds.primary_font_path = !resolved_noto_sans_font_.empty() ? resolved_noto_sans_font_ : resolved_noto_serif_font_;
    ds.fallback_font_paths = build_script_fallback_fonts(ds.primary_font_path);
    dict_renderer_.configure(ds);

    std::vector<Paragraph> dparas;
    size_t pos = 0;
    while (pos < raw_text.size()) {
        size_t nl = raw_text.find('\n', pos);
        std::string ln = (nl == std::string::npos) ? raw_text.substr(pos) : raw_text.substr(pos, nl - pos);
        if (!ln.empty()) dparas.push_back({ln, false, false, false, ""});
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    if (dparas.empty()) dparas.push_back({"(No text)", false, false, false, ""});

    std::vector<RenderedPage> dpages;
    dict_renderer_.paginate(dparas, dpages);
    if (out_total_pages) *out_total_pages = std::max(1, static_cast<int>(dpages.size()));
    if (!dpages.empty()) {
        const int idx = std::clamp(page_idx, 0, static_cast<int>(dpages.size()) - 1);
        std::vector<WordBox> unused_wb;
        const lv_image_dsc_t* dimg = dict_renderer_.render_page(dpages[static_cast<size_t>(idx)], unused_wb);
        if (dimg) {
            lv_obj_t* img = lv_image_create(parent);
            lv_image_set_src(img, dimg);
        }
    }
}

void AvocadoApp::render_dict_definition_canvas(lv_obj_t* parent, int canvas_w, int canvas_h,
                                               int page_idx, int* out_total_pages) {
    std::string raw_def = dict_found_
                              ? dict_result_.definition
                              : (dict_.is_open() ? "Word not found in offline dictionary."
                                                 : "Place a StarDict (.ifo/.idx/.dict) pack into /dict/.");
    if (raw_def.empty()) raw_def = "(No definition text)";
    render_shaped_text_canvas(parent, raw_def, canvas_w, canvas_h, 24, page_idx, out_total_pages);
}

void AvocadoApp::refresh_storage_stats() {
    storage_stats_ = paths_.compute_storage_stats();
    storage_stats_valid_ = true;
}

void AvocadoApp::refresh_highlights_cache() {
    std::unordered_map<std::string, std::pair<std::string, std::string>> fallback;
    {
        std::lock_guard<std::mutex> clk(companion_mu_);
        if (library_index_.entries().empty()) {
            library_index_.load();
        }
        for (const auto& kv : library_index_.entries()) {
            fallback[BookProgressStore::hash_book_filename(kv.first)] = {kv.first, kv.second.title};
        }
    }
    all_highlights_ = progress_store_.list_all_highlights(fallback);
    vocab_store_.load();
}

void AvocadoApp::refresh_recordings_list() {
    recordings_list_ = paths_.list_recordings();
    recordings_dur_sec_.resize(recordings_list_.size());
    for (size_t i = 0; i < recordings_list_.size(); ++i) {
        recordings_dur_sec_[i] = VoiceRecorder::wav_duration_sec(recordings_list_[i].full_path);
    }
}

bool AvocadoApp::recorder_start_demo() {
    return recorder_.start_recording(paths_.recordings_dir(), hal_.get_time());
}

std::string AvocadoApp::recorder_stop_demo() {
    std::string p = recorder_.stop_recording();
    refresh_recordings_list();
    storage_stats_valid_ = false;
    return p;
}

// ============================================================================
// 1. APP DRAWER (Paginated 3-Column Icon + Title Drawer — Zero Subtitles)
// ============================================================================
void AvocadoApp::render_apps_drawer_body() {
    if (!apps_drawer_body_) return;
    lv_obj_t* host = apps_drawer_body_;
    const int content_w = (apps_drawer_backdrop_ != nullptr) ? (kDisplayWidth - 48) : kContentW;

    const auto items = build_drawer_items(cfg_, installed_plugins_, apps_drawer_editing_);
    int vis_count = 0;
    apps_drawer_keys_.clear();
    apps_drawer_keys_.reserve(items.size());
    for (const auto& it : items) {
        apps_drawer_keys_.push_back(it.key);
        if (!it.hidden) ++vis_count;
    }
    refresh_drawer_header(vis_count);

    if (items.empty()) {
        apps_total_pages_ = 1;
        apps_page_ = 0;
        lv_obj_t* empty = lv_obj_create(host);
        lv_obj_set_size(empty, content_w, 130);
        lv_obj_add_style(empty, &st_card_, 0);
        lv_obj_clear_flag(empty, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(empty, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(empty, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(empty, 8, 0);
        a_label(empty, "All drawer icons hidden", f_md(), ac_ink());
        a_label(empty, "Tap the customize button above to restore icons.", f_xs(), ac_muted());
        return;
    }

    // 3x4 grid = 12 crisp icon+name tiles per drawer page; overflows cleanly into additional pages.
    constexpr int kAppsPerPage = 12;
    apps_total_pages_ = std::max(1, (static_cast<int>(items.size()) + kAppsPerPage - 1) / kAppsPerPage);
    apps_page_ = std::clamp(apps_page_, 0, apps_total_pages_ - 1);

    const int gap = 12;
    const int tile_w = (content_w - 2 * gap) / 3;
    const int tile_h = (apps_total_pages_ > 1 || apps_drawer_editing_) ? 124 : 132;
    const int start_i = apps_page_ * kAppsPerPage;
    const int end_i = std::min(static_cast<int>(items.size()), start_i + kAppsPerPage);

    lv_obj_t* grid = lv_obj_create(host);
    lv_obj_set_size(grid, content_w, LV_SIZE_CONTENT);
    lv_obj_add_style(grid, &st_flat_, 0);
    lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, gap, 0);
    lv_obj_set_style_pad_row(grid, gap, 0);

    for (int i = start_i; i < end_i; ++i) {
        const auto& app = items[static_cast<size_t>(i)];
        const bool is_plugin = (app.id >= 1000);
        const bool is_moving = apps_drawer_editing_ && (apps_drawer_selected_key_ == app.key);
        const bool selected_plugin =
            !apps_drawer_editing_ && is_plugin && (apps_drawer_confirm_plugin_ == (app.id - 1000));
        const bool solid_card = is_moving || selected_plugin;

        lv_obj_t* card = lv_button_create(grid);
        lv_obj_set_size(card, tile_w, tile_h);
        lv_obj_add_style(card, solid_card ? &st_btn_solid_ : &st_flat_, 0);
        if (solid_card) {
            lv_obj_set_style_border_width(card, is_moving ? 3 : 2, 0);
            lv_obj_set_style_border_color(card, ac_ink(), 0);
        } else if (apps_drawer_editing_) {
            lv_obj_set_style_bg_color(card, app.hidden ? lv_color_hex(0xEEEEEE) : ac_paper(), 0);
            lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(card, 1, 0);
            lv_obj_set_style_border_color(card, app.hidden ? lv_color_hex(0x9A9A9A) : lv_color_hex(0xCCCCCC), 0);
        } else {
            lv_obj_set_style_bg_color(card, ac_paper(), 0);
            lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(card, 0, 0);
        }
        lv_obj_set_style_radius(card, 16, 0);
        lv_obj_set_style_pad_ver(card, 4, 0);
        lv_obj_set_style_pad_hor(card, 6, 0);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(card, 6, 0);

        const lv_color_t fg = solid_card ? ac_paper()
                              : (apps_drawer_editing_ && app.hidden) ? lv_color_hex(0x707070)
                                                                     : ac_ink();

        lv_obj_t* badge = lv_obj_create(card);
        lv_obj_set_size(badge, 80, 80);
        lv_obj_add_style(badge, &st_row_, 0);
        lv_obj_set_style_bg_color(badge, solid_card ? ac_ink() : lv_color_hex(0xD8D8D8), 0);
        lv_obj_set_style_border_width(badge, solid_card ? 2 : 1, 0);
        lv_obj_set_style_border_color(
            badge,
            solid_card ? ac_paper() : (app.hidden && apps_drawer_editing_ ? lv_color_hex(0x6E6E6E) : lv_color_hex(0x7A7A7A)),
            0);
        lv_obj_set_style_radius(badge, 20, 0);
        lv_obj_set_style_pad_all(badge, 0, 0);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_CLICKABLE);
        const lv_font_t* app_ic_f = font_icon_xl_ ? font_icon_xl_ : (font_icon_back_ ? font_icon_back_ : font_icon_lg_);
        if (app_ic_f) lv_obj_center(a_icon(badge, app.icon.c_str(), app_ic_f, fg));

        lv_obj_t* t_l = a_label(card, app.title.c_str(), f_sm(), fg);
        lv_label_set_long_mode(t_l, LV_LABEL_LONG_DOT);
        lv_obj_set_width(t_l, tile_w - 16);
        lv_obj_set_style_text_align(t_l, LV_TEXT_ALIGN_CENTER, 0);

        if (apps_drawer_editing_) {
            lv_obj_t* vis_b = lv_button_create(card);
            lv_obj_add_flag(vis_b, LV_OBJ_FLAG_FLOATING);
            lv_obj_set_size(vis_b, 32, 28);
            lv_obj_align(vis_b, LV_ALIGN_TOP_RIGHT, 2, -2);
            lv_obj_add_style(vis_b, !app.hidden ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_color(vis_b, ac_ink(), 0);
            lv_obj_set_style_border_width(vis_b, 2, 0);
            lv_obj_set_style_radius(vis_b, 8, 0);
            lv_obj_set_style_pad_all(vis_b, 0, 0);
            lv_obj_set_ext_click_area(vis_b, 8);
            lv_obj_clear_flag(vis_b, LV_OBJ_FLAG_EVENT_BUBBLE);
            if (font_icon_xs_) {
                lv_obj_center(a_icon(vis_b, !app.hidden ? icons::ICON_CHECK : icons::ICON_MINUS,
                                     font_icon_xs_, !app.hidden ? ac_paper() : ac_ink()));
            }
            lv_obj_set_user_data(vis_b, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
            lv_obj_add_event_cb(vis_b, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                const size_t idx = reinterpret_cast<size_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                if (idx < a->apps_drawer_keys_.size()) {
                    const std::string k = a->apps_drawer_keys_[idx];
                    a->toggle_drawer_item_hidden(k);
                }
            }, LV_EVENT_CLICKED, this);

            lv_obj_set_user_data(card, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
            lv_obj_add_event_cb(card, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                const size_t idx = reinterpret_cast<size_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                if (idx >= a->apps_drawer_keys_.size()) return;
                const std::string key = a->apps_drawer_keys_[idx];
                if (a->apps_drawer_selected_key_.empty()) {
                    a->apps_drawer_selected_key_ = key;
                    a->rebuild_apps_drawer();
                } else if (a->apps_drawer_selected_key_ == key) {
                    a->apps_drawer_selected_key_.clear();
                    a->rebuild_apps_drawer();
                } else {
                    const std::string src = a->apps_drawer_selected_key_;
                    a->move_drawer_item_to(src, key);
                }
            }, LV_EVENT_CLICKED, this);
        } else {
            lv_obj_set_user_data(card, reinterpret_cast<void*>(static_cast<intptr_t>(app.id)));
            lv_obj_add_event_cb(card, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int aid = static_cast<int>(reinterpret_cast<intptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                a->close_apps_menu(false);
                if (aid >= 1000) {
                    const size_t pi = static_cast<size_t>(aid - 1000);
                    if (pi < a->installed_plugins_.size()) {
                        a->open_plugin_app(a->installed_plugins_[pi].id);
                    }
                    return;
                }
                switch (aid) {
                    case 0: a->request_open_library(); break;
                    case 1: a->open_dictionary_app(); break;
                    case 2: a->show_screen(ScreenId::Audiobooks); break;
                    case 3: a->open_highlights_app(0); break;
                    case 4: a->open_transfer_mode(0); break;
                    case 5: a->open_reading_sync(); break;
                    case 6: a->open_recorder_app(); break;
                    case 7: a->show_screen(ScreenId::Settings); break;
                    case 8: a->open_stats_app(0); break;
                    case 9: a->open_flashcards_app(false); break;
                    case 10: a->open_plugin_store(); break;
                    default: break;
                }
            }, LV_EVENT_SHORT_CLICKED, this);

            if (is_plugin) {
                lv_obj_add_event_cb(card, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    int aid = static_cast<int>(reinterpret_cast<intptr_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                    a->apps_drawer_confirm_plugin_ = (aid >= 1000) ? (aid - 1000) : -1;
                    a->rebuild_apps_drawer();
                }, LV_EVENT_LONG_PRESSED, this);
            }
        }
    }

    // Optional inline SD plugin management bar on long-press
    if (apps_drawer_confirm_plugin_ >= 0 &&
        apps_drawer_confirm_plugin_ < static_cast<int>(installed_plugins_.size())) {
        const auto& sel = installed_plugins_[static_cast<size_t>(apps_drawer_confirm_plugin_)];
        lv_obj_t* pbar = lv_obj_create(host);
        lv_obj_set_size(pbar, content_w, 60);
        lv_obj_add_style(pbar, &st_row_, 0);
        lv_obj_set_style_border_color(pbar, ac_ink(), 0);
        lv_obj_set_style_pad_hor(pbar, 14, 0);
        lv_obj_clear_flag(pbar, LV_OBJ_FLAG_SCROLLABLE);

        char plbl[64];
        std::snprintf(plbl, sizeof(plbl), "%s v%s", sel.name.c_str(), sel.version.c_str());
        lv_obj_align(a_label(pbar, plbl, f_xs(), ac_ink()), LV_ALIGN_LEFT_MID, 0, 0);

        lv_obj_t* rm_b = lv_button_create(pbar);
        lv_obj_set_size(rm_b, 118, 40);
        lv_obj_align(rm_b, LV_ALIGN_RIGHT_MID, -94, 0);
        lv_obj_add_style(rm_b, &st_btn_solid_, 0);
        lv_obj_set_style_pad_all(rm_b, 0, 0);
        lv_obj_center(a_label(rm_b, "Uninstall", f_xs(), ac_paper()));
        lv_obj_add_event_cb(rm_b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            if (a->apps_drawer_confirm_plugin_ >= 0 &&
                a->apps_drawer_confirm_plugin_ < static_cast<int>(a->installed_plugins_.size())) {
                const std::string pid = a->installed_plugins_[static_cast<size_t>(a->apps_drawer_confirm_plugin_)].id;
                a->uninstall_plugin(pid);
            }
            a->apps_drawer_confirm_plugin_ = -1;
            a->rebuild_apps_drawer();
        }, LV_EVENT_CLICKED, this);

        lv_obj_t* cn_b = lv_button_create(pbar);
        lv_obj_set_size(cn_b, 84, 40);
        lv_obj_align(cn_b, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_style(cn_b, &st_row_, 0);
        lv_obj_set_style_border_color(cn_b, ac_ink(), 0);
        lv_obj_set_style_pad_all(cn_b, 0, 0);
        lv_obj_center(a_label(cn_b, "Cancel", f_xs(), ac_ink()));
        lv_obj_add_event_cb(cn_b, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            a->apps_drawer_confirm_plugin_ = -1;
            a->rebuild_apps_drawer();
        }, LV_EVENT_CLICKED, this);
    }

    // Show compact page controls or Reset Default pill in customize mode
    if (apps_total_pages_ > 1 || apps_drawer_editing_) {
        lv_obj_t* pfoot = lv_obj_create(host);
        lv_obj_set_size(pfoot, content_w, 48);
        lv_obj_add_style(pfoot, &st_flat_, 0);
        lv_obj_clear_flag(pfoot, LV_OBJ_FLAG_SCROLLABLE);

        auto mk_ap = [&](const char* txt, bool en, lv_align_t al, int delta) {
            lv_obj_t* b = lv_button_create(pfoot);
            lv_obj_set_size(b, 120, 40);
            lv_obj_align(b, al, 0, 0);
            lv_obj_add_style(b, en ? &st_btn_ : &st_row_, 0);
            lv_obj_set_style_border_color(b, en ? ac_ink() : lv_color_hex(0xC2C2C2), 0);
            lv_obj_set_style_radius(b, 20, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_center(a_label(b, txt, f_xs(), en ? ac_ink() : lv_color_hex(0x969696)));
            if (en) {
                lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
                lv_obj_add_event_cb(b, [](lv_event_t* e) {
                    auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                    int d = static_cast<int>(reinterpret_cast<intptr_t>(
                        lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                    a->apps_turn_page(d);
                }, LV_EVENT_CLICKED, this);
            } else {
                lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
            }
        };
        if (apps_total_pages_ > 1) {
            mk_ap("< Prev", apps_page_ > 0, LV_ALIGN_LEFT_MID, -1);
            mk_ap("Next >", apps_page_ + 1 < apps_total_pages_, LV_ALIGN_RIGHT_MID, +1);
        }
        if (apps_drawer_editing_) {
            lv_obj_t* rst = lv_button_create(pfoot);
            lv_obj_set_size(rst, 140, 40);
            lv_obj_align(rst, LV_ALIGN_CENTER, 0, 0);
            lv_obj_add_style(rst, &st_btn_, 0);
            lv_obj_set_style_radius(rst, 20, 0);
            lv_obj_set_style_pad_all(rst, 0, 0);
            lv_obj_center(a_label(rst, "Reset Default", f_xs(), ac_ink()));
            lv_obj_add_event_cb(rst, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                a->reset_drawer_customization();
            }, LV_EVENT_CLICKED, this);
        } else {
            char pbuf[32];
            std::snprintf(pbuf, sizeof(pbuf), "Page %d / %d", apps_page_ + 1, apps_total_pages_);
            lv_obj_align(a_label(pfoot, pbuf, f_sm(), ac_ink()), LV_ALIGN_CENTER, 0, 0);
        }
    }
}

void AvocadoApp::render_apps_menu() {
    ensure_installed_plugins(false);
    char ameta[32];
    std::snprintf(ameta, sizeof(ameta), "%zu tools", drawer_visible_keys().size());
    build_title_bar(root_, "App Drawer", ameta);

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 20);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop + 8);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 12, 0);
    apps_drawer_body_ = body;
    lv_obj_add_event_cb(body, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        if (a->apps_drawer_body_ == static_cast<lv_obj_t*>(lv_event_get_target(e))) {
            a->apps_drawer_body_ = nullptr;
        }
    }, LV_EVENT_DELETE, this);
    render_apps_drawer_body();
}

// ============================================================================
// 2. DICTIONARY APP (Standalone Offline Search + HarfBuzz Bangla/English)
// ============================================================================
void AvocadoApp::render_dictionary_app() {
    ensure_dict_open();
    vocab_store_.load();
    std::string meta = dict_.is_open() ? (std::to_string(dict_.word_count() / 1000u) + "k words") : "No dict";
    build_title_bar(root_, "Dictionary", meta.c_str());

    lv_obj_t* body = lv_obj_create(root_);
    lv_obj_set_size(body, kContentW, kDisplayHeight - kBodyTop - 20);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, kBodyTop);
    lv_obj_add_style(body, &st_flat_, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 14, 0);

    // Search Input Button (opens AvocadoKeyboard)
    lv_obj_t* sbar = lv_button_create(body);
    lv_obj_set_size(sbar, kContentW, 64);
    lv_obj_add_style(sbar, &st_card_, 0);
    lv_obj_set_style_pad_hor(sbar, 18, 0);
    if (font_icon_sm_) lv_obj_align(a_icon(sbar, icons::ICON_SEARCH, font_icon_sm_, ac_ink()), LV_ALIGN_LEFT_MID, 0, 0);
    std::string s_hint = dict_query_.empty() ? "Tap to search a word..." : dict_query_;
    lv_obj_align(a_label(sbar, s_hint.c_str(), f_md(), dict_query_.empty() ? ac_muted() : ac_ink()),
                 LV_ALIGN_LEFT_MID, 38, 0);
    lv_obj_align(a_label(sbar, "Search", f_xs(), ac_muted()), LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(sbar, [](lv_event_t* e) {
        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
        KeyboardConfig kc;
        kc.title = "Dictionary Word Search";
        kc.placeholder = "Type a word to look up...";
        kc.initial_text = a->dict_query_;
        kc.submit_label = "Lookup";
        kc.max_length = 48;
        kc.on_submit = [a](const std::string& w) {
            if (!w.empty()) a->open_dictionary_app(w);
        };
        a->open_keyboard(kc);
    }, LV_EVENT_CLICKED, this);

    if (!dict_query_.empty()) {
        // Active Definition Card
        const std::string headword = dict_found_ ? dict_result_.headword : dict_query_;
        const bool saved_vocab = vocab_store_.contains(headword);

        lv_obj_t* res = lv_obj_create(body);
        lv_obj_set_size(res, kContentW, 640);
        lv_obj_add_style(res, &st_card_, 0);
        lv_obj_clear_flag(res, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(res, 20, 0);

        lv_obj_t* hw = make_ui_text(res, headword.c_str(), f_lg(), ac_ink(), 380, 1, LV_TEXT_ALIGN_LEFT);
        lv_obj_align(hw, LV_ALIGN_TOP_LEFT, 0, 0);

        lv_obj_t* vb = lv_button_create(res);
        lv_obj_set_size(vb, 136, 42);
        lv_obj_align(vb, LV_ALIGN_TOP_RIGHT, 0, 0);
        lv_obj_add_style(vb, saved_vocab ? &st_btn_solid_ : &st_row_, 0);
        lv_obj_set_style_border_width(vb, 2, 0);
        lv_obj_set_style_border_color(vb, ac_ink(), 0);
        lv_obj_set_style_radius(vb, 21, 0);
        lv_obj_set_style_pad_all(vb, 0, 0);
        lv_obj_set_flex_flow(vb, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(vb, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(vb, 6, 0);
        lv_color_t vfg = saved_vocab ? ac_paper() : ac_ink();
        if (font_icon_xs_) a_icon(vb, saved_vocab ? icons::ICON_CHECK : icons::ICON_PLUS, font_icon_xs_, vfg);
        a_label(vb, saved_vocab ? "Saved" : "Vocab", f_xs(), vfg);
        lv_obj_add_event_cb(vb, [](lv_event_t* e) {
            auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
            const std::string w = a->dict_found_ ? a->dict_result_.headword : a->dict_query_;
            if (a->vocab_store_.contains(w)) a->vocab_store_.remove_word(w);
            else a->vocab_store_.add_word(w, a->dict_found_ ? a->dict_result_.definition : "");
            a->show_screen(ScreenId::DictionaryApp);
        }, LV_EVENT_CLICKED, this);

        std::string src_line = dict_.is_open() ? dict_.name() : "No dictionary in /dict/";
        lv_obj_align(a_label(res, src_line.c_str(), f_xs(), ac_muted()), LV_ALIGN_TOP_LEFT, 0, 44);

        lv_obj_t* div = lv_obj_create(res);
        lv_obj_set_size(div, kContentW - 44, 1);
        lv_obj_align(div, LV_ALIGN_TOP_MID, 0, 72);
        lv_obj_set_style_bg_color(div, ac_rule(), 0);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(div, 0, 0);

        lv_obj_t* canvas_wrap = lv_obj_create(res);
        lv_obj_set_size(canvas_wrap, kContentW - 44, 476);
        lv_obj_align(canvas_wrap, LV_ALIGN_TOP_MID, 0, 82);
        lv_obj_add_style(canvas_wrap, &st_flat_, 0);
        lv_obj_clear_flag(canvas_wrap, LV_OBJ_FLAG_SCROLLABLE);
        dict_def_total_pages_ = 1;
        render_dict_definition_canvas(canvas_wrap, kContentW - 44, 472, dict_def_page_, &dict_def_total_pages_);
        dict_def_page_ = std::clamp(dict_def_page_, 0, std::max(0, dict_def_total_pages_ - 1));
        if (dict_def_total_pages_ > 1) {
            lv_obj_t* df = lv_obj_create(res);
            lv_obj_set_size(df, kContentW - 44, 40);
            lv_obj_align(df, LV_ALIGN_BOTTOM_MID, 0, 4);
            lv_obj_add_style(df, &st_flat_, 0);
            lv_obj_clear_flag(df, LV_OBJ_FLAG_SCROLLABLE);
            auto mk_dp = [&](const char* lbl, int delta, lv_align_t al, bool en) {
                lv_obj_t* b = lv_button_create(df);
                lv_obj_set_size(b, 96, 36);
                lv_obj_align(b, al, 0, 0);
                lv_obj_add_style(b, en ? &st_btn_ : &st_row_, 0);
                lv_obj_set_style_border_color(b, en ? ac_ink() : ac_rule(), 0);
                lv_obj_set_style_pad_all(b, 0, 0);
                lv_obj_center(a_label(b, lbl, f_xs(), en ? ac_ink() : ac_muted()));
                if (en) {
                    lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
                    lv_obj_add_event_cb(b, [](lv_event_t* e) {
                        auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                        const int d = static_cast<int>(reinterpret_cast<intptr_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                        if (a->turn_list_page(a->dict_def_page_, a->dict_def_total_pages_, d)) {
                            a->show_screen(ScreenId::DictionaryApp, -1, false);
                        }
                    }, LV_EVENT_CLICKED, this);
                } else {
                    lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
                }
            };
            mk_dp("< Prev", -1, LV_ALIGN_LEFT_MID, dict_def_page_ > 0);
            char dpb[24];
            std::snprintf(dpb, sizeof(dpb), "%d / %d", dict_def_page_ + 1, dict_def_total_pages_);
            lv_obj_align(a_label(df, dpb, f_xs(), ac_muted()), LV_ALIGN_CENTER, 0, 0);
            mk_dp("Next >", +1, LV_ALIGN_RIGHT_MID, dict_def_page_ + 1 < dict_def_total_pages_);
        }
    } else {
        lv_obj_t* info = lv_obj_create(body);
        lv_obj_set_size(info, kContentW, 130);
        lv_obj_add_style(info, &st_card_, 0);
        lv_obj_clear_flag(info, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(info, 20, 0);
        lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(info, 8, 0);
        a_label(info, dict_.is_open() ? dict_.name().c_str() : "Offline StarDict Dictionary", f_md(), ac_ink());
        std::string sub = dict_.is_open()
                              ? ("Ready · " + std::to_string(dict_.word_count()) + " indexed words · Instant offline lookup")
                              : "Copy a StarDict (.ifo/.idx/.dict) pack into /dict/ via File Transfer.";
        lv_obj_t* sl = a_label(info, sub.c_str(), f_xs(), ac_muted());
        lv_label_set_long_mode(sl, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(sl, kContentW - 44);
    }

    // Recent Lookups (compact chips row)
    if (!dict_recent_.empty()) {
        make_app_section_hdr(body, "RECENT LOOKUPS", f_xs(), kContentW);
        lv_obj_t* chips = lv_obj_create(body);
        lv_obj_set_size(chips, kContentW, LV_SIZE_CONTENT);
        lv_obj_add_style(chips, &st_flat_, 0);
        lv_obj_clear_flag(chips, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(chips, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(chips, 10, 0);
        lv_obj_set_style_pad_row(chips, 10, 0);

        for (size_t i = 0; i < std::min<size_t>(dict_recent_.size(), 8); ++i) {
            bool act = (dict_recent_[i] == dict_query_);
            lv_obj_t* cb = lv_button_create(chips);
            lv_obj_set_size(cb, LV_SIZE_CONTENT, 42);
            lv_obj_add_style(cb, act ? &st_btn_solid_ : &st_row_, 0);
            lv_obj_set_style_border_width(cb, 2, 0);
            lv_obj_set_style_border_color(cb, ac_ink(), 0);
            lv_obj_set_style_radius(cb, 21, 0);
            lv_obj_set_style_pad_hor(cb, 16, 0);
            lv_obj_set_style_pad_ver(cb, 0, 0);
            lv_obj_center(a_label(cb, dict_recent_[i].c_str(), f_xs(), act ? ac_paper() : ac_ink()));
            lv_obj_set_user_data(cb, reinterpret_cast<void*>(i));
            lv_obj_add_event_cb(cb, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                size_t idx = reinterpret_cast<size_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e))));
                if (idx < a->dict_recent_.size()) {
                    a->open_dictionary_app(a->dict_recent_[idx]);
                }
            }, LV_EVENT_CLICKED, this);
        }
    }
}


}  // namespace avocado

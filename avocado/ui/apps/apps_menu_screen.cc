#include "avocado/ui/apps/apps_internal.h"

namespace avocado {

void AvocadoApp::apps_turn_page(int delta) {
    if (!turn_list_page(apps_page_, apps_total_pages_, delta)) return;
    show_screen(ScreenId::AppsMenu, -1, false);
}

bool AvocadoApp::perform_dict_lookup(const std::string& raw_word) {
    dict_query_ = StarDict::clean_word(raw_word);
    if (dict_query_.empty()) dict_query_ = raw_word;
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
                                           int canvas_w, int canvas_h, int font_size) {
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
    std::vector<WordBox> unused_wb;
    const lv_image_dsc_t* dimg = dict_renderer_.render_page(dpages[0], unused_wb);

    lv_obj_t* img = lv_image_create(parent);
    lv_image_set_src(img, dimg);
}

void AvocadoApp::render_dict_definition_canvas(lv_obj_t* parent, int canvas_w, int canvas_h) {
    std::string raw_def = dict_found_
                              ? dict_result_.definition
                              : (dict_.is_open() ? "Word not found in offline dictionary."
                                                 : "Place a StarDict (.ifo/.idx/.dict) pack into /dict/.");
    if (raw_def.empty()) raw_def = "(No definition text)";
    render_shaped_text_canvas(parent, raw_def, canvas_w, canvas_h, 24);
}

void AvocadoApp::refresh_storage_stats() {
    storage_stats_ = paths_.compute_storage_stats();
    storage_stats_valid_ = true;
}

void AvocadoApp::refresh_highlights_cache() {
    std::unordered_map<std::string, std::pair<std::string, std::string>> fallback;
    for (const auto& kv : library_index_.entries()) {
        fallback[BookProgressStore::hash_book_filename(kv.first)] = {kv.first, kv.second.title};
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
// 1. APPS MENU (Paginated 2x4 Tactile Grid Launcher — 9 Core Apps)
// ============================================================================
void AvocadoApp::render_apps_menu() {
    const auto stats = stats_store_.summarize(hal_.get_time(), cfg_.daily_goal_min);
    cfg_.reading_minutes_today = stats.today_minutes;

    char book_sub[32];
    std::snprintf(book_sub, sizeof(book_sub), "%zu books", library_index_.entries().size());
    char stats_sub[40];
    std::snprintf(stats_sub, sizeof(stats_sub), "%um today · %ud streak",
                  static_cast<unsigned>(stats.today_minutes), static_cast<unsigned>(stats.current_streak));
    char dict_sub[32];
    if (dict_.is_open()) std::snprintf(dict_sub, sizeof(dict_sub), "%uk words",
                                       static_cast<unsigned>(dict_.word_count() / 1000u));
    else std::snprintf(dict_sub, sizeof(dict_sub), "Offline");
    const bool light = is_power_saver();
    const char* xfer_sub = light ? "USB only · Light" : "Wi-Fi · AP · USB";
    const char* sync_sub = light ? "Off · Light Mode" : (cfg_.kosync_enabled ? "Sync ON" : "Sync OFF");

    vocab_store_.load();
    const auto today_dt = hal_.get_time();
    const int64_t today_ser = ReadingStatsStore::date_to_serial(today_dt.year, today_dt.month, today_dt.day);
    const size_t fc_total = vocab_store_.entries().size();
    const size_t fc_due = vocab_store_.due_count(today_ser);
    char fc_sub[64];
    if (fc_total == 0) std::snprintf(fc_sub, sizeof(fc_sub), "0 words saved");
    else if (fc_due > 0) std::snprintf(fc_sub, sizeof(fc_sub), "%zu due · %zu %s", fc_due, fc_total,
                                       fc_total == 1 ? "card" : "cards");
    else std::snprintf(fc_sub, sizeof(fc_sub), "All caught up");

    struct AppTile { std::string icon; std::string title; std::string sub; int id; bool muted; std::string plugin_id; };
    std::vector<AppTile> apps = {
        {icons::ICON_LIBRARY, "Book Library", book_sub, 0, false, ""},
        {icons::ICON_FLAME, "Reading Stats", stats_sub, 8, false, ""},
        {icons::ICON_BOOK_A, "Dictionary", dict_sub, 1, false, ""},
        {icons::ICON_HEADPHONES, "Music & Audio", "MP3 & Books", 2, false, ""},
        {icons::ICON_HIGHLIGHTER, "Highlights", "Quotes & Vocab", 3, false, ""},
        {icons::ICON_SHARE, "File Transfer", xfer_sub, 4, false, ""},
        {icons::ICON_REFRESH, "Reading Sync", sync_sub, 5, light, ""},
        {icons::ICON_AUDIO_LINES, "Voice Recorder", "16 kHz WAV", 6, false, ""},
        {icons::ICON_ZAP, "Flashcards", fc_sub, 9, false, ""},
        {icons::ICON_DOWNLOAD, "Get Plugins", "Install from GitHub", 11, false, ""},
        {icons::ICON_SETTINGS, "Settings", "Device & Radios", 7, false, ""},
    };
    installed_plugins_ = PluginManager::list_installed(paths_.apps_dir());
    for (const auto& p : installed_plugins_) {
        apps.push_back({icons::ICON_GRID, p.name, "SD Plugin · v" + p.version, 10, false, p.id});
    }
    const int kTotalApps = static_cast<int>(apps.size());
    constexpr int kPerPage = 8;
    apps_total_pages_ = std::max(1, (kTotalApps + kPerPage - 1) / kPerPage);
    apps_page_ = std::clamp(apps_page_, 0, apps_total_pages_ - 1);

    char ameta[32];
    std::snprintf(ameta, sizeof(ameta), "%d apps", kTotalApps);
    build_title_bar(root_, "Apps", ameta);

    lv_obj_t* grid = lv_obj_create(root_);
    lv_obj_set_size(grid, kContentW, kDisplayHeight - kBodyTop - 92);
    lv_obj_align(grid, LV_ALIGN_TOP_MID, 0, kBodyTop + 6);
    lv_obj_add_style(grid, &st_flat_, 0);
    lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, 16, 0);
    lv_obj_set_style_pad_row(grid, 16, 0);

    const int tile_w = (kContentW - 16) / 2;  // 306 px
    const int tile_h = 216;
    const int start = apps_page_ * kPerPage;
    const int end = std::min(kTotalApps, start + kPerPage);

    for (int i = start; i < end; ++i) {
        const auto& app = apps[i];
        lv_obj_t* card = lv_button_create(grid);
        lv_obj_set_size(card, tile_w, tile_h);
        lv_obj_add_style(card, &st_card_, 0);
        if (app.muted) {
            lv_obj_set_style_bg_color(card, lv_color_hex(0xE8E8E8), 0);
            lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(card, 1, 0);
            lv_obj_set_style_border_color(card, lv_color_hex(0xB8B8B8), 0);
            lv_obj_clear_flag(card, LV_OBJ_FLAG_CLICKABLE);
        }
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(card, 18, 0);

        lv_color_t fg = app.muted ? lv_color_hex(0x888888) : ac_ink();
        lv_color_t sfg = app.muted ? lv_color_hex(0x969696) : ac_muted();
        lv_obj_t* badge = lv_obj_create(card);
        lv_obj_set_size(badge, 58, 58);
        lv_obj_align(badge, LV_ALIGN_TOP_LEFT, 0, 0);
        lv_obj_add_style(badge, &st_row_, 0);
        lv_obj_set_style_bg_color(badge, app.muted ? lv_color_hex(0xEEEEEE) : lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_border_color(badge, app.muted ? lv_color_hex(0xB8B8B8) : ac_ink(), 0);
        lv_obj_set_style_radius(badge, 12, 0);
        lv_obj_set_style_pad_all(badge, 0, 0);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_CLICKABLE);
        if (font_icon_md_) lv_obj_center(a_icon(badge, app.icon.c_str(), font_icon_md_, fg));

        if (!app.muted && font_icon_sm_) {
            lv_obj_align(a_icon(card, icons::ICON_CHEVRON_RIGHT, font_icon_sm_, ac_muted()),
                         LV_ALIGN_TOP_RIGHT, 0, 16);
        }

        lv_obj_align(a_label(card, app.title.c_str(), f_md(), fg), LV_ALIGN_BOTTOM_LEFT, 0, -28);
        lv_obj_t* sub_l = a_label(card, app.sub.c_str(), f_xs(), sfg);
        lv_label_set_long_mode(sub_l, LV_LABEL_LONG_DOT);
        lv_obj_set_size(sub_l, tile_w - 40, 22);
        lv_obj_align(sub_l, LV_ALIGN_BOTTOM_LEFT, 0, 0);

        if (!app.muted) {
            const int tile_tag = (app.id == 10) ? (1000 + i) : app.id;
            lv_obj_set_user_data(card, reinterpret_cast<void*>(static_cast<uintptr_t>(tile_tag)));
            lv_obj_add_event_cb(card, [](lv_event_t* e) {
                auto* a = static_cast<AvocadoApp*>(lv_event_get_user_data(e));
                int aid = static_cast<int>(reinterpret_cast<uintptr_t>(
                    lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                if (aid >= 1000) {
                    const size_t pi = static_cast<size_t>(aid - 1000);
                    // Re-resolve installed index from apps tail
                    const size_t base_count = 11;
                    if (pi >= base_count && (pi - base_count) < a->installed_plugins_.size()) {
                        a->open_plugin_app(a->installed_plugins_[pi - base_count].id);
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
                    case 11: a->open_plugin_store(); break;
                    default: break;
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
    lv_obj_set_style_border_color(pfoot, ac_rule(), 0);
    lv_obj_set_style_pad_hor(pfoot, 28, 0);

    auto mk_ap = [&](const char* txt, const char* ic, bool left, bool en, lv_align_t al, int delta) {
        lv_obj_t* b = lv_button_create(pfoot);
        lv_obj_set_size(b, 152, 50);
        lv_obj_align(b, al, 0, 0);
        lv_obj_add_style(b, en ? &st_btn_ : &st_row_, 0);
        if (!en) {
            lv_obj_set_style_bg_color(b, lv_color_hex(0xEBEBEB), 0);
            lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(b, 1, 0);
            lv_obj_set_style_border_color(b, lv_color_hex(0xC2C2C2), 0);
        } else {
            lv_obj_set_style_border_color(b, ac_ink(), 0);
        }
        lv_obj_set_style_radius(b, 25, 0);
        lv_obj_set_style_pad_hor(b, 14, 0);
        lv_obj_set_style_pad_ver(b, 0, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(b, 8, 0);
        lv_color_t fg = en ? ac_ink() : lv_color_hex(0x969696);
        if (left && font_icon_sm_) a_icon(b, ic, font_icon_sm_, fg);
        a_label(b, txt, f_sm(), fg);
        if (!left && font_icon_sm_) a_icon(b, ic, font_icon_sm_, fg);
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
    mk_ap("Prev", icons::ICON_CHEVRON_LEFT, true, apps_page_ > 0, LV_ALIGN_LEFT_MID, -1);
    char pbuf[32];
    std::snprintf(pbuf, sizeof(pbuf), "Page %d / %d", apps_page_ + 1, apps_total_pages_);
    lv_obj_align(a_label(pfoot, pbuf, f_md(), ac_ink()), LV_ALIGN_CENTER, 0, 0);
    mk_ap("Next", icons::ICON_CHEVRON_RIGHT, false, apps_page_ + 1 < apps_total_pages_, LV_ALIGN_RIGHT_MID, +1);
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
        lv_obj_set_size(canvas_wrap, kContentW - 44, 516);
        lv_obj_align(canvas_wrap, LV_ALIGN_TOP_MID, 0, 82);
        lv_obj_add_style(canvas_wrap, &st_flat_, 0);
        lv_obj_clear_flag(canvas_wrap, LV_OBJ_FLAG_SCROLLABLE);
        render_dict_definition_canvas(canvas_wrap, kContentW - 44, 512);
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

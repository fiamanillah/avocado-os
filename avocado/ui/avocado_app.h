#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "lvgl.h"
#include "avocado/core/key_bindings.h"
#include "avocado/core/reading_stats.h"
#include "avocado/core/avocado_config.h"
#include "avocado/core/avocado_diag.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/engine/audio/audiobook_player.h"
#include "avocado/engine/audio/voice_recorder.h"
#include "avocado/engine/plugins/plugin_manager.h"
#include "avocado/engine/epub/book_progress.h"
#include "avocado/engine/epub/cover_cache.h"
#include "avocado/engine/epub/epub_book.h"
#include "avocado/engine/epub/library_model.h"
#include "avocado/engine/epub/page_renderer.h"
#include "avocado/engine/epub/reader_settings.h"
#include "avocado/engine/kosync/kosync.h"
#include "avocado/engine/stardict/stardict.h"
#include "avocado/engine/transfer/gdrive_client.h"
#include "avocado/engine/transfer/web_drop_server.h"
#include "avocado/hal/avocado_hal.h"
#include "avocado/ui/avocado_app_types.h"
#include "avocado/ui/shaping_label.h"
#include "avocado/ui/avocado_keyboard.h"

namespace avocado {

struct DateTimeUiRefs;

class AvocadoApp {
public:
    explicit AvocadoApp(Hal& hal);
    ~AvocadoApp();

    void init();
    void tick(uint32_t now_ms);
    uint32_t suggested_idle_ms() const;
    void on_key(HardwareKey key, KeyPressType type);
    void go_back();
    void toggle_quickbar();
    void on_top_swipe_down();
    void handle_vertical_swipe(bool swipe_up);
    bool quickbar_open() const { return quickbar_backdrop_ != nullptr; }
    bool key_has_long_binding(int physical_idx) const {
        if (physical_idx < 0 || physical_idx >= static_cast<int>(KeyBindings::kPhysicalCount)) return false;
        return (key_long_mask_.load(std::memory_order_acquire) & (1u << physical_idx)) != 0;
    }
    bool key_has_double_binding(int physical_idx) const {
        if (physical_idx < 0 || physical_idx >= static_cast<int>(KeyBindings::kPhysicalCount)) return false;
        return (key_double_mask_.load(std::memory_order_acquire) & (1u << physical_idx)) != 0;
    }
    bool bezel_has_peek_binding(int idx) const {
        return (idx == 0 || idx == 2) && cfg_.page_peek_enabled && screen_ == ScreenId::Reader;
    }
    void flush_pending_haptic();

    // Programmatic helpers for tests / external triggers
    bool open_book_path(const std::string& path, bool precache_next = true);
    void request_open_book(const std::string& path, const std::string& title_hint = "",
                           const std::string& author_hint = "");
    void request_open_library();
    void show_loading_screen(const char* icon_glyph, const std::string& title,
                             const std::string& subtitle, std::function<void()> task);
    int reader_view_w() const;
    int reader_view_h() const;
    void apply_reader_orientation(int orient, bool persist = true);
    bool move_book_file(const std::string& src_path, const std::string& dst_dir, std::string* out_new_path = nullptr);
    void jump_to_chapter(int chapter_idx, int page_idx = 0, bool apply_chapter_frac = false);
    bool open_book_at_clipping(const std::string& path, int clip_ch, int clip_pg,
                               const std::string& clip_text = "", int sp = -1, int spw = -1);
    void jump_to_clipping_in_reader(int clip_ch, int clip_pg,
                                    const std::string& clip_text = "", int sp = -1, int spw = -1);
    void resume_reading_from_clipping();
    bool clipping_peek_active() const { return clipping_peek_active_; }
    bool open_audiobook_path(const std::string& path, const std::string& start_track_path = "");
    void open_audiobooks_view(bool grid, AudioLibraryTab tab = AudioLibraryTab::All);
    void set_audio_chapters_open(bool open);
    bool audio_chapters_open() const { return audio_chapters_open_; }
    void toggle_audio_playback();
    void stop_background_audio();
    bool audio_playing() const { return audio_player_.state().playing; }
    void set_audio_volume(uint8_t pct);
    void open_audio_search();
    void set_audio_search(const std::string& q);
    void open_settings() { show_screen(ScreenId::Settings); }
    bool show_dictionary_lookup(const std::string& raw_word);
    void open_transfer_mode(int mode);  // 0=Hub, 1=Hotspot, 2=LAN, 3=Drive, 4=USB
    void open_gdrive_preview(const std::vector<GDriveFolderEntry>& stack,
                             const std::vector<GDriveFile>& sample_files,
                             bool hide_downloaded = false,
                             const std::string& downloading_id = "",
                             const std::string& status_msg = "",
                             uint8_t download_pct = 0);
    void set_library_view(bool grid, LibraryTab tab = LibraryTab::Books,
                          LibraryStatusFilter status = LibraryStatusFilter::All,
                          LibraryFormatFilter format = LibraryFormatFilter::Any,
                          LibrarySort sort = LibrarySort::Recent, bool asc = true);
    void open_library_sheet();
    void close_library_sheet(bool full_refresh = true);
    bool library_sheet_open() const { return library_sheet_backdrop_ != nullptr; }
    void open_library_search();
    void set_library_search(const std::string& q);
    bool open_book_detail(const std::string& path);
    const std::string& detail_book_path() const { return detail_book_path_; }
    void open_keyboard(const KeyboardConfig& cfg);
    void close_keyboard() { keyboard_.close(); }
    bool keyboard_open() const { return keyboard_.is_open(); }
    void on_text_input(const std::string& utf8) { keyboard_.handle_text_input(utf8); }
    void on_keyboard_backspace() { keyboard_.handle_backspace(); }
    void on_keyboard_enter() { keyboard_.handle_enter(); }
    void on_keyboard_escape() { keyboard_.handle_escape(); }
    void open_settings_category(int cat) { show_screen(ScreenId::SettingsDetail, cat); }
    void open_apps_menu(int page = 0);
    void close_apps_menu(bool full_refresh = true);
    bool apps_drawer_open() const { return apps_drawer_backdrop_ != nullptr; }
    void apps_turn_page(int delta);
    void toggle_drawer_item_hidden(const std::string& key);
    void move_drawer_item_to(const std::string& src_key, const std::string& dst_key);
    void toggle_drawer_edit_mode();
    void reset_drawer_customization();
    void ensure_installed_plugins(bool force_reload = false);
    void invalidate_plugins_cache() { plugins_cache_valid_ = false; }
    std::vector<std::string> drawer_visible_keys() const;
    friend struct DateTimeUiRefs;
    void home_cycle_recent(int delta);
    int home_recent_index() const { return home_recent_idx_; }
    void open_stats_app(int tab = 0) {
        stats_tab_ = (tab == 1) ? 1 : 0;
        show_screen(ScreenId::Stats);
    }
    void open_plugin_app(std::string id) {
        ensure_installed_plugins(false);
        active_plugin_id_ = std::move(id);
        show_screen(ScreenId::Calculator);
    }
    void open_plugin_store() {
        ensure_installed_plugins(true);
        active_plugin_id_.clear();
        show_screen(ScreenId::Calculator);
    }
    bool uninstall_plugin(const std::string& id, std::string* removed_name = nullptr);
    void plugin_store_action(int act, size_t idx);
    void set_power_mode(CpuPowerMode mode);
    bool is_power_saver() const { return cfg_.cpu_mode == CpuPowerMode::PowerSaving; }
    void notify_user_activity(uint32_t now_ms);
    void log_event(const char* tag, const std::string& msg);
    DiagLogger& diag() { return diag_; }
    ReadingStatsStore& stats_store() { return stats_store_; }
    VocabularyStore& vocab_store() { return vocab_store_; }
    void open_dictionary_app(const std::string& word = "");
    void open_highlights_app(int tab = 0) {
        highlights_tab_ = (tab == 1) ? 1 : 0;
        highlights_page_ = 0;
        refresh_highlights_cache();
        show_screen(ScreenId::HighlightsApp);
    }
    void open_flashcards_app(bool practice_all = false);
    void flashcard_flip();
    void flashcard_rate(uint8_t quality);
    bool handle_reader_link_tap(int rx, int ry);
    void jump_to_anchor(int chapter_idx, int para_idx, bool push_back = true);
    void reader_link_go_back();
    bool open_footnote_sheet(const std::string& title, const std::string& body,
                             int target_ch = -1, int target_para = -1);
    void open_reading_sync() { show_screen(ScreenId::ReadingSync); }
    void open_recorder_app() {
        recorder_page_ = 0;
        refresh_recordings_list();
        show_screen(ScreenId::Recorder);
    }
    void open_bluetooth_tab(int tab = 0) {
        bt_tab_ = (tab == 1) ? 1 : 0;
        bt_page_ = 0;
        show_screen(ScreenId::SettingsDetail, 4);
    }
    void open_keys_haptics(int edit_key = -1, int press_tab = 0) {
        key_edit_idx_ = edit_key;
        key_edit_press_ = press_tab;
        show_screen(ScreenId::SettingsDetail, 2);
    }
    void open_owner_settings() { show_screen(ScreenId::SettingsDetail, 5); }
    void open_storage_settings() {
        storage_stats_valid_ = false;
        show_screen(ScreenId::SettingsDetail, 10);
    }
    bool enable_usb_msc(bool on);
    void eject_usb_msc_async(ScreenId return_screen, int return_detail = -1);
    bool recorder_start_demo();
    std::string recorder_stop_demo();
    void open_display_tab(int tab) {
        display_tab_ = (tab == 1) ? 1 : 0;
        show_screen(ScreenId::SettingsDetail, 0);
    }
    void open_lockscreen_settings() {
        queue_active_lockscreen_precache();
        show_screen(ScreenId::LockScreenSettings);
    }
    void open_wallpaper_picker() {
        wallpaper_page_ = 0;
        show_screen(ScreenId::WallpaperPicker);
    }
    void open_fonts_tab(int tab) {
        fonts_tab_ = (tab == 1) ? 1 : 0;
        fonts_page_ = 0;
        show_screen(ScreenId::SettingsDetail, 1);
    }
    void select_wallpaper(const std::string& name, uint8_t sleep_style = 1) {
        cfg_.selected_wallpaper = name;
        cfg_.sleep_style = sleep_style;
        sync_companion_cfg_snapshot();
    }
    void set_ui_font(const std::string& font_name) {
        cfg_.ui_font = font_name;
        sync_companion_cfg_snapshot();
        reload_ui_fonts();
    }
    bool ui_aa_enabled() const { return cfg_.aa_scope == 0 || cfg_.aa_scope == 1; }
    bool reader_aa_enabled() const { return (cfg_.aa_scope == 0 || cfg_.aa_scope == 2) && cfg_.anti_aliasing; }
    void set_aa_scope(uint8_t scope);
    void set_reader_aa(bool on);
    void set_haptics_config(bool button_on, bool touch_on, uint8_t strength) {
        cfg_.button_haptics_enabled = button_on;
        cfg_.touch_haptics_enabled = touch_on;
        cfg_.haptics_enabled = (button_on || touch_on);
        cfg_.haptic_strength = strength;
    }
    void trigger_haptic_for_test(uint8_t ev, uint8_t src) {
        haptic(static_cast<HapticEvent>(ev), static_cast<HapticSource>(src));
    }
    void sync_glyph_aa_mode();
    bool turn_list_page(int& page, int total_pages, int delta);
    void sync_companion_cfg_snapshot();
    bool companion_api_request(const std::string& method, const std::string& target,
                               const std::string& body, int& out_code,
                               std::string& out_ctype, std::string& out_body) {
        return handle_companion_api(method, target, body, out_code, out_ctype, out_body);
    }
    void open_reader_controls() { open_reader_modal(ReaderModal::Controls); }
    void open_reader_display(int tab);
    void open_reader_status_lines() { open_reader_modal(ReaderModal::StatusLines); }
    void open_reader_toc() {
        reader_toc_page_ = -1;
        reader_toc_filter_.clear();
        open_reader_modal(ReaderModal::Toc);
    }
    void open_reader_marks(int tab = 0) {
        reader_marks_tab_ = tab;
        open_reader_modal(ReaderModal::Marks);
    }
    void select_reader_word_at(int word_idx, bool extend = false);
    void clear_reader_selection();
    bool reader_selection_active() const { return sel_start_idx_ >= 0 && sel_end_idx_ >= 0; }
    std::string selected_reader_text() const;
    int reader_word_count() const { return static_cast<int>(cur_word_boxes_.size()); }
    void library_turn_page(int delta);
    int library_page() const { return library_query_.page; }
    int library_total_pages() const { return library_total_pages_; }
    size_t library_page_item_count() const { return library_page_items_.size(); }
    void open_library_subdir(const std::string& subdir) {
        library_query_.tab = LibraryTab::Folders;
        library_query_.active_category.clear();
        library_query_.active_subdir = subdir;
        library_query_.page = 0;
        show_screen(ScreenId::Library);
    }
    size_t pending_cover_count() const { return pending_covers_.size(); }
    void enqueue_book_precache(const std::string& book_path);

    ScreenId current_screen() const { return screen_; }
    int settings_detail() const { return settings_detail_; }
    int transfer_mode_for_test() const { return transfer_mode_; }
    const std::string& wifi_last_failed_saved_ssid_for_test() const { return wifi_last_failed_saved_ssid_; }
    void open_wifi_settings_from_transfer();
    bool is_wifi_saved(const std::string& ssid) const;
    void start_wifi_connect_async(const std::string& ssid, const std::string& pass, bool save_creds,
                                  bool from_saved = false);
    const std::string& transfer_error() const { return transfer_status_; }
    size_t highlights_count() const { return all_highlights_.size(); }
    const DeviceConfig& config() const { return cfg_; }
    int reader_page_for_test() const { return cur_page_; }
    const BookProgress& book_progress_for_test() const { return book_prog_; }
    void set_reading_font_size_for_test(uint8_t sz) { cfg_.reading_font_size = sz; }
    void reader_highlight_selection_for_test() { reader_highlight_selection(); }
    void reader_repaginate_for_test(bool force = true) { reader_repaginate_keep_pos(force); }
    bool renderer_has_fonts_for_test() const { return renderer_.has_fonts(); }
    std::vector<std::pair<int, int>> reader_page_highlight_ranges_for_test() const {
        std::vector<std::pair<int, int>> ranges;
        std::unordered_set<int> lines;
        const RenderedPage* pg = (cur_page_ >= 0 && cur_page_ < static_cast<int>(cur_pages_.size()))
                                     ? &cur_pages_[static_cast<size_t>(cur_page_)]
                                     : nullptr;
        collect_page_highlights(cur_chapter_, cur_page_, pg, &cur_paragraphs_, ranges, lines);
        return ranges;
    }

private:
    void init_styles();
    void load_fonts();
    void reload_icon_fonts();
    void free_icon_fonts();
    void free_ui_fonts();
    void reload_ui_fonts();
    void invalidate_font_path_cache() {
        resolved_icon_font_.clear();
        resolved_ui_primary_cfg_.clear();
        resolved_ui_primary_path_.clear();
        resolved_ui_bold_path_.clear();
        script_fonts_probed_ = false;
    }
    void detach_all_ui_for_font_swap();
    void refresh_library_cache(bool sync_index = true);
    bool refresh_library_cache_unlocked(bool sync_index = true);
    void release_all_sd_handles(bool suspend_book_only = false);
    const std::vector<MediaEntry>& get_font_entries();
    void invalidate_font_cache() { font_entries_valid_ = false; }
    void sync_datetime_ui_if_open();
    bool refresh_home_prayer_cache(bool check_disk = false);
    void update_home_prayer_banner();
    bool use_per_book_fmt() const { return book_.is_open() && book_prog_.fmt.enabled; }
    uint8_t active_reading_font_size() const {
        return use_per_book_fmt() ? book_prog_.fmt.font_size : cfg_.reading_font_size;
    }
    uint8_t active_letter_spacing_px() const {
        return use_per_book_fmt() ? book_prog_.fmt.letter_spacing_px : cfg_.letter_spacing_px;
    }
    uint8_t active_word_spacing() const {
        return use_per_book_fmt() ? book_prog_.fmt.word_spacing : cfg_.word_spacing;
    }
    bool active_first_line_indent() const {
        return use_per_book_fmt() ? book_prog_.fmt.first_line_indent : cfg_.first_line_indent;
    }
    bool active_paragraph_spacing() const {
        return use_per_book_fmt() ? book_prog_.fmt.paragraph_spacing : cfg_.paragraph_spacing;
    }
    uint8_t active_para_spacing_px() const {
        return use_per_book_fmt() ? book_prog_.fmt.para_spacing_px : cfg_.para_spacing_px;
    }
    void configure_page_renderer();
    void init_global_chrome();
    void refresh_status_bar();

    void build_title_bar(lv_obj_t* parent, const char* title, const char* right_meta = nullptr,
                         const char* right_btn_icon = nullptr, lv_event_cb_t right_cb = nullptr,
                         const char* subtitle = nullptr, const char* right_big_num = nullptr);
    void build_home_dock(lv_obj_t* parent);
    lv_obj_t* build_box_stepper(lv_obj_t* parent, const char* icon, int filled_boxes,
                                const std::string& val_txt, uintptr_t kind_tag,
                                lv_event_cb_t cb, int row_w = 644,
                                lv_obj_t** out_boxes = nullptr, lv_obj_t** out_val_lbl = nullptr);
    void update_quickbar_stepper_in_place(uint8_t k, int filled_boxes, const std::string& val_txt);

    void show_screen(ScreenId id, int detail_index = -1, bool record_history = true, int nav_dir = 0);
    void audio_turn_page(int delta);
    void update_audio_live_labels();
    void render_boot();
    void render_home();
    void render_apps_menu();
    void render_library();
    void render_book_detail();
    void render_book_loading();
    void book_detail_open_rename();
    void book_detail_toggle_finished();
    void book_detail_reset_progress();
    void book_detail_delete();
    void select_next_active_book(const std::string& exclude_path = "");
    void close_book_if_matches(const std::string& path);
    void sync_active_book_snapshot();
    void recorder_open_rename(size_t idx);
    void render_reader();
    void render_dictionary_app();
    void render_highlights_app();
    void render_flashcards_app();
    void render_audiobooks();
    std::vector<AudioBrowseItem> build_audiobooks_browse_items();
    void render_audiobook_player();
    void render_transfer();
    void render_gdrive_transfer();
    void render_reading_sync();
    void render_recorder_app();
    void render_stats_app();
    void render_plugin_host();
    void render_active_plugin();
    void render_plugin_store();
    void render_loading_screen();
    void render_settings();
    void render_settings_detail(int category);
    void render_display_settings();
    void render_lockscreen_settings();
    void render_wallpaper_picker();
    void render_fonts_settings();
    void render_keys_haptics_settings();
    void render_wifi_settings();
    void render_bluetooth_settings();
    void render_owner_settings();
    void render_storage_usb_settings();
    void render_datetime_settings();
    void render_power_settings();
    void render_about_settings();
    void render_sleep();
    void open_quickbar();
    void close_quickbar(bool full_refresh = true);

    void refresh_storage_stats();
    void refresh_highlights_cache();
    void refresh_recordings_list();
    bool ensure_dict_open();
    bool perform_dict_lookup(const std::string& raw_word);
    void render_shaped_text_canvas(lv_obj_t* parent, const std::string& raw_text,
                                   int canvas_w, int canvas_h, int font_size = 24,
                                   int page_idx = 0, int* out_total_pages = nullptr);
    void render_dict_definition_canvas(lv_obj_t* parent, int canvas_w, int canvas_h,
                                       int page_idx = 0, int* out_total_pages = nullptr);

    void open_reader_modal(ReaderModal modal);
    lv_obj_t* build_reader_sub_header(const char* heading, const char* right_ic = nullptr,
                                      lv_event_cb_t right_cb = nullptr);
    void build_reader_modal_hub(ReaderModal modal, int vw, int vh);
    void build_reader_modal_sheets(ReaderModal modal, int vw, int vh);
    void close_reader_modal(bool full_refresh = true);
    void reset_reader_zone_widgets();
    void refresh_status_lines_modal_in_place();
    void refresh_quickbar_in_place();
    void reset_quickbar_widgets();
    void refresh_home_hero_in_place();
    void reset_home_hero_widgets();
    lv_obj_t* render_reader_status_line(lv_obj_t* parent, const std::array<StatusSlot, 3>& zones,
                                        bool is_top, int bar_h, bool interactive = true,
                                        ReaderStatusZoneWidgets* out_zones = nullptr);
    void refresh_reader_status_line(const std::array<StatusSlot, 3>& zones,
                                    ReaderStatusZoneWidgets* zw, bool interactive);
    bool update_reader_in_place(bool allow_modal = false);
    bool reader_selection_is_highlighted() const;
    bool resolve_highlight_para_span(const Highlight& h, const std::vector<Paragraph>& paras,
                                     int& out_sp, int& out_spw, int& out_ep, int& out_epw) const;
    void collect_page_highlights(int ch, int pg, const RenderedPage* page,
                                 const std::vector<Paragraph>* ch_paras,
                                 std::vector<std::pair<int, int>>& word_ranges,
                                 std::unordered_set<int>& line_indices) const;
    bool page_has_highlights(int ch, int pg, const RenderedPage* page = nullptr,
                             const std::vector<Paragraph>* ch_paras = nullptr) const;
    bool switch_to_chapter_buffer(int target_ch, int want_pg, bool save_leaving);
    bool load_chapter_or_retry(int ch, std::vector<Paragraph>& out);
    void invalidate_page_cache_chapter(int ch);
    void paginate_until_para(int target_para, int target_pw = -1);
    void reader_refresh_page_only();
    void reader_repaginate_keep_pos(bool force_rebuild = false);
    void update_reader_hub_stepper_in_place(uint8_t k, const std::string& val_txt);
    void update_reader_hub_chapter_in_place();
    void update_reader_hub_dark_btn_in_place();
    void reader_start_page_peek(bool is_prev);
    void reader_end_page_peek();
    void persist_pagination_cache();
    uint64_t current_layout_sig() const;
    void load_battery_health_state();
    void log_battery_health_event(const BatteryState& b, const char* event_name);
    void run_scheduled_rtc_sync();
    void trigger_screenshot();
    void adjust_frontlight(uint8_t channel, uint8_t code);
    void update_reader_bars_in_place();
    void schedule_reader_repaginate(uint32_t delay_ms = 220);
    void handle_reader_disp_step(size_t idx, bool is_inc);
    void schedule_reader_page_refresh(uint32_t delay_ms = 120);
    void flush_pending_reader_repaginate();
    void populate_reader_display_body();
    void start_wifi_scan_async(bool enable_first = false);
    void start_bt_mode_async(BtAudioMode mode, bool auto_scan_if_empty = false,
                             const std::string& connect_addr = "");
    void start_bt_scan_async();
    void start_bt_connect_async(const BtDevice& dev);
    void start_ble_toggle_async(bool enable);
    void start_ble_scan_async();
    void start_ble_connect_async(const BtDevice& dev);
    void start_ntp_sync_async();
    void start_storage_stats_async();
    void start_library_probe_async(bool refresh_dir_scan, bool open_library_on_done);
    void start_plugin_catalog_fetch_async();
    void start_plugin_install_async(const RemotePluginEntry& plugin);
    void process_async_radio_jobs_tick(uint32_t now_ms);
    bool start_web_drop_server();
    void process_transfer_start_tick(uint32_t now_ms);
    void start_kosync_pull_async(const std::string& path);
    void process_kosync_pull_tick();
    void process_kosync_push_tick();
    void show_kosync_resume_dialog(const KoSyncProgress& remote);
    void close_kosync_resume_dialog();
    void apply_kosync_remote_progress(const KoSyncProgress& remote);
    void queue_active_lockscreen_precache();
    const std::vector<MediaEntry>& get_wallpapers();
    void reader_highlight_selection();
    void render_selection_action_panel(int top_h, int foot_h, int canvas_h);
    void reader_run_kosync();
    void reader_open_search_keyboard();
    std::string reader_current_chapter_title() const;
    int reader_top_bar_h() const;
    int reader_footer_bar_h() const;
    void paginate_current_chapter(bool goto_last_page = false);
    void reader_turn_page(int delta);
    void update_current_progress_in_memory();
    void save_current_progress();
    void mark_progress_dirty();
    void mark_config_dirty();
    void flush_pending_saves(bool force = false);
    void toggle_current_bookmark();
    bool is_current_page_bookmarked() const;
    std::string format_clock() const;

    void process_lazy_covers_tick();
    void process_incoming_transfers_tick();
    void start_cover_worker();
    void stop_cover_worker();
    void notify_cover_worker();
    void enqueue_precache_targets(const std::string& path);
    void queue_uncached_media_precache();
    void queue_next_page_covers(const std::vector<std::string>& next_page_covers);
    bool library_query_matches_cache(const LibraryQuery& q) const;
    void invalidate_library_sorted_cache();
    void render_library_cards_content(lv_obj_t* container, bool grid_view);
    void update_library_footer_ui(const LibraryPageResult& page_res);
    bool refresh_library_page_in_place();
    void render_apps_drawer_body();
    void refresh_drawer_header(int visible_count = -1);

    static const lv_font_t* fallback_xs() {
#if LV_FONT_MONTSERRAT_16
        return &lv_font_montserrat_16;
#else
        return lv_font_get_default();
#endif
    }
    static const lv_font_t* fallback_sm() {
#if LV_FONT_MONTSERRAT_20
        return &lv_font_montserrat_20;
#else
        return lv_font_get_default();
#endif
    }
    static const lv_font_t* fallback_md() {
#if LV_FONT_MONTSERRAT_24
        return &lv_font_montserrat_24;
#elif LV_FONT_MONTSERRAT_28
        return &lv_font_montserrat_28;
#else
        return lv_font_get_default();
#endif
    }
    static const lv_font_t* fallback_lg() {
#if LV_FONT_MONTSERRAT_28
        return &lv_font_montserrat_28;
#else
        return lv_font_get_default();
#endif
    }
    static const lv_font_t* fallback_title() {
#if LV_FONT_MONTSERRAT_36
        return &lv_font_montserrat_36;
#elif LV_FONT_MONTSERRAT_28
        return &lv_font_montserrat_28;
#else
        return lv_font_get_default();
#endif
    }
    static const lv_font_t* fallback_big() {
#if LV_FONT_MONTSERRAT_48
        return &lv_font_montserrat_48;
#elif LV_FONT_MONTSERRAT_28
        return &lv_font_montserrat_28;
#else
        return lv_font_get_default();
#endif
    }

    const lv_font_t* f_xs() const { return font_ui_xs_ ? font_ui_xs_ : fallback_xs(); }
    const lv_font_t* f_sm() const { return font_ui_sm_ ? font_ui_sm_ : fallback_sm(); }
    const lv_font_t* f_md() const { return font_ui_md_ ? font_ui_md_ : fallback_md(); }
    const lv_font_t* f_lg() const { return font_ui_lg_ ? font_ui_lg_ : fallback_lg(); }
    const lv_font_t* f_title() const { return font_serif_title_ ? font_serif_title_ : fallback_title(); }
    const lv_font_t* f_count_big() const { return font_count_big_ ? font_count_big_ : fallback_big(); }

    enum class HapticEvent : uint8_t { Tap = 0, PageTurn, LongPress, Confirm };
    enum class HapticSource : uint8_t { Button = 0, Touch, Any };
    void haptic(HapticEvent ev, HapticSource src = HapticSource::Button);
    void sync_key_binding_masks();
    void sync_accel_power();
    uint64_t rtc_epoch_sec() const;
    std::string resolve_font_file(const std::string& filename) const;
    std::vector<std::string> build_script_fallback_fonts(const std::string& exclude_path = "") const;
    lv_obj_t* render_loading_content(lv_obj_t* parent, const char* icon_glyph,
                                     const std::string& title, const std::string& subtitle,
                                     const std::string& status_note = "", int max_w = 628);
    bool ensure_wifi_connected_brief(bool& turned_on_out);
    lv_obj_t* make_ui_text(lv_obj_t* parent, const char* txt, const lv_font_t* font,
                           lv_color_t color, int max_w, int max_lines = 1,
                           lv_text_align_t align = LV_TEXT_ALIGN_LEFT);

    void save_config();
    void save_config_now();
    void update_reader_footer_only();
    void show_volume_toast();
    void clear_page_cache(bool free_mem = false);
    void evict_page_cache_except(int keep_ch_a, int keep_ch_b = -1);
    int find_page_cache_victim(int target_ch, bool protect_next_ch_p0) const;
    int find_page_cache_slot(int chapter, int page) const;
    bool reader_has_pending_cache_work() const;
    bool chapter_page_has_highlight(int ch, int pg) const;
    void begin_power_off();
    void finish_wake_from_sleep(bool restore_frontlight);
    void execute_key_action(KeyAction action);
    void stop_transfer_services();
    void stop_transfer_services_async(ScreenId return_screen = ScreenId::Transfer, int return_detail = -1);
    uint32_t app_now_ms() const;
    void request_wifi_off_async();
    void wait_wifi_off_worker();
    void rebuild_apps_drawer();
    void render_flashcard_content(lv_obj_t* body);
    void apply_incoming_cfg_batch(const std::vector<std::pair<std::string, std::string>>& cfg_batch);
    void refresh_sync_digests_locked();
    void gdrive_enter_folder(const std::string& name, const std::string& id);
    void gdrive_refresh_current();
    void process_gdrive_list_tick();
    void gdrive_download_file(const GDriveFile& gf);
    void gdrive_cancel_download();
    void process_gdrive_download_tick(uint32_t now_ms);
    void gdrive_turn_page(int delta);
    void gdrive_open_add_folder_prompt();
    void update_gdrive_progress_ui(uint8_t pct, uint64_t dl_bytes, uint64_t total_bytes);

    Hal& hal_;
    PathResolver paths_;
    DiagLogger diag_;
    ReadingStatsStore stats_store_;
    BookProgressStore progress_store_;
    CoverCache cover_cache_;
    LibraryIndex library_index_;
    CategoryStore category_store_;
    VocabularyStore vocab_store_;
    KeyBindings keys_;
    StarDict dict_;
    bool dict_attempted_ = false;
    AudiobookPlayer audio_player_;
    VoiceRecorder recorder_;
    WebDropServer web_drop_;
    DeviceConfig cfg_;

    int transfer_mode_ = 0;  // 0=Hub, 1=Hotspot AP, 2=LAN Wi-Fi, 3=Google Drive, 4=USB MSC
    std::string transfer_status_;
    AsyncTransferStartJob transfer_start_job_;
    bool transfer_start_pending_ = false;
    uint32_t transfer_start_requested_ms_ = 0;
    uint32_t last_transfer_ip_poll_ms_ = 0;
    uint32_t last_web_status_ms_ = 0;
    std::vector<GDriveFile> gdrive_files_;
    std::vector<GDriveFile> gdrive_page_files_;
    std::vector<GDriveFolderEntry> gdrive_stack_;
    int gdrive_page_ = 0;
    int gdrive_total_pages_ = 1;
    bool gdrive_hide_downloaded_ = false;
    bool gdrive_refresh_pending_ = false;
    GDriveDownloadJob gdrive_job_;
    GDriveListJob gdrive_list_job_;
    std::string gdrive_downloading_id_;
    uint8_t gdrive_download_pct_ = 0;
    uint64_t gdrive_dl_bytes_ = 0;
    uint64_t gdrive_dl_total_ = 0;
    uint32_t last_gdrive_ui_ms_ = 0;
    lv_obj_t* gdrive_dl_banner_lbl_ = nullptr;
    lv_obj_t* gdrive_dl_banner_bar_ = nullptr;
    lv_obj_t* gdrive_dl_pill_lbl_ = nullptr;
    lv_obj_t* gdrive_dl_sub_lbl_ = nullptr;
    lv_obj_t* gdrive_dl_row_bar_ = nullptr;
    UiShaper ui_shaper_;
    bool is_usb_msc_active() const {
        auto s = hal_.usb_msc_state();
        return s == UsbMscState::ConnectedHost || s == UsbMscState::LocalIdle;
    }

    uint32_t last_bat_poll_ms_ = 0;
    uint32_t last_clock_poll_ms_ = 0;
    uint32_t last_bt_poll_ms_ = 0;
    bool last_bt_connected_cache_ = false;
    uint8_t last_bat_pct_ = 255;
    bool last_bat_charging_ = false;
    uint32_t last_usb_poll_ms_ = 0;
    UsbMscState last_usb_msc_state_ = UsbMscState::Off;
    uint32_t bt_idle_since_ms_ = 0;
    uint32_t wifi_idle_since_ms_ = 0;
    uint32_t last_accel_poll_ms_ = 0;
    std::string kosync_status_;
    bool kosync_verified_ = false;
    KoSyncPullJob kosync_pull_job_;
    KoSyncPushJob kosync_push_job_;
    KoSyncProgress kosync_pending_remote_{};
    lv_obj_t* kosync_dialog_backdrop_ = nullptr;

    AsyncWifiScanJob wifi_scan_job_;
    AsyncWifiConnectJob wifi_connect_job_;
    AsyncBtJob bt_job_;
    AsyncNtpJob ntp_job_;
    AsyncStorageStatsJob storage_stats_job_;
    AsyncLibraryProbeJob library_probe_job_;
    AsyncPluginJob plugin_job_;
    std::string ntp_status_;
    uint32_t last_wifi_poll_ms_ = 0;
    std::string last_polled_wifi_ip_;
    bool last_wifi_connected_ = false;
    bool wifi_connecting_ = false;
    bool transfer_resume_wifi_mode2_ = false;
    std::string pending_open_book_path_;
    std::string pending_open_book_title_;
    std::string pending_open_book_author_;
    bool pending_open_book_active_ = false;
    uint32_t pending_open_book_started_ms_ = 0;
    std::string key_err_msg_;
    std::vector<WifiNetwork> wifi_networks_;
    std::string wifi_status_;
    std::string wifi_last_failed_saved_ssid_;
    int wifi_page_ = 0;
    int wifi_total_pages_ = 1;

    int bt_tab_ = 0;  // 0=Audio Devices, 1=BLE Page Turners
    int bt_page_ = 0;
    int bt_total_pages_ = 1;
    std::vector<BtDevice> bt_audio_devices_;
    std::vector<BtDevice> ble_devices_;
    std::string bt_status_;
    uint32_t last_bt_scan_poll_ms_ = 0;

    int key_edit_idx_ = -1;   // -1=overview, 0..6=editing key
    int key_edit_press_ = 0;  // 0=Short, 1=Long, 2=Double

    StorageStats storage_stats_{};
    bool storage_stats_valid_ = false;
    std::string storage_status_;

    std::vector<std::string> dict_recent_;

    int highlights_tab_ = 0;  // 0=Highlights, 1=Vocab
    int highlights_page_ = 0;
    int highlights_total_pages_ = 1;
    std::vector<GlobalHighlight> all_highlights_;

    // Flashcards SRS session state
    std::vector<size_t> flashcard_queue_;
    bool flashcard_revealed_ = false;
    uint16_t flashcard_reviewed_session_ = 0;
    uint16_t flashcard_total_session_ = 0;
    int flashcard_def_page_ = 0;
    int flashcard_def_total_pages_ = 1;
    int dict_def_page_ = 0;
    int dict_def_total_pages_ = 1;

    // Reader in-page link back stack & clipping-peek resume state
    std::vector<std::pair<int, int>> reader_link_back_stack_;
    bool clipping_peek_active_ = false;
    int clipping_resume_ch_ = 0;
    int clipping_resume_pg_ = 0;
    uint8_t clipping_resume_pct_ = 0;
    std::string footnote_title_;
    std::string footnote_body_;
    int footnote_target_chapter_ = -1;
    int footnote_target_para_ = -1;

    int apps_page_ = 0;
    int apps_total_pages_ = 1;
    int stats_tab_ = 0;       // 0=Overview & Chart, 1=Goals & Sync
    struct HomeRecentItem {
        std::string path;
        std::string title;
        std::string author;
        uint8_t progress = 0;
        uint64_t last_ts = 0;
        bool is_current = false;
    };
    int home_recent_idx_ = 0;
    int home_recent_count_ = 1;
    std::vector<HomeRecentItem> home_recents_;
    uint32_t home_recents_lib_rev_ = 0;
    uint32_t home_recents_sync_rev_ = 0;
    std::string home_recents_cur_path_;
    std::string home_selected_book_path_;
    std::string home_selected_title_;
    std::string home_selected_author_;
    lv_obj_t* home_recent_lbl_ = nullptr;
    lv_obj_t* home_hero_cov_btn_ = nullptr;
    lv_obj_t* home_dots_row_ = nullptr;
    lv_obj_t* home_hero_meta_ = nullptr;
    lv_obj_t* home_hero_prog_lbl_ = nullptr;
    lv_obj_t* home_hero_prog_bar_ = nullptr;
    lv_obj_t* home_hero_cont_lbl_ = nullptr;

    std::atomic<uint32_t> last_tick_ms_{0};
    uint32_t last_activity_ms_ = 0;
    uint32_t sleep_entered_ms_ = 0;
    bool sleep_is_preview_ = false;
    bool sleep_is_poweroff_ = false;
    bool poweroff_pending_ = false;
    uint32_t poweroff_requested_ms_ = 0;
    bool sleep_hw_enter_pending_ = false;
    uint32_t sleep_hw_enter_at_ms_ = 0;
    bool sleep_hw_entered_ = false;
    bool sleep_sd_parked_ = false;
    bool sleep_restore_bt_tx_ = false;
    uint32_t sd_park_retry_ms_ = 0;
    uint32_t sd_park_fail_streak_ = 0;
    std::string sleep_resume_book_path_;
    uint32_t sleep_toggle_guard_ms_ = 0;
    bool fl_idle_dimmed_ = false;
    int8_t pending_haptic_ = -1;
    HapticSource pending_haptic_source_ = HapticSource::Button;
    uint32_t last_touch_tap_haptic_ms_ = 0;
    uint32_t last_web_drop_req_count_ = 0;
    uint32_t reader_active_ms_ = 0;
    uint32_t reader_last_turn_ms_ = 0;

    int recorder_page_ = 0;
    int recorder_total_pages_ = 1;
    std::vector<MediaEntry> recordings_list_;
    std::vector<uint32_t> recordings_dur_sec_;
    std::string recorder_status_;
    std::string rec_confirm_delete_path_;
    lv_obj_t* rec_time_lbl_ = nullptr;
    lv_obj_t* rec_vu_bars_[12]{};
    uint32_t last_rec_ui_ms_ = 0;

    // Book Details screen state (long-press any book in Library)
    std::string detail_book_path_;
    int detail_book_chapters_ = 0;
    int detail_book_total_pages_ = 0;
    bool detail_pages_exact_ = false;
    bool detail_confirm_delete_ = false;
    std::string detail_status_;

    // Generalized Loading screen state
    const char* loading_icon_ = nullptr;
    std::string loading_title_;
    std::string loading_subtitle_;
    std::function<void()> loading_task_;
    uint32_t loading_started_ms_ = 0;

    // Reader-only orientation (0=Portrait, 1=LandscapeLeft, 2=LandscapeRight)
    int reader_orient_ = 0;

    // Cached resolved font paths (avoids repeated SD ifstream probes on Dict/Footnote/Reader open & sleep wake)
    std::string resolved_icon_font_;
    std::string resolved_ui_primary_cfg_;
    std::string resolved_ui_primary_path_;
    std::string resolved_ui_bold_path_;
    bool script_fonts_probed_ = false;
    std::string resolved_bn_font_;
    std::string resolved_serif_bn_font_;
    std::string resolved_ar_font_;
    std::string resolved_unified_font_;
    std::string resolved_noto_sans_font_;
    std::string resolved_noto_serif_font_;

    // Battery Health & cycle counter state (logged to CSV strictly on USB-C plug/unplug/+5% charge)
    bool bat_was_charging_ = false;
    bool bat_health_inited_ = false;
    uint8_t bat_last_logged_pct_ = 0;
    uint32_t bat_sw_cycles_x100_ = 0;
    uint32_t last_orient_poll_ms_ = 0;
    uint32_t last_face_down_poll_ms_ = 0;
    uint32_t face_down_since_ms_ = 0;
    std::string last_scheduled_sync_ymd_;

    // Reader scope, pagination indexing & Page Peek state
    bool reader_scope_per_book_ = false;
    bool page_peek_active_ = false;
    bool page_peek_swapped_prev_ = false;
    int page_peek_slot_idx_ = -1;
    bool pidx_dirty_ = false;
    bool clippings_dirty_ = false;
    uint32_t clippings_dirty_ms_ = 0;
    std::atomic<bool> my_clippings_dirty_{false};
    std::atomic<uint32_t> my_clippings_dirty_ms_{0};
    bool wifi_scan_attempted_ = false;
    std::atomic<bool> incoming_fs_changed_{false};
    std::atomic<bool> incoming_progress_changed_{false};
    std::string ota_github_status_;
    std::string ota_github_tag_;
    std::string ota_github_bin_url_;
    std::atomic<bool> ota_reboot_pending_{false};
    std::atomic<uint32_t> ota_reboot_requested_ms_{0};

    // Cached live reader status bar labels for zero-teardown page turns
    ReaderStatusZoneWidgets reader_top_zones_[3] = {};
    ReaderStatusZoneWidgets reader_foot_zones_[3] = {};
    bool reader_bar_aa_rendered_ = false;

    AvocadoKeyboard keyboard_;

    ScreenId screen_ = ScreenId::Boot;
    ScreenId prev_screen_ = ScreenId::Home;
    std::vector<NavEntry> nav_stack_;
    int settings_detail_ = 0;
    uint32_t boot_started_ms_ = 0;
    int last_clock_min_ = -1;
    int last_clock_hour_ = -1;
    int last_clock_sec_ = 0;
    std::string last_clock_str_;
    std::atomic<uint8_t> key_long_mask_{0};
    std::atomic<uint8_t> key_double_mask_{0};
    bool last_audio_playing_ = false;
    int last_audio_track_idx_ = -1;
    uint32_t last_audio_ui_ms_ = 0;
    int last_audio_ui_sec_ = -1;
    int turns_since_full_refresh_ = 0;

    // Active dictionary popup state
    std::string dict_query_;
    DictEntry dict_result_;
    bool dict_found_ = false;

    // Live audio player UI labels updated without full screen rebuild
    lv_obj_t* audio_time_lbl_ = nullptr;
    lv_obj_t* audio_rem_lbl_ = nullptr;
    lv_obj_t* audio_slider_ = nullptr;

    // Live reader widgets updated in place on page turns (avoids full root_ rebuild)
    lv_obj_t* reader_page_img_ = nullptr;
    lv_obj_t* reader_top_bar_ = nullptr;
    lv_obj_t* reader_foot_bar_ = nullptr;
    lv_obj_t* reader_prog_bar_ = nullptr;
    lv_obj_t* reader_bmk_icon_ = nullptr;
    lv_obj_t* reader_back_pill_ = nullptr;
    lv_obj_t* reader_resume_pill_ = nullptr;
    lv_obj_t* reader_hub_vals_[3] = {};
    lv_obj_t* reader_hub_dec_[3] = {};
    lv_obj_t* reader_hub_inc_[3] = {};
    lv_obj_t* reader_hub_ch_lbl_ = nullptr;
    lv_obj_t* reader_hub_pg_lbl_ = nullptr;
    lv_obj_t* reader_hub_dark_btn_ = nullptr;
    DateTimeUiRefs* datetime_ui_refs_ = nullptr;
    lv_obj_t* reader_display_font_val_ = nullptr;
    lv_obj_t* reader_display_sheet_ = nullptr;
    lv_obj_t* reader_display_body_ = nullptr;
    lv_obj_t* reader_display_tabs_[4] = {};
    lv_obj_t* reader_disp_val_[6] = {};
    lv_obj_t* reader_disp_dec_[6] = {};
    lv_obj_t* reader_disp_inc_[6] = {};
    bool reader_repaginate_pending_ = false;
    bool reader_refresh_only_pending_ = false;
    uint32_t reader_repaginate_at_ms_ = 0;
    bool reader_last_page_had_image_ = false;

    // Audio Library & Chapters pagination state
    AudioLibraryTab audio_tab_ = AudioLibraryTab::All;
    std::string active_audio_dir_;
    std::string audio_search_;
    int audio_page_ = 0;
    int audio_total_pages_ = 1;
    std::vector<AudioBrowseItem> audio_page_items_;
    bool audio_chapters_open_ = false;
    int audio_chapters_page_ = 0;
    int audio_chapters_total_pages_ = 1;

    // Active EPUB / TXT reading state
    BookDocument book_;
    PageRenderer renderer_;
    PageRenderer dict_renderer_;
    BookProgress book_prog_;
    std::vector<Paragraph> cur_paragraphs_;
    std::vector<RenderedPage> cur_pages_;
    std::vector<WordBox> cur_word_boxes_;
    int cur_chapter_ = 0;
    int cur_page_ = 0;
    static constexpr int kPageCacheSlots = 5;
    PrerenderSlot page_cache_[kPageCacheSlots];
    int last_rendered_chapter_ = -1;
    int last_rendered_page_ = -1;
    int preloaded_chapter_idx_ = -1;
    std::vector<Paragraph> preloaded_chapter_paras_;
    bool preloaded_chapter_page0_ready_ = false;
    std::vector<RenderedPage> preloaded_chapter_pages_;
    int prev_chapter_idx_ = -1;
    std::vector<Paragraph> prev_chapter_paras_;
    std::vector<RenderedPage> prev_chapter_pages_;
    bool prev_chapter_complete_ = false;
    std::vector<int> chapter_page_counts_;
    void set_chapter_page_count(int ch, int pages) {
        if (ch < 0 || pages <= 0) return;
        if (static_cast<size_t>(ch) >= chapter_page_counts_.size()) {
            chapter_page_counts_.resize(static_cast<size_t>(ch) + 1, 0);
        }
        chapter_page_counts_[static_cast<size_t>(ch)] = pages;
    }
    int reader_display_tab_ = 0;      // 0=Text, 1=Layout, 2=Page, 3=Page turn
    bool reader_font_picker_open_ = false;
    int reader_toc_page_ = 0;
    int reader_toc_total_pages_ = 1;
    std::string reader_toc_filter_;
    int reader_marks_tab_ = 0;        // 0=Bookmarks, 1=Highlights
    std::string reader_search_query_;
    std::vector<BookSearchHit> reader_search_hits_;
    bool reader_highlight_mode_ = false;
    int sel_start_idx_ = -1;
    int sel_end_idx_ = -1;
    bool reader_auto_turn_active_ = false;
    uint32_t last_auto_turn_ms_ = 0;
    std::string reader_toast_;

    // Display / Lock Screen / Fonts UI pagination state
    int display_tab_ = 0;     // 0=Frontlight & Refresh, 1=Calibration & Image
    int wallpaper_page_ = 0;
    int wallpaper_total_pages_ = 1;
    int fonts_tab_ = 0;       // 0=Book Font, 1=System UI Font
    int fonts_page_ = 0;
    int fonts_total_pages_ = 1;
    std::vector<std::string> fonts_cache_names_;
    bool font_entries_valid_ = false;
    std::vector<MediaEntry> cached_font_entries_;
    bool cover_prune_pending_ = false;
    std::unordered_set<std::string> cover_prune_seeds_;
    PageRenderer font_preview_renderer_;
    std::string font_preview_cache_key_;
    const lv_image_dsc_t* font_preview_dsc_ = nullptr;

    // Paginated Library state & cached query slice + lazy background cover worker
    LibraryQuery library_query_;
    LibraryQuery library_sorted_query_;
    std::vector<LibraryItem> library_sorted_items_;
    bool library_sorted_valid_ = false;
    uint32_t library_data_rev_ = 1;
    std::vector<LibraryItem> library_page_items_;
    int library_total_items_ = 0;
    int library_total_pages_ = 1;
    uint32_t library_render_gen_ = 0;
    lv_obj_t* library_cards_wrap_ = nullptr;
    lv_obj_t* library_page_lbl_ = nullptr;
    lv_obj_t* library_prev_btn_ = nullptr;
    lv_obj_t* library_next_btn_ = nullptr;
    std::deque<PendingCoverSlot> pending_covers_;

    // Background cover decode & .athm/.nocov writer thread (zero UI/EPD stall)
    std::mutex cover_bg_mu_;
    std::condition_variable cover_bg_cv_;
    std::deque<PrecacheJob> cover_priority_jobs_;
    std::deque<PrecacheJob> cover_idle_jobs_;
    bool cover_worker_stop_ = false;
    bool cover_worker_paused_ = false;
    std::atomic<bool> cover_ready_flag_{false};
    std::thread cover_worker_;

    // Background transfer -> cover pre-cache & config queue (thread-safe intake, 1-thumb/tick drain)
    bool handle_companion_api(const std::string& method, const std::string& target,
                              const std::string& body, int& out_code,
                              std::string& out_ctype, std::string& out_body);
    std::mutex companion_mu_;
    std::string active_book_path_snapshot_;
    std::vector<uint32_t> active_book_chapter_sizes_;
    mutable std::mutex cfg_snap_mu_;
    DeviceConfig companion_cfg_snapshot_;
    bool companion_forget_pending_ = false;
    std::mutex incoming_mu_;
    std::vector<std::string> incoming_books_;
    std::vector<std::pair<std::string, std::string>> incoming_cfg_;
    bool incoming_precache_all_ = false;
    bool incoming_dict_reload_ = false;
    bool pending_wifi_off_ = false;
    std::atomic<bool> wifi_off_busy_{false};
    std::atomic<bool> wifi_off_done_{false};
    std::thread wifi_off_worker_;
    lv_obj_t* flashcard_body_ = nullptr;
    std::string web_status_json_;
    std::atomic<uint32_t> sync_rev_{1};
    std::atomic<uint64_t> sync_books_sig_{0};
    std::atomic<uint64_t> sync_state_sig_{0};
    std::atomic<uint64_t> sync_clip_sig_{0};
    std::atomic<uint64_t> sync_stats_sig_{0};
    uint32_t boot_session_id_ = 1;
    uint32_t last_http_burst_ms_ = 0;
    uint32_t last_plugin_tick_ms_ = 0;
    bool library_retry_render_ = false;
    bool reader_marks_page_dirty_ = false;
    std::deque<PrecacheJob> precache_jobs_;

    // Cached directory scan results (eliminates synchronous SD walks on Home/Library/Sleep/Audiobooks redraws)
    std::vector<MediaEntry> cached_library_books_;
    std::vector<MediaEntry> cached_library_root_dirs_;
    bool library_cache_valid_ = false;
    std::vector<MediaEntry> cached_wallpapers_;
    bool wallpapers_cache_valid_ = false;
    size_t cached_audio_count_ = 0;
    bool audio_cache_valid_ = false;
    AudioLibraryTab audio_cache_tab_ = AudioLibraryTab::All;
    std::string audio_cache_dir_;
    std::vector<AudioBrowseItem> audio_cached_items_;

    // SD-card plugins
    std::string active_plugin_id_;
    std::string plugin_status_;
    int plugins_page_ = 0;
    int plugins_total_pages_ = 1;
    bool quickbar_paused_touch_lock_ = false;
    bool plugins_cache_valid_ = false;
    int64_t plugins_dir_mtime_ = -1;
    std::vector<PluginInfo> installed_plugins_;
    std::vector<RemotePluginEntry> remote_plugins_;

    // Cached Prayer plugin summary for Home screen (updated on day/settings change only)
    struct HomePrayerCache {
        bool valid = false;
        int y = 0, m = 0, d = 0;
        int64_t csv_mtime = -2;
        int64_t root_csv_mtime = -2;
        int zila_idx = 0;
        int clock_mode = -1;
        int ifb_margin = 1;
        int use_csv = 1;
        int done_mask = 0;
        int jamat_offs[6]{20, 30, 15, 5, 30, 60};
        int today_mins[6]{};
        int tomorrow_fajr = 0;
    } home_prayer_cache_{};
    lv_obj_t* home_prayer_left_lbl_ = nullptr;
    lv_obj_t* home_prayer_right_lbl_ = nullptr;

    // Reusable LVGL styles
    lv_style_t st_flat_{};
    lv_style_t st_card_{};
    lv_style_t st_row_{};
    lv_style_t st_btn_{};
    lv_style_t st_btn_solid_{};

    // Persistent top-layer chrome & modals
    lv_obj_t* root_ = nullptr;
    lv_obj_t* status_bar_ = nullptr;
    lv_obj_t* status_left_ = nullptr;
    lv_obj_t* status_left_badges_ = nullptr;
    lv_obj_t* clock_label_ = nullptr;
    lv_obj_t* status_right_ = nullptr;
    lv_obj_t* status_fl_lbl_ = nullptr;
    lv_obj_t* status_bat_lbl_ = nullptr;
    uint32_t last_status_layout_sig_ = 0xFFFFFFFFu;
    lv_obj_t* quickbar_backdrop_ = nullptr;
    lv_obj_t* qb_stepper_boxes_[3][10] = {};
    lv_obj_t* qb_stepper_val_[3] = {};
    lv_obj_t* qb_act_cells_[12] = {};
    lv_obj_t* qb_act_icons_[12] = {};
    lv_obj_t* qb_act_lbls_[12] = {};
    lv_obj_t* qb_audio_info_btn_ = nullptr;
    lv_obj_t* qb_audio_thumb_ = nullptr;
    lv_obj_t* qb_audio_sub_lbl_ = nullptr;
    lv_obj_t* qb_audio_play_btn_ = nullptr;
    lv_obj_t* qb_audio_play_ic_ = nullptr;
    bool progress_dirty_ = false;
    uint32_t progress_dirty_ms_ = 0;
    bool config_dirty_ = false;
    bool keys_dirty_ = false;
    bool vocab_dirty_ = false;
    uint32_t config_dirty_ms_ = 0;
    uint32_t stats_dirty_ms_ = 0;
    uint32_t vocab_dirty_ms_ = 0;
    uint8_t prev_brightness_ = 35;
    uint8_t prev_volume_ = 60;
    int last_random_wallpaper_idx_ = -1;
    lv_obj_t* vol_toast_ = nullptr;
    uint32_t vol_toast_hide_ms_ = 0;
    std::string last_transfer_ip_;
    lv_obj_t* library_sheet_backdrop_ = nullptr;
    lv_obj_t* apps_drawer_backdrop_ = nullptr;
    lv_obj_t* apps_drawer_sheet_ = nullptr;
    lv_obj_t* apps_drawer_body_ = nullptr;
    lv_obj_t* apps_drawer_edit_btn_ = nullptr;
    lv_obj_t* apps_drawer_edit_icon_ = nullptr;
    int8_t apps_drawer_edit_rendered_ = -1;
    lv_obj_t* apps_drawer_sub_lbl_ = nullptr;
    bool apps_drawer_editing_ = false;
    std::string apps_drawer_selected_key_;
    std::vector<std::string> apps_drawer_keys_;
    int apps_drawer_confirm_plugin_ = -1;
    lv_obj_t* reader_modal_backdrop_ = nullptr;
    ReaderModal reader_modal_ = ReaderModal::None;

    lv_font_t* font_ui_xs_ = nullptr;
    lv_font_t* font_ui_sm_ = nullptr;
    lv_font_t* font_ui_md_ = nullptr;
    lv_font_t* font_ui_lg_ = nullptr;
    lv_font_t* font_serif_title_ = nullptr;
    lv_font_t* font_count_big_ = nullptr;
    lv_font_t* font_icon_xs_ = nullptr;
    lv_font_t* font_icon_sm_ = nullptr;
    lv_font_t* font_icon_md_ = nullptr;
    lv_font_t* font_icon_lg_ = nullptr;
    lv_font_t* font_icon_back_ = nullptr;
    lv_font_t* font_icon_xl_ = nullptr;
    std::vector<lv_font_t*> ui_fallback_fonts_;
};

}  // namespace avocado

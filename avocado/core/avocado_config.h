#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "avocado/engine/epub/reader_settings.h"
#include "avocado/hal/avocado_hal.h"

namespace avocado {

struct GDriveFolderEntry {
    std::string name;
    std::string id;
};

struct PairedDeviceEntry {
    std::string id;
    std::string name;
    std::string token;
};

struct DeviceConfig {
    // Display & Frontlight
    FrontlightState frontlight{};
    RefreshMode refresh_mode = RefreshMode::Balanced;
    uint8_t full_refresh_interval = 5;
    uint8_t aa_scope = 1;            // 0=Everywhere, 1=Home (matches anti_aliasing=false), 2=Reader, 3=Off
    bool one_flash_nav = false;      // Single clean full-refresh flash when opening screens (off by default: single-pass DU/GL16 is crisp & fast)
    bool ui_wave_anim = true;        // Subtle short low-power wave transition on global UI navigation
    bool reader_wave_anim = true;    // Subtle short low-power wave animation on book page turns
    uint8_t image_contrast = 5;      // 0..10 (5=Normal) for covers, EPUB images, wallpapers
    bool vcom_auto = true;           // true=Factory default (-1600 mV), false=Manual VCOM
    int16_t vcom_mv = -1600;         // Safe ED047TC2 range: -2400..-1200 mV
    bool epd_rail_autocut = true;    // Cut TPS65185 rails immediately after refresh
    uint8_t sleep_style = 0;         // 0=Book Cover, 1=Wallpaper, 2=Calendar & Stats, 3=Minimal Clock
    bool lock_show_clock = true;
    bool lock_show_progress = true;
    bool lock_show_owner = false;
    bool lock_show_battery = true;
    std::string owner_info;     // Legacy single-line owner info (kept for compatibility)
    std::string owner_name;     // Owner display name
    std::string owner_contact;  // Email or phone number
    std::string owner_message;  // Custom lock screen / lost-device message
    bool wallpaper_grid_view = true;

    std::string formatted_owner_line() const {
        std::string out;
        if (!owner_name.empty()) out += owner_name;
        if (!owner_contact.empty()) {
            if (!out.empty()) out += " · ";
            out += owner_contact;
        }
        if (!owner_message.empty()) {
            if (!out.empty()) out += " — ";
            out += owner_message;
        }
        return out.empty() ? owner_info : out;
    }

    // Typography & Global Fonts / Reader Display / Layout / Page / Page-Turn
    std::string ui_font = "NotoSans-Regular.ttf";
    uint8_t system_font_weight = 1;   // 0=Light, 1=Normal, 2=Bold, 3=Heavy
    uint8_t system_font_contrast = 1; // 0=Soft, 1=Normal, 2=Crisp, 3=Ultra
    std::string reading_font = "UnifiedReader-AllInOne.ttf";
    uint8_t reading_font_size = 28;
    uint8_t line_spacing_pct = 138;
    uint8_t letter_spacing_px = 0;   // 0..4
    uint8_t word_spacing = 1;        // 0=Tight, 1=Normal, 2=Wide
    uint8_t margin_px = 38;          // Side margins (12..68)
    uint8_t margin_y_px = 22;        // Top & bottom margins (8..48)
    uint8_t weight_boost = 2;        // Weight level 0..5 (FT_Outline_Embolden)
    bool anti_aliasing = false;      // Crisp 1-bit B&W by default (matches OEM BOARD_READER_AA_DEFAULT=0, enables fast DU page turns)
    uint8_t contrast = 1;            // 0=Soft, 1=Normal, 2=Crisp, 3=Ultra
    uint8_t text_align = 1;          // 0=Left, 1=Justified, 2=Center, 3=Right
    bool first_line_indent = false;
    bool paragraph_spacing = true;
    uint8_t para_spacing_px = 14;    // 0..36 px (active when paragraph_spacing is true)
    bool dark_mode = false;
    uint8_t ruled_lines = 0;         // 0=No, 1=Solid, 2=Dither
    uint8_t page_frame = 0;          // 0=No, 1=Thin, 2=Double
    bool landscape_mode = false;
    uint8_t touch_zone_mode = 0;     // 0=Three tap zones, 1=Two halves, 2=Swipe only
    bool next_on_left = false;       // false=Right side turns next, true=Left side turns next
    bool volume_keys_turn = true;    // true=Page turn, false=Volume
    bool hold_keep_turning = true;   // true=Keep turning, false=One page
    uint8_t auto_turn_sec = 0;       // 0=Off, or 15/30/45/60 sec
    bool page_peek_enabled = true;   // Hold BezelPrev/Next to peek prev page / TOC
    uint8_t page_peek_target = 0;    // 0=Prev page / TOC, 1=Last bookmark / TOC
    bool auto_move_finished = false; // Move finished books into Finished/ folder
    bool orientation_auto = false;     // SC7A20H auto-rotate in Reader
    bool scheduled_sync_enabled = false; // Daily PCF8563 RTC alarm sync
    uint8_t scheduled_sync_hour = 3;
    uint8_t scheduled_sync_min = 0;
    StatusBarConfig reader_status{};
    bool library_grid_view = false;
    bool audio_grid_view = true;
    uint8_t audio_volume = 80;  // 0..100% playback volume

    // Input & Gestures
    bool swipe_gestures = true;
    bool haptics_enabled = true;
    bool button_haptics_enabled = true;
    bool touch_haptics_enabled = true;
    uint8_t haptic_strength = 2;  // 0=Off, 1=Soft(35ms), 2=Medium(50ms), 3=Strong(70ms)
    bool shake_to_turn = false;   // Off by default for best battery life
    bool touch_locked = false;

    // Connectivity & Sync
    std::string wifi_ssid;
    std::string wifi_pass;
    bool wifi_auto_off_sleep = true;
    std::string bt_audio_paired_addr;
    std::string bt_audio_paired_name;
    std::string ble_pager_paired_addr;
    std::string ble_pager_paired_name;
    bool ntp_auto_sync = true;
    int8_t timezone_offset_hours = 6;  // Default UTC+6 (configurable in Date & Time)
    bool clock_24h = true;
    bool kosync_enabled = false;
    std::string kosync_url = "https://sync.koreader.rocks";
    std::string kosync_user;
    std::string kosync_pass;
    bool kosync_match_filename = false;  // false = partial MD5 (KOReader default)
    std::string gdrive_folder_id;
    std::vector<GDriveFolderEntry> gdrive_folders;  // Multiple saved Drive folders (name + id)
    std::string gdrive_api_key;
    std::string gdrive_client_id;
    std::string gdrive_refresh_token;
    std::vector<PairedDeviceEntry> paired_devices;

    void add_paired_device(const std::string& id, const std::string& name, const std::string& token) {
        auto clean = [](std::string s, size_t max_len) {
            for (char& ch : s) {
                if (ch == '|' || ch == ';' || ch == '\n' || ch == '\r') ch = ' ';
            }
            while (!s.empty() && s.front() == ' ') s.erase(s.begin());
            while (!s.empty() && s.back() == ' ') s.pop_back();
            if (s.size() > max_len) s.resize(max_len);
            return s;
        };
        std::string cid = clean(id, 48);
        std::string ctok = clean(token, 64);
        if (cid.empty() || ctok.empty()) return;
        std::string cnm = clean(name, 48);
        if (cnm.empty()) cnm = "Companion";
        for (auto& d : paired_devices) {
            if (d.id == cid) {
                d.name = cnm;
                d.token = ctok;
                return;
            }
        }
        if (paired_devices.size() >= 4) paired_devices.erase(paired_devices.begin());
        paired_devices.push_back({cid, cnm, ctok});
    }

    std::vector<std::string> paired_tokens() const {
        std::vector<std::string> out;
        out.reserve(paired_devices.size());
        for (const auto& d : paired_devices) {
            if (!d.token.empty()) out.push_back(d.token);
        }
        return out;
    }

    void add_gdrive_folder(const std::string& name, const std::string& id) {
        if (id.empty()) return;
        std::string clean_name = name;
        for (char& ch : clean_name) {
            if (ch == '|' || ch == ';' || ch == '\n' || ch == '\r') ch = ' ';
        }
        if (clean_name.empty()) clean_name = "Drive Folder " + std::to_string(gdrive_folders.size() + 1);
        for (auto& f : gdrive_folders) {
            if (f.id == id) {
                f.name = clean_name;
                gdrive_folder_id = gdrive_folders[0].id;
                return;
            }
        }
        if (gdrive_folders.size() < 12) {
            gdrive_folders.push_back({clean_name, id});
        }
        if (gdrive_folder_id.empty()) gdrive_folder_id = id;
    }

    void remove_gdrive_folder(const std::string& id) {
        for (auto it = gdrive_folders.begin(); it != gdrive_folders.end(); ++it) {
            if (it->id == id) {
                gdrive_folders.erase(it);
                break;
            }
        }
        gdrive_folder_id = gdrive_folders.empty() ? "" : gdrive_folders[0].id;
    }
    std::string selected_wallpaper;

    // App Drawer customization (comma-separated item keys in sys_config.json)
    std::vector<std::string> drawer_order;
    std::vector<std::string> drawer_hidden;

    // Power
    uint16_t standby_timeout_sec = 300;   // 5 min
    uint16_t poweroff_timeout_min = 60;   // 0=Stay in light-sleep standby; 5..480 min auto power-off (default 60m)
    bool face_down_sleep = true;          // Auto-sleep when placed flat face-down
    bool fl_auto_off = true;              // Auto-turn off frontlight when idle
    uint16_t fl_timeout_sec = 120;        // 0=At Auto-Sleep, or 60..900s on non-reader/all screens
    bool fl_keep_on_reading = true;       // Delay frontlight auto-off until Auto-Sleep while reading
    CpuPowerMode cpu_mode = CpuPowerMode::PowerSaving;
    uint16_t charge_limit_ma = 1000;

    // Reading Goals
    uint16_t daily_goal_min = 30;         // 5..240 minutes/day
    uint16_t yearly_book_goal = 24;       // 1..365 books/year

    // Active reading state (shown on Home)
    std::string current_book_path;
    std::string current_book_title = "The Meditations";
    std::string current_book_author = "Marcus Aurelius";
    uint8_t current_book_progress = 34;
    uint32_t reading_minutes_today = 28;
};

bool load_device_config(const std::string& settings_dir, DeviceConfig& cfg);
bool save_device_config(const std::string& settings_dir, const DeviceConfig& cfg);

}  // namespace avocado

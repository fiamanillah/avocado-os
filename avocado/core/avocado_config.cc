#include "avocado/core/avocado_config.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>

namespace fs = std::filesystem;

namespace avocado {

namespace {

bool extract_str(const std::string& json, const char* key, std::string& out) {
    return json_extract_str(json, key, out);
}

bool extract_int(const std::string& json, const char* key, int& out) {
    return json_extract_int(json, key, out);
}

std::string serialize_paired_devices(const DeviceConfig& c) {
    std::string out;
    for (size_t i = 0; i < c.paired_devices.size(); ++i) {
        if (i > 0) out.push_back(';');
        out += c.paired_devices[i].id + "|" + c.paired_devices[i].name + "|" + c.paired_devices[i].token;
    }
    return out;
}

void parse_paired_devices(const std::string& paired_ser, DeviceConfig& c) {
    c.paired_devices.clear();
    size_t pos = 0;
    while (!paired_ser.empty() && pos < paired_ser.size()) {
        auto semi = paired_ser.find(';', pos);
        std::string entry = (semi == std::string::npos) ? paired_ser.substr(pos) : paired_ser.substr(pos, semi - pos);
        auto b1 = entry.find('|');
        auto b2 = (b1 == std::string::npos) ? std::string::npos : entry.find('|', b1 + 1);
        if (b1 != std::string::npos && b2 != std::string::npos) {
            c.add_paired_device(entry.substr(0, b1), entry.substr(b1 + 1, b2 - b1 - 1), entry.substr(b2 + 1));
        }
        if (semi == std::string::npos) break;
        pos = semi + 1;
    }
}

}  // namespace

#ifdef AVOCADO_TARGET_ESP32S31
bool nvs_get_secret(const char* key, std::string& out);
bool nvs_set_secret(const char* key, const std::string& val);
#endif

bool save_device_config(const std::string& settings_dir, const DeviceConfig& c) {
    std::error_code ec;
    fs::create_directories(settings_dir, ec);
    std::string dst = settings_dir + "/sys_config.json";
    std::string tmp = dst + ".tmp";
#ifdef AVOCADO_TARGET_ESP32S31
    (void)nvs_set_secret("wifi_pass", c.wifi_pass);
    (void)nvs_set_secret("kosync_pass", c.kosync_pass);
    (void)nvs_set_secret("gdrive_rtok", c.gdrive_refresh_token);
    (void)nvs_set_secret("paired_dev", serialize_paired_devices(c));
    const std::string json_wifi_pass;
    const std::string json_kosync_pass;
    const std::string json_gdrive_rtok;
    const std::string json_paired;
#else
    const std::string& json_wifi_pass = c.wifi_pass;
    const std::string& json_kosync_pass = c.kosync_pass;
    const std::string& json_gdrive_rtok = c.gdrive_refresh_token;
    const std::string json_paired = serialize_paired_devices(c);
#endif
    std::ostringstream f;
    f << "{\n"
          << "  \"version\": 4,\n"
          << "  \"fl_enabled\": " << (c.frontlight.enabled ? "true" : "false") << ",\n"
          << "  \"fl_brightness\": " << static_cast<int>(c.frontlight.brightness) << ",\n"
          << "  \"fl_warmth\": " << static_cast<int>(c.frontlight.warmth) << ",\n"
          << "  \"refresh_mode\": " << static_cast<int>(c.refresh_mode) << ",\n"
          << "  \"full_refresh_interval\": " << static_cast<int>(c.full_refresh_interval) << ",\n"
          << "  \"aa_scope\": " << static_cast<int>(c.aa_scope) << ",\n"
          << "  \"one_flash_nav\": " << (c.one_flash_nav ? "true" : "false") << ",\n"
          << "  \"ui_wave_anim\": " << (c.ui_wave_anim ? "true" : "false") << ",\n"
          << "  \"reader_wave_anim\": " << (c.reader_wave_anim ? "true" : "false") << ",\n"
          << "  \"image_contrast\": " << static_cast<int>(c.image_contrast) << ",\n"
          << "  \"vcom_auto\": " << (c.vcom_auto ? "true" : "false") << ",\n"
          << "  \"vcom_mv\": " << static_cast<int>(c.vcom_mv) << ",\n"
          << "  \"epd_rail_autocut\": " << (c.epd_rail_autocut ? "true" : "false") << ",\n"
          << "  \"sleep_style\": " << static_cast<int>(c.sleep_style) << ",\n"
          << "  \"lock_show_clock\": " << (c.lock_show_clock ? "true" : "false") << ",\n"
          << "  \"lock_show_progress\": " << (c.lock_show_progress ? "true" : "false") << ",\n"
          << "  \"lock_show_owner\": " << (c.lock_show_owner ? "true" : "false") << ",\n"
          << "  \"lock_show_battery\": " << (c.lock_show_battery ? "true" : "false") << ",\n"
          << "  \"owner_info\": \"" << json_escape(c.owner_info) << "\",\n"
          << "  \"owner_name\": \"" << json_escape(c.owner_name) << "\",\n"
          << "  \"owner_contact\": \"" << json_escape(c.owner_contact) << "\",\n"
          << "  \"owner_message\": \"" << json_escape(c.owner_message) << "\",\n"
          << "  \"wallpaper_grid_view\": " << (c.wallpaper_grid_view ? "true" : "false") << ",\n"
          << "  \"ui_font\": \"" << json_escape(c.ui_font) << "\",\n"
          << "  \"system_font_weight\": " << static_cast<int>(c.system_font_weight) << ",\n"
          << "  \"system_font_contrast\": " << static_cast<int>(c.system_font_contrast) << ",\n"
          << "  \"reading_font\": \"" << json_escape(c.reading_font) << "\",\n"
          << "  \"reading_font_size\": " << static_cast<int>(c.reading_font_size) << ",\n"
          << "  \"line_spacing_pct\": " << static_cast<int>(c.line_spacing_pct) << ",\n"
          << "  \"letter_spacing_px\": " << static_cast<int>(c.letter_spacing_px) << ",\n"
          << "  \"word_spacing\": " << static_cast<int>(c.word_spacing) << ",\n"
          << "  \"margin_px\": " << static_cast<int>(c.margin_px) << ",\n"
          << "  \"margin_y_px\": " << static_cast<int>(c.margin_y_px) << ",\n"
          << "  \"weight_boost\": " << static_cast<int>(c.weight_boost) << ",\n"
          << "  \"anti_aliasing\": " << (c.anti_aliasing ? "true" : "false") << ",\n"
          << "  \"contrast\": " << static_cast<int>(c.contrast) << ",\n"
          << "  \"text_align\": " << static_cast<int>(c.text_align) << ",\n"
          << "  \"first_line_indent\": " << (c.first_line_indent ? "true" : "false") << ",\n"
          << "  \"paragraph_spacing\": " << (c.paragraph_spacing ? "true" : "false") << ",\n"
          << "  \"para_spacing_px\": " << static_cast<int>(c.para_spacing_px) << ",\n"
          << "  \"dark_mode\": " << (c.dark_mode ? "true" : "false") << ",\n"
          << "  \"ruled_lines\": " << static_cast<int>(c.ruled_lines) << ",\n"
          << "  \"page_frame\": " << static_cast<int>(c.page_frame) << ",\n"
          << "  \"landscape_mode\": " << (c.landscape_mode ? "true" : "false") << ",\n"
          << "  \"touch_zone_mode\": " << static_cast<int>(c.touch_zone_mode) << ",\n"
          << "  \"next_on_left\": " << (c.next_on_left ? "true" : "false") << ",\n"
          << "  \"volume_keys_turn\": " << (c.volume_keys_turn ? "true" : "false") << ",\n"
          << "  \"hold_keep_turning\": " << (c.hold_keep_turning ? "true" : "false") << ",\n"
          << "  \"auto_turn_sec\": " << static_cast<int>(c.auto_turn_sec) << ",\n"
          << "  \"page_peek_enabled\": " << (c.page_peek_enabled ? "true" : "false") << ",\n"
          << "  \"page_peek_target\": " << static_cast<int>(c.page_peek_target) << ",\n"
          << "  \"auto_move_finished\": " << (c.auto_move_finished ? "true" : "false") << ",\n"
          << "  \"orientation_auto\": " << (c.orientation_auto ? "true" : "false") << ",\n"
          << "  \"scheduled_sync_enabled\": " << (c.scheduled_sync_enabled ? "true" : "false") << ",\n"
          << "  \"scheduled_sync_hour\": " << static_cast<int>(c.scheduled_sync_hour) << ",\n"
          << "  \"scheduled_sync_min\": " << static_cast<int>(c.scheduled_sync_min) << ",\n"
          << "  \"status_show_all\": " << (c.reader_status.show_all ? "true" : "false") << ",\n"
          << "  \"status_top_z\": \"" << StatusBarConfig::serialize_zones(c.reader_status.top) << "\",\n"
          << "  \"status_footer_z\": \"" << StatusBarConfig::serialize_zones(c.reader_status.footer) << "\",\n"
          << "  \"status_progress_line\": " << (c.reader_status.progress_line ? "true" : "false") << ",\n"
          << "  \"status_style\": " << static_cast<int>(c.reader_status.style) << ",\n"
          << "  \"status_font_size\": " << static_cast<int>(c.reader_status.font_size) << ",\n"
          << "  \"library_grid_view\": " << (c.library_grid_view ? "true" : "false") << ",\n"
          << "  \"audio_grid_view\": " << (c.audio_grid_view ? "true" : "false") << ",\n"
          << "  \"audio_volume\": " << static_cast<int>(c.audio_volume) << ",\n"
          << "  \"swipe_gestures\": " << (c.swipe_gestures ? "true" : "false") << ",\n"
          << "  \"haptics_enabled\": " << ((c.button_haptics_enabled || c.touch_haptics_enabled) ? "true" : "false") << ",\n"
          << "  \"button_haptics_enabled\": " << (c.button_haptics_enabled ? "true" : "false") << ",\n"
          << "  \"touch_haptics_enabled\": " << (c.touch_haptics_enabled ? "true" : "false") << ",\n"
          << "  \"haptic_strength\": " << static_cast<int>(c.haptic_strength) << ",\n"
          << "  \"shake_to_turn\": " << (c.shake_to_turn ? "true" : "false") << ",\n"
          << "  \"wifi_ssid\": \"" << json_escape(c.wifi_ssid) << "\",\n"
          << "  \"wifi_pass\": \"" << json_escape(json_wifi_pass) << "\",\n"
          << "  \"wifi_auto_off_sleep\": " << (c.wifi_auto_off_sleep ? "true" : "false") << ",\n"
          << "  \"bt_audio_paired_addr\": \"" << json_escape(c.bt_audio_paired_addr) << "\",\n"
          << "  \"bt_audio_paired_name\": \"" << json_escape(c.bt_audio_paired_name) << "\",\n"
          << "  \"ble_pager_paired_addr\": \"" << json_escape(c.ble_pager_paired_addr) << "\",\n"
          << "  \"ble_pager_paired_name\": \"" << json_escape(c.ble_pager_paired_name) << "\",\n"
          << "  \"ntp_auto_sync\": " << (c.ntp_auto_sync ? "true" : "false") << ",\n"
          << "  \"timezone_offset_hours\": " << static_cast<int>(c.timezone_offset_hours) << ",\n"
          << "  \"clock_24h\": " << (c.clock_24h ? "true" : "false") << ",\n"
          << "  \"kosync_enabled\": " << (c.kosync_enabled ? "true" : "false") << ",\n"
          << "  \"kosync_url\": \"" << json_escape(c.kosync_url) << "\",\n"
          << "  \"kosync_user\": \"" << json_escape(c.kosync_user) << "\",\n"
          << "  \"kosync_pass\": \"" << json_escape(json_kosync_pass) << "\",\n"
          << "  \"kosync_match_filename\": " << (c.kosync_match_filename ? "true" : "false") << ",\n";
        std::string gdf_ser;
        for (size_t i = 0; i < c.gdrive_folders.size(); ++i) {
            if (i > 0) gdf_ser.push_back(';');
            gdf_ser += c.gdrive_folders[i].name + "|" + c.gdrive_folders[i].id;
        }
        f << "  \"gdrive_folder_id\": \"" << json_escape(c.gdrive_folder_id) << "\",\n"
          << "  \"gdrive_folders\": \"" << json_escape(gdf_ser) << "\",\n"
          << "  \"gdrive_api_key\": \"" << json_escape(c.gdrive_api_key) << "\",\n"
          << "  \"gdrive_client_id\": \"" << json_escape(c.gdrive_client_id) << "\",\n"
          << "  \"gdrive_refresh_token\": \"" << json_escape(json_gdrive_rtok) << "\",\n"
          << "  \"paired_devices\": \"" << json_escape(json_paired) << "\",\n"
          << "  \"selected_wallpaper\": \"" << json_escape(c.selected_wallpaper) << "\",\n"
          << "  \"standby_timeout_sec\": " << c.standby_timeout_sec << ",\n"
          << "  \"poweroff_timeout_min\": " << c.poweroff_timeout_min << ",\n"
          << "  \"face_down_sleep\": " << (c.face_down_sleep ? "true" : "false") << ",\n"
          << "  \"fl_auto_off\": " << (c.fl_auto_off ? "true" : "false") << ",\n"
          << "  \"fl_timeout_sec\": " << c.fl_timeout_sec << ",\n"
          << "  \"fl_keep_on_reading\": " << (c.fl_keep_on_reading ? "true" : "false") << ",\n"
          << "  \"cpu_mode\": " << static_cast<int>(c.cpu_mode) << ",\n"
          << "  \"charge_limit_ma\": " << c.charge_limit_ma << ",\n"
          << "  \"daily_goal_min\": " << c.daily_goal_min << ",\n"
          << "  \"yearly_book_goal\": " << c.yearly_book_goal << ",\n"
          << "  \"current_book_path\": \"" << json_escape(c.current_book_path) << "\"\n"
          << "}\n";
    const std::string payload = f.str();
    FILE* fp = std::fopen(tmp.c_str(), "wb");
    if (!fp) return false;
    const size_t wr = std::fwrite(payload.data(), 1, payload.size(), fp);
    const bool ok = (wr == payload.size()) && (std::fflush(fp) == 0);
    if (ok) {
        const int fd = fileno(fp);
        if (fd >= 0) ::fsync(fd);
    }
    const bool closed = (std::fclose(fp) == 0);
    if (!ok || !closed) return false;
    return atomic_replace_file(tmp, dst);
}

bool load_device_config(const std::string& settings_dir, DeviceConfig& c) {
    const std::string dst = settings_dir + "/sys_config.json";
    const std::string tmp = dst + ".tmp";
    const std::string bak = dst + ".bak";
    auto read_file_str = [](const std::string& p) -> std::string {
        std::ifstream rf(p);
        if (!rf.good()) return {};
        std::ostringstream rss;
        rss << rf.rdbuf();
        return rss.str();
    };
    std::string j = read_file_str(dst);
    if (j.empty()) {
        j = read_file_str(tmp);
        if (!j.empty()) atomic_replace_file(tmp, dst);
    }
    if (j.empty()) {
        j = read_file_str(bak);
        if (!j.empty()) atomic_replace_file(bak, dst);
    }
    if (j.empty()) return false;

    int v = 0;
    int cfg_ver = 1;
    extract_int(j, "version", cfg_ver);
    if (extract_int(j, "fl_enabled", v)) c.frontlight.enabled = (v != 0);
    if (extract_int(j, "fl_brightness", v)) c.frontlight.brightness = static_cast<uint8_t>(std::clamp(v, 0, 100));
    if (extract_int(j, "fl_warmth", v)) c.frontlight.warmth = static_cast<uint8_t>(std::clamp(v, 0, 100));
    if (extract_int(j, "refresh_mode", v)) c.refresh_mode = static_cast<RefreshMode>(std::clamp(v, 0, 2));
    if (extract_int(j, "full_refresh_interval", v)) c.full_refresh_interval = static_cast<uint8_t>(std::clamp(v, 0, 30));
    if (extract_int(j, "aa_scope", v)) c.aa_scope = static_cast<uint8_t>(std::clamp(v, 0, 3));
    if (cfg_ver < 3) {
        c.one_flash_nav = false;
    } else if (extract_int(j, "one_flash_nav", v)) {
        c.one_flash_nav = (v != 0);
    }
    if (extract_int(j, "ui_wave_anim", v)) c.ui_wave_anim = (v != 0);
    if (extract_int(j, "reader_wave_anim", v)) c.reader_wave_anim = (v != 0);
    if (extract_int(j, "image_contrast", v)) c.image_contrast = static_cast<uint8_t>(std::clamp(v, 0, 10));
    if (extract_int(j, "vcom_auto", v)) c.vcom_auto = (v != 0);
    if (extract_int(j, "vcom_mv", v)) c.vcom_mv = static_cast<int16_t>(std::clamp(v, -2400, -1200));
    if (extract_int(j, "epd_rail_autocut", v)) c.epd_rail_autocut = (v != 0);
    if (extract_int(j, "sleep_style", v)) c.sleep_style = static_cast<uint8_t>(std::clamp(v, 0, 3));
    if (extract_int(j, "lock_show_clock", v)) c.lock_show_clock = (v != 0);
    if (extract_int(j, "lock_show_progress", v)) c.lock_show_progress = (v != 0);
    if (extract_int(j, "lock_show_owner", v)) c.lock_show_owner = (v != 0);
    if (extract_int(j, "lock_show_battery", v)) c.lock_show_battery = (v != 0);
    extract_str(j, "owner_info", c.owner_info);
    extract_str(j, "owner_name", c.owner_name);
    extract_str(j, "owner_contact", c.owner_contact);
    extract_str(j, "owner_message", c.owner_message);
    if (extract_int(j, "wallpaper_grid_view", v)) c.wallpaper_grid_view = (v != 0);
    extract_str(j, "ui_font", c.ui_font);
    if (extract_int(j, "system_font_weight", v)) c.system_font_weight = static_cast<uint8_t>(std::clamp(v, 0, 3));
    if (extract_int(j, "system_font_contrast", v)) c.system_font_contrast = static_cast<uint8_t>(std::clamp(v, 0, 3));
    extract_str(j, "reading_font", c.reading_font);
    if (extract_int(j, "reading_font_size", v)) c.reading_font_size = static_cast<uint8_t>(std::clamp(v, 18, 44));
    if (extract_int(j, "line_spacing_pct", v)) c.line_spacing_pct = static_cast<uint8_t>(std::clamp(v, 100, 180));
    if (extract_int(j, "letter_spacing_px", v)) c.letter_spacing_px = static_cast<uint8_t>(std::clamp(v, 0, 4));
    if (extract_int(j, "word_spacing", v)) c.word_spacing = static_cast<uint8_t>(std::clamp(v, 0, 2));
    if (extract_int(j, "margin_px", v)) c.margin_px = static_cast<uint8_t>(std::clamp(v, 12, 68));
    if (extract_int(j, "margin_y_px", v)) c.margin_y_px = static_cast<uint8_t>(std::clamp(v, 8, 48));
    if (extract_int(j, "weight_boost", v)) {
        // Backwards-compatible migration from old 0..45 scale to 0..5 weight level
        c.weight_boost = static_cast<uint8_t>((v > 5) ? std::clamp(v / 9, 0, 5) : std::clamp(v, 0, 5));
    }
    if (extract_int(j, "anti_aliasing", v)) c.anti_aliasing = (v != 0);
    if (extract_int(j, "contrast", v)) c.contrast = static_cast<uint8_t>(std::clamp(v, 0, 3));
    if (extract_int(j, "text_align", v)) {
        c.text_align = static_cast<uint8_t>(std::clamp(v, 0, 3));
    } else if (extract_int(j, "justified", v)) {
        c.text_align = (v != 0) ? 1 : 0;
    }
    if (extract_int(j, "first_line_indent", v)) c.first_line_indent = (v != 0);
    if (extract_int(j, "paragraph_spacing", v)) c.paragraph_spacing = (v != 0);
    if (extract_int(j, "para_spacing_px", v)) c.para_spacing_px = static_cast<uint8_t>(std::clamp(v, 0, 36));
    if (extract_int(j, "dark_mode", v)) c.dark_mode = (v != 0);
    if (extract_int(j, "ruled_lines", v)) c.ruled_lines = static_cast<uint8_t>(std::clamp(v, 0, 2));
    if (extract_int(j, "page_frame", v)) c.page_frame = static_cast<uint8_t>(std::clamp(v, 0, 2));
    if (extract_int(j, "landscape_mode", v)) c.landscape_mode = (v != 0);
    if (extract_int(j, "touch_zone_mode", v)) c.touch_zone_mode = static_cast<uint8_t>(std::clamp(v, 0, 2));
    if (extract_int(j, "next_on_left", v)) c.next_on_left = (v != 0);
    if (extract_int(j, "volume_keys_turn", v)) c.volume_keys_turn = (v != 0);
    if (extract_int(j, "hold_keep_turning", v)) c.hold_keep_turning = (v != 0);
    if (extract_int(j, "auto_turn_sec", v)) c.auto_turn_sec = static_cast<uint8_t>(std::clamp(v, 0, 120));
    if (extract_int(j, "page_peek_enabled", v)) c.page_peek_enabled = (v != 0);
    if (extract_int(j, "page_peek_target", v)) c.page_peek_target = static_cast<uint8_t>(std::clamp(v, 0, 1));
    if (extract_int(j, "auto_move_finished", v)) c.auto_move_finished = (v != 0);
    if (extract_int(j, "orientation_auto", v)) c.orientation_auto = (v != 0);
    if (extract_int(j, "scheduled_sync_enabled", v)) c.scheduled_sync_enabled = (v != 0);
    if (extract_int(j, "scheduled_sync_hour", v)) c.scheduled_sync_hour = static_cast<uint8_t>(std::clamp(v, 0, 23));
    if (extract_int(j, "scheduled_sync_min", v)) c.scheduled_sync_min = static_cast<uint8_t>(std::clamp(v, 0, 59));
    if (extract_int(j, "status_show_all", v)) c.reader_status.show_all = (v != 0);
    std::string st_csv;
    if (extract_str(j, "status_top_z", st_csv)) {
        c.reader_status.top = StatusBarConfig::parse_zones(st_csv, c.reader_status.top);
    }
    if (extract_str(j, "status_footer_z", st_csv)) {
        c.reader_status.footer = StatusBarConfig::parse_zones(st_csv, c.reader_status.footer);
    }
    if (extract_int(j, "status_progress_line", v)) c.reader_status.progress_line = (v != 0);
    if (extract_int(j, "status_style", v)) c.reader_status.style = static_cast<uint8_t>(std::clamp(v, 0, 2));
    if (extract_int(j, "status_font_size", v)) c.reader_status.font_size = static_cast<uint8_t>(std::clamp(v, 0, 1));
    if (extract_int(j, "library_grid_view", v)) c.library_grid_view = (v != 0);
    if (extract_int(j, "audio_grid_view", v)) c.audio_grid_view = (v != 0);
    if (extract_int(j, "audio_volume", v)) c.audio_volume = static_cast<uint8_t>(std::clamp(v, 0, 100));
    if (extract_int(j, "swipe_gestures", v)) c.swipe_gestures = (v != 0);
    if (extract_int(j, "haptics_enabled", v)) {
        const bool en = (v != 0);
        c.haptics_enabled = en;
        c.button_haptics_enabled = en;
        c.touch_haptics_enabled = en;
    }
    if (extract_int(j, "button_haptics_enabled", v)) c.button_haptics_enabled = (v != 0);
    if (extract_int(j, "touch_haptics_enabled", v)) c.touch_haptics_enabled = (v != 0);
    c.haptics_enabled = (c.button_haptics_enabled || c.touch_haptics_enabled);
    if (extract_int(j, "haptic_strength", v)) c.haptic_strength = static_cast<uint8_t>(std::clamp(v, 0, 3));
    if (extract_int(j, "shake_to_turn", v)) c.shake_to_turn = (v != 0);
    extract_str(j, "wifi_ssid", c.wifi_ssid);
    extract_str(j, "wifi_pass", c.wifi_pass);
    if (c.wifi_ssid.size() > 32) c.wifi_ssid.resize(32);
    if (c.wifi_pass.size() > 63) c.wifi_pass.resize(63);
    if (extract_int(j, "wifi_auto_off_sleep", v)) c.wifi_auto_off_sleep = (v != 0);
    extract_str(j, "bt_audio_paired_addr", c.bt_audio_paired_addr);
    extract_str(j, "bt_audio_paired_name", c.bt_audio_paired_name);
    extract_str(j, "ble_pager_paired_addr", c.ble_pager_paired_addr);
    extract_str(j, "ble_pager_paired_name", c.ble_pager_paired_name);
    if (extract_int(j, "ntp_auto_sync", v)) c.ntp_auto_sync = (v != 0);
    if (extract_int(j, "timezone_offset_hours", v)) c.timezone_offset_hours = static_cast<int8_t>(std::clamp(v, -12, 14));
    if (extract_int(j, "clock_24h", v)) c.clock_24h = (v != 0);
    if (extract_int(j, "kosync_enabled", v)) c.kosync_enabled = (v != 0);
    extract_str(j, "kosync_url", c.kosync_url);
    extract_str(j, "kosync_user", c.kosync_user);
    extract_str(j, "kosync_pass", c.kosync_pass);
    if (extract_int(j, "kosync_match_filename", v)) c.kosync_match_filename = (v != 0);
    extract_str(j, "gdrive_folder_id", c.gdrive_folder_id);
    std::string gdf_ser;
    if (extract_str(j, "gdrive_folders", gdf_ser)) {
        c.gdrive_folders.clear();
        size_t pos = 0;
        while (!gdf_ser.empty() && pos < gdf_ser.size()) {
            auto semi = gdf_ser.find(';', pos);
            std::string entry = (semi == std::string::npos) ? gdf_ser.substr(pos) : gdf_ser.substr(pos, semi - pos);
            auto bar = entry.find('|');
            if (bar != std::string::npos) {
                std::string nm = entry.substr(0, bar);
                std::string id = entry.substr(bar + 1);
                if (!id.empty()) c.add_gdrive_folder(nm, id);
            }
            if (semi == std::string::npos) break;
            pos = semi + 1;
        }
    }
    if (c.gdrive_folders.empty() && !c.gdrive_folder_id.empty()) {
        c.add_gdrive_folder("Google Drive", c.gdrive_folder_id);
    }
    extract_str(j, "gdrive_api_key", c.gdrive_api_key);
    extract_str(j, "gdrive_client_id", c.gdrive_client_id);
    extract_str(j, "gdrive_refresh_token", c.gdrive_refresh_token);
    std::string paired_ser;
    if (extract_str(j, "paired_devices", paired_ser)) {
        parse_paired_devices(paired_ser, c);
    }
    bool migrated_secrets = false;
#ifdef AVOCADO_TARGET_ESP32S31
    if (!c.wifi_pass.empty()) { (void)nvs_set_secret("wifi_pass", c.wifi_pass); migrated_secrets = true; }
    else { (void)nvs_get_secret("wifi_pass", c.wifi_pass); }
    if (!c.kosync_pass.empty()) { (void)nvs_set_secret("kosync_pass", c.kosync_pass); migrated_secrets = true; }
    else { (void)nvs_get_secret("kosync_pass", c.kosync_pass); }
    if (!c.gdrive_refresh_token.empty()) {
        (void)nvs_set_secret("gdrive_rtok", c.gdrive_refresh_token);
        migrated_secrets = true;
    } else {
        (void)nvs_get_secret("gdrive_rtok", c.gdrive_refresh_token);
    }
    if (!c.paired_devices.empty()) {
        (void)nvs_set_secret("paired_dev", serialize_paired_devices(c));
        migrated_secrets = true;
    } else {
        std::string nvs_paired;
        if (nvs_get_secret("paired_dev", nvs_paired) && !nvs_paired.empty()) {
            parse_paired_devices(nvs_paired, c);
        }
    }
    if (c.wifi_pass.size() > 63) c.wifi_pass.resize(63);
#endif
    extract_str(j, "selected_wallpaper", c.selected_wallpaper);
    if (extract_int(j, "standby_timeout_sec", v)) {
        c.standby_timeout_sec = (v <= 0) ? 0 : static_cast<uint16_t>(std::clamp(v, 30, 3600));
    }
    if (extract_int(j, "poweroff_timeout_min", v)) {
        c.poweroff_timeout_min = (v <= 0) ? 0 : static_cast<uint16_t>(std::clamp(v, 5, 1440));
    }
    if (extract_int(j, "face_down_sleep", v)) c.face_down_sleep = (v != 0);
    if (extract_int(j, "fl_auto_off", v)) c.fl_auto_off = (v != 0);
    if (extract_int(j, "fl_timeout_sec", v)) {
        c.fl_timeout_sec = (v <= 0) ? 0 : static_cast<uint16_t>(std::clamp(v, 30, 1800));
    }
    if (extract_int(j, "fl_keep_on_reading", v)) c.fl_keep_on_reading = (v != 0);
    if (extract_int(j, "cpu_mode", v)) c.cpu_mode = static_cast<CpuPowerMode>(std::clamp(v, 0, 1));
    if (extract_int(j, "charge_limit_ma", v)) c.charge_limit_ma = (v <= 500) ? 500 : 1000;
    if (extract_int(j, "daily_goal_min", v)) c.daily_goal_min = static_cast<uint16_t>(std::clamp(v, 5, 240));
    if (extract_int(j, "yearly_book_goal", v)) c.yearly_book_goal = static_cast<uint16_t>(std::clamp(v, 1, 365));
    extract_str(j, "current_book_path", c.current_book_path);
    if (cfg_ver < 4 || migrated_secrets) {
        save_device_config(settings_dir, c);
    }
    return true;
}

}  // namespace avocado

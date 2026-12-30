#include "avocado/core/avocado_config.h"
#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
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

std::string join_csv(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& s : items) {
        if (s.empty()) continue;
        if (!out.empty()) out.push_back(',');
        out += s;
    }
    return out;
}

void split_csv(const std::string& raw, std::vector<std::string>& out) {
    out.clear();
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t comma = raw.find(',', pos);
        std::string tok = (comma == std::string::npos) ? raw.substr(pos) : raw.substr(pos, comma - pos);
        if (!tok.empty()) out.push_back(std::move(tok));
        if (comma == std::string::npos) break;
        pos = comma + 1;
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
    const std::string paired_ser = serialize_paired_devices(c);
    const std::string json_wifi_pass = nvs_set_secret("wifi_pass", c.wifi_pass) ? "" : c.wifi_pass;
    const std::string json_kosync_pass = nvs_set_secret("kosync_pass", c.kosync_pass) ? "" : c.kosync_pass;
    const std::string json_gdrive_rtok =
        nvs_set_secret("gdrive_rtok", c.gdrive_refresh_token) ? "" : c.gdrive_refresh_token;
    const std::string json_gdrive_akey = nvs_set_secret("gdrive_akey", c.gdrive_api_key) ? "" : c.gdrive_api_key;
    const std::string json_paired = nvs_set_secret("paired_dev", paired_ser) ? "" : paired_ser;
#else
    const std::string& json_wifi_pass = c.wifi_pass;
    const std::string& json_kosync_pass = c.kosync_pass;
    const std::string& json_gdrive_rtok = c.gdrive_refresh_token;
    const std::string& json_gdrive_akey = c.gdrive_api_key;
    const std::string json_paired = serialize_paired_devices(c);
#endif
    StrBuf f;
    f.add("{\n  \"version\": 4,\n")
     .fmt("  \"fl_enabled\": %s,\n", c.frontlight.enabled ? "true" : "false")
     .fmt("  \"fl_brightness\": %d,\n", static_cast<int>(c.frontlight.brightness))
     .fmt("  \"fl_warmth\": %d,\n", static_cast<int>(c.frontlight.warmth))
     .fmt("  \"refresh_mode\": %d,\n", static_cast<int>(c.refresh_mode))
     .fmt("  \"full_refresh_interval\": %d,\n", static_cast<int>(c.full_refresh_interval))
     .fmt("  \"aa_scope\": %d,\n", static_cast<int>(c.aa_scope))
     .fmt("  \"one_flash_nav\": %s,\n", c.one_flash_nav ? "true" : "false")
     .fmt("  \"ui_wave_anim\": %s,\n", c.ui_wave_anim ? "true" : "false")
     .fmt("  \"reader_wave_anim\": %s,\n", c.reader_wave_anim ? "true" : "false")
     .fmt("  \"image_contrast\": %d,\n", static_cast<int>(c.image_contrast))
     .fmt("  \"vcom_auto\": %s,\n", c.vcom_auto ? "true" : "false")
     .fmt("  \"vcom_mv\": %d,\n", static_cast<int>(c.vcom_mv))
     .fmt("  \"epd_rail_autocut\": %s,\n", c.epd_rail_autocut ? "true" : "false")
     .fmt("  \"sleep_style\": %d,\n", static_cast<int>(c.sleep_style))
     .fmt("  \"lock_show_clock\": %s,\n", c.lock_show_clock ? "true" : "false")
     .fmt("  \"lock_show_progress\": %s,\n", c.lock_show_progress ? "true" : "false")
     .fmt("  \"lock_show_owner\": %s,\n", c.lock_show_owner ? "true" : "false")
     .fmt("  \"lock_show_battery\": %s,\n", c.lock_show_battery ? "true" : "false")
     .add("  \"owner_info\": \"").add(json_escape(c.owner_info)).add("\",\n")
     .add("  \"owner_name\": \"").add(json_escape(c.owner_name)).add("\",\n")
     .add("  \"owner_contact\": \"").add(json_escape(c.owner_contact)).add("\",\n")
     .add("  \"owner_message\": \"").add(json_escape(c.owner_message)).add("\",\n")
     .fmt("  \"wallpaper_grid_view\": %s,\n", c.wallpaper_grid_view ? "true" : "false")
     .add("  \"ui_font\": \"").add(json_escape(c.ui_font)).add("\",\n")
     .fmt("  \"system_font_weight\": %d,\n", static_cast<int>(c.system_font_weight))
     .fmt("  \"system_font_contrast\": %d,\n", static_cast<int>(c.system_font_contrast))
     .add("  \"reading_font\": \"").add(json_escape(c.reading_font)).add("\",\n")
     .fmt("  \"reading_font_size\": %d,\n", static_cast<int>(c.reading_font_size))
     .fmt("  \"line_spacing_pct\": %d,\n", static_cast<int>(c.line_spacing_pct))
     .fmt("  \"letter_spacing_px\": %d,\n", static_cast<int>(c.letter_spacing_px))
     .fmt("  \"word_spacing\": %d,\n", static_cast<int>(c.word_spacing))
     .fmt("  \"margin_px\": %d,\n", static_cast<int>(c.margin_px))
     .fmt("  \"margin_y_px\": %d,\n", static_cast<int>(c.margin_y_px))
     .fmt("  \"weight_boost\": %d,\n", static_cast<int>(c.weight_boost))
     .fmt("  \"anti_aliasing\": %s,\n", c.anti_aliasing ? "true" : "false")
     .fmt("  \"contrast\": %d,\n", static_cast<int>(c.contrast))
     .fmt("  \"text_align\": %d,\n", static_cast<int>(c.text_align))
     .fmt("  \"first_line_indent\": %s,\n", c.first_line_indent ? "true" : "false")
     .fmt("  \"paragraph_spacing\": %s,\n", c.paragraph_spacing ? "true" : "false")
     .fmt("  \"para_spacing_px\": %d,\n", static_cast<int>(c.para_spacing_px))
     .fmt("  \"dark_mode\": %s,\n", c.dark_mode ? "true" : "false")
     .fmt("  \"ruled_lines\": %d,\n", static_cast<int>(c.ruled_lines))
     .fmt("  \"page_frame\": %d,\n", static_cast<int>(c.page_frame))
     .fmt("  \"landscape_mode\": %s,\n", c.landscape_mode ? "true" : "false")
     .fmt("  \"touch_zone_mode\": %d,\n", static_cast<int>(c.touch_zone_mode))
     .fmt("  \"next_on_left\": %s,\n", c.next_on_left ? "true" : "false")
     .fmt("  \"volume_keys_turn\": %s,\n", c.volume_keys_turn ? "true" : "false")
     .fmt("  \"hold_keep_turning\": %s,\n", c.hold_keep_turning ? "true" : "false")
     .fmt("  \"auto_turn_sec\": %d,\n", static_cast<int>(c.auto_turn_sec))
     .fmt("  \"page_peek_enabled\": %s,\n", c.page_peek_enabled ? "true" : "false")
     .fmt("  \"page_peek_target\": %d,\n", static_cast<int>(c.page_peek_target))
     .fmt("  \"auto_move_finished\": %s,\n", c.auto_move_finished ? "true" : "false")
     .fmt("  \"orientation_auto\": %s,\n", c.orientation_auto ? "true" : "false")
     .fmt("  \"scheduled_sync_enabled\": %s,\n", c.scheduled_sync_enabled ? "true" : "false")
     .fmt("  \"scheduled_sync_hour\": %d,\n", static_cast<int>(c.scheduled_sync_hour))
     .fmt("  \"scheduled_sync_min\": %d,\n", static_cast<int>(c.scheduled_sync_min))
     .fmt("  \"status_show_all\": %s,\n", c.reader_status.show_all ? "true" : "false")
     .add("  \"status_top_z\": \"").add(StatusBarConfig::serialize_zones(c.reader_status.top)).add("\",\n")
     .add("  \"status_footer_z\": \"").add(StatusBarConfig::serialize_zones(c.reader_status.footer)).add("\",\n")
     .fmt("  \"status_progress_line\": %s,\n", c.reader_status.progress_line ? "true" : "false")
     .fmt("  \"status_style\": %d,\n", static_cast<int>(c.reader_status.style))
     .fmt("  \"status_font_size\": %d,\n", static_cast<int>(c.reader_status.font_size))
     .fmt("  \"library_grid_view\": %s,\n", c.library_grid_view ? "true" : "false")
     .fmt("  \"audio_grid_view\": %s,\n", c.audio_grid_view ? "true" : "false")
     .fmt("  \"audio_volume\": %d,\n", static_cast<int>(c.audio_volume))
     .fmt("  \"swipe_gestures\": %s,\n", c.swipe_gestures ? "true" : "false")
     .fmt("  \"haptics_enabled\": %s,\n", (c.button_haptics_enabled || c.touch_haptics_enabled) ? "true" : "false")
     .fmt("  \"button_haptics_enabled\": %s,\n", c.button_haptics_enabled ? "true" : "false")
     .fmt("  \"touch_haptics_enabled\": %s,\n", c.touch_haptics_enabled ? "true" : "false")
     .fmt("  \"haptic_strength\": %d,\n", static_cast<int>(c.haptic_strength))
     .fmt("  \"shake_to_turn\": %s,\n", c.shake_to_turn ? "true" : "false")
     .add("  \"wifi_ssid\": \"").add(json_escape(c.wifi_ssid)).add("\",\n")
     .add("  \"wifi_pass\": \"").add(json_escape(json_wifi_pass)).add("\",\n")
     .fmt("  \"wifi_auto_off_sleep\": %s,\n", c.wifi_auto_off_sleep ? "true" : "false")
     .add("  \"bt_audio_paired_addr\": \"").add(json_escape(c.bt_audio_paired_addr)).add("\",\n")
     .add("  \"bt_audio_paired_name\": \"").add(json_escape(c.bt_audio_paired_name)).add("\",\n")
     .add("  \"ble_pager_paired_addr\": \"").add(json_escape(c.ble_pager_paired_addr)).add("\",\n")
     .add("  \"ble_pager_paired_name\": \"").add(json_escape(c.ble_pager_paired_name)).add("\",\n")
     .fmt("  \"ntp_auto_sync\": %s,\n", c.ntp_auto_sync ? "true" : "false")
     .fmt("  \"timezone_offset_hours\": %d,\n", static_cast<int>(c.timezone_offset_hours))
     .fmt("  \"clock_24h\": %s,\n", c.clock_24h ? "true" : "false")
     .fmt("  \"kosync_enabled\": %s,\n", c.kosync_enabled ? "true" : "false")
     .add("  \"kosync_url\": \"").add(json_escape(c.kosync_url)).add("\",\n")
     .add("  \"kosync_user\": \"").add(json_escape(c.kosync_user)).add("\",\n")
     .add("  \"kosync_pass\": \"").add(json_escape(json_kosync_pass)).add("\",\n")
     .fmt("  \"kosync_match_filename\": %s,\n", c.kosync_match_filename ? "true" : "false");
        std::string gdf_ser;
        for (size_t i = 0; i < c.gdrive_folders.size(); ++i) {
            if (i > 0) gdf_ser.push_back(';');
            gdf_ser += c.gdrive_folders[i].name + "|" + c.gdrive_folders[i].id;
        }
     f.add("  \"gdrive_folder_id\": \"").add(json_escape(c.gdrive_folder_id)).add("\",\n")
      .add("  \"gdrive_folders\": \"").add(json_escape(gdf_ser)).add("\",\n")
      .add("  \"gdrive_api_key\": \"").add(json_escape(json_gdrive_akey)).add("\",\n")
      .add("  \"gdrive_client_id\": \"").add(json_escape(c.gdrive_client_id)).add("\",\n")
      .add("  \"gdrive_refresh_token\": \"").add(json_escape(json_gdrive_rtok)).add("\",\n")
      .add("  \"paired_devices\": \"").add(json_escape(json_paired)).add("\",\n")
      .add("  \"selected_wallpaper\": \"").add(json_escape(c.selected_wallpaper)).add("\",\n")
      .fmt("  \"standby_timeout_sec\": %u,\n", static_cast<unsigned>(c.standby_timeout_sec))
      .fmt("  \"poweroff_timeout_min\": %u,\n", static_cast<unsigned>(c.poweroff_timeout_min))
      .fmt("  \"face_down_sleep\": %s,\n", c.face_down_sleep ? "true" : "false")
      .fmt("  \"fl_auto_off\": %s,\n", c.fl_auto_off ? "true" : "false")
      .fmt("  \"fl_timeout_sec\": %u,\n", static_cast<unsigned>(c.fl_timeout_sec))
      .fmt("  \"fl_keep_on_reading\": %s,\n", c.fl_keep_on_reading ? "true" : "false")
      .fmt("  \"cpu_mode\": %d,\n", static_cast<int>(c.cpu_mode))
      .fmt("  \"charge_limit_ma\": %u,\n", static_cast<unsigned>(c.charge_limit_ma))
      .fmt("  \"daily_goal_min\": %u,\n", static_cast<unsigned>(c.daily_goal_min))
      .fmt("  \"yearly_book_goal\": %u,\n", static_cast<unsigned>(c.yearly_book_goal))
      .add("  \"drawer_order\": \"").add(json_escape(join_csv(c.drawer_order))).add("\",\n")
      .add("  \"drawer_hidden\": \"").add(json_escape(join_csv(c.drawer_hidden))).add("\",\n")
      .add("  \"current_book_path\": \"").add(json_escape(c.current_book_path)).add("\"\n}\n");
    const std::string& payload = f.str();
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
    auto read_file_str_local = [](const std::string& p) -> std::string {
        std::string out;
        (void)read_file_str(p, out);
        return out;
    };
    std::string j = read_file_str_local(dst);
    if (j.empty()) {
        j = read_file_str_local(tmp);
        if (!j.empty()) atomic_replace_file(tmp, dst);
    }
    if (j.empty()) {
        j = read_file_str_local(bak);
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
    auto migrate_secret = [&](const char* key, std::string& val) {
        if (!val.empty()) {
            if (nvs_set_secret(key, val)) migrated_secrets = true;
        } else {
            (void)nvs_get_secret(key, val);
        }
    };
    migrate_secret("wifi_pass", c.wifi_pass);
    migrate_secret("kosync_pass", c.kosync_pass);
    migrate_secret("gdrive_rtok", c.gdrive_refresh_token);
    migrate_secret("gdrive_akey", c.gdrive_api_key);
    if (!c.paired_devices.empty()) {
        if (nvs_set_secret("paired_dev", serialize_paired_devices(c))) migrated_secrets = true;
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
    std::string csv_tmp;
    if (extract_str(j, "drawer_order", csv_tmp)) split_csv(csv_tmp, c.drawer_order);
    if (extract_str(j, "drawer_hidden", csv_tmp)) split_csv(csv_tmp, c.drawer_hidden);
    extract_str(j, "current_book_path", c.current_book_path);
    if (cfg_ver < 4 || migrated_secrets) {
        save_device_config(settings_dir, c);
    }
    return true;
}

}  // namespace avocado

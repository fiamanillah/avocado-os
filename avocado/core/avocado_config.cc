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
    auto write_secret_cached = [](const char* key, const std::string& val) -> bool {
        static std::string s_last_val[5];
        static bool s_have[5] = {};
        int idx = 0;
        if (std::strcmp(key, "kosync_pass") == 0) idx = 1;
        else if (std::strcmp(key, "gdrive_rtok") == 0) idx = 2;
        else if (std::strcmp(key, "gdrive_akey") == 0) idx = 3;
        else if (std::strcmp(key, "paired_dev") == 0) idx = 4;
        if (s_have[idx] && s_last_val[idx] == val) return true;
        if (nvs_set_secret(key, val)) {
            s_last_val[idx] = val;
            s_have[idx] = true;
            return true;
        }
        return false;
    };
    const std::string paired_ser = serialize_paired_devices(c);
    const std::string json_wifi_pass = write_secret_cached("wifi_pass", c.wifi_pass) ? "" : c.wifi_pass;
    const std::string json_kosync_pass = write_secret_cached("kosync_pass", c.kosync_pass) ? "" : c.kosync_pass;
    const std::string json_gdrive_rtok =
        write_secret_cached("gdrive_rtok", c.gdrive_refresh_token) ? "" : c.gdrive_refresh_token;
    const std::string json_gdrive_akey = write_secret_cached("gdrive_akey", c.gdrive_api_key) ? "" : c.gdrive_api_key;
    const std::string json_paired = write_secret_cached("paired_dev", paired_ser) ? "" : paired_ser;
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

    int cfg_ver = 1;
    bool one_flash_raw = c.one_flash_nav;
    bool has_one_flash = false;
    bool has_text_align = false;
    int justified_val = -1;
    bool has_haptics_legacy = false;
    bool haptics_legacy_val = false;
    bool has_btn_haptics = false;
    bool has_touch_haptics = false;
    std::string st_top_csv, st_foot_csv;
    bool has_st_top = false, has_st_foot = false;
    std::string gdf_ser, paired_ser, csv_order, csv_hidden;
    bool has_gdf_ser = false, has_paired_ser = false, has_order = false, has_hidden = false;

    json_for_each_kv(j, [&](std::string_view key, std::string_view val) {
        int v = 0;
        if (key == "version") { json_decode_sv_int(val, cfg_ver); return; }
        if (key == "fl_enabled") { if (json_decode_sv_int(val, v)) c.frontlight.enabled = (v != 0); return; }
        if (key == "fl_brightness") { if (json_decode_sv_int(val, v)) c.frontlight.brightness = static_cast<uint8_t>(std::clamp(v, 0, 100)); return; }
        if (key == "fl_warmth") { if (json_decode_sv_int(val, v)) c.frontlight.warmth = static_cast<uint8_t>(std::clamp(v, 0, 100)); return; }
        if (key == "refresh_mode") { if (json_decode_sv_int(val, v)) c.refresh_mode = static_cast<RefreshMode>(std::clamp(v, 0, 2)); return; }
        if (key == "full_refresh_interval") { if (json_decode_sv_int(val, v)) c.full_refresh_interval = static_cast<uint8_t>(std::clamp(v, 0, 30)); return; }
        if (key == "aa_scope") { if (json_decode_sv_int(val, v)) c.aa_scope = static_cast<uint8_t>(std::clamp(v, 0, 3)); return; }
        if (key == "one_flash_nav") { if (json_decode_sv_int(val, v)) { has_one_flash = true; one_flash_raw = (v != 0); } return; }
        if (key == "ui_wave_anim") { if (json_decode_sv_int(val, v)) c.ui_wave_anim = (v != 0); return; }
        if (key == "reader_wave_anim") { if (json_decode_sv_int(val, v)) c.reader_wave_anim = (v != 0); return; }
        if (key == "image_contrast") { if (json_decode_sv_int(val, v)) c.image_contrast = static_cast<uint8_t>(std::clamp(v, 0, 10)); return; }
        if (key == "vcom_auto") { if (json_decode_sv_int(val, v)) c.vcom_auto = (v != 0); return; }
        if (key == "vcom_mv") { if (json_decode_sv_int(val, v)) c.vcom_mv = static_cast<int16_t>(std::clamp(v, -2400, -1200)); return; }
        if (key == "epd_rail_autocut") { if (json_decode_sv_int(val, v)) c.epd_rail_autocut = (v != 0); return; }
        if (key == "sleep_style") { if (json_decode_sv_int(val, v)) c.sleep_style = static_cast<uint8_t>(std::clamp(v, 0, 3)); return; }
        if (key == "lock_show_clock") { if (json_decode_sv_int(val, v)) c.lock_show_clock = (v != 0); return; }
        if (key == "lock_show_progress") { if (json_decode_sv_int(val, v)) c.lock_show_progress = (v != 0); return; }
        if (key == "lock_show_owner") { if (json_decode_sv_int(val, v)) c.lock_show_owner = (v != 0); return; }
        if (key == "lock_show_battery") { if (json_decode_sv_int(val, v)) c.lock_show_battery = (v != 0); return; }
        if (key == "owner_info") { json_decode_sv_str(val, c.owner_info); return; }
        if (key == "owner_name") { json_decode_sv_str(val, c.owner_name); return; }
        if (key == "owner_contact") { json_decode_sv_str(val, c.owner_contact); return; }
        if (key == "owner_message") { json_decode_sv_str(val, c.owner_message); return; }
        if (key == "wallpaper_grid_view") { if (json_decode_sv_int(val, v)) c.wallpaper_grid_view = (v != 0); return; }
        if (key == "ui_font") { json_decode_sv_str(val, c.ui_font); return; }
        if (key == "system_font_weight") { if (json_decode_sv_int(val, v)) c.system_font_weight = static_cast<uint8_t>(std::clamp(v, 0, 3)); return; }
        if (key == "system_font_contrast") { if (json_decode_sv_int(val, v)) c.system_font_contrast = static_cast<uint8_t>(std::clamp(v, 0, 3)); return; }
        if (key == "reading_font") { json_decode_sv_str(val, c.reading_font); return; }
        if (key == "reading_font_size") { if (json_decode_sv_int(val, v)) c.reading_font_size = static_cast<uint8_t>(std::clamp(v, 18, 44)); return; }
        if (key == "line_spacing_pct") { if (json_decode_sv_int(val, v)) c.line_spacing_pct = static_cast<uint8_t>(std::clamp(v, 100, 180)); return; }
        if (key == "letter_spacing_px") { if (json_decode_sv_int(val, v)) c.letter_spacing_px = static_cast<uint8_t>(std::clamp(v, 0, 4)); return; }
        if (key == "word_spacing") { if (json_decode_sv_int(val, v)) c.word_spacing = static_cast<uint8_t>(std::clamp(v, 0, 2)); return; }
        if (key == "margin_px") { if (json_decode_sv_int(val, v)) c.margin_px = static_cast<uint8_t>(std::clamp(v, 12, 68)); return; }
        if (key == "margin_y_px") { if (json_decode_sv_int(val, v)) c.margin_y_px = static_cast<uint8_t>(std::clamp(v, 8, 48)); return; }
        if (key == "weight_boost") {
            if (json_decode_sv_int(val, v)) {
                c.weight_boost = static_cast<uint8_t>((v > 5) ? std::clamp(v / 9, 0, 5) : std::clamp(v, 0, 5));
            }
            return;
        }
        if (key == "anti_aliasing") { if (json_decode_sv_int(val, v)) c.anti_aliasing = (v != 0); return; }
        if (key == "contrast") { if (json_decode_sv_int(val, v)) c.contrast = static_cast<uint8_t>(std::clamp(v, 0, 3)); return; }
        if (key == "text_align") { if (json_decode_sv_int(val, v)) { has_text_align = true; c.text_align = static_cast<uint8_t>(std::clamp(v, 0, 3)); } return; }
        if (key == "justified") { if (json_decode_sv_int(val, v)) justified_val = (v != 0) ? 1 : 0; return; }
        if (key == "first_line_indent") { if (json_decode_sv_int(val, v)) c.first_line_indent = (v != 0); return; }
        if (key == "paragraph_spacing") { if (json_decode_sv_int(val, v)) c.paragraph_spacing = (v != 0); return; }
        if (key == "para_spacing_px") { if (json_decode_sv_int(val, v)) c.para_spacing_px = static_cast<uint8_t>(std::clamp(v, 0, 36)); return; }
        if (key == "dark_mode") { if (json_decode_sv_int(val, v)) c.dark_mode = (v != 0); return; }
        if (key == "ruled_lines") { if (json_decode_sv_int(val, v)) c.ruled_lines = static_cast<uint8_t>(std::clamp(v, 0, 2)); return; }
        if (key == "page_frame") { if (json_decode_sv_int(val, v)) c.page_frame = static_cast<uint8_t>(std::clamp(v, 0, 2)); return; }
        if (key == "landscape_mode") { if (json_decode_sv_int(val, v)) c.landscape_mode = (v != 0); return; }
        if (key == "touch_zone_mode") { if (json_decode_sv_int(val, v)) c.touch_zone_mode = static_cast<uint8_t>(std::clamp(v, 0, 2)); return; }
        if (key == "next_on_left") { if (json_decode_sv_int(val, v)) c.next_on_left = (v != 0); return; }
        if (key == "volume_keys_turn") { if (json_decode_sv_int(val, v)) c.volume_keys_turn = (v != 0); return; }
        if (key == "hold_keep_turning") { if (json_decode_sv_int(val, v)) c.hold_keep_turning = (v != 0); return; }
        if (key == "auto_turn_sec") { if (json_decode_sv_int(val, v)) c.auto_turn_sec = static_cast<uint8_t>(std::clamp(v, 0, 120)); return; }
        if (key == "page_peek_enabled") { if (json_decode_sv_int(val, v)) c.page_peek_enabled = (v != 0); return; }
        if (key == "page_peek_target") { if (json_decode_sv_int(val, v)) c.page_peek_target = static_cast<uint8_t>(std::clamp(v, 0, 1)); return; }
        if (key == "auto_move_finished") { if (json_decode_sv_int(val, v)) c.auto_move_finished = (v != 0); return; }
        if (key == "orientation_auto") { if (json_decode_sv_int(val, v)) c.orientation_auto = (v != 0); return; }
        if (key == "scheduled_sync_enabled") { if (json_decode_sv_int(val, v)) c.scheduled_sync_enabled = (v != 0); return; }
        if (key == "scheduled_sync_hour") { if (json_decode_sv_int(val, v)) c.scheduled_sync_hour = static_cast<uint8_t>(std::clamp(v, 0, 23)); return; }
        if (key == "scheduled_sync_min") { if (json_decode_sv_int(val, v)) c.scheduled_sync_min = static_cast<uint8_t>(std::clamp(v, 0, 59)); return; }
        if (key == "status_show_all") { if (json_decode_sv_int(val, v)) c.reader_status.show_all = (v != 0); return; }
        if (key == "status_top_z") { if (json_decode_sv_str(val, st_top_csv)) has_st_top = true; return; }
        if (key == "status_footer_z") { if (json_decode_sv_str(val, st_foot_csv)) has_st_foot = true; return; }
        if (key == "status_progress_line") { if (json_decode_sv_int(val, v)) c.reader_status.progress_line = (v != 0); return; }
        if (key == "status_style") { if (json_decode_sv_int(val, v)) c.reader_status.style = static_cast<uint8_t>(std::clamp(v, 0, 2)); return; }
        if (key == "status_font_size") { if (json_decode_sv_int(val, v)) c.reader_status.font_size = static_cast<uint8_t>(std::clamp(v, 0, 1)); return; }
        if (key == "library_grid_view") { if (json_decode_sv_int(val, v)) c.library_grid_view = (v != 0); return; }
        if (key == "audio_grid_view") { if (json_decode_sv_int(val, v)) c.audio_grid_view = (v != 0); return; }
        if (key == "audio_volume") { if (json_decode_sv_int(val, v)) c.audio_volume = static_cast<uint8_t>(std::clamp(v, 0, 100)); return; }
        if (key == "swipe_gestures") { if (json_decode_sv_int(val, v)) c.swipe_gestures = (v != 0); return; }
        if (key == "haptics_enabled") { if (json_decode_sv_int(val, v)) { has_haptics_legacy = true; haptics_legacy_val = (v != 0); } return; }
        if (key == "button_haptics_enabled") { if (json_decode_sv_int(val, v)) { has_btn_haptics = true; c.button_haptics_enabled = (v != 0); } return; }
        if (key == "touch_haptics_enabled") { if (json_decode_sv_int(val, v)) { has_touch_haptics = true; c.touch_haptics_enabled = (v != 0); } return; }
        if (key == "haptic_strength") { if (json_decode_sv_int(val, v)) c.haptic_strength = static_cast<uint8_t>(std::clamp(v, 0, 3)); return; }
        if (key == "shake_to_turn") { if (json_decode_sv_int(val, v)) c.shake_to_turn = (v != 0); return; }
        if (key == "wifi_ssid") { json_decode_sv_str(val, c.wifi_ssid); return; }
        if (key == "wifi_pass") { json_decode_sv_str(val, c.wifi_pass); return; }
        if (key == "wifi_auto_off_sleep") { if (json_decode_sv_int(val, v)) c.wifi_auto_off_sleep = (v != 0); return; }
        if (key == "bt_audio_paired_addr") { json_decode_sv_str(val, c.bt_audio_paired_addr); return; }
        if (key == "bt_audio_paired_name") { json_decode_sv_str(val, c.bt_audio_paired_name); return; }
        if (key == "ble_pager_paired_addr") { json_decode_sv_str(val, c.ble_pager_paired_addr); return; }
        if (key == "ble_pager_paired_name") { json_decode_sv_str(val, c.ble_pager_paired_name); return; }
        if (key == "ntp_auto_sync") { if (json_decode_sv_int(val, v)) c.ntp_auto_sync = (v != 0); return; }
        if (key == "timezone_offset_hours") { if (json_decode_sv_int(val, v)) c.timezone_offset_hours = static_cast<int8_t>(std::clamp(v, -12, 14)); return; }
        if (key == "clock_24h") { if (json_decode_sv_int(val, v)) c.clock_24h = (v != 0); return; }
        if (key == "kosync_enabled") { if (json_decode_sv_int(val, v)) c.kosync_enabled = (v != 0); return; }
        if (key == "kosync_url") { json_decode_sv_str(val, c.kosync_url); return; }
        if (key == "kosync_user") { json_decode_sv_str(val, c.kosync_user); return; }
        if (key == "kosync_pass") { json_decode_sv_str(val, c.kosync_pass); return; }
        if (key == "kosync_match_filename") { if (json_decode_sv_int(val, v)) c.kosync_match_filename = (v != 0); return; }
        if (key == "gdrive_folder_id") { json_decode_sv_str(val, c.gdrive_folder_id); return; }
        if (key == "gdrive_folders") { if (json_decode_sv_str(val, gdf_ser)) has_gdf_ser = true; return; }
        if (key == "gdrive_api_key") { json_decode_sv_str(val, c.gdrive_api_key); return; }
        if (key == "gdrive_client_id") { json_decode_sv_str(val, c.gdrive_client_id); return; }
        if (key == "gdrive_refresh_token") { json_decode_sv_str(val, c.gdrive_refresh_token); return; }
        if (key == "paired_devices") { if (json_decode_sv_str(val, paired_ser)) has_paired_ser = true; return; }
        if (key == "selected_wallpaper") { json_decode_sv_str(val, c.selected_wallpaper); return; }
        if (key == "standby_timeout_sec") { if (json_decode_sv_int(val, v)) c.standby_timeout_sec = (v <= 0) ? 0 : static_cast<uint16_t>(std::clamp(v, 30, 3600)); return; }
        if (key == "poweroff_timeout_min") { if (json_decode_sv_int(val, v)) c.poweroff_timeout_min = (v <= 0) ? 0 : static_cast<uint16_t>(std::clamp(v, 5, 1440)); return; }
        if (key == "face_down_sleep") { if (json_decode_sv_int(val, v)) c.face_down_sleep = (v != 0); return; }
        if (key == "fl_auto_off") { if (json_decode_sv_int(val, v)) c.fl_auto_off = (v != 0); return; }
        if (key == "fl_timeout_sec") { if (json_decode_sv_int(val, v)) c.fl_timeout_sec = (v <= 0) ? 0 : static_cast<uint16_t>(std::clamp(v, 30, 1800)); return; }
        if (key == "fl_keep_on_reading") { if (json_decode_sv_int(val, v)) c.fl_keep_on_reading = (v != 0); return; }
        if (key == "cpu_mode") { if (json_decode_sv_int(val, v)) c.cpu_mode = static_cast<CpuPowerMode>(std::clamp(v, 0, 1)); return; }
        if (key == "charge_limit_ma") { if (json_decode_sv_int(val, v)) c.charge_limit_ma = (v <= 500) ? 500 : 1000; return; }
        if (key == "daily_goal_min") { if (json_decode_sv_int(val, v)) c.daily_goal_min = static_cast<uint16_t>(std::clamp(v, 5, 240)); return; }
        if (key == "yearly_book_goal") { if (json_decode_sv_int(val, v)) c.yearly_book_goal = static_cast<uint16_t>(std::clamp(v, 1, 365)); return; }
        if (key == "drawer_order") { if (json_decode_sv_str(val, csv_order)) has_order = true; return; }
        if (key == "drawer_hidden") { if (json_decode_sv_str(val, csv_hidden)) has_hidden = true; return; }
        if (key == "current_book_path") { json_decode_sv_str(val, c.current_book_path); return; }
    });

    if (cfg_ver < 3) {
        c.one_flash_nav = false;
    } else if (has_one_flash) {
        c.one_flash_nav = one_flash_raw;
    }
    if (!has_text_align && justified_val >= 0) {
        c.text_align = static_cast<uint8_t>(justified_val);
    }
    if (has_st_top) c.reader_status.top = StatusBarConfig::parse_zones(st_top_csv, c.reader_status.top);
    if (has_st_foot) c.reader_status.footer = StatusBarConfig::parse_zones(st_foot_csv, c.reader_status.footer);
    if (has_haptics_legacy) {
        if (!has_btn_haptics) c.button_haptics_enabled = haptics_legacy_val;
        if (!has_touch_haptics) c.touch_haptics_enabled = haptics_legacy_val;
    }
    c.haptics_enabled = (c.button_haptics_enabled || c.touch_haptics_enabled);
    if (c.wifi_ssid.size() > 32) c.wifi_ssid.resize(32);
    if (c.wifi_pass.size() > 63) c.wifi_pass.resize(63);
    if (has_gdf_ser) {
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
    if (has_paired_ser) {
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
    if (has_order) split_csv(csv_order, c.drawer_order);
    if (has_hidden) split_csv(csv_hidden, c.drawer_hidden);
    if (cfg_ver < 4 || migrated_secrets) {
        save_device_config(settings_dir, c);
    }
    return true;
}

}  // namespace avocado

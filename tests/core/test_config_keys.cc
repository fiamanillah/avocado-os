#include <filesystem>
#include <fstream>
#include <string>

#include "avocado/core/avocado_config.h"
#include "avocado/core/avocado_util.h"
#include "avocado/core/key_bindings.h"
#include "tests/test_common.h"

namespace fs = std::filesystem;

static void test_device_config_roundtrip_and_vcom_clamp() {
    avocado::test::TempDir tmp("avocado_test_cfg");
    avocado::DeviceConfig c;
    c.frontlight.brightness = 72;
    c.frontlight.warmth = 60;
    c.reading_font = "Lora-Medium.ttf";
    c.wifi_ssid = "StudyWiFi_5G";
    c.wifi_pass = "P@ss#1234";
    c.kosync_user = "reader1";
    c.gdrive_folder_id = "1ABC_TEST";
    c.timezone_offset_hours = 6;
    c.charge_limit_ma = 500;
    c.weight_boost = 4;
    c.letter_spacing_px = 2;
    c.word_spacing = 2;
    c.margin_px = 36;
    c.margin_y_px = 30;
    c.anti_aliasing = false;
    c.contrast = 3;
    c.text_align = 2;
    c.first_line_indent = true;
    c.paragraph_spacing = true;
    c.para_spacing_px = 24;
    c.dark_mode = true;
    c.ruled_lines = 2;
    c.page_frame = 1;
    c.touch_zone_mode = 1;
    c.next_on_left = true;
    c.volume_keys_turn = false;
    c.hold_keep_turning = false;
    c.auto_turn_sec = 45;
    c.reader_status.show_all = true;
    c.reader_status.progress_line = false;
    c.reader_status.style = 1;
    c.reader_status.font_size = 1;
    c.reader_status.top[0] = avocado::StatusSlot::Battery;
    c.reader_status.footer[1] = avocado::StatusSlot::Title;
    c.aa_scope = 2;
    c.one_flash_nav = true;
    c.ui_wave_anim = false;
    c.reader_wave_anim = false;
    c.image_contrast = 8;
    c.vcom_auto = false;
    c.vcom_mv = -9999;  // Must clamp to [-2400, -1200]
    c.epd_rail_autocut = false;
    c.sleep_style = 1;
    c.lock_show_clock = false;
    c.lock_show_progress = true;
    c.lock_show_owner = true;
    c.lock_show_battery = false;
    c.owner_info = "Fiamanillah · Metalio 4+";
    c.owner_name = "Fiamanillah";
    c.owner_contact = "owner@example.com";
    c.owner_message = "Please return if found";
    c.button_haptics_enabled = false;
    c.touch_haptics_enabled = true;
    c.haptic_strength = 3;
    c.wifi_auto_off_sleep = false;
    c.bt_audio_paired_addr = "4C:87:5D:21:A0:11";
    c.bt_audio_paired_name = "Sony WH-1000XM5";
    c.ble_pager_paired_addr = "D4:12:43:88:01:AA";
    c.ble_pager_paired_name = "Free2-R";
    c.kosync_enabled = true;
    c.wallpaper_grid_view = false;
    c.audio_grid_view = false;
    c.audio_volume = 65;
    c.daily_goal_min = 45;
    c.yearly_book_goal = 36;
    c.ui_font = "AtkinsonHyperlegible-Regular.ttf";
    c.system_font_weight = 2;
    c.system_font_contrast = 3;
    TEST_CHECK(avocado::save_device_config(tmp.str(), c));

    avocado::DeviceConfig c2;
    TEST_CHECK(avocado::load_device_config(tmp.str(), c2));
    TEST_CHECK(c2.frontlight.brightness == 72 && c2.frontlight.warmth == 60);
    TEST_CHECK(c2.reading_font == "Lora-Medium.ttf");
    TEST_CHECK(c2.wifi_ssid == "StudyWiFi_5G" && c2.wifi_pass == "P@ss#1234");
    TEST_CHECK(c2.kosync_user == "reader1" && c2.gdrive_folder_id == "1ABC_TEST");
    TEST_CHECK(c2.charge_limit_ma == 500);
    TEST_CHECK(c2.weight_boost == 4 && c2.letter_spacing_px == 2 && c2.word_spacing == 2);
    TEST_CHECK(c2.margin_px == 36 && c2.margin_y_px == 30);
    TEST_CHECK(!c2.anti_aliasing && c2.contrast == 3 && c2.text_align == 2 && c2.first_line_indent);
    TEST_CHECK(c2.paragraph_spacing && c2.para_spacing_px == 24 && c2.dark_mode && c2.ruled_lines == 2 && c2.page_frame == 1);
    TEST_CHECK(c2.touch_zone_mode == 1 && c2.next_on_left && !c2.volume_keys_turn);
    TEST_CHECK(!c2.hold_keep_turning && c2.auto_turn_sec == 45);
    TEST_CHECK(!c2.reader_status.progress_line && c2.reader_status.style == 1 && c2.reader_status.font_size == 1);
    TEST_CHECK(c2.reader_status.top == c.reader_status.top);
    TEST_CHECK(c2.reader_status.footer == c.reader_status.footer);
    TEST_CHECK(c2.aa_scope == 2 && c2.one_flash_nav && c2.image_contrast == 8);
    TEST_CHECK(!c2.vcom_auto && c2.vcom_mv == -2400);
    TEST_CHECK(!c2.epd_rail_autocut && c2.sleep_style == 1);
    TEST_CHECK(!c2.lock_show_clock && c2.lock_show_progress && c2.lock_show_owner && !c2.lock_show_battery);
    TEST_CHECK(c2.owner_info == "Fiamanillah · Metalio 4+");
    TEST_CHECK(c2.owner_name == "Fiamanillah" && c2.owner_contact == "owner@example.com");
    TEST_CHECK(c2.owner_message == "Please return if found");
    TEST_CHECK(c2.formatted_owner_line().find("Fiamanillah") != std::string::npos);
    TEST_CHECK(!c2.button_haptics_enabled && c2.touch_haptics_enabled && c2.haptics_enabled);
    TEST_CHECK(c2.haptic_strength == 3 && !c2.wifi_auto_off_sleep);
    TEST_CHECK(c2.bt_audio_paired_name == "Sony WH-1000XM5" && c2.ble_pager_paired_name == "Free2-R");
    TEST_CHECK(c2.kosync_enabled);
    TEST_CHECK(!c2.wallpaper_grid_view && c2.ui_font == "AtkinsonHyperlegible-Regular.ttf");
    TEST_CHECK(!c2.audio_grid_view && c2.audio_volume == 65);
    TEST_CHECK(c2.daily_goal_min == 45 && c2.yearly_book_goal == 36);
    TEST_CHECK(c2.system_font_weight == 2 && c2.system_font_contrast == 3);
    TEST_CHECK(c2.gdrive_folders.size() == 1 && c2.gdrive_folders[0].id == "1ABC_TEST");

    // Multi-folder GDrive + high-end VCOM clamp (-1200)
    c2.add_gdrive_folder("Sci-Fi Books", "2DEF_SCIFI");
    c2.add_gdrive_folder("Audiobooks", "3GHI_AUDIO");
    c2.standby_timeout_sec = 0;
    c2.poweroff_timeout_min = 0;
    c2.vcom_mv = 500;
    TEST_CHECK(avocado::save_device_config(tmp.str(), c2));
    avocado::DeviceConfig c3;
    TEST_CHECK(avocado::load_device_config(tmp.str(), c3));
    TEST_CHECK(c3.gdrive_folders.size() == 3);
    TEST_CHECK(c3.vcom_mv == -1200);
    TEST_CHECK(c3.standby_timeout_sec == 0 && c3.poweroff_timeout_min == 0);
    TEST_CHECK(!c3.ui_wave_anim && !c3.reader_wave_anim);
    c3.remove_gdrive_folder("2DEF_SCIFI");
    TEST_CHECK(c3.gdrive_folders.size() == 2);

    // Legacy configs with animation toggles must load cleanly into v3 (default one_flash_nav=false)
    {
        std::ofstream lf(tmp.str() + "/sys_config.json", std::ios::trunc);
        lf << "{\"version\":2,\"one_flash_nav\":true,\"animations_enabled\":false,\"turn_effect\":3,\"turn_black_flash\":true}\n";
    }
    avocado::DeviceConfig mig;
    mig.one_flash_nav = true;
    TEST_CHECK(avocado::load_device_config(tmp.str(), mig));
    TEST_CHECK(mig.one_flash_nav == false);
}

static void test_config_migration_escape_and_crash_recovery() {
    avocado::test::TempDir tmp("avocado_test_cfg_mig");

    // v2 -> v3 migration (drops legacy one_flash_nav default=true -> false and persists version 3)
    tmp.write_file("v2_mig/sys_config.json", "{\n  \"version\": 2,\n  \"one_flash_nav\": true\n}\n");
    avocado::DeviceConfig mv;
    mv.one_flash_nav = true;
    TEST_CHECK(avocado::load_device_config((tmp.path() / "v2_mig").string(), mv));
    TEST_CHECK(mv.one_flash_nav == false);
    {
        std::ifstream f2(tmp.path() / "v2_mig" / "sys_config.json");
        std::string body((std::istreambuf_iterator<char>(f2)), std::istreambuf_iterator<char>());
        TEST_CHECK(body.find("\"version\": 4") != std::string::npos);
    }
    mv.one_flash_nav = true;
    TEST_CHECK(avocado::save_device_config((tmp.path() / "v2_mig").string(), mv));
    avocado::DeviceConfig mv2;
    TEST_CHECK(avocado::load_device_config((tmp.path() / "v2_mig").string(), mv2));
    TEST_CHECK(mv2.one_flash_nav == true);

    // .tmp crash recovery
    tmp.write_file("tmp_rec/sys_config.json.tmp", "{\n  \"version\": 3,\n  \"reading_font_size\": 31\n}\n");
    avocado::DeviceConfig rec_c;
    TEST_CHECK(avocado::load_device_config((tmp.path() / "tmp_rec").string(), rec_c));
    TEST_CHECK(rec_c.reading_font_size == 31);
    TEST_CHECK(fs::exists(tmp.path() / "tmp_rec" / "sys_config.json"));

    // .bak crash recovery + legacy haptics_enabled=false propagation
    tmp.write_file("bak_rec/sys_config.json.bak",
                   "{\n  \"version\": 3,\n  \"reading_font_size\": 29,\n  \"haptics_enabled\": false\n}\n");
    avocado::DeviceConfig bak_c;
    TEST_CHECK(avocado::load_device_config((tmp.path() / "bak_rec").string(), bak_c));
    TEST_CHECK(bak_c.reading_font_size == 29);
    TEST_CHECK(!bak_c.button_haptics_enabled && !bak_c.touch_haptics_enabled && !bak_c.haptics_enabled);
    TEST_CHECK(fs::exists(tmp.path() / "bak_rec" / "sys_config.json"));

    // Escaped quotes/newlines + embedded fake key must NOT corrupt sibling fields
    avocado::DeviceConfig jc;
    jc.owner_message = "Line 1\nLine 2 \"vcom_mv\": -2400";
    jc.vcom_mv = -1650;
    TEST_CHECK(avocado::save_device_config((tmp.path() / "esc").string(), jc));
    avocado::DeviceConfig jc2;
    TEST_CHECK(avocado::load_device_config((tmp.path() / "esc").string(), jc2));
    TEST_CHECK(jc2.owner_message == "Line 1\nLine 2 \"vcom_mv\": -2400");
    TEST_CHECK(jc2.vcom_mv == -1650);

    // Repeated overwrite safety
    avocado::DeviceConfig oc;
    oc.daily_goal_min = 25;
    oc.current_book_path = "/books/a.epub";
    TEST_CHECK(avocado::save_device_config((tmp.path() / "ov").string(), oc));
    oc.daily_goal_min = 60;
    oc.current_book_path = "/books/b.epub";
    TEST_CHECK(avocado::save_device_config((tmp.path() / "ov").string(), oc));
    avocado::DeviceConfig oc2;
    TEST_CHECK(avocado::load_device_config((tmp.path() / "ov").string(), oc2));
    TEST_CHECK(oc2.daily_goal_min == 60 && oc2.current_book_path == "/books/b.epub");
}

static void test_key_bindings_guardrails_and_corrupt_json() {
    avocado::test::TempDir tmp("avocado_test_keys");
    avocado::KeyBindings kb;
    TEST_CHECK(kb.is_valid());
    std::string err;
    TEST_CHECK(!kb.set(avocado::HardwareKey::Power, avocado::KeyPressType::Short, avocado::KeyAction::None, &err));
    TEST_CHECK(!err.empty());
    TEST_CHECK(!kb.set(avocado::HardwareKey::BezelHome, avocado::KeyPressType::Short, avocado::KeyAction::SleepWake, &err));
    TEST_CHECK(!kb.set(avocado::HardwareKey::BezelPrev, avocado::KeyPressType::Long, avocado::KeyAction::SleepWake, &err));
    TEST_CHECK(!kb.set(avocado::HardwareKey::BezelNext, avocado::KeyPressType::Short, avocado::KeyAction::SleepWake, &err));
    TEST_CHECK(!kb.set(avocado::HardwareKey::VolumeUp, avocado::KeyPressType::Double, avocado::KeyAction::SleepWake, &err));

    TEST_CHECK(kb.set(avocado::HardwareKey::Boot, avocado::KeyPressType::Short, avocado::KeyAction::FrontlightToggle));
    TEST_CHECK(kb.set(avocado::HardwareKey::VolumeUp, avocado::KeyPressType::Double, avocado::KeyAction::DictLookup));
    TEST_CHECK(kb.save(tmp.str()));

    avocado::KeyBindings kb2;
    TEST_CHECK(kb2.load(tmp.str()));
    TEST_CHECK(kb2.get(avocado::HardwareKey::Boot).short_action == avocado::KeyAction::FrontlightToggle);
    TEST_CHECK(kb2.get(avocado::HardwareKey::VolumeUp).double_action == avocado::KeyAction::DictLookup);
    TEST_CHECK(kb2.get(avocado::HardwareKey::BezelHome).double_action == avocado::KeyAction::AppsMenu);

    // Corrupt file must preserve valid defaults (at least one physical SleepWake)
    tmp.write_file("bad_keys/key_bindings.json", "{corrupt!!!");
    avocado::KeyBindings kb3;
    kb3.load((tmp.path() / "bad_keys").string());
    TEST_CHECK(kb3.is_valid());

    // Crash mid-swap (.pos/.json missing, only .bak exists) recovers key bindings cleanly
    avocado::test::TempDir kb_bak_dir("avocado_test_keys_bak");
    TEST_CHECK(kb.save(kb_bak_dir.str()));
    std::error_code ec;
    fs::rename(kb_bak_dir.path() / "key_bindings.json", kb_bak_dir.path() / "key_bindings.json.bak", ec);
    TEST_CHECK(!ec && !fs::exists(kb_bak_dir.path() / "key_bindings.json"));
    avocado::KeyBindings kb_rec;
    TEST_CHECK(kb_rec.load(kb_bak_dir.str()));
    TEST_CHECK(kb_rec.get(avocado::HardwareKey::Boot).short_action == avocado::KeyAction::FrontlightToggle);
    TEST_CHECK(fs::exists(kb_bak_dir.path() / "key_bindings.json"));
}

static void test_face_down_sleep_config_roundtrip() {
    avocado::test::TempDir tmp("avocado_test_cfg_facedown");
    avocado::DeviceConfig c;
    TEST_CHECK(c.face_down_sleep == true);
    c.face_down_sleep = false;
    TEST_CHECK(avocado::save_device_config(tmp.str(), c));
    avocado::DeviceConfig loaded;
    TEST_CHECK(avocado::load_device_config(tmp.str(), loaded));
    TEST_CHECK(loaded.face_down_sleep == false);
    TEST_CHECK(avocado::url_decode("Text/C++_Guide%201+2.xhtml", false) == "Text/C++_Guide 1+2.xhtml");
    TEST_CHECK(avocado::url_decode("a+b%20c", true) == "a b c");
}

int main() {
    TEST_CASE("device_config_roundtrip_and_vcom_clamp", test_device_config_roundtrip_and_vcom_clamp);
    TEST_CASE("config_migration_escape_and_crash_recovery", test_config_migration_escape_and_crash_recovery);
    TEST_CASE("key_bindings_guardrails_and_corrupt_json", test_key_bindings_guardrails_and_corrupt_json);
    TEST_CASE("face_down_sleep_config_roundtrip", test_face_down_sleep_config_roundtrip);
    return avocado::test::finish("test_config_keys");
}

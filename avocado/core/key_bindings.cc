#include "avocado/core/key_bindings.h"
#include "avocado/core/avocado_paths.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace avocado {

namespace {

const char* key_json_name(size_t idx) {
    static const char* kNames[KeyBindings::kPhysicalCount] = {
        "power", "boot", "volume_up", "volume_down", "previous", "home", "next"
    };
    return (idx < KeyBindings::kPhysicalCount) ? kNames[idx] : "unknown";
}

}  // namespace

KeyBindings::KeyBindings() { reset_defaults(); }

void KeyBindings::reset_defaults() {
    bindings_[static_cast<size_t>(HardwareKey::Power)] = {KeyAction::SleepWake, KeyAction::PowerOff, KeyAction::None};
    bindings_[static_cast<size_t>(HardwareKey::Boot)] = {KeyAction::QuickControls, KeyAction::TouchLock, KeyAction::FrontlightToggle};
    bindings_[static_cast<size_t>(HardwareKey::VolumeUp)] = {KeyAction::PrevPage, KeyAction::FrontlightToggle, KeyAction::None};
    bindings_[static_cast<size_t>(HardwareKey::VolumeDown)] = {KeyAction::NextPage, KeyAction::FullRefresh, KeyAction::None};
    bindings_[static_cast<size_t>(HardwareKey::BezelPrev)] = {KeyAction::PrevPage, KeyAction::Back, KeyAction::None};
    bindings_[static_cast<size_t>(HardwareKey::BezelHome)] = {KeyAction::Back, KeyAction::Home, KeyAction::AppsMenu};
    bindings_[static_cast<size_t>(HardwareKey::BezelNext)] = {KeyAction::NextPage, KeyAction::QuickControls, KeyAction::None};
}

bool KeyBindings::is_physical_wake_key(HardwareKey k) {
    // Only side physical keys can wake from light sleep (bezel capacitive keys sleep)
    return k == HardwareKey::Power || k == HardwareKey::Boot ||
           k == HardwareKey::VolumeUp || k == HardwareKey::VolumeDown;
}

const char* KeyBindings::action_name(KeyAction a) {
    switch (a) {
        case KeyAction::None: return "None";
        case KeyAction::NextPage: return "Next Page";
        case KeyAction::PrevPage: return "Prev Page";
        case KeyAction::Back: return "Back";
        case KeyAction::Home: return "Home";
        case KeyAction::QuickControls: return "Quick Controls";
        case KeyAction::FrontlightToggle: return "Toggle Frontlight";
        case KeyAction::FullRefresh: return "Full Refresh";
        case KeyAction::SleepWake: return "Sleep / Wake";
        case KeyAction::PowerOff: return "Power Off";
        case KeyAction::AppsMenu: return "Apps Menu";
        case KeyAction::DictLookup: return "Dictionary";
        case KeyAction::TouchLock: return "Touch Lock";
        default: return "None";
    }
}

KeySlotBinding KeyBindings::get(HardwareKey key) const {
    size_t idx = static_cast<size_t>(key);
    if (idx < kPhysicalCount) return bindings_[idx];
    if (key == HardwareKey::BlePrev) return {KeyAction::PrevPage, KeyAction::PrevPage, KeyAction::PrevPage};
    if (key == HardwareKey::BleNext) return {KeyAction::NextPage, KeyAction::NextPage, KeyAction::NextPage};
    return {};
}

bool KeyBindings::is_valid(std::string* err) const {
    bool has_wake = false;
    bool has_poweroff = false;
    for (size_t i = 0; i < kPhysicalCount; ++i) {
        auto k = static_cast<HardwareKey>(i);
        if (is_physical_wake_key(k) && bindings_[i].short_action == KeyAction::SleepWake) {
            has_wake = true;
        }
        if (bindings_[i].short_action == KeyAction::PowerOff ||
            bindings_[i].long_action == KeyAction::PowerOff ||
            bindings_[i].double_action == KeyAction::PowerOff) {
            has_poweroff = true;
        }
    }
    if (!has_wake) {
        if (err) *err = "At least one side physical key must have short-press Sleep/Wake.";
        return false;
    }
    if (!has_poweroff) {
        if (err) *err = "At least one key must remain bound to Power Off.";
        return false;
    }
    return true;
}

bool KeyBindings::set(HardwareKey key, KeyPressType press, KeyAction action, std::string* err) {
    size_t idx = static_cast<size_t>(key);
    if (idx >= kPhysicalCount) return false;
    if (action == KeyAction::SleepWake && (!is_physical_wake_key(key) || press != KeyPressType::Short)) {
        if (err) *err = "Sleep/Wake must be a short press on a side physical key.";
        return false;
    }
    auto prev = bindings_[idx];
    if (press == KeyPressType::Short) bindings_[idx].short_action = action;
    else if (press == KeyPressType::Long) bindings_[idx].long_action = action;
    else bindings_[idx].double_action = action;

    if (!is_valid(err)) {
        bindings_[idx] = prev;
        return false;
    }
    return true;
}

bool KeyBindings::save(const std::string& settings_dir) const {
    std::error_code ec;
    fs::create_directories(settings_dir, ec);
    std::string dst = settings_dir + "/key_bindings.json";
    std::string tmp = dst + ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        if (!f.good()) return false;
        f << "{\n  \"version\": 2,\n  \"keys\": {\n";
        for (size_t i = 0; i < kPhysicalCount; ++i) {
            f << "    \"" << key_json_name(i) << "\": { \"short\": "
              << static_cast<int>(bindings_[i].short_action)
              << ", \"long\": " << static_cast<int>(bindings_[i].long_action)
              << ", \"double\": " << static_cast<int>(bindings_[i].double_action) << " }"
              << (i + 1 < kPhysicalCount ? "," : "") << "\n";
        }
        f << "  }\n}\n";
        if (!f.good()) return false;
    }
    return atomic_replace_file(tmp, dst);
}

bool KeyBindings::load(const std::string& settings_dir) {
    std::ifstream f(settings_dir + "/key_bindings.json");
    if (!f.good()) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string text = ss.str();

    KeyBindings candidate;
    for (size_t i = 0; i < kPhysicalCount; ++i) {
        std::string needle = std::string("\"") + key_json_name(i) + "\"";
        auto p = text.find(needle);
        if (p == std::string::npos) continue;
        auto close_brace = text.find('}', p);
        auto limit = (close_brace == std::string::npos) ? text.size() : close_brace;

        auto parse_field = [&](const char* fname, KeyAction& dst_act) {
            auto pf = text.find(fname, p);
            if (pf == std::string::npos || pf > limit) return;
            auto colon = text.find(':', pf);
            if (colon == std::string::npos || colon > limit) return;
            int v = std::atoi(text.c_str() + colon + 1);
            if (v >= 0 && v < static_cast<int>(KeyAction::Count)) {
                dst_act = static_cast<KeyAction>(v);
            }
        };
        parse_field("\"short\"", candidate.bindings_[i].short_action);
        parse_field("\"long\"", candidate.bindings_[i].long_action);
        parse_field("\"double\"", candidate.bindings_[i].double_action);
    }
    if (!candidate.is_valid()) return false;
    bindings_ = candidate.bindings_;
    return true;
}

}  // namespace avocado

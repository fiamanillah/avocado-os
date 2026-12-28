#pragma once

#include <array>
#include <cstdint>
#include <string>

#include "avocado/hal/avocado_hal.h"

namespace avocado {

enum class KeyAction : uint8_t {
    None = 0,
    NextPage,
    PrevPage,
    Back,
    Home,
    QuickControls,
    FrontlightToggle,
    FullRefresh,
    SleepWake,
    PowerOff,
    AppsMenu,
    DictLookup,
    TouchLock,
    Count
};

struct KeySlotBinding {
    KeyAction short_action = KeyAction::None;
    KeyAction long_action = KeyAction::None;
    KeyAction double_action = KeyAction::None;
};

// Manages all 7 Metalio E-Ink 4 Plus physical/bezel keys with safety guardrails.
class KeyBindings {
public:
    static constexpr size_t kPhysicalCount = 7;

    KeyBindings();
    void reset_defaults();

    KeySlotBinding get(HardwareKey key) const;
    // Returns false if change would leave device without a physical SleepWake or PowerOff key.
    bool set(HardwareKey key, KeyPressType press, KeyAction action, std::string* err = nullptr);
    bool is_valid(std::string* err = nullptr) const;

    bool load(const std::string& settings_dir);
    bool save(const std::string& settings_dir) const;

    static const char* action_name(KeyAction a);
    static bool is_physical_wake_key(HardwareKey k);

private:
    std::array<KeySlotBinding, kPhysicalCount> bindings_{};
};

}  // namespace avocado

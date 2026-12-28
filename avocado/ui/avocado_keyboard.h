#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>

#ifndef AVOCADO_KEYBOARD_LOGIC_ONLY
#include "lvgl.h"
#endif

namespace avocado {

enum class KbLayer : uint8_t {
    Lower = 0,
    ShiftOnce,
    CapsLock,
    Symbols,
};

enum class KbKeyResult : uint8_t {
    None = 0,
    TextChanged,
    LayerChanged,
    Submit,
};

// Pure UTF-8-safe keyboard state machine (unit-testable without LVGL).
inline KbKeyResult apply_keyboard_key(std::string& text, KbLayer& layer,
                                      const char* key, const char* submit_label,
                                      size_t max_len) {
    if (!key || !key[0]) return KbKeyResult::None;
    if (submit_label && std::strcmp(key, submit_label) == 0) {
        return KbKeyResult::Submit;
    }
    if (std::strcmp(key, "Shift") == 0 || std::strcmp(key, "SHIFT") == 0 ||
        std::strcmp(key, "CAPS") == 0 || std::strcmp(key, "\xee\x87\xa4") == 0 ||
        std::strcmp(key, "\xee\x90\xa0") == 0) {
        if (layer == KbLayer::Lower) layer = KbLayer::ShiftOnce;
        else if (layer == KbLayer::ShiftOnce) layer = KbLayer::CapsLock;
        else layer = KbLayer::Lower;
        return KbKeyResult::LayerChanged;
    }
    if (std::strcmp(key, "123") == 0) {
        layer = KbLayer::Symbols;
        return KbKeyResult::LayerChanged;
    }
    if (std::strcmp(key, "ABC") == 0) {
        layer = KbLayer::Lower;
        return KbKeyResult::LayerChanged;
    }
    if (std::strcmp(key, "Del") == 0 || std::strcmp(key, "\xee\x82\xae") == 0) {
        if (text.empty()) return KbKeyResult::None;
        // UTF-8 safe single codepoint pop
        while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) {
            text.pop_back();
        }
        if (!text.empty()) text.pop_back();
        return KbKeyResult::TextChanged;
    }
    if (std::strcmp(key, "Space") == 0) {
        if (text.size() >= max_len) return KbKeyResult::None;
        text.push_back(' ');
        return KbKeyResult::TextChanged;
    }

    size_t klen = std::strlen(key);
    if (text.size() + klen > max_len) return KbKeyResult::None;
    text.append(key, klen);
    if (layer == KbLayer::ShiftOnce) {
        layer = KbLayer::Lower;
        return KbKeyResult::LayerChanged;
    }
    return KbKeyResult::TextChanged;
}

#ifndef AVOCADO_KEYBOARD_LOGIC_ONLY

struct KeyboardConfig {
    std::string title;
    std::string placeholder;
    std::string initial_text;
    std::string submit_label = "Done";
    bool password_mode = false;
    uint16_t max_length = 96;
    std::function<void(const std::string&)> on_submit;
    std::function<void()> on_cancel;
};

struct KeyboardFonts {
    const lv_font_t* ui_sm = nullptr;
    const lv_font_t* ui_md = nullptr;
    const lv_font_t* icon_sm = nullptr;
};

// Minimal, fast, E-Ink-optimized English QWERTY modal keyboard.
// Uses a single lv_buttonmatrix (1 LVGL widget instead of ~40 buttons) for instant partial
// redraws, zero animations, crisp 1px key borders, and optional password eye toggle.
class AvocadoKeyboard {
public:
    AvocadoKeyboard() = default;
    ~AvocadoKeyboard() { close(); }

    AvocadoKeyboard(const AvocadoKeyboard&) = delete;
    AvocadoKeyboard& operator=(const AvocadoKeyboard&) = delete;

    void open(const KeyboardConfig& cfg, const KeyboardFonts& fonts);
    void close();
    bool is_open() const { return backdrop_ != nullptr; }

    // Physical keyboard passthrough (for simulator laptop typing or BT HID keyboards)
    void handle_text_input(const std::string& utf8);
    void handle_backspace();
    void handle_enter();
    void handle_escape();

    const std::string& text() const { return text_; }
    KbLayer layer() const { return layer_; }

private:
    void rebuild_matrix();
    void sync_textarea();
    void submit();
    void cancel();

    KeyboardConfig cfg_;
    KeyboardFonts fonts_;
    std::string text_;
    KbLayer layer_ = KbLayer::Lower;
    bool show_password_ = false;

    // Storage for dynamic buttonmatrix map pointers (keeps submit_label alive cleanly)
    std::array<const char*, 64> map_{};
    std::array<lv_buttonmatrix_ctrl_t, 56> ctrl_{};

    lv_obj_t* backdrop_ = nullptr;
    lv_obj_t* textarea_ = nullptr;
    lv_obj_t* btnm_ = nullptr;
    lv_obj_t* eye_icon_ = nullptr;
};

#endif  // AVOCADO_KEYBOARD_LOGIC_ONLY

}  // namespace avocado

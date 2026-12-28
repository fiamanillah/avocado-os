#define AVOCADO_KEYBOARD_LOGIC_ONLY
#include "avocado/ui/avocado_keyboard.h"
#include "tests/test_common.h"

static void test_layers_and_auto_revert() {
    std::string txt;
    avocado::KbLayer lay = avocado::KbLayer::Lower;
    TEST_CHECK(avocado::apply_keyboard_key(txt, lay, "Shift", "Search", 16) == avocado::KbKeyResult::LayerChanged);
    TEST_CHECK(lay == avocado::KbLayer::ShiftOnce);
    TEST_CHECK(avocado::apply_keyboard_key(txt, lay, "H", "Search", 16) == avocado::KbKeyResult::LayerChanged);
    TEST_CHECK(txt == "H" && lay == avocado::KbLayer::Lower);
    TEST_CHECK(avocado::apply_keyboard_key(txt, lay, "i", "Search", 16) == avocado::KbKeyResult::TextChanged);
    TEST_CHECK(avocado::apply_keyboard_key(txt, lay, "Space", "Search", 16) == avocado::KbKeyResult::TextChanged);

    avocado::apply_keyboard_key(txt, lay, "Shift", "Search", 16);
    avocado::apply_keyboard_key(txt, lay, "SHIFT", "Search", 16);
    TEST_CHECK(lay == avocado::KbLayer::CapsLock);
    avocado::apply_keyboard_key(txt, lay, "W", "Search", 16);
    avocado::apply_keyboard_key(txt, lay, "I", "Search", 16);
    TEST_CHECK(txt == "Hi WI" && lay == avocado::KbLayer::CapsLock);

    avocado::apply_keyboard_key(txt, lay, "123", "Search", 16);
    TEST_CHECK(lay == avocado::KbLayer::Symbols);
    avocado::apply_keyboard_key(txt, lay, "@", "Search", 16);
    TEST_CHECK(txt == "Hi WI@");
    avocado::apply_keyboard_key(txt, lay, "Del", "Search", 16);
    TEST_CHECK(txt == "Hi WI");

    // UTF-8 3-byte Bangla pop
    txt += "\xe0\xa6\xac";
    avocado::apply_keyboard_key(txt, lay, "Del", "Search", 16);
    TEST_CHECK(txt == "Hi WI");
    TEST_CHECK(avocado::apply_keyboard_key(txt, lay, "Search", "Search", 16) == avocado::KbKeyResult::Submit);
}

static void test_icons_bounds_and_utf8_edge_cases() {
    // Empty backspace must be safe no-op
    std::string empty;
    avocado::KbLayer kl = avocado::KbLayer::Lower;
    TEST_CHECK(avocado::apply_keyboard_key(empty, kl, "Del", "Done", 32) == avocado::KbKeyResult::None);
    TEST_CHECK(empty.empty());

    // Max length guard
    std::string cap = "1234";
    TEST_CHECK(avocado::apply_keyboard_key(cap, kl, "5", "Search", 4) == avocado::KbKeyResult::None);
    TEST_CHECK(cap == "1234");

    // Lucide Shift / Caps / Backspace icon keycodes
    std::string kt = "ab";
    TEST_CHECK(avocado::apply_keyboard_key(kt, kl, "\xee\x87\xa4", "Done", 32) == avocado::KbKeyResult::LayerChanged);
    TEST_CHECK(kl == avocado::KbLayer::ShiftOnce);
    TEST_CHECK(avocado::apply_keyboard_key(kt, kl, "\xee\x87\xa4", "Done", 32) == avocado::KbKeyResult::LayerChanged);
    TEST_CHECK(kl == avocado::KbLayer::CapsLock);
    TEST_CHECK(avocado::apply_keyboard_key(kt, kl, "\xee\x90\xa0", "Done", 32) == avocado::KbKeyResult::LayerChanged);
    TEST_CHECK(kl == avocado::KbLayer::Lower);
    TEST_CHECK(avocado::apply_keyboard_key(kt, kl, "\xee\x82\xae", "Done", 32) == avocado::KbKeyResult::TextChanged);
    TEST_CHECK(kt == "a");

    // 4-byte emoji UTF-8 pop
    kt += "\xf0\x9f\x93\x96";
    TEST_CHECK(avocado::apply_keyboard_key(kt, kl, "Del", "Done", 32) == avocado::KbKeyResult::TextChanged);
    TEST_CHECK(kt == "a");
}

int main() {
    TEST_CASE("layers_and_auto_revert", test_layers_and_auto_revert);
    TEST_CASE("icons_bounds_and_utf8_edge_cases", test_icons_bounds_and_utf8_edge_cases);
    return avocado::test::finish("test_keyboard");
}

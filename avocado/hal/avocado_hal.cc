#include "avocado/hal/avocado_hal.h"

namespace avocado {

const char* hardware_key_name(HardwareKey key) {
    switch (key) {
        case HardwareKey::Power: return "Power (Side P1.7)";
        case HardwareKey::Boot: return "Boot / AI (Side)";
        case HardwareKey::VolumeUp: return "Volume + (Side P1.0)";
        case HardwareKey::VolumeDown: return "Volume - (Side P1.1)";
        case HardwareKey::BezelPrev: return "Bezel Left";
        case HardwareKey::BezelHome: return "Bezel Home";
        case HardwareKey::BezelNext: return "Bezel Right";
        case HardwareKey::BlePrev: return "BLE Prev";
        case HardwareKey::BleNext: return "BLE Next";
        case HardwareKey::ScreenshotCombo: return "Screenshot (Vol+ + Vol-)";
        default: return "Unknown";
    }
}

}  // namespace avocado

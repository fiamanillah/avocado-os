# ESP32-S31 Hardware Overlay Mapping (`470-global`)

Every portable module under `avocado/` talks only to `avocado::Hal` (`avocado/hal/avocado_hal.h`).
In Stage 6, the ESP32-S31 glue layer maps each HAL method directly to CloudZao's verified drivers:

| `avocado::Hal` Method | Metalio E-Ink 4 Plus Upstream Driver |
| :--- | :--- |
| `set_frontlight()` | Dual PWM Cool/Warm channels in `boards/metalio-e-ink4-plus/` |
| `request_full_refresh()` / `set_refresh_mode()` | EPDiy + TI `TPS65185` PMIC (`main/ui/` + `boards/metalio-e-ink4-plus/`) |
| `set_wifi_enabled()` | `components/esp-wifi-connect/wifi_station.cc` (strictly OFF when idle) |
| `set_bt_audio_mode()` | UART1 GPIO 39/38 AT protocol (`AT+MODE=1/2/4` in `boards/common/audio/bluetooth/`) |
| `set_ble_pager_enabled()` | `main/boards/common/bluetooth/` (NimBLE; full stack de-init when OFF) |
| `audio_open/queue_pcm/stop()` | `bt_audio_codec.cc` (I2S slave 16 kHz) |
| `get_time()` / `set_time()` | `PCF8563` hardware RTC over I2C |
| `get_battery()` | TI `BQ27220` fuel gauge (I2C `0x55`) + `CX25601N` charger (`0x6B`) |
| `trigger_haptic()` | Onboard vibration motor driver |
| `enter_sleep()` / `power_off()` | `main/sysmgmt/power/policy/` + TCA9555 `P1.3` (`PWR_KEY_PULSE`) |
| `http_request()` / `http_download_file()` | ESP-IDF `esp_http_client` + mbedTLS cert bundle + chunked progress callback |
| `set_accel_mode()` / `poll_accel_gesture()` | `SC7A20H` accelerometer (`boards/common/sensor/sc7a20h/`) — Tilt Page-Turn ONLY; pedometer/speedometer permanently disabled |
| `get_ota_info()` / `ota_apply_file()` | `esp_ota_ops` dual 5 MB `ota_0`/`ota_1` (`16m.csv`) with `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` |
| Web Transfer (Hotspot / LAN + Web OTA) | Reuses upstream `main/business/transfer/ap_transfer.cc` + `/api/ota` |

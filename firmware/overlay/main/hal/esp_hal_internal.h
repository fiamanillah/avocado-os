#pragma once

#include "avocado_esp_hal.h"
#include "avocado/core/avocado_util.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <driver/uart.h>
#include <esp_app_desc.h>
#include <esp_app_format.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_ota_ops.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>

#include "boards/common/audio/bluetooth/bluetooth_audio.h"
#include "boards/common/audio/bluetooth/bt_audio_codec.h"
#include "boards/common/audio/bluetooth/simple_uart.hpp"
#include "boards/common/bluetooth/ble_page_turner.h"
#include "boards/common/display/epdiy/panel/epd_board_adapter.h"
#include "boards/common/display/frontlight.h"
#include "boards/common/display/panel_calibration_storage.h"
#include "boards/common/haptics/vibration.h"
#include "boards/common/input/input.h"
#include "boards/common/input/buttons/io_expander/expander_button_input.h"
#include "boards/common/input/touch/ft6336u/touch_input.h"
#include "boards/common/power/battery_gauge/battery_gauge.h"
#include "boards/common/power/cx25601n/charger_control.h"
#include "boards/common/power/cx25601n/cx25601n.h"
#include "boards/common/power/power_hw.h"
#include "boards/common/rtc/pcf8563/pcf8563.h"
#include "boards/common/sensor/sc7a20h/accelerometer.h"
#include "boards/common/storage/sd_access.h"
#include "boards/common/storage/sdmmc/sdmmc_storage.h"
#include "boards/common/storage/usb_virtual_disk.h"
#include "boards/common/storage/wifi_config_storage.h"
#include "business/diagnostics/panel_vcom.h"
#include "config.h"
#include "infra/network/time/ntp_server.h"
#include "infra/network/wifi_radio.h"
#include "infra/tasks/task_create.h"
#include "infra/time/time_service.h"
#include "sysmgmt/power/policy/power_policy.h"
#include "ui/common/drawing/adapter/epd_refresh.h"
#include "ui/common/drawing/adapter/epdiy/lv_adapter_epdiy.h"
#include "ui/common/drawing/display.h"
#include "ui/common/drawing/display_orient.h"
#include "ui/common/drawing/rendering/epd_content_policy.h"
#include "ui/common/drawing/rendering/epd_reader_aa.h"
#include "ui/common/runtime/input/touch_lock.h"
#include "wifi_scan_lease.h"
#include "wifi_station.h"
#include "ssid_manager.h"


namespace avocado::esp_hal_internal {

inline constexpr const char* kTag = "AvocadoHAL";
inline constexpr size_t kMaxPcmFifoSamples = 65536;  // ~128 KB PSRAM ring (~4.1 s @ 16 kHz)
inline constexpr size_t kMaxRecFifoSamples = 16384;  // ~32 KB bounded 16 kHz mono mic FIFO (~1 s)
inline constexpr size_t kHttpDownloadChunkBytes = 16384;

extern std::atomic<bool> s_preserve_sleep_on_poweroff;
extern std::atomic<bool> s_rtc_alarm_armed_flag;

}  // namespace avocado::esp_hal_internal

extern void AvocadoEnsureBlePagerInit();
extern bool AvocadoIsBlePagerInited();
extern void AvocadoSetBlePagerActive(bool active);
extern bool AvocadoIsBlePagerActive();
extern bool AvocadoTriggerBleScan();
extern bool TouchUiFingerIsDown();
extern bool TouchUiHasPendingEdges();
extern int AvocadoGetCachedFactoryVcomMv();
extern void AvocadoSetVcomManualOverride(bool manual);

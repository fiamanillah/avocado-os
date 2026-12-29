/**
 * @file metalio_e_ink4_plus_board.cc
 * @brief Lean Wi-Fi-only board bring-up for Metalio E-Ink 4 Plus (Avocado OS).
 *        Retains all proven silicon drivers (EPDiy, TPS65185, FT6336U, PCA9555,
 *        BQ27220, CX25601N, YX6016N frontlight, PCF8563, SC7A20H, SDMMC, Wi-Fi,
 *        on-demand BT audio) with Camera, Cellular/NT26, and log-spam monitors removed.
 */
#include <algorithm>
#include <atomic>
#include <vector>

#include <esp_log.h>

#include "boards/common/audio/bluetooth/bluetooth_audio.h"
#include "boards/common/audio/bluetooth/bt_audio_codec.h"
#include "boards/common/board/wifi_board.h"
#include "boards/common/bus/i2c/shared_i2c_bus.h"
#include "boards/common/display/epdiy/epd_panel.h"
#include "boards/common/display/epdiy/panel/epd_board_adapter.h"
#include "boards/common/display/frontlight.h"
#include "boards/common/display/panel_calibration_storage.h"
#include "boards/common/haptics/vibration.h"
#include "boards/common/input/buttons/io_expander/expander_button_input.h"
#include "boards/common/input/touch/ft6336u/touch_firmware.h"
#include "boards/common/input/touch/ft6336u/touch_input.h"
#include "boards/common/power/battery_gauge/battery_gauge.h"
#include "boards/common/power/cx25601n/charger_control.h"
#include "boards/common/power/power_hw.h"
#include "boards/common/rtc/pcf8563/rtc_service.h"
#include "boards/common/sensor/sc7a20h/accelerometer.h"
#include "boards/common/storage/sdmmc/sdmmc_storage.h"
#include "boards/common/storage/wifi_config_storage.h"
#include "business/diagnostics/panel_vcom.h"
#include "config.h"
#include "infra/network/time/ntp_server.h"
#include "infra/storage/settings.h"
#include "infra/tasks/task_create.h"
#include "infra/time/time_service.h"
#include "sysmgmt/power/policy/power_policy.h"
#include "ui/common/drawing/adapter/epd_refresh.h"
#include "ui/common/drawing/adapter/epdiy/display_setup.h"
#include "ui/common/drawing/rendering/panel_vcom_notice.h"

#define TAG "MetalioEInk4Plus"

extern void AvocadoDispatchBtUartRx(const std::vector<uint8_t>& data);
extern void AvocadoRequestFullRefresh();

namespace {

std::atomic<int> s_factory_vcom_mv{0};
std::atomic<bool> s_factory_vcom_dirty{false};
std::atomic<bool> s_factory_probe_done_dirty{false};
std::atomic<bool> s_vcom_manual_override{false};

int NormalizeVcomMv(int mv) {
    const int rounded = ((mv >= 0 ? mv + 5 : mv - 5) / 10) * 10;
    return std::clamp(rounded, -EPD_VCOM_MAX_MV, -EPD_VCOM_MIN_MV);
}

bool IsValidFactoryVcomMv(int mv) {
    return mv <= -EPD_VCOM_MIN_MV && mv >= -EPD_VCOM_MAX_MV && (mv % 10 == 0);
}

void SharedBtUartObserver(const std::vector<uint8_t>& data) {
    PanelCalibrationStorageOnUartData(data);
    AvocadoDispatchBtUartRx(data);
}

void SubscribeAccelIrq() {
    epd_board_adapter_gpio2_irq_subscribe(xTaskGetCurrentTaskHandle());
}

bool ApplyFactoryVcom(int mv) {
    if (!IsValidFactoryVcomMv(mv)) {
        return false;
    }
    const int safe_mv = NormalizeVcomMv(mv);
    s_factory_vcom_mv.store(safe_mv, std::memory_order_release);
    // Defer NVS write to internal-DRAM task (panel_vcom worker runs on PSRAM stack).
    s_factory_vcom_dirty.store(true, std::memory_order_release);
    s_factory_probe_done_dirty.store(true, std::memory_order_release);
    ESP_LOGW(TAG, "Factory panel VCOM read: %d mV", safe_mv);
    if (s_vcom_manual_override.load(std::memory_order_acquire)) {
        return true;
    }
    const bool ok = EpdSetVcomMv(safe_mv);
    if (ok) {
        AvocadoRequestFullRefresh();
    }
    return ok;
}

bool EnableSavedBlackDepth() {
    if (BluetoothAudio_ModeReady()) {
        // BT chip was responsive at AT+MODE=1, so slot 470 has no valid record on this unit.
        s_factory_probe_done_dirty.store(true, std::memory_order_release);
    }
    const int cached = s_factory_vcom_mv.load(std::memory_order_acquire);
    if (IsValidFactoryVcomMv(cached)) {
        return EpdSetVcomMv(cached);
    }
    return EpdSetVcomMv(-1600);
}

FrontlightCct NormalizeFrontlightCct(int value) {
    if (value < static_cast<int>(FrontlightCct::kWarm) || value > static_cast<int>(FrontlightCct::kOff)) {
        return FrontlightCct::kOff;
    }
    return static_cast<FrontlightCct>(value);
}

void ApplySavedFrontlight() {
    auto& fl = Frontlight::GetInstance();
    Settings settings("frontlight", false);
    const FrontlightCct cct =
        NormalizeFrontlightCct(static_cast<int>(settings.GetInt("cct", static_cast<int>(FrontlightCct::kOff))));
    fl.SetCct(cct);
    fl.RestoreBrightness();
}

}  // namespace

int AvocadoGetCachedFactoryVcomMv() {
    const int mv = s_factory_vcom_mv.load(std::memory_order_acquire);
    return IsValidFactoryVcomMv(mv) ? mv : 0;
}

void AvocadoSetVcomManualOverride(bool manual) {
    s_vcom_manual_override.store(manual, std::memory_order_release);
}

void AvocadoFlushFactoryVcomCache() {
    const bool vcom_dirty = s_factory_vcom_dirty.exchange(false, std::memory_order_acq_rel);
    const bool probe_dirty = s_factory_probe_done_dirty.exchange(false, std::memory_order_acq_rel);
    if (!vcom_dirty && !probe_dirty) {
        return;
    }
    const int mv = s_factory_vcom_mv.load(std::memory_order_acquire);
    Settings settings("panel_cal", true);
    if (vcom_dirty && IsValidFactoryVcomMv(mv)) {
        settings.SetInt("vcom_mv", mv);
    }
    settings.SetInt("probe_done", 1);
    settings.Commit();
    ESP_LOGW(TAG, "Cached panel_cal to NVS (vcom_mv=%d probe_done=1)", IsValidFactoryVcomMv(mv) ? mv : 0);
}

class MetalioEInk4PlusBoard : public WifiBoard {
public:
    MetalioEInk4PlusBoard() {
        if (!EpdPanel_Init()) {
            ESP_LOGE(TAG, "epd init fail");
            return;
        }
        SdmmcStorage_Init();
        if (!TouchFirmware_UpgradeOnBoot()) {
            ESP_LOGW(TAG, "touch upgrade skipped; continuing with touch probe");
        }
        static const power_i2c_t s_power_bus = {I2C_NUM_1, shared_i2c_bus_lock, shared_i2c_bus_unlock,
                                               shared_i2c_bus_device_locked};
        FirmwareCreateTask(
            [](void* arg) {
                (void)BatteryGauge::GetInstance().Begin(static_cast<const power_i2c_t*>(arg));
                vTaskDelete(nullptr);
            },
            "bq_init", 4096, const_cast<power_i2c_t*>(&s_power_bus), 2, nullptr, 0, 0);
        ChargerControl_Init(&s_power_bus, "charger", "current_ma");

        auto& fl = Frontlight::GetInstance();
        fl.Init(FL_COOL_PIN, FL_WARM_PIN);
        fl.SetOutputDeferred(false);
        ApplySavedFrontlight();

        NtpServer::GetInstance().Initialize();
        RtcService_Init();
        Accelerometer_Init(&s_power_bus, SubscribeAccelIrq);
        Accelerometer_SetReadingTracking(false, false);
        touch_input_init();
        display_ = DisplaySetup_Create(/*cellular_hardware=*/false);

        if (epd_board_adapter_ioexp_ok()) {
            Vibration_Init({
                .drive = VibrationDrive::Pwm,
                .output = VibrationOutput::ExpandedPin,
                .gpio = GPIO_NUM_NC,
                .active_high = true,
                .write_expanded = epd_board_adapter_motor_set,
                .feedback_pulse_ms = BOARD_VIBRATION_FEEDBACK_PULSE_MS,
                .pulse_ms = VIBRATION_MOTOR_PULSE_MS,
            });
        }
        WifiConfigStorage_Init();
        ExpanderButtonInput_Init();
        PowerPolicy::GetInstance().Init(this);

        if (display_ != nullptr) {
            DisplaySetup_SetSystemReady(display_);
        }
        int cached_vcom = 0;
        int probe_done = 0;
        {
            Settings cal_settings("panel_cal", false);
            cached_vcom = static_cast<int>(cal_settings.GetInt("vcom_mv", 0));
            probe_done = static_cast<int>(cal_settings.GetInt("probe_done", 0));
        }
        if (IsValidFactoryVcomMv(cached_vcom)) {
            s_factory_vcom_mv.store(cached_vcom, std::memory_order_release);
            EpdSetVcomMv(cached_vcom);
            ESP_LOGW(TAG, "Applied cached factory VCOM: %d mV (BT/PanelVcom skipped)", cached_vcom);
        } else if (probe_done != 0) {
            EpdSetVcomMv(-1600);
            ESP_LOGW(TAG, "Factory VCOM already probed (using -1600 mV; BT/PanelVcom skipped)");
        } else {
            // First boot only: bring up BT rail + UART1 so PanelVcomInit can read AT+RDATA=470.
            // Note: never send AT+MODE=4 on this board (dead UART until rail reset).
            if (!epd_board_adapter_bt_rail_is_on()) {
                epd_board_adapter_bt_rail_set(true);
                vTaskDelay(pdMS_TO_TICKS(80));
            }
            epd_board_adapter_audio_route_set(false);
            BluetoothAudio_Init({UART_NUM_1, false, epd_board_adapter_pa_set, SharedBtUartObserver,
                                 "METALIO-E-INK4-PLUS"},
                                nullptr);
            PanelVcomInit({ApplyFactoryVcom, EpdGetVcomMv, UiNotifyPanelVcom, EnableSavedBlackDepth});
        }
        ESP_LOGI(TAG, "board ready (Wi-Fi only, no camera/cellular): display=%s sd=%s gauge=%s",
                 display_ ? "ok" : "FAIL", SdmmcStorage_Ok() ? "ok" : "FAIL",
                 BatteryGauge::GetInstance().IsReady() ? "ok" : "N/A");
    }

    void OnNetworkTimeSynced() override {
        TimeServiceStoreRtc();
    }

    Display* GetDisplay() override { return display_; }

    AudioCodec* GetAudioCodec() override {
        static BTAudioCodecDuplex audio_codec(AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE, AUDIO_I2S_BCLK,
                                              AUDIO_I2S_WS, AUDIO_I2S_DOUT, AUDIO_I2S_DIN);
        return &audio_codec;
    }

    bool GetBatteryLevel(int& level, bool& charging, bool& discharging) override {
        return BatteryGauge::GetInstance().GetCachedBatteryLevel(level, charging, discharging);
    }

    void SetVibration(bool on) override { Vibration_Set(on); }
    esp_err_t TouchEnterSleep() override {
        touch_input_set_hibernate(true);
        return ESP_OK;
    }
    esp_err_t TouchWakeByReset() override {
        touch_input_set_hibernate(false);
        return ESP_OK;
    }

private:
    Display* display_ = nullptr;
};

DECLARE_BOARD(MetalioEInk4PlusBoard);

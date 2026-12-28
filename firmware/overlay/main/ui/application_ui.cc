/**
 * @file application_ui.cc
 * @brief Minimal LvAdapterEpdiy host bridge for Avocado OS (replaces legacy CloudZao/Monoleaf UI screens).
 */
#include <lvgl.h>

#include "ui/application_ui.h"
#include "ui/apps/cloud/cloud_screen.h"
#include "ui/common/drawing/adapter/lv_adapter_display.h"
#include "ui/common/runtime/display_ui.h"
#include "ui/common/runtime/page_lifecycle.h"
#include "ui/common/runtime/screen_common_nav.h"
#include "boards/common/board/dual_network_board.h"
#include "business/app_store/app_camera_preview.h"
#include "business/app_store/app_files.h"
#include "business/app_store/app_network.h"
#include "business/conversation/activation_polling.h"
#include "business/conversation/conversation_presentation.h"
#include "business/diagnostics/aging_test.h"
#include "business/diagnostics/log_upload.h"
#include "business/network/network_settings.h"
#include "business/network/wifi_setup.h"
#include "business/telephony/phone_call.h"
#include "sysmgmt/power/standby_presentation.h"
#include "sysmgmt/update/update_presentation.h"

namespace {

lv_obj_t* CreateAvocadoHostScreen() {
    lv_obj_t* scr = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scr, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    return scr;
}

lv_obj_t* CreateStartupPage(bool /*touch_ready*/, bool /*defer_restore*/, bool /*cellular_hardware*/,
                            DisplayUiScreenFactory& pending) {
    pending = nullptr;
    return CreateAvocadoHostScreen();
}

void NoopPrepare() {}
bool PreparePowerOffOk() { return true; }
bool IsWaveVisible() { return false; }

}  // namespace

UiAppInfo UiGetAppInfo(UiAppId /*id*/) { return {}; }
bool UiOpenApp(UiAppId /*id*/) { return false; }

void UiInitializeApplications() {
    DisplayUiConfigure({CreateStartupPage, PreparePowerOffOk, IsWaveVisible});
    ScreenConfigureNavigation({CreateAvocadoHostScreen, NoopPrepare, StandbyPresentation::IsActive,
                               NoopPrepare, NoopPrepare});
}

void UiLoadApplicationPreferences() {}

void UiRollbackPowerOff() {
    if (StandbyPresentation::IsActive()) {
        StandbyPresentation::FinishWake();
    }
    if (auto* display = LVAdapterDisplay::Instance()) {
        display->CancelPowerOff();
    }
}

void UiPrepareStandbyOverlay() {
    UiPageLifecycle::NotifyPower(UiPagePowerEvent::PrepareOverlay);
    if (auto* display = LVAdapterDisplay::Instance()) {
        display->PrepareWallpaperOverlay();
    }
}

void UiPauseStandbyApplications() {
    UiPageLifecycle::NotifyPower(UiPagePowerEvent::PauseApplications);
}

void UiPauseStandbyViews() {
    UiPageLifecycle::NotifyPower(UiPagePowerEvent::PauseViews);
    if (auto* display = LVAdapterDisplay::Instance()) {
        display->PauseStandbyBackgroundWork();
    }
}

void UiResumeStandbyCalibration() {
    UiPageLifecycle::NotifyPower(UiPagePowerEvent::ResumeCalibration);
}

void UiResumeStandbyApplications() {
    UiPageLifecycle::NotifyPower(UiPagePowerEvent::ResumeApplications);
}

void UiResumeStandbyViews() {
    UiPageLifecycle::NotifyPower(UiPagePowerEvent::ResumeViews);
    if (auto* display = LVAdapterDisplay::Instance()) {
        display->ResumeStandbyBackgroundWork();
    }
}

void UiPauseWallpaperDecode(bool paused) {
    UiPageLifecycle::NotifyPower(paused ? UiPagePowerEvent::PauseImages : UiPagePowerEvent::ResumeImages);
}

void UiFinishStandbyResume() {
    UiPageLifecycle::NotifyPower(UiPagePowerEvent::FinishResume);
}

void UiStopTransferForStandby() {
    UiPageLifecycle::NotifyPower(UiPagePowerEvent::StopTransfers);
}

bool OtaUpgradeScreen::IsActive() {
    return false;
}

// --- Minimal stubs for stripped Camera, Cellular, and legacy CloudZao modules ---
bool AppCameraPreviewBusy() { return false; }
bool AppNetworkBusy() { return false; }
bool AppFilesBusy() { return false; }
void LogUploadCancel() {}
bool AgingTestIsActive() { return false; }
bool ConversationPresentation::IsActive() { return false; }
void ConversationPresentation::RequestOpen() {}
ActivationPolling& ActivationPolling::GetInstance() {
    static ActivationPolling inst;
    return inst;
}
bool ActivationPolling::IsPaused() const { return false; }
void ActivationPolling::RequestCheck() {}
std::string ActivationPolling::Code() { return {}; }
bool ActivationPolling::HasCode() { return false; }
PhoneCallSnapshot PhoneCallGetSnapshot() { return {}; }
void PhoneCallHangup() {}
void CloudScreen::StopTransfer() {}
void CloudScreen::ParkApForStandby() {}
bool WifiSetupIsClosed() { return true; }
void WifiSetupCloseCurrent(bool /*resume_station*/) {}
bool NetworkSettingsResult::Pending() const { return false; }
NetworkSettingsRequest NetworkSettingsCurrent() { return nullptr; }
NetworkType NetworkSettingsCurrentType() { return NetworkType::WIFI; }
bool NetworkSettingsSupportsCellular() { return false; }
bool NetworkSettingsSupportsSim() { return false; }
bool NetworkCellularIsEnabled() { return false; }
NetworkSwitchState NetworkCellularGetSwitchState() { return NetworkSwitchState::kIdle; }
NetworkSwitchState NetworkWifiGetSwitchState() { return NetworkSwitchState::kIdle; }
int NetworkSettingsSimSlot() { return 0; }

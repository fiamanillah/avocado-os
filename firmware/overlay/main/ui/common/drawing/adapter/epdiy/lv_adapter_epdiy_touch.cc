/**
 * @file lv_adapter_epdiy_touch.cc
 * @brief Clean Avocado OS FT6336U touch + top-edge QuickBar swipe + 3 bezel keys.
 *        Zero CloudZao ScreenFrontlightShow / ScreenHandleHorizontalSwipe / VkKey interference.
 */
#include <atomic>
#include <cstdlib>
#include <mutex>
#include <esp_timer.h>
#include <lvgl.h>

#include "boards/common/input/touch/ft6336u/touch_input.h"
#include "config.h"
#include "lv_adapter_epdiy_touch.h"
#include "sysmgmt/power/policy/power_policy.h"
#include "sysmgmt/power/standby_presentation.h"
#include "ui/common/drawing/display_orient.h"
#include "ui/common/runtime/input/touch_lock.h"

// Implemented in app_main.cc / lv_adapter_epdiy.cc
extern void AvocadoPostBezelKey(int key_idx, bool long_press);
extern void AvocadoPostBezelKeyEvent(int key_idx, int press_type);
extern "C" bool AvocadoBezelHasDoubleBinding(int key_idx);
extern "C" bool AvocadoBezelHasHoldBinding(int key_idx);
extern void AvocadoOnTopSwipeDown();
extern void LvAdapterEpdiy_WakeTick();

namespace {

// Bezel key indices matching avocado::HardwareKey (BezelPrev=0, BezelHome=1, BezelNext=2)
int HitBezelKey(int raw_x, int raw_y) {
    if (raw_y < TOUCH_VK_Y - TOUCH_VK_TOL || raw_y > TOUCH_VK_Y + TOUCH_VK_TOL) {
        return -1;
    }
    if (std::abs(raw_x - TOUCH_VK_PREV_X) <= TOUCH_VK_TOL) return 0;
    if (std::abs(raw_x - TOUCH_VK_HOME_X) <= TOUCH_VK_TOL) return 1;
    if (std::abs(raw_x - TOUCH_VK_NEXT_X) <= TOUCH_VK_TOL) return 2;
    return -1;
}

bool MapLogicalToUi(int lx, int ly, int* ux, int* uy) {
    int x = 0, y = 0;
    DisplayUiTouchToLogical(lx + DISPLAY_TOUCH_OFFSET_X, ly + DISPLAY_TOUCH_OFFSET_Y, &x, &y);
    if (x < 0 || x >= DisplayUiLogW() || y < 0 || y >= DisplayUiLogH()) {
        return false;
    }
    *ux = x;
    *uy = y;
    return true;
}

int s_bezel_held = -1;
int64_t s_bezel_down_us = 0;
bool s_bezel_long_fired = false;
bool s_bezel_down_fired = false;
std::mutex s_bezel_dbl_mu;
esp_timer_handle_t s_bezel_dbl_timer = nullptr;
int s_bezel_dbl_pending = -1;
std::atomic<bool> s_finger_down{false};
std::atomic<bool> s_touch_cancelled{false};
std::atomic<bool> s_touch_locked{false};

void OnBezelDoubleTimeout(void* /*arg*/) {
    int pending = -1;
    {
        std::lock_guard<std::mutex> lk(s_bezel_dbl_mu);
        pending = s_bezel_dbl_pending;
        s_bezel_dbl_pending = -1;
    }
    if (pending >= 0) {
        AvocadoPostBezelKey(pending, false);
    }
}

void CancelPendingBezelDouble(bool flush_pending_as_short) {
    int pending = -1;
    {
        std::lock_guard<std::mutex> lk(s_bezel_dbl_mu);
        if (s_bezel_dbl_timer) {
            esp_timer_stop(s_bezel_dbl_timer);
        }
        pending = s_bezel_dbl_pending;
        s_bezel_dbl_pending = -1;
    }
    if (flush_pending_as_short && pending >= 0) {
        AvocadoPostBezelKey(pending, false);
    }
}

void ScheduleBezelDoubleOrShort(int idx) {
    if (!AvocadoBezelHasDoubleBinding(idx)) {
        AvocadoPostBezelKey(idx, false);
        return;
    }
    std::lock_guard<std::mutex> lk(s_bezel_dbl_mu);
    if (!s_bezel_dbl_timer) {
        esp_timer_create_args_t args{};
        args.callback = OnBezelDoubleTimeout;
        args.arg = nullptr;
        args.dispatch_method = ESP_TIMER_TASK;
        args.name = "bezel_dbl";
        args.skip_unhandled_events = true;
        if (esp_timer_create(&args, &s_bezel_dbl_timer) != ESP_OK) {
            s_bezel_dbl_timer = nullptr;
            AvocadoPostBezelKey(idx, false);
            return;
        }
    }
    esp_timer_stop(s_bezel_dbl_timer);
    s_bezel_dbl_pending = idx;
    if (esp_timer_start_once(s_bezel_dbl_timer, 130000) != ESP_OK) {
        s_bezel_dbl_pending = -1;
        AvocadoPostBezelKey(idx, false);
    }
}

uint32_t OnTouchSample(touch_input_sample_state_t state, int raw_x, int raw_y, int /*lx*/, int /*ly*/) {
    const bool pressed = (state == TouchInputSamplePressed);
    PowerPolicy::GetInstance().NotifyTouchPressed(pressed);

    if (!pressed) {
        const bool cancelled = (state == TouchInputSampleCancelled);
        if (cancelled) {
            s_touch_cancelled.store(true, std::memory_order_release);
            CancelPendingBezelDouble(false);
        }
        if (s_bezel_held >= 0) {
            if (s_bezel_long_fired) {
                if (s_bezel_held == 0 || s_bezel_held == 2) {
                    AvocadoPostBezelKeyEvent(s_bezel_held, /*HoldRelease=*/4);
                }
            } else if (!cancelled && !s_bezel_down_fired) {
                ScheduleBezelDoubleOrShort(s_bezel_held);
            }
            s_bezel_held = -1;
            s_bezel_down_us = 0;
            s_bezel_long_fired = false;
            s_bezel_down_fired = false;
        }
        touch_input_set_ui_suppress(false);
        s_finger_down.store(false, std::memory_order_relaxed);
        LvAdapterEpdiy_WakeTick();
        return 0;
    }

    const int bk = HitBezelKey(raw_x, raw_y);
    if (s_bezel_held < 0 && !s_finger_down.load(std::memory_order_relaxed) && bk >= 0) {
        PowerPolicy::GetInstance().NotifyUserActivity();
        int pending = -1;
        {
            std::lock_guard<std::mutex> lk(s_bezel_dbl_mu);
            pending = s_bezel_dbl_pending;
            if (pending >= 0) {
                if (s_bezel_dbl_timer) esp_timer_stop(s_bezel_dbl_timer);
                s_bezel_dbl_pending = -1;
            }
        }
        s_bezel_held = bk;
        s_bezel_down_us = esp_timer_get_time();
        s_bezel_long_fired = false;
        s_bezel_down_fired = false;
        touch_input_set_ui_suppress(true);
        if (pending == bk) {
            // Second tap within 190ms fires Double immediately on touch-down.
            s_bezel_down_fired = true;
            AvocadoPostBezelKeyEvent(bk, /*Double=*/2);
        } else {
            if (pending >= 0) {
                AvocadoPostBezelKey(pending, false);
            }
            if (!AvocadoBezelHasDoubleBinding(bk) && !AvocadoBezelHasHoldBinding(bk)) {
                // Single-action bezel key fires immediately on press-down (0 ms release lag).
                s_bezel_down_fired = true;
                AvocadoPostBezelKey(bk, false);
            }
        }
        return 0;
    }
    if (s_bezel_held >= 0) {
        PowerPolicy::GetInstance().NotifyUserActivity();
        touch_input_set_ui_suppress(true);
        const int64_t held_ms = (esp_timer_get_time() - s_bezel_down_us) / 1000LL;
        if (!s_bezel_down_fired && !s_bezel_long_fired && held_ms >= 450) {
            s_bezel_long_fired = true;
            if (s_bezel_held == 0 || s_bezel_held == 2) {
                AvocadoPostBezelKeyEvent(s_bezel_held, /*HoldStart=*/3);
            } else {
                AvocadoPostBezelKey(s_bezel_held, true);
            }
        }
        return 0;
    }

    if (s_touch_locked.load(std::memory_order_acquire)) {
        // Keep FT6336U active for the 3 bottom capacitive bezel keys while ignoring display touches/swipes.
        touch_input_set_ui_suppress(true);
        s_finger_down.store(false, std::memory_order_relaxed);
        return 0;
    }

    PowerPolicy::GetInstance().NotifyUserActivity();
    touch_input_set_ui_suppress(false);
    s_finger_down.store(true, std::memory_order_relaxed);
    LvAdapterEpdiy_WakeTick();
    return 0;
}

}  // namespace

// Minimal compatibility shims expected by retained upstream runtime/haptics
void TouchLockSet(bool locked) {
    if (s_touch_locked.exchange(locked, std::memory_order_acq_rel) != locked && locked) {
        s_finger_down.store(false, std::memory_order_relaxed);
        s_touch_cancelled.store(true, std::memory_order_release);
    }
}
bool TouchLockIsOn() { return s_touch_locked.load(std::memory_order_acquire); }
bool TouchUiFingerIsDown() { return s_finger_down.load(std::memory_order_relaxed); }
bool TouchUiHasPendingEdges() { return touch_input_has_pending_edges(); }

void LvAdapterEpdiy_TouchBind(void) {
    touch_input_set_sample_cb(OnTouchSample);
    auto discard = [](lv_event_t*) {
        touch_input_discard_pending();
        s_touch_cancelled.store(true, std::memory_order_release);
    };
    lv_display_add_event_cb(lv_display_get_default(), discard, LV_EVENT_SCREEN_LOAD_START, nullptr);
    lv_display_add_event_cb(lv_display_get_default(), discard, LV_EVENT_INDEV_RESET, nullptr);
}

void LvAdapterEpdiy_TouchReadCb(lv_indev_t* indev, lv_indev_data_t* data) {
    static bool top_tracking = false;
    static bool top_consumed = false;
    static int start_x = 0, start_y = 0;

    if (s_touch_cancelled.exchange(false, std::memory_order_acq_rel)) {
        lv_indev_reset(indev, nullptr);
        top_tracking = false;
        top_consumed = false;
    }

    touch_input_point_t p = {};
    const bool pressed = touch_input_read(&p);
    if (StandbyPresentation::IsActive() || s_touch_locked.load(std::memory_order_acquire)) {
        top_tracking = false;
        top_consumed = false;
        data->state = LV_INDEV_STATE_RELEASED;
        data->continue_reading = touch_input_has_pending_edges();
        return;
    }

    int ux = 0, uy = 0;
    const bool in_bounds = MapLogicalToUi(p.x, p.y, &ux, &uy);

    if (pressed && in_bounds && !top_tracking) {
        int sx = ux, sy = uy;
        MapLogicalToUi(p.start_x, p.start_y, &sx, &sy);
        if (sy <= 64) {
            top_tracking = true;
            top_consumed = false;
            start_x = sx;
            start_y = sy;
        }
    }

    if (pressed && top_tracking && !top_consumed && in_bounds) {
        const int dy = uy - start_y;
        const int dx = std::abs(ux - start_x);
        if (dy >= 64 && dy > 2 * dx) {
            top_consumed = true;
            lv_indev_wait_release(indev);
        }
    }

    if (in_bounds) {
        data->point.x = static_cast<lv_coord_t>(ux);
        data->point.y = static_cast<lv_coord_t>(uy);
    }

    if (!pressed) {
        const bool fire_quickbar = top_consumed;
        top_tracking = false;
        top_consumed = false;
        data->state = LV_INDEV_STATE_RELEASED;
        data->continue_reading = touch_input_has_pending_edges();
        if (fire_quickbar) {
            AvocadoOnTopSwipeDown();
        }
        return;
    }

    if (top_consumed) {
        data->state = LV_INDEV_STATE_RELEASED;
        data->continue_reading = touch_input_has_pending_edges();
        return;
    }

    data->state = in_bounds ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->continue_reading = touch_input_has_pending_edges();
}

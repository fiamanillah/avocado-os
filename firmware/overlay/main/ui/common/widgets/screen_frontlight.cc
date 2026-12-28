/**
 * @file screen_frontlight.cc
 * @brief Disabled stub — CloudZao's legacy top-swipe quick settings panel is removed in Avocado OS.
 */
#include "ui/common/widgets/screen_frontlight.h"

void ScreenFrontlightShow() {}
void ScreenFrontlightHide() {}
bool ScreenFrontlightIsVisible() { return false; }
bool ScreenFrontlightOwnsDrag(int /*x*/, int /*y*/) { return false; }
void ScreenFrontlightSetChangedCallback(void (*/*changed*/)()) {}
void ScreenSetReaderFontGesture(bool (*/*handler*/)(bool)) {}
bool ScreenReaderFontGesture(bool /*open*/) { return false; }
void ScreenFrontlightSetHomeSettingsAction(void (*/*action*/)()) {}

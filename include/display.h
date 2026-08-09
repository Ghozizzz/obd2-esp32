#pragma once

// Panel + LVGL bring-up for the confirmed hardware: QSPI bus, NV3041A
// controller (480x272), backlight on GPIO1. Pins per README "Which display
// do I have?" / atomic14.com teardown of the JC4827W543C.
//
// GT911 touch is NOT wired up yet -- this HUD is read-only (matches the
// Flutter hud_screen.dart, which has no on-screen controls), so touch isn't
// needed for v1. Revisit if a settings screen needs it later.

namespace Display {

constexpr int kWidth = 480;
constexpr int kHeight = 272;

// Bring up the QSPI bus, panel, and LVGL (lv_init + buffers + driver
// registration). Call once from setup(), before building any screen.
void init();

// Pump LVGL's timer handler + tick. Call every loop() iteration.
void tick();

// Whether the panel's begin() reported success. Worth surfacing because a
// false here means Arduino_TFT::begin() skipped tftInit() and setRotation()
// after a bus failure, which leaves the panel at its power-on defaults
// (rotated 180 degrees, colors inverted) while pixel writes still work.
bool beginOk();

// Live panel tweaks, for finding the right orientation/polarity on real
// hardware without a rebuild-reflash cycle per guess. Only rotations 0 and 2
// are offered: 1 and 3 swap the panel to portrait 272x480, which would not
// match the LVGL driver's registered resolution.
void setRotation180(bool flipped);
void setInverted(bool inverted);

}  // namespace Display

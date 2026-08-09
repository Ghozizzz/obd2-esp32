#pragma once

#include "obd_service.h"

// LVGL HUD screen, loosely adapted from ../obd2/lib/hud_view.dart's "big
// number" template but since retuned for this hardware. Deliberate
// differences from the Dart version:
//   - Layout is redesigned for 480x272 landscape (the phone version is a
//     tall portrait stack) and pared down to just two readouts: a big km/h
//     number and a throttle bar. km/L, L/h, and RPM (shown in the phone
//     app) are dropped here to keep the windshield-reflected HUD minimal.
//   - Yellow-on-black color scheme, chosen for reflection legibility off
//     glass -- the phone app's cyan/white scheme doesn't need to survive
//     that reflection.
//   - The throttle bar's scale is 0-25, not the ECU's full 0-100% range:
//     normal cruising throttle position is usually under 25%, so this
//     trades off high-throttle resolution for much finer low-throttle
//     resolution, which is what matters for watching fuel-efficient driving
//     habits. The label above the bar still shows the real percentage.
//   - The mirror-for-windshield-reflection transform is ported, but lower
//     down: a top-left "MIR" button toggles Display::setMirror(), which flips
//     the whole panel image (overlays and buttons included) in the LVGL flush
//     callback, where the Dart version wraps only the HUD widgets in a
//     Transform. It is a live on-screen toggle here rather than a settings
//     switch, and is remembered in NVS across reboots.
//   - The "No MAF" banner text drops the em dash for a plain hyphen -- the
//     built-in LVGL font glyph set doesn't include it.
//   - A small always-visible "SET" button (top-right, needs Touch::init())
//     opens a one-screen settings overlay with a "Reconfigure WiFi" button
//     (see WifiSetup) that scans/picks/enters-password/connects entirely on
//     this touchscreen -- no phone needed, unlike the WiFiManager captive
//     portal in main.cpp (kept only as the boot-time bootstrap/fallback).
//     Still no navigation *stack* -- just this one overlay and a way back.
namespace HudScreen {

// Build the screen's widgets once. Call after Display::init().
void init();

// Push a new snapshot to the widgets. Cheap to call every tick -- LVGL only
// repaints labels whose text actually changed. A no-op while the settings
// overlay (or anything opened from it, e.g. WifiSetup) is open, so it
// doesn't fight those for visibility.
void update(const ObdData& d);

// Called when the settings screen's "Reconfigure WiFi" button is tapped.
// Wired to WifiSetup::open() in main.cpp.
void setReconfigureWifiHandler(void (*handler)());

// Called when the settings screen's "Trip History" button is tapped. Wired to
// TripsScreen::open() in main.cpp. Kept as a handler, like the WiFi one, so
// this file doesn't need to know about the screens it can open.
void setTripHistoryHandler(void (*handler)());

// Hides any HudScreen overlay (currently just the settings screen) and
// returns to the main HUD. Public so other modules opened *from* settings
// (WifiSetup's cancel button) can back all the way out, not just settings'
// own "Back" button.
void closeOverlay();

}  // namespace HudScreen

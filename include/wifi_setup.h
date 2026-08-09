#pragma once

// On-device WiFi network picker: scan -> tap a network -> (password entry +
// on-screen keyboard, if it's secured) -> connect, entirely on the HUD's
// own touchscreen. This is what the settings screen's "Reconfigure WiFi"
// button opens (see hud_screen.h/main.cpp) -- no phone needed, unlike the
// WiFiManager captive-portal path in main.cpp (kept only as the boot-time
// bootstrap/fallback, e.g. if this ever gets to a screen before touch is
// confirmed working).
//
// A successful connection here restarts the board rather than trying to
// live-swap main.cpp's WiFi/ObdService state -- WiFi.begin() persists the
// new credentials the same way WiFiManager's own connect does, so the
// normal boot path (main.cpp's connectWifi()) just picks them up.
namespace WifiSetup {

// Builds the (initially hidden) screens. Call once, after HudScreen::init()
// (reuses lv_scr_act(), the same screen).
void init();

// Shows the network list and kicks off a scan.
void open();

}  // namespace WifiSetup

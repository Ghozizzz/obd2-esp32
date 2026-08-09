#pragma once

// GT911 capacitive touch (TAMC_GT911 driver) wired up as an LVGL pointer
// input device, so the HUD can have a tappable settings button. Pins per
// README "Which display do I have?" / the atomic14.com teardown of the
// JC4827W543C: SDA 8, SCL 4, RST 38, INT 3.
namespace Touch {

// Bring up the GT911 and register it as an LVGL indev. Call after
// Display::init() (needs lv_init() already done).
void init();

}  // namespace Touch

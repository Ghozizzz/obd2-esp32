#pragma once

// On-device trip history list: what the `trips` serial command prints, but on
// the screen. Opened from the settings overlay's "Trip History" button (see
// hud_screen.h / main.cpp), and backs straight out to the HUD the same way
// WifiSetup's cancel does -- there is still no navigation stack, so "Back"
// returns to the HUD rather than to Settings.
//
// Trips carry no wall-clock date (no RTC on this board -- see trip_log.h), so
// rows are identified by trip number and elapsed duration, newest first.
namespace TripsScreen {

// Builds the (initially hidden) overlay. Call once, after HudScreen::init()
// -- it shares lv_scr_act() and must be created later than the settings
// overlay so it draws on top of it.
void init();

// Repopulates from TripLog and shows the list.
void open();

}  // namespace TripsScreen

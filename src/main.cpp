// obd2-esp32-hud — bring-up stage.
//
// Current scope (see README.md for the full plan):
//   [x] join the ELM327 adapter's WiFi (scan/pick/remember via WiFiManager,
//       no hardcoded SSID/password)
//   [x] poll fuel-economy PIDs (ObdService, ported logic)
//   [x] LVGL HUD screen (QSPI/NV3041A panel, confirmed via physical FPC check)
//   [x] touch input (GT911) + a settings screen with an on-device WiFi
//       picker (WifiSetup: scan/pick/type-password/connect, no phone
//       needed) -- no NVS-persisted adapter host/port yet
#include <math.h>

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>

#include "display.h"
#include "hud_screen.h"
#include "obd_service.h"
#include "obd_transport.h"
#include "touch.h"
#include "trip_log.h"
#include "trips_screen.h"
#include "wifi_setup.h"

// DEMO MODE: skips WiFi/ELM327 entirely and feeds the HUD synthetic,
// animated data instead -- lets the display/layout be checked without the
// car running (no adapter to join). Set back to false + reflash to return
// to the real adapter path.
constexpr bool kDemoMode = false;

static Elm327Transport transport("192.168.0.10", 35000);
static ObdService obd(transport);
static WiFiManager wm;

// Smoothly varying fake readings (sine waves at different periods so speed/
// rpm/throttle/L-per-h don't all peak together) -- enough to see every HUD
// element move, including a km/L idle guard at the low points and both the
// MAF/no-MAF banner states (toggles every 15s).
static ObdData demoSnapshot() {
  const double t = millis() / 1000.0;

  ObdData d;
  d.connected = true;
  d.mafSupported = fmod(t, 30.0) < 15.0;
  d.speed = static_cast<int>(40 + 35 * sin(t / 6.0));
  if (d.speed < 0) d.speed = 0;
  d.rpm = static_cast<int>(1800 + 900 * sin(t / 5.0));
  d.throttle = 25 + 15 * sin(t / 4.0);
  d.litersPerHour = 3.0 + 1.8 * sin(t / 7.0);
  if (d.litersPerHour < 0.1) d.litersPerHour = 0.1;
  d.kmPerLiter = d.speed > 0 ? d.speed / d.litersPerHour : 0.0;  // fuel_calc.dart's idle guard
  d.avgKmPerLiter = 12.4;  // static stand-in for the session average
  return d;
}

// There is no on-screen trip history yet (see README), so the recorded trips
// are read back over Serial. Non-blocking on purpose: Serial.readStringUntil()
// would stall the loop for its whole timeout when a partial line arrives, and
// LVGL needs lv_timer_handler() called continuously.
static void runCommand(const String& cmd) {
  if (cmd == "trips") {
    Trip live;
    if (TripLog::current(live)) {
      Serial.printf("  in progress  #%lu  %2lum  %6.1f km  %5.2f L  %5.1f km/L\n",
                    static_cast<unsigned long>(live.id),
                    static_cast<unsigned long>(live.durationSec / 60),
                    live.distanceKm, live.fuelLiters, live.avgKmPerLiter());
    }
    const std::vector<Trip> trips = TripLog::history();
    Serial.printf("  %d finished trip(s), newest first:\n",
                  static_cast<int>(trips.size()));
    for (const Trip& t : trips) {
      Serial.printf("  #%-4lu  %3lum  %6.1f km  %5.2f L  %5.1f km/L  %5.1f L/100km\n",
                    static_cast<unsigned long>(t.id),
                    static_cast<unsigned long>(t.durationSec / 60),
                    t.distanceKm, t.fuelLiters, t.avgKmPerLiter(),
                    t.litersPer100km());
    }
  } else if (cmd == "rot0" || cmd == "rot2") {
    Display::setRotation180(cmd == "rot2");
    Serial.printf("  rotation -> %s\n", cmd == "rot2" ? "2" : "0");
  } else if (cmd == "inv0" || cmd == "inv1") {
    Display::setInverted(cmd == "inv1");
    Serial.printf("  invert -> %s\n", cmd == "inv1" ? "on" : "off");
  } else if (cmd == "disp") {
    Serial.printf("  panel begin(): %s\n",
                  Display::beginOk() ? "ok" : "FAILED (bus init returned false)");
  } else if (cmd == "export") {
    if (!TripLog::exportToSd())
      Serial.println("  no TF card (or nothing to export yet)");
  } else if (cmd == "cleartrips") {
    TripLog::clear();
    Serial.println("  trip history erased");
  }
}

static void pollSerialCommands() {
  static String buf;
  while (Serial.available()) {
    const char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (buf.length()) runCommand(buf);
      buf = "";
    } else if (buf.length() < 32) {
      buf += c;
    }
  }
}

// Shown on the HUD while the config portal is open, so "nothing is
// happening" doesn't look like a crash.
static void showWifiSetupMessage() {
  ObdData d;
  d.connected = false;
  d.hasError = true;
  d.error = "Connect your phone to WiFi \"OBD-HUD-Setup\" to pick the adapter's network";
  HudScreen::update(d);
}

// Joins the ELM327 adapter's WiFi AP. No SSID/password is hardcoded: on
// first boot (or after a "resetwifi" over Serial) there's nothing saved, so
// this opens a config portal AP ("OBD-HUD-Setup") with a captive page where
// you scan/pick the real network and enter its password -- WiFiManager then
// persists it (ESP32's own WiFi NVS storage) so every later boot reconnects
// automatically with no portal needed.
static void connectWifi() {
  constexpr uint16_t kConnectTimeoutSec = 5;
  wm.setConnectTimeout(kConnectTimeoutSec);  // fail quickly; never hold the boot screen for 30s
  wm.setConfigPortalTimeout(0);    // keep the HUD usable; don't trap the board in AP mode
  wm.setConfigPortalBlocking(false);  // do not block the app while setup portal is idle
  wm.setAPCallback([](WiFiManager*) { showWifiSetupMessage(); });

  Serial.println("Joining saved WiFi; if that fails, continue showing the HUD without it.");
  if (!wm.autoConnect("OBD-HUD-Setup")) {
    Serial.println("No WiFi joined; continuing without it -- HUD remains usable.");
    return;
  }
  Serial.printf("Joined %s. IP: %s\n", WiFi.SSID().c_str(),
                WiFi.localIP().toString().c_str());
}

void setup() {
  Serial.begin(115200);
  delay(300);  // let USB-CDC settle
  Serial.println("obd2-esp32-hud starting");

  Display::init();
  Touch::init();
  HudScreen::init();
  WifiSetup::init();
  TripsScreen::init();  // after HudScreen::init() -- must layer above settings
  HudScreen::setReconfigureWifiHandler(WifiSetup::open);
  HudScreen::setTripHistoryHandler(TripsScreen::open);
  ObdData loading;
  loading.connected = false;
  loading.isConnecting = true;
  loading.error = "Starting...";
  HudScreen::update(loading);
  // Flush the first frame before filesystem or network setup begins. This
  // gives immediate visual confirmation that the unit booted successfully.
  Display::tick();

  // Finalises the trip the last key-off interrupted. Deliberately does NOT
  // call exportToSd() -- bringing up SPI on the unverified TF pins resets the
  // panel out from under Display::init() (see kSdExportEnabled in
  // trip_log.cpp). Nothing is lost: internal flash is the system of record.
  TripLog::begin();
  Serial.println("(send 'trips' or 'cleartrips' at any time)");

  if (kDemoMode) {
    Serial.println("DEMO MODE: skipping WiFi/ELM327, feeding synthetic data to the HUD.");
    return;
  }

  ObdData wifiConnecting;
  wifiConnecting.connected = false;
  wifiConnecting.isConnecting = true;
  wifiConnecting.error = "Connecting WiFi...";
  HudScreen::update(wifiConnecting);
  Display::tick();

  connectWifi();

  ObdData connecting;
  connecting.connected = false;
  connecting.isConnecting = true;
  connecting.error = WiFi.status() == WL_CONNECTED
                         ? "Connecting to OBD2..."
                         : "No WiFi connection";
  HudScreen::update(connecting);

  Serial.println("Connecting to ELM327...");
  obd.start();
  Serial.println("ELM327 connection started in background; HUD remains responsive.");
}

void loop() {
  // Required by WiFiManager's non-blocking setup portal.
  wm.process();
  const ObdData d = kDemoMode ? demoSnapshot() : obd.snapshot();
  HudScreen::update(d);
  // Records in demo mode too, so the whole journal/recovery path can be
  // exercised on the desk without a car. Those synthetic trips land in the
  // same history as real ones -- 'cleartrips' wipes them before first drive.
  TripLog::update(d);
  Display::tick();
  pollSerialCommands();

  static uint32_t lastLog = 0;
  if (millis() - lastLog > 1000) {
    lastLog = millis();
    Serial.printf(
        "conn=%d maf=%d speed=%dkm/h rpm=%d throttle=%.1f%% "
        "L/h=%.2f km/L=%.1f avg=%.1f%s%s\n",
        d.connected, d.mafSupported, d.speed, d.rpm, d.throttle,
        d.litersPerHour, d.kmPerLiter, d.avgKmPerLiter,
        d.hasError ? " err=" : "", d.hasError ? d.error.c_str() : "");
  }
  delay(5);  // LVGL wants frequent lv_timer_handler() calls, not a slow poll
}

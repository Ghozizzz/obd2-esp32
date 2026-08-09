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
#include "wifi_setup.h"

// DEMO MODE: skips WiFi/ELM327 entirely and feeds the HUD synthetic,
// animated data instead -- lets the display/layout be checked without the
// car running (no adapter to join). Set back to false + reflash to return
// to the real adapter path.
constexpr bool kDemoMode = true;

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
  wm.setConnectTimeout(30);        // give the dongle time to power up & broadcast
  wm.setConfigPortalTimeout(300);  // don't sit in setup mode forever if no one configures it
  wm.setAPCallback([](WiFiManager*) { showWifiSetupMessage(); });

  Serial.println(
      "Joining saved WiFi (or opening setup portal 'OBD-HUD-Setup' if none saved)...");
  if (!wm.autoConnect("OBD-HUD-Setup")) {
    Serial.println("No WiFi joined; continuing without it -- will retry next boot.");
    return;
  }
  Serial.printf("Joined %s. IP: %s\n", WiFi.SSID().c_str(),
                WiFi.localIP().toString().c_str());
}

void setup() {
  Serial.begin(115200);
  delay(300);  // let USB-CDC settle
  Serial.println("obd2-esp32-hud starting");

  // Secondary escape hatch (the settings screen's "Reconfigure WiFi" button
  // is the normal way now): send "resetwifi" over Serial in the first 2s
  // after a reset to forget the saved network and reopen the config portal
  // on this boot. Useful if touch isn't working for some reason.
  Serial.println("(send 'resetwifi' now to forget the saved WiFi network)");
  for (uint32_t start = millis(); millis() - start < 2000;) {
    if (Serial.available() && Serial.readStringUntil('\n') == "resetwifi") {
      Serial.println("Forgetting saved WiFi credentials...");
      wm.resetSettings();
      break;
    }
  }

  Display::init();
  Touch::init();
  HudScreen::init();
  WifiSetup::init();
  HudScreen::setReconfigureWifiHandler(WifiSetup::open);
  HudScreen::update(obd.snapshot());  // shows "Connection lost..." immediately

  if (kDemoMode) {
    Serial.println("DEMO MODE: skipping WiFi/ELM327, feeding synthetic data to the HUD.");
    return;
  }

  connectWifi();

  Serial.println("Connecting to ELM327...");
  obd.start();

  const ObdData initial = obd.snapshot();
  if (!initial.connected) {
    Serial.printf("ELM327 connect failed: %s\n", initial.error.c_str());
  } else {
    Serial.printf("Connected. MAF sensor: %s\n",
                   initial.mafSupported ? "yes" : "no (speed-density estimate)");
  }
}

void loop() {
  const ObdData d = kDemoMode ? demoSnapshot() : obd.snapshot();
  HudScreen::update(d);
  Display::tick();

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

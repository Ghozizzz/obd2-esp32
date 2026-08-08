// obd2-esp32-hud — bring-up stage.
//
// Current scope (see README.md for the full plan):
//   [x] join the ELM327 adapter's WiFi
//   [x] poll fuel-economy PIDs (ObdService, ported logic)
//   [ ] LVGL display — NOT wired up yet, pending display-variant confirmation
//       (see README "Which display do I have?"). For now this just prints
//       snapshots to Serial so the OBD side can be validated on its own.
#include <Arduino.h>
#include <WiFi.h>

#include "obd_service.h"
#include "obd_transport.h"

// TODO: replace with your adapter's WiFi AP credentials (Settings > WiFi on
// most ELM327 WiFi dongles, or check the adapter's manual/label). Many ship
// with an open AP or a fixed password like "12345678".
static const char* kAdapterSsid = "WiFi_OBDII";
static const char* kAdapterPassword = "";

static Elm327Transport transport("192.168.0.10", 35000);
static ObdService obd(transport);

static void connectWifi() {
  Serial.printf("Joining %s...\n", kAdapterSsid);
  WiFi.mode(WIFI_STA);
  WiFi.begin(kAdapterSsid, kAdapterPassword);
  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
    Serial.print('.');
  }
  Serial.printf("\nJoined. IP: %s\n", WiFi.localIP().toString().c_str());
}

void setup() {
  Serial.begin(115200);
  delay(300);  // let USB-CDC settle
  Serial.println("obd2-esp32-hud starting");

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
  const ObdData d = obd.snapshot();
  Serial.printf(
      "conn=%d maf=%d speed=%dkm/h rpm=%d throttle=%.1f%% "
      "L/h=%.2f km/L=%.1f avg=%.1f%s%s\n",
      d.connected, d.mafSupported, d.speed, d.rpm, d.throttle,
      d.litersPerHour, d.kmPerLiter, d.avgKmPerLiter,
      d.hasError ? " err=" : "", d.hasError ? d.error.c_str() : "");
  delay(500);
}

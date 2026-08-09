#include "trip_log.h"

#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <SD.h>
#include <SPI.h>
#include <stdlib.h>

#include <algorithm>

double Trip::avgKmPerLiter() const {
  return fuelLiters > 0 ? distanceKm / fuelLiters : 0.0;
}

double Trip::litersPer100km() const {
  return distanceKm > 0 ? fuelLiters / distanceKm * 100.0 : 0.0;
}

namespace {

// Journal of the trip currently being driven: one line appended per
// checkpoint. Promoted to kTripsPath on the next boot (see recoverJournal).
constexpr const char* kJournalPath = "/current.csv";
constexpr const char* kTripsPath = "/trips.csv";

// How often the running totals hit flash. This is also the guaranteed data
// loss on every drive, since every trip ends by having its power cut: 10 s is
// ~250 m at highway speed. Cheap to shorten -- ~30 KB/day into a 896 KB
// wear-levelled partition is nowhere near flash endurance limits.
constexpr uint32_t kCheckpointMs = 10000;

// Ignore steps longer than this. A big gap means the poll loop was blocked
// (WiFi config portal, adapter reconnect); integrating across it would invent
// distance and fuel that were never burned. Mirrors trip_recorder.dart.
constexpr uint32_t kMaxGapMs = 5000;

// Below both of these a "trip" is just the engine being started and shut off
// again, so it is dropped rather than cluttering the history.
constexpr double kMinDistanceKm = 0.1;
constexpr double kMinFuelL = 0.01;

// DISABLED pending pin verification. The four pins below are the *documented*
// Guition JC4827W543 pinout, but have never been checked against a schematic
// for this unit and this code has never run on hardware. The risk is not bus
// contention -- the card is on HSPI/SPI3_HOST while the panel drives
// SPI2_HOST -- it is that display.cpp passes GFX_NOT_DEFINED for RST, so the
// panel's reset line sits on some board pin the display driver never touches.
// If that pin is one of these four, bringing this bus up would reset the
// panel out from under Display::init().
//
// Trip history does not depend on the card: LittleFS on internal flash is the
// system of record, and the card was only ever a convenience copy.
constexpr bool kSdExportEnabled = false;
constexpr int8_t kSdCs = 10;
constexpr int8_t kSdMosi = 11;
constexpr int8_t kSdSck = 12;
constexpr int8_t kSdMiso = 13;

// Deliberately HSPI (SPI3_HOST) and not the global SPI object: on the S3 the
// default host is SPI2_HOST, which is what Arduino_ESP32QSPI drives the panel
// with. Sharing it would fight the display.
SPIClass g_sdSpi(HSPI);

bool g_ready = false;
bool g_recording = false;
Trip g_trip;
uint32_t g_nextId = 1;
uint32_t g_startMs = 0;
uint32_t g_lastTickMs = 0;
uint32_t g_lastFlushMs = 0;
bool g_dirty = false;

// strtoul/strtod rather than sscanf("%lu,%lu,%lf,%lf"): floating-point
// *input* conversion is compiled out of newlib's nano formatting, so whether
// sscanf can read a %lf at all depends on build config. These always work.
// Checking each separator also makes a torn final line fail cleanly, which is
// exactly what recoverJournal() relies on.
bool parseLine(const String& line, Trip& out) {
  const char* p = line.c_str();
  char* end = nullptr;

  const unsigned long id = strtoul(p, &end, 10);
  if (end == p || *end != ',') return false;
  p = end + 1;
  const unsigned long dur = strtoul(p, &end, 10);
  if (end == p || *end != ',') return false;
  p = end + 1;
  const double km = strtod(p, &end);
  if (end == p || *end != ',') return false;
  p = end + 1;
  const double liters = strtod(p, &end);
  if (end == p) return false;

  out.id = id;
  out.durationSec = dur;
  out.distanceKm = km;
  out.fuelLiters = liters;
  return true;
}

void appendLine(const char* path, const Trip& t) {
  File f = LittleFS.open(path, FILE_APPEND);
  if (!f) return;
  char buf[64];
  snprintf(buf, sizeof(buf), "%lu,%lu,%.4f,%.5f\n",
           static_cast<unsigned long>(t.id),
           static_cast<unsigned long>(t.durationSec), t.distanceKm,
           t.fuelLiters);
  f.print(buf);
  f.close();  // close() flushes; a checkpoint that is still buffered is not a
              // checkpoint, given the supply can vanish at any instant.
}

bool worthKeeping(const Trip& t) {
  return t.distanceKm >= kMinDistanceKm || t.fuelLiters >= kMinFuelL;
}

// Create the file if it is missing, and truncate it if it is not. Both files
// are kept permanently present (empty rather than deleted) so that reads never
// hit a missing path: Arduino's FS::exists()/open() logs a red
// "does not exist, no permits for creation" at ERROR level in that case, which
// would otherwise spam the serial log on every boot.
void truncateFile(const char* path) {
  File f = LittleFS.open(path, FILE_WRITE);
  if (f) f.close();
}

void ensureFile(const char* path) {
  File f = LittleFS.open(path, FILE_APPEND);  // creates, keeps existing content
  if (f) f.close();
}

// Walk every line of a file, handing each parsed Trip to fn. Lines that do not
// parse are skipped rather than aborting the scan -- the final line of a
// journal is routinely torn in half by the power cut that ended the trip.
template <typename Fn>
void forEachTrip(const char* path, Fn fn) {
  File f = LittleFS.open(path, FILE_READ);
  if (!f) return;
  while (f.available()) {
    const String line = f.readStringUntil('\n');
    Trip t;
    if (parseLine(line, t)) fn(t);
  }
  f.close();
}

// The other half of the power-cut story: whatever was mid-flight when the
// ignition went off is finalised here, one boot late.
void recoverJournal() {
  Trip last;
  bool found = false;
  forEachTrip(kJournalPath, [&](const Trip& t) {
    last = t;
    found = true;
  });
  truncateFile(kJournalPath);

  if (!found) return;
  if (!worthKeeping(last)) {
    Serial.printf("TripLog: discarding recovered trip %lu (too short)\n",
                  static_cast<unsigned long>(last.id));
    return;
  }
  appendLine(kTripsPath, last);
  Serial.printf("TripLog: recovered trip %lu -- %.1f km, %.2f L, %.1f km/L\n",
                static_cast<unsigned long>(last.id), last.distanceKm,
                last.fuelLiters, last.avgKmPerLiter());
}

}  // namespace

namespace TripLog {

bool begin() {
  // true = format if the partition has never been used. Uses the "spiffs"
  // partition huge_app.csv defines at 0x310000 (896 KB) -- ~20k trips.
  if (!LittleFS.begin(true)) {
    Serial.println("TripLog: LittleFS mount failed; trip logging disabled.");
    g_ready = false;
    return false;
  }
  g_ready = true;

  // Must precede any read: creates both files on a virgin filesystem.
  ensureFile(kTripsPath);
  ensureFile(kJournalPath);

  recoverJournal();

  // Ids are appended in order, so the last parseable line carries the highest.
  uint32_t maxId = 0;
  forEachTrip(kTripsPath, [&](const Trip& t) {
    if (t.id > maxId) maxId = t.id;
  });
  g_nextId = maxId + 1;
  Serial.printf("TripLog: ready, next trip id %lu\n",
                static_cast<unsigned long>(g_nextId));
  return true;
}

void update(const ObdData& d) {
  if (!g_ready) return;
  const uint32_t now = millis();

  if (!g_recording) {
    // Start on the engine actually turning, not on boot. The lighter socket is
    // live in accessory position too, so booting is not evidence of a drive --
    // gating on rpm avoids logging a phantom 0 km trip every time the key is
    // turned without starting the engine.
    if (!d.connected || d.rpm <= 0) {
      g_lastTickMs = now;
      return;
    }
    g_recording = true;
    g_trip = Trip{};
    g_trip.id = g_nextId;
    g_startMs = now;
    g_lastTickMs = now;
    g_lastFlushMs = now;
    g_dirty = false;
    Serial.printf("TripLog: started trip %lu\n",
                  static_cast<unsigned long>(g_trip.id));
    return;
  }

  const uint32_t dtMs = now - g_lastTickMs;  // unsigned: wraps correctly
  g_lastTickMs = now;
  if (d.connected && dtMs > 0 && dtMs < kMaxGapMs) {
    const double hours = dtMs / 3600000.0;
    g_trip.fuelLiters += d.litersPerHour * hours;  // L/h * h = L
    g_trip.distanceKm += d.speed * hours;          // km/h * h = km
    g_trip.durationSec = (now - g_startMs) / 1000;
    g_dirty = true;
  }

  if (g_dirty && now - g_lastFlushMs >= kCheckpointMs) {
    g_lastFlushMs = now;
    g_dirty = false;
    appendLine(kJournalPath, g_trip);
  }
}

std::vector<Trip> history() {
  std::vector<Trip> out;
  if (!g_ready) return out;
  forEachTrip(kTripsPath, [&](const Trip& t) { out.push_back(t); });
  // File is oldest-first; the UI wants newest-first.
  std::reverse(out.begin(), out.end());
  return out;
}

bool current(Trip& out) {
  if (!g_ready || !g_recording) return false;
  out = g_trip;
  return true;
}

void clear() {
  if (!g_ready) return;
  truncateFile(kJournalPath);  // emptied, not deleted -- see truncateFile
  truncateFile(kTripsPath);
  g_recording = false;
  g_dirty = false;
  g_nextId = 1;
}

bool exportToSd() {
  if (!kSdExportEnabled) {
    Serial.println(
        "TripLog: SD export disabled -- TF pinout unverified. See "
        "kSdExportEnabled in trip_log.cpp.");
    return false;
  }
  if (!g_ready) return false;
  if (!LittleFS.exists(kTripsPath)) return false;

  g_sdSpi.begin(kSdSck, kSdMiso, kSdMosi, kSdCs);
  if (!SD.begin(kSdCs, g_sdSpi)) {
    g_sdSpi.end();
    return false;  // no card inserted -- optional, so not an error
  }

  File dst = SD.open("/trips.csv", FILE_WRITE);  // FILE_WRITE truncates
  if (!dst) {
    SD.end();
    g_sdSpi.end();
    return false;
  }
  // Derived columns are written out too: the point of the card is reading it
  // somewhere else, where nothing knows how to recompute them.
  dst.println("trip,duration_s,distance_km,fuel_l,km_per_l,l_per_100km");
  int n = 0;
  forEachTrip(kTripsPath, [&](const Trip& t) {
    char buf[96];
    snprintf(buf, sizeof(buf), "%lu,%lu,%.3f,%.4f,%.2f,%.2f",
             static_cast<unsigned long>(t.id),
             static_cast<unsigned long>(t.durationSec), t.distanceKm,
             t.fuelLiters, t.avgKmPerLiter(), t.litersPer100km());
    dst.println(buf);
    ++n;
  });
  dst.close();
  SD.end();
  g_sdSpi.end();
  Serial.printf("TripLog: exported %d trips to TF card\n", n);
  return true;
}

}  // namespace TripLog

#pragma once

#include <stdint.h>

#include <vector>

#include "obd_service.h"

// One recorded journey. Ported from ../obd2/lib/trip.dart, minus wall-clock
// time: this board has no RTC, and the WiFi it joins is the ELM327 adapter's
// own AP, which has no internet -- so there is no way to learn the date. Every
// boot starts its clock at zero. Trips are therefore identified by a monotonic
// counter and their own elapsed duration ("Trip 14 - 34 min, 23.4 km"), with
// no calendar date.
//
// A direct consequence: two trips can never be auto-merged, because the
// firmware cannot tell whether the board was off for 20 seconds or 3 days.
// A fuel stop splits a drive into two trips, permanently.
struct Trip {
  uint32_t id = 0;
  uint32_t durationSec = 0;
  double distanceKm = 0;
  double fuelLiters = 0;

  // Whole-trip economy. 0 when no fuel has been counted yet (avoids inf),
  // matching trip.dart's guard.
  double avgKmPerLiter() const;
  double litersPer100km() const;
};

// Records trips to internal flash, and mirrors finished ones to the TF card so
// they can be pulled out and read on a PC.
//
// Power model -- this is the whole reason the design looks like it does. The
// board is fed from the cigarette-lighter socket, which dies with the
// ignition. There is no warning and no graceful shutdown: the supply collapses
// and the ESP32 stops mid-instruction, so loop() gets no final pass and
// nothing can be flushed "on stop". Instead the live trip is journalled to
// /current.csv every kCheckpointMs, and the *next* boot promotes the last
// intact journal line to a finished trip in /trips.csv. Worst-case loss is one
// checkpoint interval -- and unlike a crash-recovery scheme, that path runs on
// every single drive, so the interval is kept short.
//
// Storage is LittleFS on internal flash rather than the TF card on purpose:
// cutting power mid-write to a FAT-formatted SD card can corrupt the
// allocation table and lose the whole card, while LittleFS is explicitly
// designed to be power-loss safe. The card is a copy target, never the
// system of record.
namespace TripLog {

// Mount the filesystem, recover whatever the last power cut interrupted, and
// work out the next trip id. Call once from setup(). Returns false if the
// filesystem could not be mounted, after which every other call no-ops.
bool begin();

// Feed the latest snapshot. Safe (and intended) to call every loop(): the
// integration is dt-weighted, so the call rate does not change the totals --
// it only makes them smoother. Starts a trip on the first sample with the
// engine actually running, and checkpoints on its own timer. Adds no polling
// of its own; it rides the snapshots the HUD already reads.
void update(const ObdData& d);

// Finished trips, newest first.
std::vector<Trip> history();

// The trip being recorded right now. False if none is in progress.
bool current(Trip& out);

// Delete all history and any in-progress journal.
void clear();

// Copy finished trips to the TF card as a CSV with derived columns, so the
// card can be pulled and opened on a PC. Returns false if no card is present,
// which is not an error -- the card is optional.
bool exportToSd();

}  // namespace TripLog

#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <string>

#include "obd_transport.h"

// Snapshot of the latest decoded values for the UI. Ported from
// ../obd2/lib/obd_service.dart's ObdData, minus copyWith (not needed in C).
struct ObdData {
  double kmPerLiter = 0;
  double avgKmPerLiter = 0;  // distance-weighted session average: SUM speed / SUM L*h
  double litersPerHour = 0;
  double throttle = 0;  // %
  int speed = 0;         // km/h
  int rpm = 0;
  bool mafSupported = true;
  bool connected = false;
  bool isConnecting = false;  // true while WiFi/ELM327 is still trying to connect
  bool hasError = false;
  std::string error;
};

// Connects to the adapter and polls the fuel-relevant PIDs in a FreeRTOS
// task, mirroring ../obd2/lib/obd_service.dart's poll loop.
//
// Note: the raw CAN-sniffing "monitor mode" (beginMonitor/sendRaw/endMonitor
// in the Dart version, used by a diagnostics screen) is NOT ported here --
// out of scope for the dash HUD. Cost tracking, vehicle profiles etc. stay
// phone-side in the Flutter app. Trip recording *is* on-device (see
// trip_log.h), but it rides these snapshots from loop() rather than hooking
// into this poll task -- keeping flash writes off the OBD core.
class ObdService {
 public:
  explicit ObdService(Elm327Transport& transport);
  ~ObdService();

  // Start the background task. The socket connection, ELM327 handshake, MAF
  // check, and polling all happen there so the UI task never blocks on OBD I/O.
  void start();

  void stop();

  // Thread-safe copy of the latest state for the UI task to read.
  ObdData snapshot() const;

 private:
  static void taskTrampoline(void* self);
  void taskLoop();
  void checkMafSupport();

  bool readSpeed(int& out);
  bool readThrottle(double& out);
  bool readRpm(int& out);
  bool readMaf(double& out);
  bool readMap(int& out);
  bool readIat(int& out);

  Elm327Transport& transport_;
  ObdData state_;
  mutable SemaphoreHandle_t mutex_;
  SemaphoreHandle_t stopped_;  // signaled by taskLoop() just before it exits
  TaskHandle_t task_ = nullptr;
  volatile bool running_ = false;

  double sumSpeed_ = 0;
  double sumLh_ = 0;
};

#include "obd_service.h"

#include "fuel_calc.h"
#include "pids.h"

namespace {
constexpr uint32_t kStackSize = 4096;
constexpr UBaseType_t kPriority = 2;
constexpr BaseType_t kCore = 0;  // leave core 1 free for the LVGL/UI loop
}  // namespace

ObdService::ObdService(Elm327Transport& transport) : transport_(transport) {
  mutex_ = xSemaphoreCreateMutex();
  stopped_ = xSemaphoreCreateBinary();
}

ObdService::~ObdService() {
  stop();
  vSemaphoreDelete(mutex_);
  vSemaphoreDelete(stopped_);
}

void ObdService::start() {
  if (running_) return;
  sumSpeed_ = 0;
  sumLh_ = 0;

  xSemaphoreTake(mutex_, portMAX_DELAY);
  state_.connected = false;
  state_.isConnecting = true;
  state_.hasError = false;
  state_.error.clear();
  xSemaphoreGive(mutex_);

  running_ = true;
  if (xTaskCreatePinnedToCore(taskTrampoline, "obd_poll", kStackSize, this,
                              kPriority, &task_, kCore) != pdPASS) {
    running_ = false;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    state_.isConnecting = false;
    state_.hasError = true;
    state_.error = "could not start OBD task";
    xSemaphoreGive(mutex_);
  }
}

void ObdService::stop() {
  if (!running_ && !task_) return;
  running_ = false;
  // Closing the socket also releases a task currently waiting for a reply.
  transport_.close();
  // taskLoop() checks running_ each iteration; it signals stopped_ right
  // before returning (and the trampoline then self-deletes). Wait on the
  // semaphore rather than polling eTaskGetState(task_) -- once a task calls
  // vTaskDelete(NULL) on itself its handle may already be reclaimed by the
  // idle task, so touching it afterwards is undefined behavior.
  if (task_) {
    xSemaphoreTake(stopped_, pdMS_TO_TICKS(1000));
    task_ = nullptr;
  }
  xSemaphoreTake(mutex_, portMAX_DELAY);
  state_.connected = false;
  state_.isConnecting = false;
  xSemaphoreGive(mutex_);
}

ObdData ObdService::snapshot() const {
  xSemaphoreTake(mutex_, portMAX_DELAY);
  ObdData copy = state_;
  xSemaphoreGive(mutex_);
  return copy;
}

void ObdService::taskTrampoline(void* self) {
  ObdService* svc = static_cast<ObdService*>(self);
  svc->taskLoop();
  xSemaphoreGive(svc->stopped_);
  vTaskDelete(nullptr);
}

// Query 0100 bitmask; bit for PID 0x10 (MAF) is bit 16 from the MSB.
void ObdService::checkMafSupport() {
  std::string raw;
  if (!transport_.send(Pids::kSupported, raw)) return;
  PidReply r;
  if (!PidReply::parse(raw, 0x00, r) || r.bytes.size() < 4) return;

  const uint32_t mask = (static_cast<uint32_t>(r.bytes[0]) << 24) |
                         (static_cast<uint32_t>(r.bytes[1]) << 16) |
                         (static_cast<uint32_t>(r.bytes[2]) << 8) |
                         static_cast<uint32_t>(r.bytes[3]);
  const bool supported = (mask & (1u << (32 - 0x10))) != 0;

  xSemaphoreTake(mutex_, portMAX_DELAY);
  state_.mafSupported = supported;
  xSemaphoreGive(mutex_);
}

bool ObdService::readSpeed(int& out) {
  std::string raw;
  PidReply r;
  if (!transport_.send(Pids::kSpeed, raw) || !PidReply::parse(raw, 0x0D, r))
    return false;
  out = Pids::decodeSpeed(r);
  return true;
}

bool ObdService::readThrottle(double& out) {
  std::string raw;
  PidReply r;
  if (!transport_.send(Pids::kThrottle, raw) || !PidReply::parse(raw, 0x11, r))
    return false;
  out = Pids::decodeThrottle(r);
  return true;
}

bool ObdService::readRpm(int& out) {
  std::string raw;
  PidReply r;
  if (!transport_.send(Pids::kRpm, raw) || !PidReply::parse(raw, 0x0C, r))
    return false;
  out = Pids::decodeRpm(r);
  return true;
}

bool ObdService::readMaf(double& out) {
  std::string raw;
  PidReply r;
  if (!transport_.send(Pids::kMaf, raw) || !PidReply::parse(raw, 0x10, r))
    return false;
  out = Pids::decodeMaf(r);
  return true;
}

bool ObdService::readMap(int& out) {
  std::string raw;
  PidReply r;
  if (!transport_.send(Pids::kMap, raw) || !PidReply::parse(raw, 0x0B, r))
    return false;
  out = Pids::decodeMap(r);
  return true;
}

bool ObdService::readIat(int& out) {
  std::string raw;
  PidReply r;
  if (!transport_.send(Pids::kIat, raw) || !PidReply::parse(raw, 0x0F, r))
    return false;
  out = Pids::decodeIat(r);
  return true;
}

void ObdService::taskLoop() {
  if (!transport_.connect()) {
    xSemaphoreTake(mutex_, portMAX_DELAY);
    state_.connected = false;
    state_.isConnecting = false;
    state_.hasError = true;
    state_.error = "connect failed";
    xSemaphoreGive(mutex_);
    return;
  }

  if (!running_) {
    transport_.close();
    return;
  }

  xSemaphoreTake(mutex_, portMAX_DELAY);
  state_.connected = true;
  state_.isConnecting = false;
  state_.hasError = false;
  state_.error.clear();
  xSemaphoreGive(mutex_);

  checkMafSupport();

  while (running_ && transport_.isConnected()) {
    int speed = 0, rpm = 0;
    double throttle = 0;
    const bool haveSpeed = readSpeed(speed);
    const bool haveThrottle = readThrottle(throttle);
    const bool haveRpm = readRpm(rpm);

    // Use the MAF sensor when present; otherwise estimate airflow from
    // manifold pressure (speed-density) for QR25 trims without a MAF.
    bool haveMaf = false;
    double maf = 0;
    const bool mafSupported = snapshot().mafSupported;
    if (mafSupported) {
      haveMaf = readMaf(maf);
    } else {
      int mapKpa = 0, iatC = 0;
      if (readMap(mapKpa) && haveRpm && readIat(iatC)) {
        maf = FuelCalc::mafFromSpeedDensity(mapKpa, rpm, iatC);
        haveMaf = true;
      }
    }

    const double kmPerLiter =
        haveMaf ? FuelCalc::kmPerLiter(maf, haveSpeed ? speed : 0) : 0.0;
    const double litersPerHour = haveMaf ? FuelCalc::litersPerHour(maf) : 0.0;

    // Distance-weighted running average: SUM speed / SUM L*h. Ticks are
    // ~uniform, so dt cancels and the ratio is a true km/L average.
    sumSpeed_ += haveSpeed ? speed : 0;
    sumLh_ += litersPerHour;
    const double avgKmPerLiter = sumLh_ > 0 ? sumSpeed_ / sumLh_ : 0.0;

    xSemaphoreTake(mutex_, portMAX_DELAY);
    state_.kmPerLiter = kmPerLiter;
    state_.avgKmPerLiter = avgKmPerLiter;
    state_.litersPerHour = litersPerHour;
    if (haveSpeed) state_.speed = speed;
    if (haveThrottle) state_.throttle = throttle;
    if (haveRpm) state_.rpm = rpm;
    state_.hasError = false;
    xSemaphoreGive(mutex_);

    vTaskDelay(pdMS_TO_TICKS(10));  // yield between ticks
  }
}

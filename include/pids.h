#pragma once

#include <string>
#include <vector>

// OBD-II mode 01 PID parsing for the values the HUD needs.
// Ported from ../obd2/lib/pids.dart.
//
// Each reply (headers off) looks like "41 0D 3C" -- the "41" echoes mode 01,
// then the PID byte, then data bytes. We strip spaces and parse hex.

struct PidReply {
  std::vector<int> bytes;  // data bytes after the "41 <pid>" prefix

  int a() const { return bytes.empty() ? 0 : bytes[0]; }
  int b() const { return bytes.size() > 1 ? bytes[1] : 0; }

  // Parse a raw ELM327 text reply for an expected PID (e.g. 0x0D).
  // Returns false if the reply is an error ("NO DATA", "SEARCHING...", etc.)
  // or does not match the expected mode/pid; `out` is left untouched on
  // failure. No exceptions, no heap surprises beyond the returned vector --
  // safe to call every poll tick from the OBD task.
  static bool parse(const std::string& raw, int expectedPid, PidReply& out);
};

// PID command strings (mode 01) and their decoders.
namespace Pids {

constexpr const char* kMaf = "0110";        // mass air flow, g/s
constexpr const char* kSpeed = "010D";      // vehicle speed, km/h
constexpr const char* kThrottle = "0111";   // throttle position, %
constexpr const char* kRpm = "010C";        // engine RPM
constexpr const char* kMap = "010B";        // intake manifold abs pressure, kPa
constexpr const char* kIat = "010F";        // intake air temp, degC
constexpr const char* kSupported = "0100";  // bitmask of supported PIDs 01-20

double decodeMaf(const PidReply& r);        // g/s
int decodeSpeed(const PidReply& r);         // km/h
double decodeThrottle(const PidReply& r);   // %
int decodeRpm(const PidReply& r);           // rpm
int decodeMap(const PidReply& r);           // kPa
int decodeIat(const PidReply& r);           // degC

}  // namespace Pids

#include "pids.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace {

std::string toUpperTrimCollapsed(const std::string& raw) {
  std::string cleaned;
  cleaned.reserve(raw.size());
  bool lastWasSpace = false;
  for (char c : raw) {
    if (c == '\r' || c == '\n') c = ' ';
    if (std::isspace(static_cast<unsigned char>(c))) {
      if (!lastWasSpace && !cleaned.empty()) cleaned += ' ';
      lastWasSpace = true;
    } else {
      cleaned += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      lastWasSpace = false;
    }
  }
  while (!cleaned.empty() && cleaned.back() == ' ') cleaned.pop_back();
  return cleaned;
}

bool tryParseHex(const std::string& token, int& out) {
  if (token.empty()) return false;
  char* end = nullptr;
  long v = std::strtol(token.c_str(), &end, 16);
  if (end != token.c_str() + token.size()) return false;
  out = static_cast<int>(v);
  return true;
}

}  // namespace

bool PidReply::parse(const std::string& raw, int expectedPid, PidReply& out) {
  const std::string cleaned = toUpperTrimCollapsed(raw);

  if (cleaned.empty() || cleaned.find("NO DATA") != std::string::npos ||
      cleaned.find("UNABLE") != std::string::npos ||
      cleaned.find("SEARCHING") != std::string::npos ||
      cleaned.find("ERROR") != std::string::npos || cleaned == "?") {
    return false;
  }

  std::vector<std::string> tokens;
  std::istringstream iss(cleaned);
  std::string tok;
  while (iss >> tok) tokens.push_back(tok);

  // Find the "41" response marker, then verify the PID byte.
  for (size_t i = 0; i + 1 < tokens.size(); i++) {
    int pidByte;
    if (tokens[i] == "41" && tryParseHex(tokens[i + 1], pidByte) &&
        pidByte == expectedPid) {
      std::vector<int> data;
      for (size_t j = i + 2; j < tokens.size(); j++) {
        int v;
        if (tryParseHex(tokens[j], v)) data.push_back(v);
      }
      out.bytes = std::move(data);
      return true;
    }
  }
  return false;
}

namespace Pids {

double decodeMaf(const PidReply& r) { return (256 * r.a() + r.b()) / 100.0; }
int decodeSpeed(const PidReply& r) { return r.a(); }
double decodeThrottle(const PidReply& r) { return r.a() * 100.0 / 255.0; }
int decodeRpm(const PidReply& r) { return (256 * r.a() + r.b()) / 4; }
int decodeMap(const PidReply& r) { return r.a(); }
int decodeIat(const PidReply& r) { return r.a() - 40; }

}  // namespace Pids

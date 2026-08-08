#include "obd_transport.h"

#include <Arduino.h>

Elm327Transport::Elm327Transport(const char* host, uint16_t port,
                                  uint32_t timeoutMs)
    : host_(host), port_(port), timeoutMs_(timeoutMs) {}

bool Elm327Transport::connect() {
  client_.stop();
  client_.setTimeout(timeoutMs_);
  if (!client_.connect(host_.c_str(), port_)) return false;
  return init();
}

// ELM327 init handshake. Each command terminated by CR, same order as the
// Dart _init(): reset, echo off, linefeeds off, headers off, auto protocol.
bool Elm327Transport::init() {
  std::string reply;
  const char* cmds[] = {"ATZ", "ATE0", "ATL0", "ATH0", "ATSP0"};
  for (const char* cmd : cmds) {
    if (!send(cmd, reply)) return false;
  }
  return true;
}

bool Elm327Transport::send(const std::string& cmd, std::string& reply) {
  if (!isConnected()) return false;
  const std::string line = cmd + "\r";
  client_.write(reinterpret_cast<const uint8_t*>(line.data()), line.size());
  return readUntilPrompt(reply);
}

// Read bytes until the '>' prompt (or timeout), mirroring the Dart
// Elm327Transport.onBytes framing: strip '>' and surrounding whitespace.
bool Elm327Transport::readUntilPrompt(std::string& out) {
  std::string buf;
  const uint32_t start = millis();
  while (millis() - start < timeoutMs_) {
    if (!client_.connected()) return false;
    while (client_.available()) {
      buf += static_cast<char>(client_.read());
      if (buf.find('>') != std::string::npos) {
        // Strip every '>' (ELM327 can send more than one) and trim.
        std::string cleaned;
        for (char c : buf)
          if (c != '>') cleaned += c;
        size_t s = cleaned.find_first_not_of(" \t\r\n");
        size_t e = cleaned.find_last_not_of(" \t\r\n");
        out = (s == std::string::npos) ? "" : cleaned.substr(s, e - s + 1);
        return true;
      }
    }
    delay(1);
  }
  return false;  // TimeoutException equivalent
}

void Elm327Transport::close() { client_.stop(); }

bool Elm327Transport::isConnected() const {
  return const_cast<WiFiClient&>(client_).connected();
}

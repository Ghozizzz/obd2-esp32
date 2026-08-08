#pragma once

#include <WiFiClient.h>

#include <string>

// ELM327-over-WiFi transport. Ported from
// ../obd2/lib/obd_transport.dart + wifi_transport.dart.
//
// Default adapter AP: SSID "WiFi_OBDII", host 192.168.0.10, port 35000.
// The ESP32 must join the adapter's WiFi network (see main.cpp) -- like the
// phone app, this kills any other WiFi uplink since the adapter has none.
//
// Unlike the Dart version this is a blocking, synchronous API: one OBD
// FreeRTOS task owns the socket and polls in a simple loop, so there's no
// need for the async completer/queue machinery the Flutter UI thread needed.
// Only one command may be in flight at a time -- enforced naturally by the
// blocking call, not by bookkeeping.
class Elm327Transport {
 public:
  explicit Elm327Transport(const char* host = "192.168.0.10",
                            uint16_t port = 35000, uint32_t timeoutMs = 5000);

  // Open the socket and run the ELM327 init handshake (ATZ, ATE0, ATL0,
  // ATH0, ATSP0). Returns false on failure.
  bool connect();

  // Send one command (no trailing \r needed) and block for the reply, which
  // ends at the adapter's '>' prompt. Returns false on timeout/disconnect;
  // `reply` is the prompt-stripped, trimmed response text on success.
  bool send(const std::string& cmd, std::string& reply);

  void close();
  bool isConnected() const;

 private:
  bool init();
  bool readUntilPrompt(std::string& out);

  WiFiClient client_;
  std::string host_;
  uint16_t port_;
  uint32_t timeoutMs_;
};

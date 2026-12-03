// WiFi station mode with an access point as fallback.
//
// - With stored credentials the flasher joins that network. If the network
//   is not found or rejects the password, it opens its own access point at
//   once; after losing an established connection it waits kApFallbackMs.
//   Either way it keeps retrying the network in the background.
// - Once the network connection is back, the access point closes as soon as
//   no client has used it for kApIdleMs (at the latest after kApMaxOverlapMs).
// - Without credentials only the access point runs.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFi.h>

class WifiLink {
 public:
  void begin(const char *hostname, const String &ssid, const String &pass, const String &apPass);
  void loop();

  // Applies new credentials immediately. An empty SSID means access point only.
  void setCredentials(const String &ssid, const String &pass);
  void setApPassword(const String &apPass);

  void status(JsonObject out);
  // Starts a scan, or returns its results once it has finished.
  void scan(JsonDocument &doc);

  const String &apSsid() const { return _apSsid; }
  bool apActive() const { return _apOn; }
  bool staConnected() const { return WiFi.status() == WL_CONNECTED; }
  // The address to show to the user: the network address if connected.
  IPAddress ip() const { return staConnected() ? WiFi.localIP() : WiFi.softAPIP(); }

 private:
  static constexpr uint32_t kBootWaitMs = 15000;
  static constexpr uint32_t kApFallbackMs = 10000;
  static constexpr uint32_t kAttemptTimeoutMs = 20000;
  static constexpr uint32_t kRetryMs = 20000;
  static constexpr uint32_t kRetryWithClientsMs = 60000;
  static constexpr uint32_t kApIdleMs = 15000;
  static constexpr uint32_t kApMaxOverlapMs = 10 * 60 * 1000;

  void onEvent(arduino_event_id_t event, arduino_event_info_t info);
  static const char *reasonText(uint8_t reason);
  void startAp();
  void stopAp();
  void connectSta();

  String _ssid, _pass, _apPass, _apSsid;
  bool _apOn = false;
  bool _wasConnected = false;
  uint32_t _lastAttempt = 0;
  uint32_t _lostSince = 0;
  uint32_t _connectedSince = 0;
  uint32_t _apLastClient = 0;
  uint32_t _lastLoop = 0;
  // Written by the WiFi event task
  volatile bool _attemptDone = true;  // the last connection attempt has ended
  volatile uint8_t _lastReason = 0;   // disconnect reason of the last failure
};

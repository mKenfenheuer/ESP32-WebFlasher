#include "WifiLink.h"

#include <esp_mac.h>

#include <map>

const char *WifiLink::reasonText(uint8_t reason) {
  switch (reason) {
    case 0: return "";
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD: return "network not found";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_AUTH_EXPIRE:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT: return "wrong password?";
    case WIFI_REASON_BEACON_TIMEOUT: return "signal lost";
    default: return "connection failed";
  }
}

void WifiLink::onEvent(arduino_event_id_t event, arduino_event_info_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    _lastReason = info.wifi_sta_disconnected.reason;
    _attemptDone = true;
  } else if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    _lastReason = 0;
    _attemptDone = true;
  }
}

void WifiLink::begin(const char *hostname, const String &ssid, const String &pass,
                     const String &apPass) {
  _ssid = ssid;
  _pass = pass;
  _apPass = apPass;

  // The base MAC from eFuse: stable, and readable before WiFi starts.
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char buf[32];
  snprintf(buf, sizeof(buf), "ESP-Flasher-%02X%02X", mac[4], mac[5]);
  _apSsid = buf;

  WiFi.persistent(false);  // credentials live in our own NVS namespace
  WiFi.setHostname(hostname);
  // Retries are handled in loop(); the driver's own reconnect would collide.
  WiFi.setAutoReconnect(false);
  WiFi.onEvent([this](arduino_event_id_t e, arduino_event_info_t i) { onEvent(e, i); });

  if (_ssid.isEmpty()) {
    Serial.println("[wifi] no network configured");
    startAp();
    return;
  }

  WiFi.mode(WIFI_STA);
  connectSta();
  // Wait until connected or the attempt fails (network not found, wrong
  // password, ...), at most kBootWaitMs.
  uint32_t start = millis();
  while (!staConnected() && !_attemptDone && millis() - start < kBootWaitMs) delay(50);
  if (staConnected()) {
    _wasConnected = true;
    _connectedSince = millis();
    Serial.printf("[wifi] connected to '%s', IP %s\n", _ssid.c_str(),
                  WiFi.localIP().toString().c_str());
  } else {
    Serial.printf("[wifi] cannot connect to '%s' (%s), falling back to access point\n",
                  _ssid.c_str(), _lastReason ? reasonText(_lastReason) : "timeout");
    _lostSince = millis();
    startAp();
  }
}

void WifiLink::startAp() {
  if (_apOn) return;
  // AP+STA, so the station interface can keep retrying (and scan) meanwhile.
  WiFi.mode(WIFI_AP_STA);
  const char *pass = _apPass.length() >= 8 ? _apPass.c_str() : nullptr;
  WiFi.softAP(_apSsid.c_str(), pass);
  _apOn = true;
  _apLastClient = millis();
  Serial.printf("[wifi] access point '%s' (password: %s), IP %s\n", _apSsid.c_str(),
                pass ? pass : "none", WiFi.softAPIP().toString().c_str());
}

void WifiLink::stopAp() {
  if (!_apOn) return;
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  _apOn = false;
  Serial.println("[wifi] access point closed");
}

void WifiLink::connectSta() {
  _lastAttempt = millis();
  if (_ssid.isEmpty()) return;
  _attemptDone = false;
  WiFi.begin(_ssid.c_str(), _pass.c_str());
}

void WifiLink::loop() {
  uint32_t now = millis();
  if (now - _lastLoop < 500) return;
  _lastLoop = now;

  if (_ssid.isEmpty()) {
    startAp();
    return;
  }

  bool connected = staConnected();
  uint8_t clients = _apOn ? WiFi.softAPgetStationNum() : 0;
  if (clients) _apLastClient = now;

  if (connected) {
    if (!_wasConnected) {
      _wasConnected = true;
      _connectedSince = now;
      Serial.printf("[wifi] connected to '%s', IP %s\n", _ssid.c_str(),
                    WiFi.localIP().toString().c_str());
    }
    _lostSince = 0;
    if (_apOn && now - _connectedSince >= kApIdleMs &&
        (now - _apLastClient >= kApIdleMs || now - _connectedSince >= kApMaxOverlapMs)) {
      stopAp();
    }
    return;
  }

  if (_wasConnected) {
    _wasConnected = false;
    Serial.printf("[wifi] connection to '%s' lost (%s)\n", _ssid.c_str(), reasonText(_lastReason));
    connectSta();  // reconnect right away; the access point follows if this fails
  }
  if (!_lostSince) _lostSince = now;
  if (!_apOn && now - _lostSince >= kApFallbackMs) {
    Serial.printf("[wifi] '%s' unavailable (%s), opening access point\n", _ssid.c_str(),
                  _attemptDone ? reasonText(_lastReason) : "timeout");
    startAp();
  }
  // Retrying makes the radio scan, which briefly disturbs access point
  // clients: retry less often while someone is connected. Never start a new
  // attempt while one is still running (unless it hangs) or during a scan.
  uint32_t interval = clients ? kRetryWithClientsMs : kRetryMs;
  bool idle = _attemptDone || now - _lastAttempt >= kAttemptTimeoutMs;
  if (idle && now - _lastAttempt >= interval && WiFi.scanComplete() != WIFI_SCAN_RUNNING) {
    WiFi.disconnect(false);
    connectSta();
  }
}

void WifiLink::setCredentials(const String &ssid, const String &pass) {
  _ssid = ssid;
  _pass = pass;
  _wasConnected = false;
  _lostSince = millis();
  _lastReason = 0;
  WiFi.disconnect(false);
  if (_ssid.isEmpty()) {
    Serial.println("[wifi] network cleared, access point only");
    startAp();
    return;
  }
  Serial.printf("[wifi] connecting to '%s'\n", _ssid.c_str());
  if (!_apOn) WiFi.mode(WIFI_STA);
  connectSta();
}

void WifiLink::setApPassword(const String &apPass) {
  _apPass = apPass;
  if (_apOn) {
    WiFi.softAPdisconnect(false);
    _apOn = false;
    startAp();
  }
}

void WifiLink::status(JsonObject out) {
  bool connected = staConnected();
  out["ssid"] = _ssid;
  out["connected"] = connected;
  out["state"] = _ssid.isEmpty() ? "not configured" : connected ? "connected" : "connecting";
  if (!connected && _lastReason) out["lastError"] = reasonText(_lastReason);
  if (connected) {
    out["ip"] = WiFi.localIP().toString();
    out["rssi"] = WiFi.RSSI();
  }
  out["apActive"] = _apOn;
  out["apSsid"] = _apSsid;
  if (_apOn) {
    out["apIp"] = WiFi.softAPIP().toString();
    out["apClients"] = WiFi.softAPgetStationNum();
  }
}

void WifiLink::scan(JsonDocument &doc) {
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) {
    doc["running"] = true;
    return;
  }
  if (n >= 0) {
    // One entry per SSID, strongest signal wins.
    std::map<String, JsonObject> seen;
    JsonArray list = doc["networks"].to<JsonArray>();
    for (int i = 0; i < n; i++) {
      String ssid = WiFi.SSID(i);
      if (ssid.isEmpty()) continue;
      int rssi = WiFi.RSSI(i);
      auto it = seen.find(ssid);
      if (it != seen.end()) {
        if (rssi > it->second["rssi"].as<int>()) it->second["rssi"] = rssi;
        continue;
      }
      JsonObject o = list.add<JsonObject>();
      o["ssid"] = ssid;
      o["rssi"] = rssi;
      o["open"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
      seen[ssid] = o;
    }
    WiFi.scanDelete();
    doc["running"] = false;
    return;
  }
  // No scan yet (or the last one failed): start one in the background.
  if (WiFi.getMode() == WIFI_AP) WiFi.mode(WIFI_AP_STA);
  WiFi.scanNetworks(true);
  doc["running"] = true;
}

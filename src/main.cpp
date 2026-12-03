// ESP32 Web Flasher
//
// Stores firmware images on LittleFS and writes them to a second ESP32-family
// chip through its ROM serial bootloader. Everything is controlled from a web
// UI (or the JSON API behind it).

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <driver/gpio.h>
#include <esp_private/esp_gpio_reserve.h>

#include "EspLoader.h"
#include "Flasher.h"
#include "WifiLink.h"
#include "web_ui.h"

#ifndef TARGET_PIN_RX
#define TARGET_PIN_RX 16
#endif
#ifndef TARGET_PIN_TX
#define TARGET_PIN_TX 17
#endif
#ifndef TARGET_PIN_EN
#define TARGET_PIN_EN 25
#endif
#ifndef TARGET_PIN_BOOT
#define TARGET_PIN_BOOT 26
#endif
#ifndef DEFAULT_AP_PASSWORD
#define DEFAULT_AP_PASSWORD "flasher123"
#endif
#ifndef HOSTNAME
#define HOSTNAME "esp-flasher"
#endif

static const char *kFwDir = "/fw";
static const char *kTmpFile = "/fw/.upload.tmp";

struct Config {
  String ssid;
  String pass;
  String apPass;
  TargetPins pins;
};

static Config config;
static Preferences prefs;
static WebServer server(80);
static Flasher flasher;
static WifiLink wifi;

// ---------------------------------------------------------------------------
// Configuration

static String prefString(const char *key, const char *def) {
  return prefs.isKey(key) ? prefs.getString(key, def) : String(def);
}

static void loadConfig() {
  prefs.begin("flasher", false);  // read-write: creates the namespace on first boot
  config.ssid = prefString("ssid", "");
  config.pass = prefString("pass", "");
  config.apPass = prefString("appass", DEFAULT_AP_PASSWORD);
  config.pins.rx = prefs.getInt("rx", TARGET_PIN_RX);
  config.pins.tx = prefs.getInt("tx", TARGET_PIN_TX);
  config.pins.en = prefs.getInt("en", TARGET_PIN_EN);
  config.pins.boot = prefs.getInt("boot", TARGET_PIN_BOOT);
  prefs.end();
}

static void saveConfig() {
  prefs.begin("flasher", false);
  prefs.putString("ssid", config.ssid);
  prefs.putString("pass", config.pass);
  prefs.putString("appass", config.apPass);
  prefs.putInt("rx", config.pins.rx);
  prefs.putInt("tx", config.pins.tx);
  prefs.putInt("en", config.pins.en);
  prefs.putInt("boot", config.pins.boot);
  prefs.end();
}

// ---------------------------------------------------------------------------
// Image storage. Files are stored as /fw/<offset hex>_<name>, so the flash
// offset travels with the file.

static String sanitizeName(const String &in) {
  String out;
  int slash = max(in.lastIndexOf('/'), in.lastIndexOf('\\'));
  for (size_t i = slash + 1; i < in.length() && out.length() < 40; i++) {
    char c = in[i];
    out += (isalnum(c) || c == '.' || c == '-' || c == '_') ? c : '_';
  }
  if (out.isEmpty() || out[0] == '.') out = "image" + out;
  return out;
}

static bool parseStoredName(const String &file, uint32_t &offset, String &name) {
  if (file.length() < 10 || file[8] != '_') return false;
  char *end = nullptr;
  offset = strtoul(file.substring(0, 8).c_str(), &end, 16);
  if (!end || *end) return false;
  name = file.substring(9);
  return true;
}

static bool validStoredFile(const String &file) {
  uint32_t offset;
  String name;
  return file.indexOf('/') < 0 && file.indexOf("..") < 0 && parseStoredName(file, offset, name);
}

static bool parseNumber(const String &s, uint32_t &out) {
  if (s.isEmpty()) return false;
  char *end = nullptr;
  out = strtoul(s.c_str(), &end, 0);  // accepts 0x... and decimal
  return end && *end == '\0';
}

// ---------------------------------------------------------------------------
// HTTP helpers

static void sendJson(int code, JsonDocument &doc) {
  String out;
  serializeJson(doc, out);
  server.send(code, "application/json", out);
}

static void sendError(int code, const String &msg) {
  JsonDocument doc;
  doc["ok"] = false;
  doc["error"] = msg;
  sendJson(code, doc);
}

static void sendOk() {
  JsonDocument doc;
  doc["ok"] = true;
  sendJson(200, doc);
}

// ---------------------------------------------------------------------------
// Handlers

static void handleFiles() {
  JsonDocument doc;
  JsonArray files = doc["files"].to<JsonArray>();
  File dir = LittleFS.open(kFwDir);
  if (dir) {
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
      String file = f.name();
      uint32_t offset;
      String name;
      if (f.isDirectory() || !parseStoredName(file, offset, name)) continue;
      JsonObject o = files.add<JsonObject>();
      o["file"] = file;
      o["name"] = name;
      o["offset"] = offset;
      o["size"] = f.size();
    }
  }
  doc["fsTotal"] = LittleFS.totalBytes();
  doc["fsUsed"] = LittleFS.usedBytes();
  sendJson(200, doc);
}

// The core calls upload callbacks for raw (non-multipart) bodies too, and
// server.upload() is then invalid: only handle real multipart uploads.
static bool isMultipartUpload() {
  return server.header("Content-Type").startsWith("multipart/form-data");
}

static File uploadFile;
static String uploadError;
static String uploadPath;

static void handleUploadData() {
  if (!isMultipartUpload()) return;
  HTTPUpload &up = server.upload();
  switch (up.status) {
    case UPLOAD_FILE_START: {
      uploadError = "";
      uploadPath = "";
      uint32_t offset;
      if (flasher.busy()) {
        uploadError = "a flash job is running";
      } else if (!parseNumber(server.arg("offset"), offset)) {
        uploadError = "missing or invalid offset";
      } else if (offset % 0x1000 != 0) {
        uploadError = "offset must be a multiple of 0x1000";
      } else {
        size_t free = LittleFS.totalBytes() - LittleFS.usedBytes();
        int length = server.clientContentLength();
        if (length > 0 && size_t(length) + 16 * 1024 > free) {
          uploadError = "not enough storage (" + String(free / 1024) + " KB free)";
        }
      }
      if (uploadError.isEmpty()) {
        char prefix[16];
        snprintf(prefix, sizeof(prefix), "%08lx_", (unsigned long)offset);
        uploadPath = String(kFwDir) + "/" + prefix + sanitizeName(up.filename);
        uploadFile = LittleFS.open(kTmpFile, "w");
        if (!uploadFile) uploadError = "cannot create file";
      }
      break;
    }
    case UPLOAD_FILE_WRITE:
      if (uploadFile && uploadFile.write(up.buf, up.currentSize) != up.currentSize) {
        uploadError = "storage full";
        uploadFile.close();
        LittleFS.remove(kTmpFile);
      }
      break;
    case UPLOAD_FILE_END:
      if (uploadFile) {
        uploadFile.close();
        LittleFS.remove(uploadPath);
        if (!LittleFS.rename(kTmpFile, uploadPath)) uploadError = "cannot store file";
      }
      break;
    case UPLOAD_FILE_ABORTED:
      if (uploadFile) uploadFile.close();
      LittleFS.remove(kTmpFile);
      uploadError = "upload aborted";
      break;
  }
}

static int startFlashFromRequest(const String &list, String &err);

static void handleUploadDone() {
  // Take the state of this request and clear it for the next one.
  String uploadError = ::uploadError, uploadPath = ::uploadPath;
  ::uploadError = "";
  ::uploadPath = "";
  if (uploadError.length()) {
    sendError(400, uploadError);
    return;
  }
  if (uploadPath.isEmpty()) {
    sendError(400, "no file received");
    return;
  }
  String file = uploadPath.substring(strlen(kFwDir) + 1);
  JsonDocument doc;
  doc["ok"] = true;
  doc["file"] = file;
  // flash=1: flash the uploaded image right away (options as for /api/flash).
  if (server.arg("flash") == "1") {
    String err;
    int code = startFlashFromRequest(file, err);
    if (code != 200) {
      doc["ok"] = false;
      doc["error"] = "stored, but flashing did not start: " + err;
      return sendJson(code, doc);
    }
    doc["flashing"] = true;
  }
  sendJson(200, doc);
}

static void handleDelete() {
  String file = server.arg("file");
  if (!validStoredFile(file)) return sendError(400, "invalid file name");
  if (flasher.busy()) return sendError(409, "a flash job is running");
  if (!LittleFS.remove(String(kFwDir) + "/" + file)) return sendError(404, "file not found");
  sendOk();
}

static FlashOptions flashOptionsFromRequest() {
  FlashOptions opts;
  uint32_t v;
  if (parseNumber(server.arg("baud"), v)) opts.baud = v;
  if (parseNumber(server.arg("flashSize"), v)) opts.flashSize = v;
  if (server.hasArg("verify")) opts.verify = server.arg("verify") != "0";
  if (server.hasArg("reset")) opts.resetAfter = server.arg("reset") != "0";
  return opts;
}

static std::vector<String> splitList(const String &list) {
  std::vector<String> out;
  int start = 0;
  while (start <= (int)list.length() && list.length()) {
    int comma = list.indexOf(',', start);
    if (comma < 0) comma = list.length();
    String item = list.substring(start, comma);
    item.trim();
    out.push_back(item);
    start = comma + 1;
  }
  return out;
}

// ---------------------------------------------------------------------------
// Direct flashing: the files of a multipart upload go straight to the target,
// nothing is stored. Query: offsets=0x1000,0x10000 sizes=<bytes>,<bytes>
// (one entry per file part, in upload order), optional names=, plus baud,
// flashSize, verify and reset as for /api/flash. The response comes once
// the job has finished and carries its result.

static struct {
  bool started = false;  // first file part seen
  bool job = false;      // this request started a flash job
  bool active = false;   // job running and taking data
  size_t part = 0;       // index of the current file part
  uint32_t got = 0;      // bytes received for the current part
  String error;
  std::vector<FlashImage> images;
} direct;

static void resetDirect() {
  direct.started = direct.job = direct.active = false;
  direct.part = 0;
  direct.got = 0;
  direct.error = "";
  direct.images.clear();
}

static void failDirect(const String &err) {
  if (direct.error.isEmpty()) direct.error = err;
  if (direct.active) flasher.streamAbort();
  direct.active = false;
}

static void startDirect() {
  std::vector<String> offsets = splitList(server.arg("offsets"));
  std::vector<String> sizes = splitList(server.arg("sizes"));
  std::vector<String> names = splitList(server.arg("names"));
  if (offsets.empty() || offsets.size() != sizes.size())
    return failDirect("offsets and sizes must list one entry per file");
  for (size_t i = 0; i < offsets.size(); i++) {
    FlashImage img;
    if (!parseNumber(offsets[i], img.offset) || !parseNumber(sizes[i], img.size))
      return failDirect("invalid offset or size: " + offsets[i] + " / " + sizes[i]);
    img.name = i < names.size() && names[i].length() ? sanitizeName(names[i]) : "image" + String(i + 1);
    direct.images.push_back(img);
  }
  String err;
  if (!flasher.startStream(direct.images, flashOptionsFromRequest(), err)) return failDirect(err);
  direct.job = direct.active = true;
}

static void handleDirectData() {
  if (!isMultipartUpload()) return;
  HTTPUpload &up = server.upload();
  switch (up.status) {
    case UPLOAD_FILE_START:
      if (!direct.started) {
        direct.started = true;
        startDirect();
      } else if (direct.active) {
        direct.part++;
      }
      direct.got = 0;
      if (direct.active && direct.part >= direct.images.size())
        failDirect("more files than offsets");
      break;
    case UPLOAD_FILE_WRITE:
      if (!direct.active) break;  // job failed: drop the rest
      if (direct.got + up.currentSize > direct.images[direct.part].size) {
        failDirect(direct.images[direct.part].name + " is larger than its declared size");
        break;
      }
      direct.got += up.currentSize;
      if (!flasher.streamWrite(up.buf, up.currentSize)) direct.active = false;
      break;
    case UPLOAD_FILE_END:
      if (direct.active && direct.got != direct.images[direct.part].size)
        failDirect(direct.images[direct.part].name + " is smaller than its declared size");
      break;
    case UPLOAD_FILE_ABORTED:
      failDirect("upload aborted");
      resetDirect();
      break;
  }
}

static void handleDirectDone() {
  if (direct.active && direct.part + 1 < direct.images.size())
    failDirect("fewer files than offsets");
  String err = direct.error;
  bool ok = false;
  if (!direct.started) {
    err = "no file received";
  } else if (direct.job) {
    String jobErr;
    ok = flasher.waitForResult(180000, jobErr) && err.isEmpty();
    if (err.isEmpty()) err = jobErr;
  }
  resetDirect();
  JsonDocument doc;
  doc["ok"] = ok;
  if (!ok) doc["error"] = err.length() ? err : String("flashing failed");
  sendJson(ok ? 200 : 400, doc);
}

// Starts a flash job for a comma-separated list of stored files. Options come
// from the request: baud, flashSize, verify, reset. Returns an HTTP status.
static int startFlashFromRequest(const String &list, String &err) {
  std::vector<FlashImage> images;
  int start = 0;
  while (start < (int)list.length()) {
    int comma = list.indexOf(',', start);
    if (comma < 0) comma = list.length();
    String file = list.substring(start, comma);
    start = comma + 1;
    file.trim();
    if (file.isEmpty()) continue;
    FlashImage img;
    if (!validStoredFile(file) || !parseStoredName(file, img.offset, img.name)) {
      err = "invalid file name: " + file;
      return 400;
    }
    img.path = String(kFwDir) + "/" + file;
    File f = LittleFS.open(img.path, "r");
    if (!f) {
      err = "file not found: " + file;
      return 404;
    }
    img.size = f.size();
    f.close();
    images.push_back(img);
  }

  return flasher.startFlash(images, flashOptionsFromRequest(), err) ? 200 : 409;
}

static void handleFlash() {
  String err;
  int code = startFlashFromRequest(server.arg("files"), err);
  if (code != 200) return sendError(code, err);
  sendOk();
}

static void handleSimpleJob(bool (Flasher::*start)(String &)) {
  String err;
  if (!(flasher.*start)(err)) return sendError(409, err);
  sendOk();
}

static void handleStatus() {
  uint32_t logSince = 0, monSince = 0;
  parseNumber(server.arg("log"), logSince);
  parseNumber(server.arg("mon"), monSince);
  JsonDocument doc;
  flasher.status(doc, logSince, monSince);
  sendJson(200, doc);
}

static void handleMonitor() {
  uint32_t baud = 0;
  parseNumber(server.arg("baud"), baud);
  flasher.setMonitor(server.arg("enabled") == "1", baud);
  if (server.arg("clear") == "1") flasher.clearMonitor();
  sendOk();
}

// Pins the host board itself needs: SPI flash, PSRAM and USB. The IDF
// reservation check does not cover all of them.
static bool hostOwnsPin(int pin) {
#if CONFIG_IDF_TARGET_ESP32
  if (pin >= 6 && pin <= 11) return true;                     // SPI flash
  if ((pin == 16 || pin == 17) && psramFound()) return true;  // PSRAM (WROVER)
#elif CONFIG_IDF_TARGET_ESP32S3
  if (pin >= 26 && pin <= 32) return true;  // SPI flash
#if CONFIG_SPIRAM_MODE_OCT
  if (pin >= 33 && pin <= 37) return true;  // octal PSRAM
#endif
  if (pin == 19 || pin == 20) return true;  // USB D-/D+
#elif CONFIG_IDF_TARGET_ESP32C3
  if (pin >= 12 && pin <= 17) return true;  // SPI flash
  if (pin == 18 || pin == 19) return true;  // USB D-/D+
#elif CONFIG_IDF_TARGET_ESP32C6
  if (pin >= 24 && pin <= 30) return true;  // SPI flash
  if (pin == 12 || pin == 13) return true;  // USB D-/D+
#endif
  return false;
}

// EN and BOOT may be -1 (not wired); RX and TX are required.
static bool validPin(int pin, bool output, bool optional) {
  if (pin < 0) return optional && pin == -1;
  if (pin >= SOC_GPIO_PIN_COUNT) return false;
  if (esp_gpio_is_reserved(1ULL << pin) || hostOwnsPin(pin)) return false;
  return output ? GPIO_IS_VALID_OUTPUT_GPIO(pin) : GPIO_IS_VALID_GPIO(pin);
}

// Board pin labels, shown next to the GPIO numbers in the UI.
struct PinLabel {
  int gpio;
  const char *label;
};
#if defined(ARDUINO_XIAO_ESP32S3)
static const PinLabel kPinLabels[] = {{1, "D0"},  {2, "D1"},  {3, "D2"}, {4, "D3"},
                                      {5, "D4"},  {6, "D5"},  {43, "D6"}, {44, "D7"},
                                      {7, "D8"},  {8, "D9"},  {9, "D10"}};
#else
static const PinLabel kPinLabels[] = {};
#endif

static void handleGetConfig() {
  JsonDocument doc;
  doc["ssid"] = config.ssid;
  doc["hasPass"] = config.pass.length() > 0;
  doc["hostname"] = HOSTNAME;
  doc["hostChip"] = ESP.getChipModel();
  wifi.status(doc["wifi"].to<JsonObject>());
  JsonObject pins = doc["pins"].to<JsonObject>();
  pins["rx"] = config.pins.rx;
  pins["tx"] = config.pins.tx;
  pins["en"] = config.pins.en;
  pins["boot"] = config.pins.boot;
  JsonObject labels = doc["pinLabels"].to<JsonObject>();
  for (const PinLabel &l : kPinLabels) labels[String(l.gpio)] = l.label;
  sendJson(200, doc);
}

static void handleScan() {
  JsonDocument doc;
  wifi.scan(doc);
  sendJson(200, doc);
}


static void handleSetConfig() {
  bool wifiChanged = false;
  bool apChanged = false;
  if (server.hasArg("ssid") && server.arg("ssid") != config.ssid) {
    config.ssid = server.arg("ssid");
    wifiChanged = true;
  }
  // An empty password field keeps the stored one, unless the SSID changed.
  if (server.hasArg("pass") && (server.arg("pass").length() || wifiChanged)) {
    config.pass = server.arg("pass");
    wifiChanged = true;
  }
  if (server.hasArg("appass") && server.arg("appass").length()) {
    if (server.arg("appass").length() < 8)
      return sendError(400, "access point password needs at least 8 characters");
    config.apPass = server.arg("appass");
    apChanged = true;
  }

  TargetPins pins = config.pins;
  const char *names[] = {"rx", "tx", "en", "boot"};
  int *fields[] = {&pins.rx, &pins.tx, &pins.en, &pins.boot};
  for (int i = 0; i < 4; i++) {
    if (!server.hasArg(names[i])) continue;
    int pin = server.arg(names[i]).toInt();
    if (!validPin(pin, i != 0, i >= 2)) return sendError(400, String("invalid GPIO for ") + names[i]);
    *fields[i] = pin;
  }
  config.pins = pins;
  flasher.setPins(pins);
  saveConfig();

  // Respond first: applying WiFi settings can drop the client's connection.
  sendOk();
  if (apChanged) wifi.setApPassword(config.apPass);
  if (wifiChanged) wifi.setCredentials(config.ssid, config.pass);
}

// ---------------------------------------------------------------------------
// Serial console, for setting up WiFi over USB without the web UI.

static void printNetworkStatus() {
  JsonDocument doc;
  wifi.status(doc.to<JsonObject>());
  serializeJsonPretty(doc, Serial);
  Serial.println();
}

// Splits a command line into words; "double quotes" keep spaces together.
static std::vector<String> splitWords(const String &line) {
  std::vector<String> words;
  String cur;
  bool quoted = false, any = false;
  for (size_t i = 0; i < line.length(); i++) {
    char c = line[i];
    if (c == '"') {
      quoted = !quoted;
      any = true;
    } else if (c == ' ' && !quoted) {
      if (any) words.push_back(cur);
      cur = "";
      any = false;
    } else {
      cur += c;
      any = true;
    }
  }
  if (any) words.push_back(cur);
  return words;
}

static void handleSerialCommand(const String &line) {
  std::vector<String> w = splitWords(line);
  if (w.empty()) return;
  String cmd = w[0];
  cmd.toLowerCase();
  if (cmd == "wifi" && w.size() >= 2) {
    if (w[1] == "clear" && w.size() == 2) {
      config.ssid = "";
      config.pass = "";
    } else {
      config.ssid = w[1];
      config.pass = w.size() >= 3 ? w[2] : "";
    }
    saveConfig();
    wifi.setCredentials(config.ssid, config.pass);
  } else if (cmd == "pins" && w.size() == 5) {
    TargetPins p{(int)w[1].toInt(), (int)w[2].toInt(), (int)w[3].toInt(), (int)w[4].toInt()};
    if (!validPin(p.rx, false, false) || !validPin(p.tx, true, false) ||
        !validPin(p.en, true, true) || !validPin(p.boot, true, true)) {
      Serial.println("invalid GPIO");
      return;
    }
    config.pins = p;
    saveConfig();
    flasher.setPins(p);
    Serial.printf("Target pins: RX %d, TX %d, EN %d, BOOT %d\n", p.rx, p.tx, p.en, p.boot);
  } else if (cmd == "status") {
    printNetworkStatus();
    Serial.printf("Target pins: RX %d, TX %d, EN %d, BOOT %d\n", config.pins.rx, config.pins.tx,
                  config.pins.en, config.pins.boot);
  } else if (cmd == "restart") {
    ESP.restart();
  } else {
    Serial.println("Commands:\n"
                   "  wifi <ssid> [password]   join a network (use \"quotes\" for spaces)\n"
                   "  wifi clear               forget the network, access point only\n"
                   "  pins <rx> <tx> <en> <boot>  target pins (-1 for EN/BOOT: not wired)\n"
                   "  status                   show the network status\n"
                   "  restart                  restart the flasher");
  }
}

static void pollSerialConsole() {
  static String line;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r' || c == '\n') {
      if (line.length()) handleSerialCommand(line);
      line = "";
    } else if (line.length() < 200) {
      line += c;
    }
  }
}

static void setupRoutes() {
  server.on("/", HTTP_GET, [] { server.send_P(200, "text/html", INDEX_HTML); });
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/files", HTTP_GET, handleFiles);
  server.on("/api/upload", HTTP_POST, handleUploadDone, handleUploadData);
  server.on("/api/delete", HTTP_POST, handleDelete);
  server.on("/api/flash", HTTP_POST, handleFlash);
  server.on("/api/flash-direct", HTTP_POST, handleDirectDone, handleDirectData);
  server.on("/api/detect", HTTP_POST, [] { handleSimpleJob(&Flasher::startDetect); });
  server.on("/api/reset", HTTP_POST, [] { handleSimpleJob(&Flasher::startReset); });
  server.on("/api/cancel", HTTP_POST, [] {
    flasher.cancel();
    sendOk();
  });
  server.on("/api/monitor", HTTP_POST, handleMonitor);
  server.on("/api/config", HTTP_GET, handleGetConfig);
  server.on("/api/config", HTTP_POST, handleSetConfig);
  server.on("/api/scan", HTTP_GET, handleScan);
  server.on("/api/reboot", HTTP_POST, [] {
    sendOk();
    delay(500);
    ESP.restart();
  });
  server.onNotFound([] { sendError(404, "not found"); });
}

// ---------------------------------------------------------------------------

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\nESP32 Web Flasher");

  if (!LittleFS.begin(true)) {
    Serial.println("LittleFS mount failed");
  }
  LittleFS.mkdir(kFwDir);
  LittleFS.remove(kTmpFile);

  loadConfig();
  flasher.begin(config.pins);
  wifi.begin(HOSTNAME, config.ssid, config.pass, config.apPass);

  if (MDNS.begin(HOSTNAME)) MDNS.addService("http", "tcp", 80);
  setupRoutes();
  static const char *headers[] = {"Content-Type"};
  server.collectHeaders(headers, 1);
  server.begin();
  Serial.printf("Web UI: http://%s/ or http://%s.local/ (type 'help' for serial commands)\n",
                wifi.ip().toString().c_str(), HOSTNAME);
}

void loop() {
  server.handleClient();
  wifi.loop();
  pollSerialConsole();
  delay(2);
}

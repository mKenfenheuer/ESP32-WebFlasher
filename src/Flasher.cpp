#include "Flasher.h"

#include <LittleFS.h>
#include <MD5Builder.h>
#include <stdarg.h>

#include <algorithm>

Flasher::Flasher() : _serial(1), _loader(_serial) {}

void Flasher::begin(const TargetPins &pins) {
  {
    std::lock_guard<std::mutex> lock(_mtx);
    _pins = pins;
    _pinsChanged = true;
  }
  _loader.begin(pins, EspLoader::kRomBaud);
  _uartReady = true;
  _uartBaud = EspLoader::kRomBaud;
  _stream = xStreamBufferCreate(16 * 1024, 1);
  xTaskCreatePinnedToCore(taskEntry, "flasher", 8192, this, 2, &_task, ARDUINO_RUNNING_CORE);
  log("Flasher ready (RX %d, TX %d, EN %d, BOOT %d)", pins.rx, pins.tx, pins.en, pins.boot);
}

void Flasher::setPins(const TargetPins &pins) {
  std::lock_guard<std::mutex> lock(_mtx);
  _pins = pins;
  _pinsChanged = true;
}

TargetPins Flasher::pins() {
  std::lock_guard<std::mutex> lock(_mtx);
  return _pins;
}

bool Flasher::busy() {
  std::lock_guard<std::mutex> lock(_mtx);
  return _state == State::Busy || _pending != nullptr;
}

// ---------------------------------------------------------------------------
// Job submission (called from the web server)

bool Flasher::submit(std::unique_ptr<Job> job, String &err) {
  {
    std::lock_guard<std::mutex> lock(_mtx);
    if (_state == State::Busy || _pending) {
      err = "a job is already running";
      return false;
    }
    _pending = std::move(job);
    _state = State::Busy;
    _phase = "Queued";
    _error = "";
    _done = 0;
    _total = 0;
    _jobId++;
    _jobStart = millis();
  }
  _cancel = false;
  xTaskNotifyGive(_task);
  return true;
}

// Checks alignment, flash size and overlaps. Takes a copy: sorting must not
// change the write order of a stream job.
bool Flasher::validateImages(std::vector<FlashImage> images, const FlashOptions &opts,
                             String &err) {
  if (images.empty()) {
    err = "no images selected";
    return false;
  }
  std::sort(images.begin(), images.end(),
            [](const FlashImage &a, const FlashImage &b) { return a.offset < b.offset; });
  for (size_t i = 0; i < images.size(); i++) {
    const FlashImage &img = images[i];
    if (img.offset % 0x1000 != 0) {
      err = img.name + ": offset is not 4 KB aligned";
      return false;
    }
    if (uint64_t(img.offset) + img.size > opts.flashSize) {
      err = img.name + ": does not fit into the selected flash size";
      return false;
    }
    if (i + 1 < images.size() && img.offset + img.size > images[i + 1].offset) {
      err = img.name + " overlaps " + images[i + 1].name;
      return false;
    }
    if (img.size == 0) {
      err = img.name + " is empty";
      return false;
    }
  }
  return true;
}

bool Flasher::startFlash(std::vector<FlashImage> images, const FlashOptions &opts, String &err) {
  if (!validateImages(images, opts, err)) return false;
  std::sort(images.begin(), images.end(),
            [](const FlashImage &a, const FlashImage &b) { return a.offset < b.offset; });
  std::unique_ptr<Job> job(new Job{JobType::Flash, std::move(images), opts});
  return submit(std::move(job), err);
}

bool Flasher::startStream(std::vector<FlashImage> images, const FlashOptions &opts, String &err) {
  if (!validateImages(images, opts, err)) return false;
  if (busy()) {
    err = "a job is already running";
    return false;
  }
  xStreamBufferReset(_stream);  // nobody reads or writes while idle
  _streamAborted = false;
  _streamOpen = true;
  std::unique_ptr<Job> job(new Job{JobType::Stream, std::move(images), opts});
  if (!submit(std::move(job), err)) {
    _streamOpen = false;
    return false;
  }
  return true;
}

bool Flasher::streamWrite(const uint8_t *data, size_t len) {
  while (len > 0) {
    if (!_streamOpen) return false;
    size_t sent = xStreamBufferSend(_stream, data, len, pdMS_TO_TICKS(200));
    data += sent;
    len -= sent;
  }
  return true;
}

void Flasher::streamAbort() { _streamAborted = true; }

// Reads exactly len bytes of streamed image data.
bool Flasher::readStream(uint8_t *buf, size_t len, String &err) {
  size_t have = 0;
  uint32_t lastData = millis();
  while (have < len) {
    if (_cancel) {
      err = "cancelled";
      return false;
    }
    size_t n = xStreamBufferReceive(_stream, buf + have, len - have, pdMS_TO_TICKS(200));
    if (n > 0) {
      have += n;
      lastData = millis();
    } else if (_streamAborted) {
      err = "upload aborted";
      return false;
    } else if (millis() - lastData > 30000) {
      err = "upload stalled (no data for 30 s)";
      return false;
    }
  }
  return true;
}

bool Flasher::waitForResult(uint32_t timeoutMs, String &err) {
  uint32_t start = millis();
  while (busy() && millis() - start < timeoutMs) delay(20);
  std::lock_guard<std::mutex> lock(_mtx);
  if (_state == State::Busy) {
    err = "job still running";
    return false;
  }
  err = _error;
  return _state == State::Ok;
}

bool Flasher::startDetect(String &err) {
  return submit(std::unique_ptr<Job>(new Job{JobType::Detect, {}, {}}), err);
}

bool Flasher::startReset(String &err) {
  return submit(std::unique_ptr<Job>(new Job{JobType::Reset, {}, {}}), err);
}

void Flasher::cancel() { _cancel = true; }

void Flasher::setMonitor(bool enabled, uint32_t baud) {
  std::lock_guard<std::mutex> lock(_mtx);
  _monitor = enabled;
  if (baud) _monitorBaud = baud;
}

void Flasher::clearMonitor() {
  std::lock_guard<std::mutex> lock(_mtx);
  _monPos = 0;
}

// ---------------------------------------------------------------------------
// Status, log and progress

void Flasher::log(const char *fmt, ...) {
  char buf[192];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  Serial.printf("[flasher] %s\n", buf);
  std::lock_guard<std::mutex> lock(_mtx);
  _log[_logSeq % kLogLines] = buf;
  _logSeq++;
}

void Flasher::setPhase(const String &phase) {
  std::lock_guard<std::mutex> lock(_mtx);
  _phase = phase;
}

void Flasher::setProgress(uint32_t done, uint32_t total) {
  std::lock_guard<std::mutex> lock(_mtx);
  _done = done;
  _total = total;
}

void Flasher::status(JsonDocument &doc, uint32_t logSince, uint32_t monSince) {
  std::lock_guard<std::mutex> lock(_mtx);
  static const char *states[] = {"idle", "busy", "ok", "error"};
  doc["state"] = states[int(_state)];
  doc["phase"] = _phase;
  doc["error"] = _error;
  doc["chip"] = _chip;
  doc["done"] = _done;
  doc["total"] = _total;
  doc["jobId"] = _jobId;
  doc["elapsedMs"] = _state == State::Busy ? millis() - _jobStart : _jobMs;

  uint32_t first = _logSeq > kLogLines ? _logSeq - kLogLines : 0;
  if (logSince < first) logSince = first;
  JsonArray lines = doc["log"].to<JsonArray>();
  for (uint32_t i = logSince; i < _logSeq; i++) lines.add(_log[i % kLogLines]);
  doc["logSeq"] = _logSeq;

  JsonObject mon = doc["monitor"].to<JsonObject>();
  mon["enabled"] = _monitor;
  mon["baud"] = _monitorBaud;
  uint32_t monFirst = _monPos > kMonSize ? _monPos - kMonSize : 0;
  if (monSince > _monPos) monSince = 0;  // buffer was cleared
  if (monSince < monFirst) monSince = monFirst;
  String text;
  text.reserve(_monPos - monSince);
  for (uint32_t i = monSince; i < _monPos; i++) text += _mon[i % kMonSize];
  mon["text"] = text;
  mon["pos"] = _monPos;
}

// ---------------------------------------------------------------------------
// Worker task

void Flasher::taskEntry(void *arg) { static_cast<Flasher *>(arg)->taskLoop(); }

void Flasher::taskLoop() {
  for (;;) {
    bool monitor;
    {
      std::lock_guard<std::mutex> lock(_mtx);
      monitor = _monitor;
    }
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(monitor ? 5 : 50));

    std::unique_ptr<Job> job;
    {
      std::lock_guard<std::mutex> lock(_mtx);
      job = std::move(_pending);
    }
    if (job) {
      run(*job);
    } else if (monitor) {
      pumpMonitor();
    }
  }
}

void Flasher::run(Job &job) {
  TargetPins pins;
  {
    std::lock_guard<std::mutex> lock(_mtx);
    pins = _pins;
    _pinsChanged = false;
  }
  _loader.begin(pins, EspLoader::kRomBaud);
  _uartReady = true;
  _uartBaud = EspLoader::kRomBaud;

  String err;
  bool ok = true;
  switch (job.type) {
    case JobType::Flash:
    case JobType::Stream: ok = runFlash(job, err); break;
    case JobType::Detect: ok = runDetect(err); break;
    case JobType::Reset: ok = runReset(err); break;
  }
  if (!ok) {
    _loader.releasePins();
    log("ERROR: %s", err.c_str());
  }
  _streamOpen = false;  // stop accepting streamed data

  std::lock_guard<std::mutex> lock(_mtx);
  _state = ok ? State::Ok : State::Error;
  _error = err;
  _phase = ok ? "Done" : "Failed";
  _jobMs = millis() - _jobStart;
}

// Resets the target into its application. When the serial monitor is on,
// the UART switches to the monitor baud first so the boot log is captured.
void Flasher::resetIntoApp() {
  bool monitor;
  uint32_t baud;
  {
    std::lock_guard<std::mutex> lock(_mtx);
    monitor = _monitor;
    baud = _monitorBaud;
  }
  if (monitor && _uartBaud != baud) {
    _serial.flush();
    _serial.updateBaudRate(baud);
    _uartBaud = baud;
  }
  while (_serial.available()) _serial.read();
  if (_loader.canReset()) {
    _loader.hardReset();
  } else {
    _loader.releasePins();
    log("No EN pin: press RESET on the target to start its firmware");
  }
}

bool Flasher::connectTarget(String &err) {
  if (_loader.canReset()) {
    setPhase("Connecting to target");
    log("Connecting to target...");
  } else {
    setPhase("Press RESET on the target now");
    log("No EN pin: press RESET on the target within %lu s",
        (unsigned long)(EspLoader::kManualResetWaitMs / 1000));
  }
  if (!_loader.connect(err)) return false;
  const char *name = chipName(_loader.chip());
  {
    std::lock_guard<std::mutex> lock(_mtx);
    _chip = name;
  }
  log("Detected %s", name);
  return true;
}

bool Flasher::runReset(String &err) {
  if (!_loader.canReset()) {
    err = "no EN pin configured: reset the target by hand";
    return false;
  }
  setPhase("Resetting target");
  resetIntoApp();
  log("Target reset");
  return true;
}

bool Flasher::runDetect(String &err) {
  if (!connectTarget(err)) return false;
  resetIntoApp();
  return true;
}

bool Flasher::runFlash(Job &job, String &err) {
  uint32_t total = 0;
  for (const FlashImage &img : job.images) total += img.size;
  setProgress(0, total);

  if (!connectTarget(err)) return false;

  if (job.opts.baud != EspLoader::kRomBaud) {
    setPhase("Changing baud rate");
    if (!_loader.changeBaud(job.opts.baud, err)) return false;
    _uartBaud = job.opts.baud;
    log("Baud rate %lu", (unsigned long)job.opts.baud);
  }

  setPhase("Attaching flash");
  if (!_loader.attachFlash(job.opts.flashSize, err)) return false;

  static uint8_t block[EspLoader::kBlockSize];
  uint32_t done = 0;
  uint32_t started = millis();

  const bool stream = job.type == JobType::Stream;
  for (const FlashImage &img : job.images) {
    File f;
    if (!stream) {
      f = LittleFS.open(img.path, "r");
      if (!f) {
        err = "cannot open " + img.path;
        return false;
      }
    }
    uint32_t size = stream ? img.size : f.size();
    if (size == 0) {
      err = img.name + " is empty";
      return false;
    }
    char where[16];
    snprintf(where, sizeof(where), "0x%05lX", (unsigned long)img.offset);

    setPhase("Erasing " + img.name + " @ " + where);
    log("Erasing %lu bytes at %s", (unsigned long)size, where);
    if (!_loader.flashBegin(size, img.offset, err)) return false;

    setPhase("Writing " + img.name + " @ " + where);
    MD5Builder md5;
    md5.begin();
    uint32_t seq = 0;
    uint32_t remaining = size;
    while (remaining > 0) {
      if (_cancel) {
        err = "cancelled";
        return false;
      }
      size_t want = std::min<uint32_t>(remaining, EspLoader::kBlockSize);
      size_t n = want;
      if (stream) {
        if (!readStream(block, want, err)) return false;
      } else if (f.read(block, want) != want) {
        err = "read error in " + img.name;
        return false;
      }
      md5.add(block, n);
      if (n < EspLoader::kBlockSize) memset(block + n, 0xFF, EspLoader::kBlockSize - n);
      if (!_loader.flashData(block, seq++, err)) {
        err = img.name + ": " + err;
        return false;
      }
      remaining -= n;
      done += n;
      setProgress(done, total);
    }
    if (f) f.close();
    md5.calculate();
    String localMd5 = md5.toString();
    log("Wrote %s (%lu bytes) at %s", img.name.c_str(), (unsigned long)size, where);

    if (job.opts.verify) {
      setPhase("Verifying " + img.name);
      String targetMd5;
      if (!_loader.flashMd5(img.offset, size, targetMd5, err)) return false;
      if (!targetMd5.equalsIgnoreCase(localMd5)) {
        err = img.name + ": verify failed (expected " + localMd5 + ", got " + targetMd5 + ")";
        return false;
      }
      log("Verified %s (MD5 %s)", img.name.c_str(), localMd5.c_str());
    }
  }

  uint32_t ms = millis() - started;
  log("Flashed %u image(s), %lu bytes in %.1f s (%.1f KB/s)", (unsigned)job.images.size(),
      (unsigned long)total, ms / 1000.0, ms ? total / 1.024 / ms : 0.0);

  if (job.opts.resetAfter) {
    setPhase("Resetting target");
    resetIntoApp();
    if (_loader.canReset()) log("Target reset, application started");
  } else {
    _loader.releasePins();
    log("Target left in download mode");
  }
  return true;
}

void Flasher::pumpMonitor() {
  TargetPins pins;
  uint32_t baud;
  bool pinsChanged;
  {
    std::lock_guard<std::mutex> lock(_mtx);
    pins = _pins;
    baud = _monitorBaud;
    pinsChanged = _pinsChanged;
    _pinsChanged = false;
  }
  if (!_uartReady || pinsChanged) {
    _loader.begin(pins, baud);
    _uartReady = true;
    _uartBaud = baud;
  } else if (_uartBaud != baud) {
    _serial.updateBaudRate(baud);
    _uartBaud = baud;
  }

  uint8_t buf[256];
  size_t n = 0;
  while (n < sizeof(buf) && _serial.available()) {
    int c = _serial.read();
    if (c < 0) break;
    if (c == '\r') continue;
    // Keep the text JSON- and display-safe.
    buf[n++] = (c == '\n' || c == '\t' || (c >= 0x20 && c < 0x7F)) ? uint8_t(c) : '.';
  }
  if (n == 0) return;
  std::lock_guard<std::mutex> lock(_mtx);
  for (size_t i = 0; i < n; i++) _mon[(_monPos + i) % kMonSize] = char(buf[i]);
  _monPos += n;
}

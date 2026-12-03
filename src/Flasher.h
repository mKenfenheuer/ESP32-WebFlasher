// Runs flash jobs against the target in a background task and keeps the
// status, the log and the target's serial output for the web UI.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include <freertos/stream_buffer.h>

#include <memory>
#include <mutex>
#include <vector>

#include "EspLoader.h"

struct FlashImage {
  String path;  // file on LittleFS; empty for images streamed from a request
  String name;  // display name
  uint32_t offset = 0;
  uint32_t size = 0;
};

struct FlashOptions {
  uint32_t baud = 460800;
  uint32_t flashSize = 4 * 1024 * 1024;
  bool verify = true;
  bool resetAfter = true;
};

class Flasher {
 public:
  Flasher();

  void begin(const TargetPins &pins);
  void setPins(const TargetPins &pins);
  TargetPins pins();

  bool startFlash(std::vector<FlashImage> images, const FlashOptions &opts, String &err);

  // Direct flashing without storage: starts a job that writes the images in
  // the given order from data passed to streamWrite() (all images back to
  // back, each exactly img.size bytes).
  bool startStream(std::vector<FlashImage> images, const FlashOptions &opts, String &err);
  // Blocks until the data is queued. Returns false once the job no longer
  // takes data (it failed or was cancelled).
  bool streamWrite(const uint8_t *data, size_t len);
  // Tells the job that no more data comes (the client went away).
  void streamAbort();
  // Waits for the running job to finish; returns its result.
  bool waitForResult(uint32_t timeoutMs, String &err);
  bool startDetect(String &err);
  bool startReset(String &err);
  void cancel();
  bool busy();

  void setMonitor(bool enabled, uint32_t baud);
  void clearMonitor();

  // Fills doc with the status, log lines newer than logSince and serial
  // output from position monSince on.
  void status(JsonDocument &doc, uint32_t logSince, uint32_t monSince);

 private:
  enum class JobType { Flash, Stream, Detect, Reset };
  enum class State { Idle, Busy, Ok, Error };

  struct Job {
    JobType type;
    std::vector<FlashImage> images;
    FlashOptions opts;
  };

  static void taskEntry(void *arg);
  void taskLoop();
  bool submit(std::unique_ptr<Job> job, String &err);
  static bool validateImages(std::vector<FlashImage> images, const FlashOptions &opts, String &err);
  bool readStream(uint8_t *buf, size_t len, String &err);
  void run(Job &job);
  bool runFlash(Job &job, String &err);
  bool runDetect(String &err);
  bool runReset(String &err);
  void resetIntoApp();
  bool connectTarget(String &err);
  void pumpMonitor();

  void log(const char *fmt, ...);
  void setPhase(const String &phase);
  void setProgress(uint32_t done, uint32_t total);

  std::mutex _mtx;
  TaskHandle_t _task = nullptr;
  HardwareSerial _serial;
  EspLoader _loader;

  // Guarded by _mtx
  TargetPins _pins{-1, -1, -1, -1};
  std::unique_ptr<Job> _pending;
  State _state = State::Idle;
  String _phase = "Idle";
  String _error;
  String _chip;
  uint32_t _done = 0;
  uint32_t _total = 0;
  uint32_t _jobId = 0;
  uint32_t _jobStart = 0;
  uint32_t _jobMs = 0;
  bool _monitor = false;
  uint32_t _monitorBaud = 115200;

  static constexpr size_t kLogLines = 80;
  String _log[kLogLines];
  uint32_t _logSeq = 0;  // number of lines ever logged

  static constexpr size_t kMonSize = 16 * 1024;
  char _mon[kMonSize];
  uint32_t _monPos = 0;  // number of bytes ever received

  // Direct flashing
  StreamBufferHandle_t _stream = nullptr;
  volatile bool _streamOpen = false;     // a stream job is queued or running
  volatile bool _streamAborted = false;  // the client stopped sending

  // Owned by the task
  volatile bool _cancel = false;
  bool _uartReady = false;
  uint32_t _uartBaud = 0;
  bool _pinsChanged = true;
};

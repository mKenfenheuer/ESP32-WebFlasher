// Minimal implementation of the Espressif ROM serial bootloader protocol
// (the protocol esptool speaks), used to write flash on a target chip.
#pragma once

#include <Arduino.h>

enum class TargetChip : uint8_t {
  Unknown,
  ESP8266,
  ESP32,
  ESP32S2,
  ESP32S3,
  ESP32C2,
  ESP32C3,
  ESP32C5,
  ESP32C6,
  ESP32C61,
  ESP32H2,
  ESP32P4,
};

const char *chipName(TargetChip chip);

// Default flash offset of the second-stage bootloader for a chip.
uint32_t bootloaderOffset(TargetChip chip);

struct TargetPins {
  int rx;    // host RX  <- target TX0
  int tx;    // host TX  -> target RX0
  int en;    // host pin -> target EN / CHIP_PU (reset); -1: not wired
  int boot;  // host pin -> target boot strapping pin (GPIO0, or GPIO9 on C3/C6/H2); -1: not wired
};

class EspLoader {
 public:
  static constexpr uint32_t kRomBaud = 115200;
  static constexpr uint32_t kBlockSize = 0x400;  // ROM FLASH_WRITE_SIZE
  // Without an EN line the user resets the target by hand within this time.
  static constexpr uint32_t kManualResetWaitMs = 20000;

  explicit EspLoader(HardwareSerial &serial) : _serial(serial) {}

  // Configures the UART and the control pins. Safe to call repeatedly.
  void begin(const TargetPins &pins, uint32_t baud);
  void end();

  // Resets the target into the ROM bootloader, syncs and detects the chip.
  bool connect(String &err);
  bool changeBaud(uint32_t baud, String &err);
  // SPI_ATTACH + SPI_SET_PARAMS. flashSize in bytes.
  bool attachFlash(uint32_t flashSize, String &err);

  bool flashBegin(uint32_t size, uint32_t offset, String &err);
  // data must hold exactly kBlockSize bytes (pad the last block with 0xFF).
  bool flashData(const uint8_t *data, uint32_t seq, String &err);
  bool flashMd5(uint32_t offset, uint32_t size, String &md5Hex, String &err);
  bool readReg(uint32_t addr, uint32_t &value, String &err);

  // Pulses EN with the boot pin released: the target runs its application.
  void hardReset();
  // Releases both control pins (high-Z with pull-up).
  void releasePins();

  TargetChip chip() const { return _chip; }
  bool canReset() const { return _pins.en >= 0; }
  HardwareSerial &serial() { return _serial; }

 private:
  struct Response {
    uint32_t value = 0;
    uint8_t data[64];
    size_t len = 0;  // response data length (without status bytes)
  };

  bool sync();
  bool detectChip(String &err);
  // respLen: expected response data length; the two status bytes follow it.
  bool command(uint8_t op, const uint8_t *data, size_t len, uint32_t checksum,
               uint32_t timeoutMs, size_t respLen, Response *resp, String &err);
  void sendFrame(const uint8_t *data, size_t len);
  int readFrame(uint8_t *buf, size_t cap, uint32_t timeoutMs);
  void flushInput(uint32_t quietMs = 20);
  void enterBootloader(uint32_t holdMs);
  void assertPin(int pin);
  void releasePin(int pin);

  HardwareSerial &_serial;
  TargetPins _pins{-1, -1, -1, -1};
  TargetChip _chip = TargetChip::Unknown;
  uint8_t _tx[2 * (8 + 16 + kBlockSize) + 2];
  uint8_t _rx[256];
};

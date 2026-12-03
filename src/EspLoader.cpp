#include "EspLoader.h"

namespace {

// ROM bootloader commands
constexpr uint8_t CMD_FLASH_BEGIN = 0x02;
constexpr uint8_t CMD_FLASH_DATA = 0x03;
constexpr uint8_t CMD_SYNC = 0x08;
constexpr uint8_t CMD_READ_REG = 0x0A;
constexpr uint8_t CMD_SPI_SET_PARAMS = 0x0B;
constexpr uint8_t CMD_SPI_ATTACH = 0x0D;
constexpr uint8_t CMD_CHANGE_BAUDRATE = 0x0F;
constexpr uint8_t CMD_SPI_FLASH_MD5 = 0x13;
constexpr uint8_t CMD_GET_SECURITY_INFO = 0x14;

constexpr uint8_t SLIP_END = 0xC0;
constexpr uint8_t SLIP_ESC = 0xDB;
constexpr uint8_t SLIP_ESC_END = 0xDC;
constexpr uint8_t SLIP_ESC_ESC = 0xDD;

constexpr uint32_t CHIP_DETECT_MAGIC_REG = 0x40001000;
constexpr uint32_t DEFAULT_TIMEOUT_MS = 3000;

void put32(uint8_t *p, uint32_t v) {
  p[0] = v & 0xFF;
  p[1] = (v >> 8) & 0xFF;
  p[2] = (v >> 16) & 0xFF;
  p[3] = (v >> 24) & 0xFF;
}

uint32_t get32(const uint8_t *p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// Timeout that scales with the amount of data, like esptool's timeout_per_mb().
uint32_t timeoutPerMb(uint32_t msPerMb, uint32_t size) {
  uint32_t t = uint32_t((uint64_t(msPerMb) * size) / 1000000ULL);
  return t < DEFAULT_TIMEOUT_MS ? DEFAULT_TIMEOUT_MS : t;
}

TargetChip chipFromId(uint32_t id) {
  switch (id) {
    case 0: return TargetChip::ESP32;
    case 2: return TargetChip::ESP32S2;
    case 5: return TargetChip::ESP32C3;
    case 9: return TargetChip::ESP32S3;
    case 12: return TargetChip::ESP32C2;
    case 13: return TargetChip::ESP32C6;
    case 16: return TargetChip::ESP32H2;
    case 18: return TargetChip::ESP32P4;
    case 20: return TargetChip::ESP32C61;
    case 23: return TargetChip::ESP32C5;
    default: return TargetChip::Unknown;
  }
}

TargetChip chipFromMagic(uint32_t magic) {
  switch (magic) {
    case 0xFFF0C101: return TargetChip::ESP8266;
    case 0x00F01D83: return TargetChip::ESP32;
    case 0x000007C6: return TargetChip::ESP32S2;
    case 0x00000009: return TargetChip::ESP32S3;
    case 0x6F51306F:
    case 0x7C41A06F: return TargetChip::ESP32C2;
    case 0x6921506F:
    case 0x1B31506F:
    case 0x4881606F:
    case 0x4361606F: return TargetChip::ESP32C3;
    case 0x2CE0806F: return TargetChip::ESP32C6;
    case 0xD7B73E80: return TargetChip::ESP32H2;
    default: return TargetChip::Unknown;
  }
}

}  // namespace

const char *chipName(TargetChip chip) {
  switch (chip) {
    case TargetChip::ESP8266: return "ESP8266";
    case TargetChip::ESP32: return "ESP32";
    case TargetChip::ESP32S2: return "ESP32-S2";
    case TargetChip::ESP32S3: return "ESP32-S3";
    case TargetChip::ESP32C2: return "ESP32-C2";
    case TargetChip::ESP32C3: return "ESP32-C3";
    case TargetChip::ESP32C5: return "ESP32-C5";
    case TargetChip::ESP32C6: return "ESP32-C6";
    case TargetChip::ESP32C61: return "ESP32-C61";
    case TargetChip::ESP32H2: return "ESP32-H2";
    case TargetChip::ESP32P4: return "ESP32-P4";
    default: return "unknown";
  }
}

uint32_t bootloaderOffset(TargetChip chip) {
  switch (chip) {
    case TargetChip::ESP32:
    case TargetChip::ESP32S2: return 0x1000;
    case TargetChip::ESP32P4:
    case TargetChip::ESP32C5: return 0x2000;
    default: return 0x0;
  }
}

// ---------------------------------------------------------------------------
// Pins and UART

void EspLoader::begin(const TargetPins &pins, uint32_t baud) {
  _pins = pins;
  releasePins();
  _serial.end();
  _serial.setRxBufferSize(2048);
  _serial.begin(baud, SERIAL_8N1, _pins.rx, _pins.tx);
}

void EspLoader::end() {
  _serial.end();
  releasePins();
}

// The control pins act like open-drain outputs: driven low when asserted,
// input with pull-up when released, so they never fight the target's own
// pull-ups or its EN button.
void EspLoader::assertPin(int pin) {
  if (pin < 0) return;
  digitalWrite(pin, LOW);
  pinMode(pin, OUTPUT);
  digitalWrite(pin, LOW);
}

void EspLoader::releasePin(int pin) {
  if (pin < 0) return;
  pinMode(pin, INPUT_PULLUP);
}

void EspLoader::releasePins() {
  releasePin(_pins.boot);
  releasePin(_pins.en);
}

void EspLoader::enterBootloader(uint32_t holdMs) {
  assertPin(_pins.boot);  // strap pin low: download mode
  assertPin(_pins.en);    // hold in reset
  delay(100);
  releasePin(_pins.en);   // leave reset while the strap pin is still low
  delay(holdMs);
  releasePin(_pins.boot);
}

void EspLoader::hardReset() {
  releasePin(_pins.boot);
  assertPin(_pins.en);
  delay(100);
  releasePin(_pins.en);
}

// ---------------------------------------------------------------------------
// SLIP framing

void EspLoader::sendFrame(const uint8_t *data, size_t len) {
  size_t n = 0;
  _tx[n++] = SLIP_END;
  for (size_t i = 0; i < len; i++) {
    uint8_t b = data[i];
    if (b == SLIP_END) {
      _tx[n++] = SLIP_ESC;
      _tx[n++] = SLIP_ESC_END;
    } else if (b == SLIP_ESC) {
      _tx[n++] = SLIP_ESC;
      _tx[n++] = SLIP_ESC_ESC;
    } else {
      _tx[n++] = b;
    }
  }
  _tx[n++] = SLIP_END;
  _serial.write(_tx, n);
}

// Reads one SLIP frame. Bytes outside a frame (boot messages) are skipped.
// Returns the decoded length, or -1 on timeout.
int EspLoader::readFrame(uint8_t *buf, size_t cap, uint32_t timeoutMs) {
  uint32_t start = millis();
  bool inFrame = false;
  bool escaped = false;
  size_t n = 0;
  while (millis() - start < timeoutMs) {
    int c = _serial.read();
    if (c < 0) {
      delay(1);
      continue;
    }
    if (!inFrame) {
      if (c == SLIP_END) {
        inFrame = true;
        n = 0;
        escaped = false;
      }
      continue;
    }
    if (c == SLIP_END) {
      if (n == 0) continue;  // back-to-back delimiters: treat as frame start
      return int(n);
    }
    if (escaped) {
      escaped = false;
      if (c == SLIP_ESC_END) {
        c = SLIP_END;
      } else if (c == SLIP_ESC_ESC) {
        c = SLIP_ESC;
      } else {
        inFrame = false;  // invalid escape: drop the frame
        continue;
      }
    } else if (c == SLIP_ESC) {
      escaped = true;
      continue;
    }
    if (n < cap) {
      buf[n++] = uint8_t(c);
    } else {
      inFrame = false;  // too long to be a response we care about
    }
  }
  return -1;
}

// Discards input until the line is quiet for quietMs. Capped, so a target
// that never stops talking (e.g. stuck in a boot loop) cannot block us.
void EspLoader::flushInput(uint32_t quietMs) {
  uint32_t start = millis();
  uint32_t last = start;
  while (millis() - last < quietMs && millis() - start < quietMs + 500) {
    if (_serial.available()) {
      _serial.read();
      last = millis();
    } else {
      delay(1);
    }
  }
}

// ---------------------------------------------------------------------------
// Commands

bool EspLoader::command(uint8_t op, const uint8_t *data, size_t len, uint32_t checksum,
                        uint32_t timeoutMs, size_t respLen, Response *resp, String &err) {
  static uint8_t packet[8 + 16 + kBlockSize];
  if (len > sizeof(packet) - 8) {
    err = "command payload too large";
    return false;
  }
  packet[0] = 0x00;  // direction: request
  packet[1] = op;
  packet[2] = len & 0xFF;
  packet[3] = (len >> 8) & 0xFF;
  put32(packet + 4, checksum);
  if (len) memcpy(packet + 8, data, len);
  sendFrame(packet, 8 + len);

  char buf[80];
  uint32_t start = millis();
  while (true) {
    uint32_t elapsed = millis() - start;
    if (elapsed >= timeoutMs) break;
    int n = readFrame(_rx, sizeof(_rx), timeoutMs - elapsed);
    if (n < 0) break;
    if (n < 8 || _rx[0] != 0x01 || _rx[1] != op) continue;  // not our response

    // Response: 8 byte header, respLen data bytes, then the status bytes
    // (status, error code; ROMs of the ESP32 family append two reserved bytes).
    size_t payloadLen = size_t(n) - 8;
    const uint8_t *payload = _rx + 8;
    if (payloadLen < respLen + 2) {
      if (payloadLen >= 2 && payload[0] != 0) {
        snprintf(buf, sizeof(buf), "command 0x%02X failed (ROM error 0x%02X)", op, payload[1]);
      } else {
        snprintf(buf, sizeof(buf), "command 0x%02X: short response (%u bytes)", op,
                 (unsigned)payloadLen);
      }
      err = buf;
      return false;
    }
    if (payload[respLen] != 0) {
      snprintf(buf, sizeof(buf), "command 0x%02X failed (ROM error 0x%02X)", op,
               payload[respLen + 1]);
      err = buf;
      return false;
    }
    if (resp) {
      resp->value = get32(_rx + 4);
      resp->len = min(respLen, sizeof(resp->data));
      memcpy(resp->data, payload, resp->len);
    }
    return true;
  }
  snprintf(buf, sizeof(buf), "timeout waiting for response to command 0x%02X", op);
  err = buf;
  return false;
}

bool EspLoader::sync() {
  uint8_t data[36] = {0x07, 0x07, 0x12, 0x20};
  memset(data + 4, 0x55, 32);
  String err;
  if (!command(CMD_SYNC, data, sizeof(data), 0, 100, 0, nullptr, err)) return false;
  // The ROM answers a SYNC with several responses: discard the rest.
  flushInput(50);
  return true;
}

bool EspLoader::readReg(uint32_t addr, uint32_t &value, String &err) {
  uint8_t data[4];
  put32(data, addr);
  Response r;
  if (!command(CMD_READ_REG, data, sizeof(data), 0, DEFAULT_TIMEOUT_MS, 0, &r, err)) return false;
  value = r.value;
  return true;
}

bool EspLoader::detectChip(String &err) {
  // Newer ROMs report a chip id in GET_SECURITY_INFO. The ESP32 ROM does not
  // support the command and the ESP32-S2 ROM answers without a chip id.
  Response r;
  String ignored;
  if (command(CMD_GET_SECURITY_INFO, nullptr, 0, 0, 500, 20, &r, ignored)) {
    TargetChip c = chipFromId(get32(r.data + 12));
    if (c != TargetChip::Unknown) {
      _chip = c;
      return true;
    }
  }
  // An unsupported command can produce several error responses: drain them.
  flushInput(200);

  uint32_t magic = 0;
  if (!readReg(CHIP_DETECT_MAGIC_REG, magic, err)) return false;
  _chip = chipFromMagic(magic);
  if (_chip == TargetChip::Unknown) {
    char buf[64];
    snprintf(buf, sizeof(buf), "unknown chip (magic 0x%08lX)", (unsigned long)magic);
    err = buf;
    return false;
  }
  return true;
}

bool EspLoader::connect(String &err) {
  _chip = TargetChip::Unknown;
  _serial.updateBaudRate(kRomBaud);

  bool synced = false;
  if (canReset()) {
    for (int attempt = 0; attempt < 6 && !synced; attempt++) {
      // Alternate between a short and a long strap hold time, like esptool.
      enterBootloader(attempt % 2 == 0 ? 50 : 550);
      flushInput(30);  // drop the ROM boot banner
      for (int i = 0; i < 5 && !synced; i++) synced = sync();
    }
  } else {
    // No EN line: hold the strap pin low and keep syncing while the user
    // resets the target (or, without a boot pin, holds BOOT and resets it).
    assertPin(_pins.boot);
    uint32_t start = millis();
    while (!synced && millis() - start < kManualResetWaitMs) synced = sync();
    releasePin(_pins.boot);
  }
  if (!synced) {
    err = canReset() ? "no response from the target bootloader (check wiring, EN/BOOT pins and power)"
                     : "no response from the target bootloader (reset the target while connecting; check wiring)";
    return false;
  }
  if (!detectChip(err)) return false;
  if (_chip == TargetChip::ESP8266) {
    err = "ESP8266 detected: only ESP32-family targets are supported";
    return false;
  }
  return true;
}

bool EspLoader::changeBaud(uint32_t baud, String &err) {
  if (baud == kRomBaud) return true;
  uint32_t romBaud = baud;
  if (_chip == TargetChip::ESP32) {
    // The ESP32 ROM derives its UART clock from a crystal frequency it
    // calibrated against the drifting internal 8 MHz oscillator. Scale the
    // requested rate the same way esptool does so the result is exact.
    uint32_t cal = 0, efuse = 0;
    String ignored;
    if (readReg(0x3FF5F06C, cal, ignored) && readReg(0x3FF5A000 + 4 * 4, efuse, ignored)) {
      double romFreq = double((cal >> 7) & 0x01FFFFFF) * 15625.0 * double(efuse & 0xFF) / 40.0;
      double xtal = romFreq > 33e6 ? 40e6 : 26e6;
      if (romFreq > 0) romBaud = uint32_t(double(baud) * romFreq / xtal);
    }
  }
  uint8_t data[8];
  put32(data, romBaud);
  put32(data + 4, 0);  // old baud: 0 when talking to the ROM
  if (!command(CMD_CHANGE_BAUDRATE, data, sizeof(data), 0, DEFAULT_TIMEOUT_MS, 0, nullptr, err))
    return false;
  _serial.flush();
  _serial.updateBaudRate(baud);
  delay(50);
  flushInput();
  return true;
}

bool EspLoader::attachFlash(uint32_t flashSize, String &err) {
  uint8_t attach[8] = {0};  // default SPI pins, not legacy
  if (!command(CMD_SPI_ATTACH, attach, sizeof(attach), 0, DEFAULT_TIMEOUT_MS, 0, nullptr, err))
    return false;

  uint8_t params[24];
  put32(params + 0, 0);           // flash id
  put32(params + 4, flashSize);   // total size
  put32(params + 8, 64 * 1024);   // block size
  put32(params + 12, 4 * 1024);   // sector size
  put32(params + 16, 256);        // page size
  put32(params + 20, 0xFFFF);     // status mask
  return command(CMD_SPI_SET_PARAMS, params, sizeof(params), 0, DEFAULT_TIMEOUT_MS, 0, nullptr, err);
}

bool EspLoader::flashBegin(uint32_t size, uint32_t offset, String &err) {
  uint32_t blocks = (size + kBlockSize - 1) / kBlockSize;
  uint8_t data[20];
  put32(data + 0, size);  // erase size
  put32(data + 4, blocks);
  put32(data + 8, kBlockSize);
  put32(data + 12, offset);
  // All ROMs after the ESP32 take an extra "encrypted" flag.
  size_t len = 16;
  if (_chip != TargetChip::ESP32 && _chip != TargetChip::ESP8266) {
    put32(data + 16, 0);
    len = 20;
  }
  // FLASH_BEGIN erases the region, so the timeout grows with the size.
  return command(CMD_FLASH_BEGIN, data, len, 0, timeoutPerMb(30000, size), 0, nullptr, err);
}

bool EspLoader::flashData(const uint8_t *block, uint32_t seq, String &err) {
  static uint8_t data[16 + kBlockSize];
  put32(data + 0, kBlockSize);
  put32(data + 4, seq);
  put32(data + 8, 0);
  put32(data + 12, 0);
  memcpy(data + 16, block, kBlockSize);
  uint8_t checksum = 0xEF;
  for (uint32_t i = 0; i < kBlockSize; i++) checksum ^= block[i];
  // Like esptool, retry a block a few times before giving up.
  for (int attempt = 0; attempt < 3; attempt++) {
    if (command(CMD_FLASH_DATA, data, sizeof(data), checksum, 5000, 0, nullptr, err)) return true;
    flushInput();
  }
  return false;
}

bool EspLoader::flashMd5(uint32_t offset, uint32_t size, String &md5Hex, String &err) {
  uint8_t data[16];
  put32(data + 0, offset);
  put32(data + 4, size);
  put32(data + 8, 0);
  put32(data + 12, 0);
  Response r;
  // The ROM answers with the digest as 32 hex characters.
  if (!command(CMD_SPI_FLASH_MD5, data, sizeof(data), 0, timeoutPerMb(8000, size), 32, &r, err))
    return false;
  md5Hex = "";
  for (size_t i = 0; i < 32; i++) md5Hex += char(tolower(r.data[i]));
  return true;
}

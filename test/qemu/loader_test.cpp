#include <CommonCrypto/CommonDigest.h>
#include <stdlib.h>
#include <vector>
#include "EspLoader.h"

#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static std::string md5hex(const std::vector<uint8_t> &d) {
  unsigned char out[16];
  CC_MD5(d.data(), (CC_LONG)d.size(), out);
  char hex[33];
  for (int i = 0; i < 16; i++) snprintf(hex + 2 * i, 3, "%02x", out[i]);
  return hex;
}

static bool flashImage(EspLoader &l, const std::vector<uint8_t> &img, uint32_t off) {
  String err;
  if (!l.flashBegin(img.size(), off, err)) { printf("flashBegin: %s\n", err.c_str()); return false; }
  uint8_t block[EspLoader::kBlockSize];
  uint32_t seq = 0;
  for (size_t pos = 0; pos < img.size(); pos += EspLoader::kBlockSize) {
    size_t n = std::min<size_t>(EspLoader::kBlockSize, img.size() - pos);
    memcpy(block, img.data() + pos, n);
    if (n < EspLoader::kBlockSize) memset(block + n, 0xFF, EspLoader::kBlockSize - n);
    if (!l.flashData(block, seq++, err)) { printf("flashData seq %u: %s\n", seq - 1, err.c_str()); return false; }
  }
  String md5;
  if (!l.flashMd5(off, img.size(), md5, err)) { printf("flashMd5: %s\n", err.c_str()); return false; }
  std::string local = md5hex(img);
  printf("  0x%05x %6zu bytes  local %s  target %s  %s\n", off, img.size(), local.c_str(), md5.c_str(),
         local == md5 ? "MATCH" : "MISMATCH");
  return local == md5;
}

int main(int argc, char **argv) {
  int port = atoi(argv[1]);
  const char *outDir = argv[2];
  HardwareSerial ser(port);
  EspLoader l(ser);
  l.begin({-1, -1, -1, -1}, 115200);
  String err;
  unsigned long t = millis();
  if (!l.connect(err)) { printf("connect: %s\n", err.c_str()); return 1; }
  printf("connected in %lu ms, chip %s, bootloader offset 0x%x\n", millis() - t, chipName(l.chip()), bootloaderOffset(l.chip()));
  if (getenv("NOBAUD")) printf("skipping baud change\n");
  else if (!l.changeBaud(460800, err)) { printf("changeBaud: %s\n", err.c_str()); return 1; }
  printf("baud change ok (uart set to %lu)\n", ser.baudChanges.empty() ? 0 : ser.baudChanges.back());
  if (!l.attachFlash(4 * 1024 * 1024, err)) { printf("attachFlash: %s\n", err.c_str()); return 1; }
  printf("flash attached\n");

  srand(42);
  struct Img { uint32_t off; size_t size; } imgs[] = {{0x8000, 3072}, {0x10000, 70001}, {0x3F0000, 5000}};
  bool ok = true;
  for (auto &i : imgs) {
    std::vector<uint8_t> d(i.size);
    for (auto &b : d) b = rand() & 0xFF;
    // Put SLIP special bytes in to exercise escaping.
    d[0] = 0xC0; d[1] = 0xDB; d[2] = 0xDB; d[3] = 0xDC; d[4] = 0xC0;
    ok &= flashImage(l, d, i.off);
    char path[512];
    snprintf(path, sizeof(path), "%s/img_%x.bin", outDir, i.off);
    FILE *f = fopen(path, "wb"); fwrite(d.data(), 1, d.size(), f); fclose(f);
  }
  // Error path: writing beyond the configured flash size must be rejected by the ROM.
  if (l.flashBegin(4096, 0x400000, err)) { printf("expected out-of-range flashBegin to fail\n"); ok = false; }
  else printf("out-of-range flashBegin rejected: %s\n", err.c_str());
  printf("%s, %zu bytes sent\n", ok ? "ALL OK" : "FAILED", ser.bytesWritten);
  return ok ? 0 : 1;
}

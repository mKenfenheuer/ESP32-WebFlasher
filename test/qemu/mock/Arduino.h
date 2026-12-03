// Minimal Arduino shim to run EspLoader.cpp on the host against QEMU.
#pragma once
#include <arpa/inet.h>
#include <ctype.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <string>
#include <vector>
using std::min;

#define LOW 0
#define HIGH 1
#define OUTPUT 1
#define INPUT_PULLUP 2
#define SERIAL_8N1 0
#define HEX 16

class String : public std::string {
 public:
  String() {}
  String(const char *s) : std::string(s ? s : "") {}
  String(const std::string &s) : std::string(s) {}
  String &operator=(const char *s) { assign(s ? s : ""); return *this; }
  bool isEmpty() const { return empty(); }
};

inline unsigned long millis() {
  using namespace std::chrono;
  static auto t0 = steady_clock::now();
  return duration_cast<milliseconds>(steady_clock::now() - t0).count();
}
inline void delay(unsigned long ms) { usleep(ms * 1000); }
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}

class HardwareSerial {
 public:
  explicit HardwareSerial(int port) : _port(port) {}
  void setRxBufferSize(size_t) {}
  void begin(unsigned long baud, int, int, int) {
    if (_fd >= 0) return;
    _fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(_port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(_fd, (sockaddr *)&a, sizeof(a)) != 0) { perror("connect"); exit(2); }
    int one = 1;
    setsockopt(_fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    baudChanges.clear();
  }
  void end() {}
  void updateBaudRate(unsigned long baud) { baudChanges.push_back(baud); }
  void flush() {}
  int available() { fill(); return int(_len - _pos); }
  int read() {
    fill();
    if (_pos >= _len) return -1;
    return _buf[_pos++];
  }
  size_t write(const uint8_t *d, size_t n) {
    size_t off = 0;
    while (off < n) { ssize_t w = send(_fd, d + off, n - off, 0); if (w <= 0) { perror("send"); exit(2); } off += w; }
    bytesWritten += n;
    if (getenv("TRACE")) { fprintf(stderr, "[%lu TX %zu]", millis(), n); for (size_t i = 0; i < n && i < 16; i++) fprintf(stderr, " %02x", d[i]); fprintf(stderr, "\n"); }
    return n;
  }
  std::vector<unsigned long> baudChanges;
  size_t bytesWritten = 0;
 private:
  void fill() {
    if (_pos < _len) return;
    ssize_t r = recv(_fd, _buf, sizeof(_buf), MSG_DONTWAIT);
    _pos = 0;
    _len = r > 0 ? size_t(r) : 0;
    if (_len && getenv("TRACE")) { fprintf(stderr, "[%lu RX %zu]", millis(), _len); for (size_t i = 0; i < _len && i < 48; i++) fprintf(stderr, " %02x", _buf[i]); fprintf(stderr, "\n"); }
  }
  int _port, _fd = -1;
  uint8_t _buf[4096];
  size_t _pos = 0, _len = 0;
};

#include "ws.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

static constexpr size_t MAX_MESSAGE = 1500000;

// Masks only have to vary; the connection itself is encrypted.
static uint32_t dice() { static uint32_t x = 2463534242u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }

void Ws::close() {
  if (open_) { frame(8, "\x03\xe8", 2); open_ = false; }
  t_.close();
  in_.clear(); in_.shrink_to_fit(); at_ = 0;
  message_.clear(); message_.shrink_to_fit();
}

bool Ws::writeAll(const char *p, size_t n) {
  uint32_t start = t_.ms();
  while (n) {
    const int w = t_.write(p, n);
    if (w > 0) { p += w; n -= w; start = t_.ms(); continue; }
    if (w != Transport::WAIT || t_.ms() - start > 8000) return false;
  }
  return true;
}

int Ws::fill() {
  char b[2048];
  const int n = t_.read(b, sizeof b);
  if (n == Transport::WAIT) return 0;
  if (n <= 0) return -1;
  if (at_ && (at_ == in_.size() || at_ > 32768)) { in_.erase(0, at_); at_ = 0; }
  in_.append(b, n);
  return 1;
}

int Ws::open(const std::string &path, const std::string &key, bool connected, const Cancel &cancel) {
  code_ = 0; reason_.clear(); refusal_.clear();
  for (int attempt = 0; attempt < 2; attempt++) {
    in_.clear(); at_ = 0; message_.clear();
    if (cancel()) { t_.close(); return 0; }
    if (!connected && !t_.connect()) return 0;
    char nonce[25];
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    dice(); for (uint32_t i = t_.ms() & 15; i--;) dice();
    for (int i = 0; i < 21; i++) nonce[i] = T[dice() >> 13 & 63];
    strcpy(nonce + 21, "A==");                  // 16 bytes in base64
    const std::string h = "GET " + path + " HTTP/1.1\r\nHost: " + t_.host() + "\r\nAuthorization: Bearer " + key +
                          "\r\nX-Title: Voice Orb\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\n"
                          "Sec-WebSocket-Key: " + nonce + "\r\n\r\n";
    const uint32_t t0 = t_.ms();
    int r = writeAll(h.data(), h.size()) ? 0 : -1;
    size_t end = std::string::npos;
    while (r >= 0 && (end = in_.find("\r\n\r\n")) == std::string::npos) {
      if (cancel() || t_.ms() - t0 > 15000 || in_.size() > 16384) { t_.close(); return 0; }
      r = fill();
    }
    if (end == std::string::npos) {
      t_.close();
      if (connected && in_.empty()) { connected = false; continue; }    // the idle connection had died
      return 0;
    }
    if (in_.size() < 12 || in_.compare(0, 5, "HTTP/")) { t_.close(); return 0; }
    const int status = atoi(in_.c_str() + 9);
    if (status == 101) { at_ = end + 4; open_ = true; return 101; }
    // Read the reason that comes with a refusal, for a moment at most.
    size_t length = 2000;
    if (const char *l = strcasestr(in_.c_str(), "\r\ncontent-length:")) length = atoi(l + 17);
    const uint32_t t1 = t_.ms();
    while (in_.size() < end + 4 + length && in_.size() < 16384 && in_.find("\r\n0\r\n") == std::string::npos && t_.ms() - t1 < 1500 && fill() >= 0) {}
    refusal_ = in_.substr(end + 4);
    const size_t brace = refusal_.find('{'), last = refusal_.rfind('}');   // also steps over chunk sizes
    refusal_ = brace == std::string::npos || last == std::string::npos || last < brace ? "" : refusal_.substr(brace, last - brace + 1);
    t_.close();
    return status;
  }
  return 0;
}

bool Ws::frame(int op, const char *data, size_t n) {
  if (!open_) return false;
  std::string f;
  f.reserve(n + 14);
  f += (char)(0x80 | op);
  if (n < 126) f += (char)(0x80 | n);
  else if (n < 65536) { f += (char)(0x80 | 126); f += (char)(n >> 8); f += (char)n; }
  else { f += (char)(0x80 | 127); for (int i = 7; i >= 0; i--) f += (char)((uint64_t)n >> (8 * i)); }
  const uint32_t m = dice();
  char mask[4];
  memcpy(mask, &m, 4);
  f.append(mask, 4);
  for (size_t i = 0; i < n; i++) f += (char)(data[i] ^ mask[i & 3]);
  return writeAll(f.data(), f.size());
}

int Ws::poll(std::string &message) {
  if (!open_) return -1;
  for (;;) {
    const uint8_t *p = (const uint8_t *)in_.data() + at_;
    const size_t have = in_.size() - at_;
    size_t head = 2, n = 0;
    bool whole = false;
    if (have >= 2) {
      n = p[1] & 127;
      if (n == 126) head = 4; else if (n == 127) head = 10;
      if (have >= head) {
        if (n == 126) n = p[2] << 8 | p[3];
        else if (n == 127) { n = 0; if (p[2] | p[3] | p[4] | p[5]) return gone(); for (int i = 6; i < 10; i++) n = n << 8 | p[i]; }
        if (n > MAX_MESSAGE || p[1] & 128) return gone();
        whole = have >= head + n;
      }
    }
    if (!whole) {
      const int r = fill();
      if (r < 0) return gone();
      if (!r) return 0;
      continue;
    }
    const int op = p[0] & 15;
    const bool last = p[0] & 128;
    const char *d = (const char *)p + head;
    at_ += head + n;
    if (op == 9) { const std::string echo(d, n); if (!frame(10, echo.data(), n)) return gone(); }
    else if (op == 8) {
      if (n >= 2) { code_ = (uint8_t)d[0] << 8 | (uint8_t)d[1]; reason_.assign(d + 2, n - 2); }
      return gone();
    } else if (op <= 2) {
      if (message_.size() + n > MAX_MESSAGE) return gone();
      message_.append(d, n);
      if (last) { message = std::move(message_); message_ = std::string(); return 1; }
    }
    if (at_ == in_.size()) return 0;
  }
}

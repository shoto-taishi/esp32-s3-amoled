// WebSocket client on top of a Transport. Plain C++.
#pragma once
#include <string>

#include "http.h"

class Ws {
 public:
  explicit Ws(Transport &t) : t_(t) {}
  // Returns 101 once open, the HTTP status when refused, 0 when there was no answer.
  // `connected`: the transport is already connected, for example by Http::handOver().
  int open(const std::string &path, const std::string &key, bool connected, const Cancel &cancel);
  bool send(const std::string &text) { return frame(1, text.data(), text.size()); }
  int poll(std::string &message);               // 1 a message, 0 nothing yet, -1 closed
  void close();
  const std::string &refusal() const { return refusal_; }    // body of a refused request
  int closeCode() const { return code_; }
  const std::string &closeReason() const { return reason_; }

 private:
  bool frame(int op, const char *data, size_t n);
  bool writeAll(const char *p, size_t n);
  int fill();                                   // 1 got bytes, 0 nothing yet, -1 gone
  int gone() { close(); return -1; }
  Transport &t_;
  Cancel cancel_;
  bool open_ = false;
  std::string in_, message_, refusal_, reason_;
  size_t at_ = 0;                               // consumed part of in_
  int code_ = 0;
};

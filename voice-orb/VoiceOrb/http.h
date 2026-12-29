// Small HTTP/1.1 client: keep-alive, streamed bodies, chunked replies, cancel.
// Plain C++ so it can be tested on a computer; the TLS part is in net.cpp.
#pragma once
#include <functional>
#include <stddef.h>
#include <stdint.h>
#include <string>

struct Transport {
  static constexpr int WAIT = -2;               // nothing yet, ask again
  virtual ~Transport() {}
  virtual bool connect() = 0;
  virtual int read(char *buf, size_t n) = 0;        // >0 bytes, 0 closed, -1 error, WAIT
  virtual int write(const char *buf, size_t n) = 0; // same; must return within ~200 ms
  virtual void close() = 0;
  virtual void patience(int ms) { (void)ms; }       // how long read() may wait for something to arrive
  virtual uint32_t ms() = 0;
  virtual std::string host() = 0;
};

using Cancel = std::function<bool()>;           // true once the user has moved on

class Http {
 public:
  explicit Http(Transport &t) : t_(t) {}
  using Body = std::function<bool(Http &)>;     // calls send() until all is written

  // Sends the request and reads the reply headers. Returns the status, or 0 on failure.
  int request(const char *method, const std::string &path, const std::string &key,
              size_t length, const Body &body, const Cancel &cancel, uint32_t timeoutMs);
  void from(size_t at) { from_ = at; }          // the next request asks for the body from there on
  bool send(const void *data, size_t n);
  int read(void *buf, size_t n);                // >0 bytes, 0 end of body, -1 failed or cancelled
  std::string readAll(size_t limit);
  const std::string &contentType() const { return type_; }
  const std::string &generation() const { return generation_; }       // OpenRouter's name for the last request, or empty
  bool cancelled() const { return cancel_ && cancel_(); }
  bool warmUp();                                // connect ahead of time, replacing a dead connection
  void close();
  uint32_t date() const { return date_; }       // what the server's clock said last, 0 if unknown
  uint32_t now() { return t_.ms(); }
  bool handOver();                              // gives the open connection away; false if there is none

 private:
  bool ready();
  bool fill();
  bool line(std::string &out);
  bool headers();
  Transport &t_;
  Cancel cancel_;
  bool open_ = false, clean_ = true, chunked_ = false, keep_ = false, done_ = true, gotReply_ = false;
  size_t from_ = 0;
  long left_ = 0;                               // bytes left in body or chunk, -1 until closed
  int status_ = 0;
  uint32_t date_ = 0;
  uint32_t timeout_ = 20000, lastUse_ = 0;
  std::string type_, generation_;
  char buf_[2048];
  size_t pos_ = 0, len_ = 0;
};

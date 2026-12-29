#include "http.h"

#include "clock.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

void Http::close() {
  if (open_) t_.close();
  open_ = false; clean_ = true; done_ = true;
  pos_ = len_ = 0;
}

bool Http::handOver() {
  const bool good = open_ && clean_ && t_.ms() - lastUse_ < 45000;
  if (!good) close();
  open_ = false; clean_ = true; done_ = true;
  pos_ = len_ = 0;
  return good;
}

bool Http::warmUp() {
  if (open_ && clean_) {                        // between requests the server only ever says goodbye
    const int n = t_.read(buf_, sizeof buf_);
    if (n != Transport::WAIT) close();
  }
  return ready();
}

bool Http::ready() {
  // Servers drop quiet connections, so do not trust one that has been idle for long.
  if (open_ && (!clean_ || t_.ms() - lastUse_ > 45000)) close();
  if (!open_) {
    open_ = t_.connect();
    lastUse_ = t_.ms();
    clean_ = true;
  }
  return open_;
}

bool Http::fill() {
  const uint32_t start = t_.ms();
  for (;;) {
    if (cancelled()) return false;
    const int n = t_.read(buf_, sizeof buf_);
    if (n > 0) { pos_ = 0; len_ = n; gotReply_ = true; return true; }
    if (n != Transport::WAIT) return false;
    if (t_.ms() - start > timeout_) return false;
  }
}

bool Http::send(const void *data, size_t n) {
  const char *p = (const char *)data;
  uint32_t start = t_.ms();
  while (n) {
    if (cancelled()) return false;
    const int w = t_.write(p, n);
    if (w > 0) { p += w; n -= w; start = t_.ms(); continue; }
    if (w != Transport::WAIT || t_.ms() - start > timeout_) return false;
  }
  return true;
}

bool Http::line(std::string &out) {
  out.clear();
  for (;;) {
    if (pos_ == len_ && !fill()) return false;
    const char c = buf_[pos_++];
    if (c == '\n') { if (!out.empty() && out.back() == '\r') out.pop_back(); return true; }
    if (out.size() < 4096) out += c;
  }
}

bool Http::headers() {
  std::string l;
  do {                                          // skip "100 Continue" style replies
    if (!line(l) || l.size() < 12 || l.compare(0, 5, "HTTP/")) return false;
    status_ = atoi(l.c_str() + 9);
    keep_ = l.compare(0, 8, "HTTP/1.1") == 0;
    chunked_ = false; left_ = -1; type_.clear(); generation_.clear();
    while (line(l) && !l.empty()) {
      const size_t c = l.find(':');
      if (c == std::string::npos) continue;
      std::string v = l.substr(c + 1);
      v.erase(0, v.find_first_not_of(" \t") == std::string::npos ? v.size() : v.find_first_not_of(" \t"));
      l.resize(c);
      if (!strcasecmp(l.c_str(), "content-length")) left_ = atol(v.c_str());
      else if (!strcasecmp(l.c_str(), "transfer-encoding")) chunked_ = strcasestr(v.c_str(), "chunked");
      else if (!strcasecmp(l.c_str(), "date")) date_ = httpDate(v);
      else if (!strcasecmp(l.c_str(), "content-type")) type_ = v;
      else if (!strcasecmp(l.c_str(), "x-generation-id")) generation_ = v.substr(0, 80);
      else if (!strcasecmp(l.c_str(), "connection") && strcasestr(v.c_str(), "close")) keep_ = false;
    }
    if (!l.empty()) return false;
  } while (status_ >= 100 && status_ < 200);
  if (chunked_) left_ = 0;
  if (status_ == 204) { chunked_ = false; left_ = 0; }
  done_ = !chunked_ && left_ == 0;
  clean_ = done_ && keep_;
  return true;
}

int Http::request(const char *method, const std::string &path, const std::string &key,
                  size_t length, const Body &body, const Cancel &cancel, uint32_t timeoutMs) {
  cancel_ = cancel;
  timeout_ = timeoutMs;
  generation_.clear();
  struct Forget { size_t &n; ~Forget() { n = 0; } } forget{from_};
  for (int attempt = 0; attempt < 2; attempt++) {
    const bool reused = open_;
    if (cancelled() || !ready()) return 0;
    std::string h = std::string(method) + " " + path + " HTTP/1.1\r\nHost: " + t_.host() +
                    (key.empty() ? "\r\nUser-Agent: VoiceOrb\r\n" : "\r\nAuthorization: Bearer " + key + "\r\nX-Title: Voice Orb\r\n");
    if (from_) h += "Range: bytes=" + std::to_string(from_) + "-\r\n";
    if (body) h += "Content-Type: application/json\r\nContent-Length: " + std::to_string(length) + "\r\n";
    h += "\r\n";
    clean_ = false; done_ = false; gotReply_ = false;
    pos_ = len_ = 0;
    if (send(h.data(), h.size()) && (!body || body(*this)) && headers()) {
      lastUse_ = t_.ms();
      return status_;
    }
    const bool again = reused && !gotReply_ && !cancelled();   // the idle connection had died
    close();
    if (!again) return 0;
  }
  return 0;
}

int Http::read(void *out, size_t n) {
  if (done_ || !n) return 0;
  if (chunked_ && left_ == 0) {
    std::string l;
    if (!line(l)) { close(); return -1; }
    char *end;
    left_ = strtol(l.c_str(), &end, 16);
    if (end == l.c_str() || left_ < 0) { close(); return -1; }
    if (left_ == 0) {
      while (line(l) && !l.empty()) {}
      done_ = true; clean_ = keep_; lastUse_ = t_.ms();
      return 0;
    }
  }
  if (pos_ == len_ && !fill()) {
    const bool ended = left_ < 0 && !cancelled();   // body without a length ends at close
    close();
    return ended ? 0 : -1;
  }
  size_t k = len_ - pos_;
  if (k > n) k = n;
  if (left_ >= 0 && k > (size_t)left_) k = left_;
  memcpy(out, buf_ + pos_, k);
  pos_ += k;
  if (left_ > 0) {
    left_ -= k;
    if (left_ == 0) {
      if (chunked_) { std::string l; if (!line(l)) close(); }
      else { done_ = true; clean_ = keep_; lastUse_ = t_.ms(); }
    }
  }
  return (int)k;
}

std::string Http::readAll(size_t limit) {
  std::string s;
  char b[512];
  int n;
  while (s.size() < limit && (n = read(b, sizeof b)) > 0) s.append(b, n);
  return s;
}

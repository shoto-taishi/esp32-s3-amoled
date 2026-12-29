// Encrypted connection to openrouter.ai, or to another host.
#pragma once
#include <esp_tls.h>

#include "http.h"

class OpenRouterLink : public Transport {
 public:
  explicit OpenRouterLink(const char *host = "openrouter.ai") : host_(host) {}
  bool connect() override;
  int read(char *buf, size_t n) override;
  int write(const char *buf, size_t n) override;
  void close() override;
  void patience(int ms) override { wait_ = ms; }
  uint32_t ms() override;
  std::string host() override { return host_; }
 private:
  const char *host_;
  int wait(bool forWrite);
  int wait_ = 100;
  esp_tls_t *tls_ = nullptr;
};

void useExternalMemoryForTls();                 // call before Wi-Fi starts

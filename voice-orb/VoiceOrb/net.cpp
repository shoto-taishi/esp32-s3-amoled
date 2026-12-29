#include "net.h"

#include "perf.h"

#include <Arduino.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <mbedtls/platform.h>
#include <mbedtls/ssl.h>
#include <sys/select.h>

// Two connections need 16 KB buffers in each direction. Keep those out of the small internal memory.
static void *tlsCalloc(size_t n, size_t size) {
  if (n * size >= 4096)
    if (void *p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) return p;
  return heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
void useExternalMemoryForTls() { mbedtls_platform_set_calloc_free(tlsCalloc, heap_caps_free); }

uint32_t OpenRouterLink::ms() { return millis(); }

bool OpenRouterLink::connect() {
  close();
  esp_tls_cfg_t c = {};
  c.crt_bundle_attach = esp_crt_bundle_attach;  // checks the server against the built-in root certificates
  c.timeout_ms = 10000;
  c.non_block = true;
  tls_ = esp_tls_init();
  if (!tls_) return false;
  const uint32_t t0 = millis();
  const int r = esp_tls_conn_new_sync(host_, strlen(host_), 443, &c, tls_);
  if (r == 1 && !strcmp(host_, "openrouter.ai")) perf::connectMs = millis() - t0;
  Serial.printf("tls: %s in %lu ms, free %u internal\n", r == 1 ? "connected" : "FAILED",
                (unsigned long)(millis() - t0), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  if (r == 1) return true;
  close();
  return false;
}

void OpenRouterLink::close() {
  if (tls_) esp_tls_conn_destroy(tls_);
  tls_ = nullptr;
}

int OpenRouterLink::wait(bool forWrite) {
  int fd = -1;
  if (esp_tls_get_conn_sockfd(tls_, &fd) != ESP_OK || fd < 0) return -1;
  fd_set s;
  FD_ZERO(&s);
  FD_SET(fd, &s);
  timeval tv = {0, wait_ * 1000};
  return select(fd + 1, forWrite ? nullptr : &s, forWrite ? &s : nullptr, nullptr, &tv) < 0 ? -1 : WAIT;
}

int OpenRouterLink::read(char *buf, size_t n) {
  if (!tls_) return -1;
  const int r = esp_tls_conn_read(tls_, buf, n);
  if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) return wait(r == MBEDTLS_ERR_SSL_WANT_WRITE);
  return r < 0 ? (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY ? 0 : -1) : r;
}

int OpenRouterLink::write(const char *buf, size_t n) {
  if (!tls_) return -1;
  const int r = esp_tls_conn_write(tls_, buf, n > 2048 ? 2048 : n);
  if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) return wait(r == MBEDTLS_ERR_SSL_WANT_WRITE);
  return r <= 0 ? -1 : r;
}

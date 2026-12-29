// Emulator build only: QEMU has no ADC calibration and no display on SPI2,
// so those calls return at once, after the length checks that ESP-IDF's
// check_trans_valid() applies. Everything else is the real firmware.
#include <driver/spi_master.h>
#include <esp_rom_sys.h>
#include <stdint.h>
static esp_err_t check(spi_transaction_t *t) {
  const int tx = (t->flags & SPI_TRANS_USE_TXDATA) || t->tx_buffer;
  const char *e = !t->length && tx ? "data flagged but length is 0" : t->length && !tx ? "length without data" :
                  (t->flags & SPI_TRANS_USE_TXDATA) && t->length > 32 ? "more than 4 inline bytes" :
                  t->length > 368 * 16 * 16 ? "longer than the bus maximum" : 0;
  if (e) esp_rom_printf("[emu] SPI REJECTED command %02x: %s\n", (unsigned)(t->addr >> 8), e);
  return e ? ESP_ERR_INVALID_ARG : ESP_OK;
}
uint32_t __wrap_adc_hal_self_calibration() { return 0; }
esp_err_t __wrap_spi_device_polling_transmit(spi_device_handle_t h, spi_transaction_t *t) { return check(t); }
esp_err_t __wrap_spi_device_queue_trans(spi_device_handle_t h, spi_transaction_t *t, TickType_t w) { return check(t); }
esp_err_t __wrap_spi_device_get_trans_result(spi_device_handle_t h, spi_transaction_t **t, TickType_t w) { return ESP_OK; }

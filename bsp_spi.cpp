#include "bsp_spi.h"

SPIClass bsp_spi(FSPI);

static SemaphoreHandle_t s_spi_mux = NULL;

void bsp_spi_init(void) {
  if (s_spi_mux == NULL) {
    s_spi_mux = xSemaphoreCreateRecursiveMutex();
  }
  /* CS는 각 드라이버가 직접 제어하므로 -1 */
  bsp_spi.begin(BSP_PIN_SPI_SCLK, BSP_PIN_SPI_MISO, BSP_PIN_SPI_MOSI, -1);
}

bool bsp_spi_lock(int timeout_ms) {
  if (s_spi_mux == NULL) return false;
  const TickType_t ticks = (timeout_ms < 0) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
  return xSemaphoreTakeRecursive(s_spi_mux, ticks) == pdTRUE;
}

void bsp_spi_unlock(void) {
  if (s_spi_mux == NULL) return;
  xSemaphoreGiveRecursive(s_spi_mux);
}

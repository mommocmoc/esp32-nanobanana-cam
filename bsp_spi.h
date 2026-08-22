/*
 * bsp_spi.h - LCD와 SD 카드가 공유하는 FSPI 버스 관리
 *
 * ESP32-S3-Touch-LCD-2 보드는 ST7789 LCD와 TF 카드 슬롯이
 * 동일한 SPI 버스(SCLK 39 / MOSI 38 / MISO 40)를 사용하고 CS 핀만 다르다.
 *   - LCD CS : GPIO 45  (Arduino_GFX / esp_lcd 드라이버가 사용)
 *   - SD  CS : GPIO 41  (Arduino SD 라이브러리가 사용)
 * 두 드라이버가 동시에 버스를 만지면 화면이 깨지거나 SD 접근이 실패하므로
 * 모든 SPI 접근은 bsp_spi_lock() / bsp_spi_unlock() 으로 감싼다.
 */
#pragma once

#include <Arduino.h>
#include <SPI.h>

#define BSP_PIN_SPI_SCLK 39
#define BSP_PIN_SPI_MOSI 38
#define BSP_PIN_SPI_MISO 40
#define BSP_PIN_SD_CS    41

/* SD 라이브러리에 넘겨줄 SPI 인스턴스 (FSPI = LCD와 동일 호스트) */
extern SPIClass bsp_spi;

/* gfx->begin() 이후에 호출할 것 (LCD가 먼저 버스를 초기화해야 한다) */
void bsp_spi_init(void);

/* timeout_ms == -1 이면 획득할 때까지 블로킹 */
bool bsp_spi_lock(int timeout_ms);
void bsp_spi_unlock(void);

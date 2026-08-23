#include "bsp_display.h"
#include "bsp_spi.h"

#include <Arduino_GFX_Library.h>
#include <Wire.h>
#include <driver/gpio.h>
#include "bsp_cst816.h"

#define LCD_LEDC_FREQ      5000
#define LCD_LEDC_RES_BIT   10
/*
 * 백라이트용 LEDC 채널을 명시적으로 지정한다.
 * ledcAttach() 는 비어 있는 가장 낮은 채널(=0)을 고르는데, esp_camera 드라이버가
 * XCLK 생성에 LEDC_CHANNEL_0 을 쓰기 때문에 그대로 두면 두 개가 겹친다.
 * (백라이트 밝기를 바꾸면 카메라 XCLK 듀티가 같이 바뀌는 증상)
 */
#define LCD_LEDC_CHANNEL   4

/* 패널 네이티브 해상도(세로 기준). rotation 은 생성자에서 처리된다. */
#define LCD_PANEL_W 240
#define LCD_PANEL_H 320

static Arduino_DataBus *bus = new Arduino_ESP32SPI(
  BSP_PIN_LCD_DC, BSP_PIN_LCD_CS,
  BSP_PIN_SPI_SCLK, BSP_PIN_SPI_MOSI, BSP_PIN_SPI_MISO,
  FSPI /* SD 카드와 같은 호스트 */, true /* 버스 공유 모드 */);

static Arduino_GFX *gfx = new Arduino_ST7789(
  bus, BSP_PIN_LCD_RST, BSP_LCD_ROTATION, true /* IPS */,
  LCD_PANEL_W, LCD_PANEL_H);

static uint8_t s_backlight = 0;
static SemaphoreHandle_t s_lvgl_mux = NULL;
static lv_disp_draw_buf_t s_draw_buf;
static lv_disp_drv_t s_disp_drv;
static lv_indev_drv_t s_indev_drv;

bool lvgl_lock(int timeout_ms) {
  if (s_lvgl_mux == NULL) return false;
  const TickType_t ticks = (timeout_ms < 0) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
  return xSemaphoreTakeRecursive(s_lvgl_mux, ticks) == pdTRUE;
}

void lvgl_unlock(void) {
  if (s_lvgl_mux == NULL) return;
  xSemaphoreGiveRecursive(s_lvgl_mux);
}

static void disp_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map) {
  const uint32_t w = (area->x2 - area->x1 + 1);
  const uint32_t h = (area->y2 - area->y1 + 1);

  if (bsp_spi_lock(-1)) {
#if (LV_COLOR_16_SWAP != 0)
    gfx->draw16bitBeRGBBitmap(area->x1, area->y1, (uint16_t *)&color_map->full, w, h);
#else
    gfx->draw16bitRGBBitmap(area->x1, area->y1, (uint16_t *)&color_map->full, w, h);
#endif
    bsp_spi_unlock();
  }
  lv_disp_flush_ready(drv);
}

static void touch_read_cb(lv_indev_drv_t *drv, lv_indev_data_t *data) {
  uint16_t x = 0, y = 0;
  bsp_touch_read();
  if (bsp_touch_get_coordinates(&x, &y)) {
    data->point.x = x;
    data->point.y = y;
    data->state = LV_INDEV_STATE_PRESSED;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

void bsp_display_set_backlight(uint8_t percent) {
  if (percent > 100) percent = 100;
  s_backlight = percent;
  const uint32_t duty = ((1 << LCD_LEDC_RES_BIT) - 1) * percent / 100;
  ledcWrite(BSP_PIN_LCD_BL, duty);
}

uint8_t bsp_display_get_backlight(void) { return s_backlight; }

void bsp_display_sleep(void) {
  bsp_display_set_backlight(0);

  if (bsp_spi_lock(-1)) {
    gfx->displayOff();  /* ST7789 SLPIN - 패널 자체를 재운다 */
    bsp_spi_unlock();
  }

  /*
   * 딥슬립에 들어가면 LEDC 가 멈춰 BL 핀이 뜬 채로 남는다. 그대로 두면
   * 백라이트가 희미하게 되살아나므로 LOW 로 고정하고 잠금까지 건다.
   * (잠금은 부팅 시 bsp_power_init() 이 풀어준다 - 안 풀면 화면이 안 켜진다)
   */
  ledcDetach(BSP_PIN_LCD_BL);
  pinMode(BSP_PIN_LCD_BL, OUTPUT);
  digitalWrite(BSP_PIN_LCD_BL, LOW);
  gpio_hold_en((gpio_num_t)BSP_PIN_LCD_BL);
}

static void lvgl_task(void *arg) {
  for (;;) {
    uint32_t delay_ms = 5;
    if (lvgl_lock(-1)) {
      delay_ms = lv_timer_handler();
      lvgl_unlock();
    }
    if (delay_ms < 2) delay_ms = 2;
    if (delay_ms > 20) delay_ms = 20;  /* 카메라 프리뷰를 위해 짧게 유지 */
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
  }
}

void bsp_display_init(void) {
  s_lvgl_mux = xSemaphoreCreateRecursiveMutex();

  /* 1) LCD */
  if (!gfx->begin()) {
    Serial.println("[LCD] gfx->begin() failed");
  }
  gfx->fillScreen(RGB565_BLACK);

  ledcAttachChannel(BSP_PIN_LCD_BL, LCD_LEDC_FREQ, LCD_LEDC_RES_BIT, LCD_LEDC_CHANNEL);
  bsp_display_set_backlight(85);

  /* 2) 터치 (I2C) */
  Wire.begin(BSP_PIN_TP_SDA, BSP_PIN_TP_SCL);
  for (int retry = 0; retry < 3; retry++) {
    if (bsp_touch_init(&Wire, BSP_LCD_ROTATION, gfx->width(), gfx->height())) break;
    Serial.println("[TP] CST816 not found, retrying...");
    delay(200);
  }

  /* 3) LVGL */
  lv_init();

  const size_t px = (size_t)BSP_LCD_WIDTH * BSP_LCD_HEIGHT;
  lv_color_t *buf1 = (lv_color_t *)heap_caps_malloc(px * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
  lv_color_t *buf2 = (lv_color_t *)heap_caps_malloc(px * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
  if (!buf1) {
    /* PSRAM이 없으면 내부 RAM에 1/10 크기 부분 버퍼로 폴백 */
    const size_t part = (size_t)BSP_LCD_WIDTH * 40;
    if (buf2) { heap_caps_free(buf2); buf2 = NULL; }
    buf1 = (lv_color_t *)heap_caps_malloc(part * sizeof(lv_color_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    lv_disp_draw_buf_init(&s_draw_buf, buf1, NULL, part);
    Serial.println("[LVGL] PSRAM alloc failed, using small internal buffer");
  } else {
    lv_disp_draw_buf_init(&s_draw_buf, buf1, buf2, px);
  }

  lv_disp_drv_init(&s_disp_drv);
  s_disp_drv.hor_res = gfx->width();
  s_disp_drv.ver_res = gfx->height();
  s_disp_drv.flush_cb = disp_flush_cb;
  s_disp_drv.draw_buf = &s_draw_buf;
  s_disp_drv.full_refresh = (buf2 != NULL) ? 1 : 0;
  lv_disp_t *disp = lv_disp_drv_register(&s_disp_drv);

  lv_indev_drv_init(&s_indev_drv);
  s_indev_drv.type = LV_INDEV_TYPE_POINTER;
  s_indev_drv.disp = disp;
  s_indev_drv.read_cb = touch_read_cb;
  lv_indev_drv_register(&s_indev_drv);

  Serial.printf("[LCD] %dx%d ready (rotation %d)\n", gfx->width(), gfx->height(), BSP_LCD_ROTATION);
}

void bsp_display_run(void) {
  xTaskCreatePinnedToCore(lvgl_task, "lvgl", 1024 * 8, NULL, 4, NULL, 1);
}

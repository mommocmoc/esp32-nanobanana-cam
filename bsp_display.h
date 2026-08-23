/*
 * bsp_display.h - ST7789 LCD + CST816D 터치 + LVGL 포팅
 *
 * 화면은 가로 모드(rotation 1, 320x240)로 쓴다.
 * 카메라 프레임(QVGA 320x240)과 1:1 로 맞아 크롭/여백/스케일 없이 꽉 찬다.
 * 갤러리에 저장된 사진(320x240)도 같은 이유로 화면을 정확히 채운다.
 *
 * 케이블이 반대쪽으로 나오게 잡고 싶으면 3 으로 바꾼다. (1 과 3 은 180도 차이)
 * 1 <-> 3 변경은 UI 와 카메라 영상이 함께 돌기 때문에 카메라 설정은 손댈 필요 없다.
 *
 * [주의] 카메라 모듈은 패널 기준 180도 돌아간 방향으로 실장돼 있다.
 * 이 어긋남은 BSP_LCD_ROTATION 으로는 절대 고쳐지지 않는다.
 * (rotation 을 바꾸면 UI 와 영상이 같이 돌아서 둘 사이 각도는 그대로다)
 * 영상 쪽을 돌려야 하며, app_camera.h 의 CAM_ROTATE_180 이 그 역할을 한다.
 */
#pragma once

#include <Arduino.h>
#include <lvgl.h>

#define BSP_PIN_LCD_DC   42
#define BSP_PIN_LCD_CS   45
#define BSP_PIN_LCD_RST  (-1)
#define BSP_PIN_LCD_BL   1
#define BSP_PIN_TP_SDA   48
#define BSP_PIN_TP_SCL   47

#define BSP_LCD_ROTATION 1  /* 1 또는 3: 320x240 가로(권장) / 0, 2: 240x320 세로 */

/* rotation 1 기준 논리 해상도 */
#if BSP_LCD_ROTATION == 1 || BSP_LCD_ROTATION == 3
#define BSP_LCD_WIDTH  320
#define BSP_LCD_HEIGHT 240
#else
#define BSP_LCD_WIDTH  240
#define BSP_LCD_HEIGHT 320
#endif

/* LCD/터치/LVGL 초기화. bsp_spi_init() 보다 먼저 호출한다. */
void bsp_display_init(void);

/* lv_timer_handler() 를 돌리는 태스크 시작 (core 1) */
void bsp_display_run(void);

/* 백라이트 밝기 0~100% */
void bsp_display_set_backlight(uint8_t percent);

/* 현재 백라이트 밝기. 절전으로 어둡게 한 뒤 원래 값으로 되돌릴 때 쓴다 */
uint8_t bsp_display_get_backlight(void);

/*
 * 딥슬립 직전 화면 정리 - 백라이트 소등 + 패널 슬립 + BL 핀 고정.
 * 호출자가 lvgl_lock 을 쥔 채로 부를 것 (이 뒤로 LVGL 이 그리면 안 된다).
 */
void bsp_display_sleep(void);

/*
 * LVGL API는 스레드 안전하지 않다. LVGL 태스크 밖에서 lv_* 를 호출할 때는
 * 반드시 이 락을 잡을 것.
 *
 * [락 순서 규칙] lvgl_lock -> bsp_spi_lock 순서만 허용한다.
 * (LVGL flush 콜백이 lvgl 락을 쥔 채 spi 락을 잡으므로,
 *  반대 순서로 잡으면 데드락이 발생한다.)
 */
bool lvgl_lock(int timeout_ms);
void lvgl_unlock(void);

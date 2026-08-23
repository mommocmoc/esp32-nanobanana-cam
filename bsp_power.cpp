#include "bsp_power.h"
/*
 * config.h 가 없으면 여기서 멈춥니다.
 * 이 폴더의 config.h.example 을 복사해 config.h 로 이름을 바꾼 뒤
 * WiFi 정보와 API 키를 채우세요.  (cp config.h.example config.h)
 */
#if !__has_include("config.h")
#error "config.h 가 없습니다. config.h.example 을 복사해 config.h 로 만든 뒤 WiFi/API 키를 채우세요."
#endif
#include "config.h"
#include "bsp_display.h"
#include "app_camera.h"
#include "app_storage.h"
#include "app_ui.h"
#include "app_ai.h"

#include <OneButton.h>
#include <WiFi.h>
#include <driver/gpio.h>
#include <esp_sleep.h>

/* BOOT 버튼. 눌리면 LOW 이고 내부 풀업이 있다 */
#define PWR_BTN_PIN 0

/* 딥슬립 동안 상태를 고정해 둔 핀들 - 부팅 때 반드시 다시 풀어줘야 한다 */
#define PWR_HOLD_PIN_BL   BSP_PIN_LCD_BL
#define PWR_HOLD_PIN_PWDN 17  /* 카메라 PWDN (app_camera.cpp 의 PWDN_GPIO_NUM) */

static OneButton s_btn(PWR_BTN_PIN, true /* active low */, true /* pullup */);
static bool s_dimmed = false;
static uint8_t s_bright_saved = 0;
static bool s_sleep_req = false;

/* OneButton 콜백은 poll 안에서 불린다. 여기서 바로 자면 콜백 안에서 태스크가
 * 사라지므로, 플래그만 세우고 poll 로 돌아온 뒤에 잔다. */
static void on_long_press(void) {
  Serial.println("[PWR] BOOT long press");
  s_sleep_req = true;
}

static void restore_brightness(void) {
  if (!s_dimmed) return;
  bsp_display_set_backlight(s_bright_saved);
  s_dimmed = false;
}

void bsp_power_init(void) {
  const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  if (cause == ESP_SLEEP_WAKEUP_EXT0) {
    Serial.println("[PWR] woke from deep sleep (BOOT button)");
  } else if (cause != ESP_SLEEP_WAKEUP_UNDEFINED) {
    Serial.printf("[PWR] woke from deep sleep (cause %d)\n", (int)cause);
  }

  /*
   * 딥슬립 직전에 걸어둔 핀 잠금을 푼다. 이걸 빠뜨리면 백라이트가 LOW 로
   * 고정된 채라 부팅해도 화면이 까맣고, 카메라는 파워다운에서 안 나온다.
   * (리셋으로 켠 경우에도 잠금은 그대로 남아 있다)
   */
  gpio_deep_sleep_hold_dis();
  gpio_hold_dis((gpio_num_t)PWR_HOLD_PIN_BL);
  gpio_hold_dis((gpio_num_t)PWR_HOLD_PIN_PWDN);

  s_btn.setPressMs(PWR_BUTTON_HOLD_MS);
  s_btn.attachLongPressStart(on_long_press);

  Serial.printf("[PWR] dim %lus / sleep %lus / wake-on-boot %d\n",
                (unsigned long)(PWR_DIM_MS / 1000), (unsigned long)(PWR_SLEEP_MS / 1000),
                PWR_WAKE_ON_BOOT_BTN);
}

void bsp_power_poll(void) {
  s_btn.tick();

  if (s_sleep_req) {
    s_sleep_req = false;
    bsp_power_sleep();
    return;  /* 여기로 돌아오지 않는다 */
  }

  /* 변환이 걸려 있는 동안에는 절전 판정을 아예 하지 않는다.
   * 10~20초 왕복 중에 화면이 어두워지거나 자버리면 결과를 잃는다. */
  if (app_ai_pending() > 0) {
    restore_brightness();
    return;
  }

  /*
   * 유휴 시간은 LVGL 이 이미 재고 있다 (마지막 터치 이후 경과 ms).
   * 프리뷰 갱신은 입력이 아니므로 시간이 계속 흐른다.
   */
  uint32_t idle = 0;
  if (!lvgl_lock(10)) return;  /* flush 중이면 이번 차례는 건너뛴다 */
  idle = lv_disp_get_inactive_time(NULL);
  lvgl_unlock();

  if (idle < PWR_DIM_MS) {
    restore_brightness();
    return;
  }

  if (!s_dimmed) {
    s_bright_saved = bsp_display_get_backlight();
    bsp_display_set_backlight(PWR_DIM_PERCENT);
    s_dimmed = true;
    Serial.println("[PWR] dimmed");
  }

  if (PWR_SLEEP_MS > 0 && idle >= PWR_SLEEP_MS) {
    Serial.printf("[PWR] idle %lus -> sleep\n", (unsigned long)(idle / 1000));
    bsp_power_sleep();
  }
}

void bsp_power_sleep(void) {
  Serial.println("[PWR] powering off");

  /* 왜 꺼지는지 한 번은 보여준다 (자동 절전으로 꺼질 때가 특히 그렇다) */
  if (lvgl_lock(200)) {
    ui_toast(LV_SYMBOL_POWER " Powering off", 1000);
    lvgl_unlock();
  }
  delay(400);

  /* 1) 무선 */
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);

  /* 2) 카메라 (센서 파워다운) */
  app_camera_sleep();

  /* 3) SD 언마운트 */
  storage_deinit();

  /* 4) 화면. 이 뒤로 LVGL 이 다시 그리면 안 되므로 락을 쥔 채 잔다 */
  lvgl_lock(-1);
  bsp_display_sleep();

  /*
   * 5) 버튼을 누른 채로 자면 그 LOW 레벨에 곧바로 다시 깨어난다.
   *    손을 뗄 때까지 기다린다. (BOOT 웨이크를 안 쓰더라도, 누른 채 자면
   *    채터링으로 리셋되는 경우가 있어 그대로 둔다)
   */
  for (int waited = 0; waited < 5000 && digitalRead(PWR_BTN_PIN) == LOW; waited += 20) {
    delay(20);  /* 버튼이 눌린 채 고착돼도 5초 뒤에는 그냥 잔다 */
  }
  delay(50);

#if PWR_WAKE_ON_BOOT_BTN
  esp_sleep_enable_ext0_wakeup((gpio_num_t)PWR_BTN_PIN, 0);
#endif

  /* 백라이트/PWDN 을 고정한 상태 그대로 재운다 */
  gpio_deep_sleep_hold_en();

  Serial.println("[PWR] sleeping - press RESET to wake");
  Serial.flush();
  esp_deep_sleep_start();
}

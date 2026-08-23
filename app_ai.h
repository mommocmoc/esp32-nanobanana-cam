/*
 * app_ai.h - Gemini 이미지 변환 (WiFi + HTTPS)
 *
 * [구조] AI 왕복은 10~20초라 app_core 에서 동기로 처리하면 그동안 프리뷰·촬영이
 * 전부 멈춘다. 그래서 네트워크 작업만 별도 태스크로 분리했다.
 *
 *   app_core (core0)  촬영 -> 원본 저장 -> app_ai_submit() -> 즉시 프리뷰 복귀
 *   app_ai   (core1)  WiFi/TLS/base64 만 수행 -> 결과를 app_core 큐로 되돌림
 *   app_core (core0)  APP_REQ_AI_RESULT 수신 -> SD 에 저장
 *
 * 이 모듈은 SD 와 카메라를 절대 건드리지 않는다.
 * (SD 접근을 app_core 한 곳으로 유지해야 SPI 락 규칙이 단순하게 유지된다)
 * LVGL 은 배너 갱신을 위해 lvgl_lock 안에서만 만지며, SPI 락은 잡지 않는다.
 */
#pragma once

#include <Arduino.h>
#include "app_storage.h"  /* PHOTO_NAME_LEN */

/*
 * WiFi 접속 후보. config.h 의 표에서 위에서부터 순서대로 시도한다.
 * (교육장 WiFi 가 안 되면 핸드폰 핫스팟으로 자동으로 넘어가라고 만든 것)
 */
#define WIFI_AP_MAX 4

typedef struct {
  const char *ssid;
  const char *pass;
} wifi_ap_t;

extern const wifi_ap_t wifi_ap_table[];
extern const int wifi_ap_table_count;

typedef enum {
  AI_OK = 0,
  AI_ERR_NO_WIFI,
  AI_ERR_NO_MEM,
  AI_ERR_CONNECT,
  AI_ERR_HTTP,
  AI_ERR_NO_IMAGE,
  AI_ERR_TOO_LARGE,
  AI_ERR_TIMEOUT,
} ai_err_t;

typedef struct {
  uint8_t *src;      /* 원본 JPEG (PSRAM). submit 시 소유권이 app_ai 로 넘어온다 */
  size_t src_len;
  const char *prompt;
  uint8_t style_index;
  char base_name[PHOTO_NAME_LEN]; /* 원본 파일명 (예: IMG_0007.JPG) */

  uint8_t *out;      /* 변환 결과 JPEG (PSRAM). app_core 가 저장 후 release */
  size_t out_len;
  ai_err_t err;
  int http_status;
  char detail[64];   /* 상태줄에 그대로 쓸 수 있는 ASCII 설명 */
  uint32_t elapsed_ms;
} ai_job_t;

void app_ai_init(void);   /* WiFi.begin(논블로킹) + 슬롯 초기화 */
void app_ai_run(void);    /* app_ai 태스크 시작 */

bool app_ai_is_online(void);
int  app_ai_rssi(void);

/* 현재 붙어 있는 AP 이름. 접속 전이면 빈 문자열 (상태줄 표시용) */
const char *app_ai_ssid(void);
int  app_ai_pending(void);  /* 대기 + 진행 중 작업 수 (배너 표시용) */

/*
 * 촬영 직후 app_core 가 호출한다.
 * 성공하면 jpg 버퍼 소유권이 app_ai 로 넘어간다(호출자는 해제하면 안 된다).
 * 실패(슬롯 없음)하면 false 를 돌려주고 소유권은 호출자에게 남는다.
 */
bool app_ai_submit(uint8_t *jpg, size_t len, const char *prompt,
                   uint8_t style_index, const char *base_name);

/* APP_REQ_AI_RESULT 를 받은 app_core 가 결과를 꺼내 쓰고, 반드시 release 로 반납한다 */
ai_job_t *app_ai_take_result(int slot);
void app_ai_release(int slot);

const char *app_ai_err_text(ai_err_t err);

/* 진단용: 지정 호스트로 TLS 연결만 시험한다 (요청은 보내지 않는다) */
bool app_ai_tls_probe(const char *tag);

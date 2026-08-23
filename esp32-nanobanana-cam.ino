/*
 * esp32-nanobanana-cam
 * --------------------
 * Waveshare ESP32-S3-Touch-LCD-2 + OV5640(OV2640) + MicroSD + WiFi
 *
 * 11번 예제(촬영/갤러리)에 AI 화풍 변환을 한 단계 얹은 것이다.
 *
 *  - 왼쪽 스타일 버튼으로 변환 스타일을 고른다 (0번은 "변환 안 함")
 *  - 셔터를 누르면 원본을 SD 에 저장하고, AI 스타일이면 백그라운드로 변환 요청
 *  - 변환본은 IMG_0007_S1.JPG 처럼 원본 옆에 저장돼 갤러리에서 나란히 보인다
 *  - 변환 중에도 프리뷰/촬영/스타일 변경/갤러리가 모두 그대로 동작한다
 *  - BOOT 를 길게 누르거나 3분간 안 만지면 딥슬립으로 들어간다 (RESET 으로 복귀)
 *
 * 설정은 config.h 한 파일에 모여 있다 (WiFi, API 키, 프롬프트, 스타일 표).
 *
 * 구성 파일
 *   config.h       WiFi / API 키 / 프롬프트 / 스타일 표  <- 워크숍에서 여기만 고친다
 *   build_opt.h    LVGL 이미지 변환기 출력(.c)을 무수정으로 컴파일하기 위한 플래그
 *   app_style.*    스타일 표 접근자
 *   app_ai.*       WiFi + HTTPS + base64 + 응답 스캔 (별도 태스크)
 *   bsp_power.*    전원 끄기(딥슬립) / 자동 절전
 *   bsp_spi.*      LCD/SD가 공유하는 FSPI 버스 + 뮤텍스
 *   bsp_display.*  ST7789 + CST816D 터치 + LVGL 포팅
 *   app_camera.*   카메라 초기화 / 회전·크롭 / JPEG 인코딩
 *   app_storage.*  SD 마운트 / 사진 목록 / 저장 / JPEG 디코딩
 *   app_ui.*       LVGL 화면 (프리뷰, 갤러리, 배너, 토스트)
 *   app_core.*     상태 머신 태스크 (카메라·SD 접근은 전부 여기서)
 *
 * 태스크 구성
 *   LVGL   core1 prio4   화면/터치
 *   core   core0 prio3   카메라 + SD 전담
 *   ai     core1 prio2   네트워크 전담 (SD·카메라 접근 없음)
 *
 * 빌드 설정: README.md 참고 (PSRAM: OPI 필수)
 */

/*
 * 처음 빌드하기 전에 config.h 를 만들어야 합니다.
 * 이 폴더의 config.h.example 을 복사해 config.h 로 이름을 바꾼 뒤
 * WiFi 정보와 API 키를 채우세요.
 */
#if !__has_include("config.h")
#error "config.h 가 없습니다. config.h.example 을 복사해 config.h 로 만든 뒤 WiFi/API 키를 채우세요."
#endif

#include "bsp_spi.h"
#include "bsp_display.h"
#include "bsp_power.h"
#include "app_camera.h"
#include "app_storage.h"
#include "app_style.h"
#include "app_ui.h"
#include "app_ai.h"
#include "app_core.h"

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println("\n=== ESP32-S3 Camera & Gallery ===");

  /*
   * 0) 전원 모듈 - 반드시 화면보다 먼저다.
   *    딥슬립에서 깬 직후에는 백라이트와 카메라 PWDN 핀이 잠긴 채라,
   *    여기서 풀어주지 않으면 화면이 켜지지 않는다.
   */
  bsp_power_init();

  /* 1) LCD + 터치 + LVGL (SPI 버스를 먼저 잡는 쪽이 LCD 드라이버다) */
  bsp_display_init();

  /* 2) 같은 버스를 쓰는 SD용 SPI 인스턴스 준비 */
  bsp_spi_init();

  /* 3) 스타일 표를 읽고 UI를 띄운다 */
  app_style_init();
  ui_init();
  bsp_display_run();

  /* 4) SD 카드 (없어도 프리뷰는 동작) */
  if (!storage_init()) {
    Serial.println("[SYS] SD not available - capture/gallery disabled");
  }

  /* 5) 카메라 */
  if (!app_camera_init()) {
    Serial.println("[SYS] camera init failed");
    if (lvgl_lock(-1)) {
      ui_set_status(LV_SYMBOL_WARNING " Camera init failed");
      lvgl_unlock();
    }
  }

  /*
   * 6) WiFi + AI (카메라 다음에 시작한다 - WiFi 스택이 내부 RAM 을 45KB 가량 가져가므로
   *    카메라 DMA 버퍼를 먼저 확보해 두는 편이 안전하다)
   */
  app_ai_init();
  app_ai_run();

  /* 7) 앱 태스크 */
  app_core_init();
  app_core_run();

  Serial.printf("[SYS] setup done, free heap %u / psram %u\n",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
}

void loop() {
  /* 실제 작업은 lvgl 태스크(core 1)와 app_core 태스크(core 0)에서 돈다 */
  vTaskDelay(pdMS_TO_TICKS(1000));
}

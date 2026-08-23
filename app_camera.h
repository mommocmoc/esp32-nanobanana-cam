/*
 * app_camera.h - OV5640 / OV2640 카메라 제어
 *
 * [이 보드의 핵심 제약]
 * 카메라 모듈이 패널 기준 90도 돌아간 방향으로 실장돼 있다. 이 어긋남은
 * BSP_LCD_ROTATION 으로 고칠 수 없다(UI 와 영상이 같이 돌기 때문에 둘 사이
 * 각도는 그대로다). 센서의 set_hmirror/set_vflip 도 회전은 못 만든다.
 * 결국 프레임 자체를 소프트웨어로 90도 돌려야 한다.
 *
 * 그런데 센서는 항상 가로가 긴 프레임만 내보내므로, 90도 돌리면 세로 영상이
 * 되어 320x240 가로 화면에 여백이 생긴다. 그래서 원본을 화면보다 긴
 * HVGA(480x320)로 받고, 회전과 동시에 가운데를 320x240 으로 잘라낸다.
 *
 *      센서 480x320  --회전 270도-->  320x480  --중앙 크롭-->  320x240
 *                                     ^^^                       ^^^^^^^
 *                        폭이 정확히 320 이라 확대/축소가 없다   화면에 1:1
 *
 * 세로 화각의 절반은 잘려 나가지만(가로 화면을 꽉 채우려면 불가피),
 * 스케일링이 없어 가장 선명하고 빠르다. 프리뷰와 저장 사진이 동일하다.
 */
#pragma once

#include <Arduino.h>
#include "esp_camera.h"
#include "bsp_display.h"

/*
 * 1로 바꾸면 촬영 시 카메라를 재초기화해 고해상도(기본 UXGA 1600x1200) JPEG로
 * 찍는다. 화질은 크게 좋아지지만 촬영마다 0.5~1초 정도 프리뷰가 멈추고,
 * 회전/크롭이 적용되지 않아 화면에서 본 구도와 달라진다.
 */
#define CAPTURE_HIGH_RES      0
#define CAPTURE_HIGH_RES_SIZE FRAMESIZE_UXGA
#define CAPTURE_JPEG_QUALITY  10   /* 0~63, 낮을수록 고화질 */

/* 센서에서 받는 원본 프레임 */
#define PREVIEW_FRAME_SIZE    FRAMESIZE_HVGA
#define CAM_SRC_WIDTH         480
#define CAM_SRC_HEIGHT        320

/* 화면에 그릴 최종 크기 (= LCD 해상도, 항상 1:1) */
#define CAM_OUT_WIDTH         BSP_LCD_WIDTH
#define CAM_OUT_HEIGHT        BSP_LCD_HEIGHT

/*
 * 프레임 회전 (시계방향 90도 단위: 0/1/2/3 = 0/90/180/270도).
 * 이 보드는 270도가 맞다. 영상이 돌아 보이면 이 값만 바꾸면 된다.
 */
#define CAM_ROTATION          3

bool app_camera_init(void);
bool app_camera_is_ready(void);

/*
 * 딥슬립 직전 카메라를 내린다 - 드라이버 해제 + 센서 파워다운 고정.
 * 이 뒤로는 app_camera_init() 을 다시 부르기 전까지 프레임을 얻을 수 없다.
 */
void app_camera_sleep(void);

/* 회전/크롭까지 끝나 화면에 바로 그릴 수 있는 프레임 */
typedef struct {
  uint8_t *data;    /* RGB565, CAM_OUT_WIDTH x CAM_OUT_HEIGHT */
  uint16_t w;
  uint16_t h;
  size_t   len;
  camera_fb_t *fb;  /* 내부용 - 반납할 원본 프레임 (없으면 NULL) */
} cam_frame_t;

bool app_camera_get_frame(cam_frame_t *out);
void app_camera_return_frame(cam_frame_t *frame);

/*
 * 프리뷰 프로파일링 - 직전 구간의 누적 시간을 us 단위로 돌려주고 초기화한다.
 * wait_us: 센서에서 프레임이 나오길 기다린 시간, rot_us: 회전/크롭 처리 시간.
 */
void app_camera_take_profile(uint32_t *wait_us, uint32_t *rot_us, uint32_t *frames);

/*
 * 사진 1장을 JPEG로 만든다(프리뷰와 동일한 회전/크롭 적용).
 * 성공 시 *out 에 버퍼 주소를, *out_len 에 길이를 넣는다.
 * 사용 후 반드시 app_camera_free_jpeg() 호출.
 */
bool app_camera_capture_jpeg(uint8_t **out, size_t *out_len);
void app_camera_free_jpeg(uint8_t *buf);

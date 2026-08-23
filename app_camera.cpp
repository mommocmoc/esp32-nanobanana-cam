#include "app_camera.h"

#include <driver/gpio.h>
#include "img_converters.h"

/* OV5640 / OV2640 24pin FPC 핀맵 (ESP32-S3-Touch-LCD-2) */
#define PWDN_GPIO_NUM  17
#define RESET_GPIO_NUM (-1)
#define XCLK_GPIO_NUM  8
#define SIOD_GPIO_NUM  21
#define SIOC_GPIO_NUM  16
#define Y9_GPIO_NUM    2
#define Y8_GPIO_NUM    7
#define Y7_GPIO_NUM    10
#define Y6_GPIO_NUM    14
#define Y5_GPIO_NUM    11
#define Y4_GPIO_NUM    15
#define Y3_GPIO_NUM    13
#define Y2_GPIO_NUM    12
#define VSYNC_GPIO_NUM 6
#define HREF_GPIO_NUM  4
#define PCLK_GPIO_NUM  9

/*
 * 센서 자체 반전. 회전은 소프트웨어(CAM_ROTATION)가 담당하므로
 * 여기서는 좌우가 거울처럼 보일 때만 CAM_HMIRROR 를 토글한다.
 * (한쪽만 토글하면 거울, 양쪽을 함께 토글하면 180도 회전이 된다)
 */
#define CAM_HMIRROR 0
#define CAM_VFLIP   1

/* 회전/크롭 타일 크기. PSRAM 캐시 라인(32B = 16픽셀)에 맞춘 값. */
#define ROT_TILE 16

static bool s_ready = false;
static camera_config_t s_preview_cfg;

/*
 * 출력 버퍼 2개를 번갈아 쓴다.
 * LVGL이 이전 프레임을 그리는 도중에 덮어쓰지 않도록 하기 위함.
 */
static uint8_t *s_out_buf[2] = { NULL, NULL };
static uint8_t s_out_idx = 0;

/* 프로파일링 누적치 */
static uint32_t s_prof_wait_us = 0;
static uint32_t s_prof_rot_us = 0;
static uint32_t s_prof_frames = 0;

void app_camera_take_profile(uint32_t *wait_us, uint32_t *rot_us, uint32_t *frames) {
  if (wait_us) *wait_us = s_prof_wait_us;
  if (rot_us) *rot_us = s_prof_rot_us;
  if (frames) *frames = s_prof_frames;
  s_prof_wait_us = 0;
  s_prof_rot_us = 0;
  s_prof_frames = 0;
}

static bool ensure_out_buffers(void) {
  const size_t need = (size_t)CAM_OUT_WIDTH * CAM_OUT_HEIGHT * 2;
  for (int i = 0; i < 2; i++) {
    if (s_out_buf[i] == NULL) {
      s_out_buf[i] = (uint8_t *)heap_caps_malloc(need, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (s_out_buf[i] == NULL) {
        Serial.println("[CAM] output buffer alloc failed");
        return false;
      }
    }
  }
  return true;
}

/*
 * RGB565 프레임을 90도 단위로 회전하면서 가운데를 출력 크기로 잘라낸다.
 *
 * turns: 시계방향 90도 횟수(0~3). 90/270 도에서는 회전 결과의 가로/세로가
 * 원본과 뒤바뀌므로, 그 크기를 기준으로 중앙 크롭 오프셋을 계산한다.
 *
 * 타일 단위로 처리하는 이유: 90/270 도 회전은 원본을 세로로 훑기 때문에
 * 한 픽셀(2B)마다 캐시 라인(32B)을 새로 읽어 PSRAM 대역폭을 16배 낭비한다.
 * 16x16 타일로 묶으면 읽어온 캐시 라인을 타일 안에서 모두 재사용한다.
 */
static void rotate_crop_rgb565(const uint16_t *src, int sw, int sh,
                               uint16_t *dst, int dw, int dh, int turns) {
  /* 회전 후 전체 크기 */
  const int rw = (turns & 1) ? sh : sw;
  const int rh = (turns & 1) ? sw : sh;

  /* 중앙 크롭 오프셋 (출력이 더 크면 0) */
  int ox = (rw - dw) / 2;
  int oy = (rh - dh) / 2;
  if (ox < 0) ox = 0;
  if (oy < 0) oy = 0;

  const int copy_w = (dw < rw - ox) ? dw : (rw - ox);
  const int copy_h = (dh < rh - oy) ? dh : (rh - oy);

  for (int ty = 0; ty < copy_h; ty += ROT_TILE) {
    const int ty_end = (ty + ROT_TILE < copy_h) ? (ty + ROT_TILE) : copy_h;
    for (int tx = 0; tx < copy_w; tx += ROT_TILE) {
      const int tx_end = (tx + ROT_TILE < copy_w) ? (tx + ROT_TILE) : copy_w;

      for (int dy = ty; dy < ty_end; dy++) {
        uint16_t *out = dst + (size_t)dy * dw + tx;
        const int ry = dy + oy;  /* 회전 결과 좌표 */

        for (int dx = tx; dx < tx_end; dx++) {
          const int rx = dx + ox;
          int sx, sy;
          switch (turns) {
            case 1:  /* 시계 90도: rot(rx,ry) = src(ry, sh-1-rx) */
              sx = ry;
              sy = sh - 1 - rx;
              break;
            case 2:  /* 180도 */
              sx = sw - 1 - rx;
              sy = sh - 1 - ry;
              break;
            case 3:  /* 시계 270도(=반시계 90도): rot(rx,ry) = src(sw-1-ry, rx) */
              sx = sw - 1 - ry;
              sy = rx;
              break;
            default:
              sx = rx;
              sy = ry;
              break;
          }
          *out++ = src[(size_t)sy * sw + sx];
        }
      }
    }
  }
}

/* fb 를 회전/크롭해서 화면 크기 프레임으로 만든다 */
static bool build_frame(camera_fb_t *fb, cam_frame_t *out) {
  if (fb == NULL) return false;

  /* 이미 화면과 같은 크기이고 회전도 없으면 그대로 쓴다 (복사 없음) */
  if (CAM_ROTATION == 0 && fb->format == PIXFORMAT_RGB565 &&
      fb->width == CAM_OUT_WIDTH && fb->height == CAM_OUT_HEIGHT) {
    out->data = fb->buf;
    out->w = fb->width;
    out->h = fb->height;
    out->len = fb->len;
    out->fb = fb;  /* LVGL이 그리는 동안 붙잡아 둔다 */
    return true;
  }

  if (fb->format != PIXFORMAT_RGB565 || !ensure_out_buffers()) {
    out->data = fb->buf;
    out->w = fb->width;
    out->h = fb->height;
    out->len = fb->len;
    out->fb = fb;
    return true;
  }

  uint8_t *dst = s_out_buf[s_out_idx];
  s_out_idx ^= 1;

  const int64_t t0 = esp_timer_get_time();
  rotate_crop_rgb565((const uint16_t *)fb->buf, fb->width, fb->height,
                     (uint16_t *)dst, CAM_OUT_WIDTH, CAM_OUT_HEIGHT, CAM_ROTATION);
  s_prof_rot_us += (uint32_t)(esp_timer_get_time() - t0);

  out->data = dst;
  out->w = CAM_OUT_WIDTH;
  out->h = CAM_OUT_HEIGHT;
  out->len = (size_t)CAM_OUT_WIDTH * CAM_OUT_HEIGHT * 2;
  out->fb = NULL;

  esp_camera_fb_return(fb);  /* 복사가 끝났으므로 바로 반납 */
  return true;
}

static void fill_preview_config(camera_config_t *c) {
  memset(c, 0, sizeof(camera_config_t));
  c->ledc_channel = LEDC_CHANNEL_0;
  c->ledc_timer   = LEDC_TIMER_1;
  c->pin_d0 = Y2_GPIO_NUM;
  c->pin_d1 = Y3_GPIO_NUM;
  c->pin_d2 = Y4_GPIO_NUM;
  c->pin_d3 = Y5_GPIO_NUM;
  c->pin_d4 = Y6_GPIO_NUM;
  c->pin_d5 = Y7_GPIO_NUM;
  c->pin_d6 = Y8_GPIO_NUM;
  c->pin_d7 = Y9_GPIO_NUM;
  c->pin_xclk = XCLK_GPIO_NUM;
  c->pin_pclk = PCLK_GPIO_NUM;
  c->pin_vsync = VSYNC_GPIO_NUM;
  c->pin_href = HREF_GPIO_NUM;
  c->pin_sccb_sda = SIOD_GPIO_NUM;
  c->pin_sccb_scl = SIOC_GPIO_NUM;
  c->pin_pwdn = PWDN_GPIO_NUM;
  c->pin_reset = RESET_GPIO_NUM;
  c->xclk_freq_hz = 24000000;
  c->frame_size = PREVIEW_FRAME_SIZE;
  c->pixel_format = PIXFORMAT_RGB565;  /* LVGL에 그대로 넘기기 위한 포맷 */
  c->grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  c->fb_location = CAMERA_FB_IN_PSRAM;
  c->jpeg_quality = CAPTURE_JPEG_QUALITY;
  c->fb_count = 2;
}

static void apply_sensor_settings(void) {
  sensor_t *s = esp_camera_sensor_get();
  if (s == NULL) {
    Serial.println("[CAM] sensor_get() returned NULL");
    return;
  }
  const int hm = s->set_hmirror(s, CAM_HMIRROR);
  const int vf = s->set_vflip(s, CAM_VFLIP);
  Serial.printf("[CAM] PID 0x%04x, hmirror=%d(ret %d) vflip=%d(ret %d)\n",
                s->id.PID, CAM_HMIRROR, hm, CAM_VFLIP, vf);
}

bool app_camera_init(void) {
  fill_preview_config(&s_preview_cfg);
  const esp_err_t err = esp_camera_init(&s_preview_cfg);
  if (err != ESP_OK) {
    Serial.printf("[CAM] init failed: 0x%x\n", err);
    s_ready = false;
    return false;
  }
  apply_sensor_settings();
  ensure_out_buffers();
  s_ready = true;
  Serial.printf("[CAM] ready: sensor %dx%d -> rot %d deg -> crop %dx%d\n",
                CAM_SRC_WIDTH, CAM_SRC_HEIGHT, CAM_ROTATION * 90,
                CAM_OUT_WIDTH, CAM_OUT_HEIGHT);
  return true;
}

bool app_camera_is_ready(void) { return s_ready; }

void app_camera_sleep(void) {
  s_ready = false;
  esp_camera_deinit();

  /*
   * PWDN 을 HIGH 로 두면 센서가 파워다운으로 들어간다.
   * 딥슬립 중에는 핀 상태가 유지되지 않으므로 잠금까지 걸어둔다.
   * (잠금 해제는 bsp_power_init() 이 부팅 때 한다)
   */
  pinMode(PWDN_GPIO_NUM, OUTPUT);
  digitalWrite(PWDN_GPIO_NUM, HIGH);
  gpio_hold_en((gpio_num_t)PWDN_GPIO_NUM);
  Serial.println("[CAM] powered down");
}

bool app_camera_get_frame(cam_frame_t *out) {
  if (!s_ready || out == NULL) return false;

  const int64_t t0 = esp_timer_get_time();
  camera_fb_t *fb = esp_camera_fb_get();
  s_prof_wait_us += (uint32_t)(esp_timer_get_time() - t0);
  s_prof_frames++;

  if (fb == NULL) return false;
  return build_frame(fb, out);
}

void app_camera_return_frame(cam_frame_t *frame) {
  if (frame == NULL) return;
  if (frame->fb) {
    esp_camera_fb_return(frame->fb);
    frame->fb = NULL;
  }
  frame->data = NULL;
}

#if CAPTURE_HIGH_RES
/* 센서를 고해상도 JPEG 모드로 재초기화 */
static bool reinit_camera(bool still_mode) {
  esp_camera_deinit();
  delay(20);

  camera_config_t cfg = s_preview_cfg;
  if (still_mode) {
    cfg.pixel_format = PIXFORMAT_JPEG;
    cfg.frame_size = CAPTURE_HIGH_RES_SIZE;
    cfg.fb_count = 1;
    cfg.grab_mode = CAMERA_GRAB_LATEST;
  }
  const esp_err_t err = esp_camera_init(&cfg);
  if (err != ESP_OK) {
    Serial.printf("[CAM] reinit(%s) failed: 0x%x\n", still_mode ? "still" : "preview", err);
    return false;
  }
  apply_sensor_settings();
  return true;
}

/*
 * 고해상도 프레임을 PSRAM 버퍼로 복사해 돌려준다.
 * 주의: 이 경로는 회전/크롭이 적용되지 않아 화면에서 본 구도와 다르다.
 */
static bool capture_high_res(uint8_t **out, size_t *out_len) {
  if (!reinit_camera(true)) return false;

  /* 노출/화이트밸런스가 잡히도록 앞쪽 프레임은 버린다 */
  for (int i = 0; i < 2; i++) {
    camera_fb_t *warm = esp_camera_fb_get();
    if (warm) esp_camera_fb_return(warm);
  }

  bool ok = false;
  camera_fb_t *fb = esp_camera_fb_get();
  if (fb && fb->format == PIXFORMAT_JPEG && fb->len > 0) {
    uint8_t *copy = (uint8_t *)heap_caps_malloc(fb->len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (copy) {
      memcpy(copy, fb->buf, fb->len);
      *out = copy;
      *out_len = fb->len;
      ok = true;
    }
  }
  if (fb) esp_camera_fb_return(fb);

  if (!reinit_camera(false)) s_ready = false;  /* 프리뷰 복귀 실패 */
  return ok;
}
#endif /* CAPTURE_HIGH_RES */

bool app_camera_capture_jpeg(uint8_t **out, size_t *out_len) {
  if (!s_ready || out == NULL || out_len == NULL) return false;
  *out = NULL;
  *out_len = 0;

#if CAPTURE_HIGH_RES
  if (capture_high_res(out, out_len)) return true;
  Serial.println("[CAM] high-res capture failed, falling back to preview frame");
  if (!s_ready) return false;
#endif

  camera_fb_t *fb = esp_camera_fb_get();
  if (fb == NULL) {
    Serial.println("[CAM] fb_get failed");
    return false;
  }

  bool ok = false;
  if (fb->format == PIXFORMAT_JPEG) {
    uint8_t *copy = (uint8_t *)heap_caps_malloc(fb->len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (copy) {
      memcpy(copy, fb->buf, fb->len);
      *out = copy;
      *out_len = fb->len;
      ok = true;
    }
    esp_camera_fb_return(fb);
  } else {
    /* 화면에서 본 그대로(회전/크롭 적용) 저장한다 */
    cam_frame_t f;
    if (build_frame(fb, &f)) {
      ok = fmt2jpg(f.data, f.len, f.w, f.h, PIXFORMAT_RGB565, 90, out, out_len);
      app_camera_return_frame(&f);  /* build_frame 이 이미 반납했으면 no-op */
    } else {
      esp_camera_fb_return(fb);
    }
  }

  if (!ok) Serial.println("[CAM] jpeg encode failed");
  return ok;
}

void app_camera_free_jpeg(uint8_t *buf) {
  if (buf) free(buf);
}

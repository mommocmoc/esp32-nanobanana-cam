#include "app_core.h"
#include "app_camera.h"
#include "app_storage.h"
#include "app_ui.h"
#include "app_style.h"
#include "app_ai.h"
#include "bsp_display.h"
#include "bsp_power.h"
#include <WiFi.h>

typedef enum { MODE_PREVIEW = 0, MODE_GALLERY } app_mode_t;

typedef struct {
  app_req_t req;
  int32_t arg;
} app_msg_t;

static QueueHandle_t s_queue = NULL;

/* SD 아이콘 비트맵. LVGL 이 계속 참조하므로 절대 해제하지 않는다 */
static lv_img_dsc_t s_icon_dsc[AI_STYLE_MAX];
static app_mode_t s_mode = MODE_PREVIEW;
static int s_index = -1;

/* 프리뷰 프레임을 감싸는 디스크립터. data 만 매 프레임 교체된다. */
static lv_img_dsc_t s_preview_dsc;
static lv_img_dsc_t s_photo_dsc;

/* LVGL이 그리는 동안 드라이버가 덮어쓰지 않도록 직전 프레임을 붙잡아 둔다 */
static cam_frame_t s_held = { NULL, 0, 0, 0, NULL };

static void set_status(const char *text) {
  if (lvgl_lock(-1)) {
    ui_set_status(text);
    lvgl_unlock();
  }
}

static void toast(const char *text, uint32_t ms) {
  if (lvgl_lock(-1)) {
    ui_toast(text, ms);
    lvgl_unlock();
  }
}

static void release_held_fb(void) {
  app_camera_return_frame(&s_held);
}

static void report_idle_status(void) {
  char buf[96];
  char sd[32];
  char net[40];  /* WiFi 아이콘 + SSID 12자 + RSSI */

  if (storage_is_ready()) {
    snprintf(sd, sizeof(sd), LV_SYMBOL_SD_CARD " %luMB " LV_SYMBOL_IMAGE " %d",
             (unsigned long)storage_size_mb(), storage_count());
  } else {
    snprintf(sd, sizeof(sd), LV_SYMBOL_WARNING " No SD");
  }

  if (app_ai_is_online()) {
    /* 어느 AP 에 붙었는지가 폴백이 있는 지금은 더 중요하다 (이름이 길면 잘라 쓴다) */
    snprintf(net, sizeof(net), LV_SYMBOL_WIFI " %.12s %ddBm", app_ai_ssid(), app_ai_rssi());
  } else {
    snprintf(net, sizeof(net), LV_SYMBOL_WARNING " No WiFi");
  }

  snprintf(buf, sizeof(buf), "%s\n%s  %s", sd, app_style_get(app_style_selected())->label, net);

  /*
   * 상단 배너는 "지금 문제가 있다" 일 때만 띄운다.
   * 평상시 정보는 정보 패널(i 버튼) 안에만 두어 프리뷰를 가리지 않는다.
   */
  const char *problem = NULL;
  if (!app_camera_is_ready()) {
    problem = LV_SYMBOL_WARNING " Camera failed";
  } else if (!storage_is_ready()) {
    problem = LV_SYMBOL_WARNING " No SD card";
  } else if (app_style_uses_ai(app_style_selected()) && !app_ai_is_online()) {
    /* AI 스타일이 아닐 때의 WiFi 없음은 문제가 아니다 */
    problem = LV_SYMBOL_WARNING " No WiFi";
  }

  if (lvgl_lock(-1)) {
    ui_set_status(buf);
    ui_alert(problem);
    lvgl_unlock();
  }
}

/*
 * SD 아이콘(방법 B)을 읽어 텍스트 폴백 위에 올린다.
 * 비트맵은 LVGL 이 계속 참조하므로 해제하지 않는다 (4개 * 48*48*2 = 18KB).
 */
static void load_style_icons(void) {
  if (!storage_is_ready()) return;

  for (int i = 0; i < app_style_count(); i++) {
    const ai_style_t *st = app_style_get(i);
    if (st->icon_c) continue;                        /* 컴파일 타임 이미지가 이미 붙어 있다 */
    if (st->icon_sd == NULL || st->icon_sd[0] == 0) continue;

    photo_bitmap_t bm;
    if (!storage_decode_jpeg_path(st->icon_sd, 48, 48, &bm)) continue;  /* 없으면 텍스트 유지 */

    s_icon_dsc[i].header.always_zero = 0;
    s_icon_dsc[i].header.cf = LV_IMG_CF_TRUE_COLOR;
    s_icon_dsc[i].header.w = bm.width;
    s_icon_dsc[i].header.h = bm.height;
    s_icon_dsc[i].data_size = bm.size;
    s_icon_dsc[i].data = bm.data;

    if (lvgl_lock(-1)) {
      ui_style_set_icon(i, &s_icon_dsc[i]);
      lvgl_unlock();
    }
    Serial.printf("[STYLE] icon %d from %s\n", i, st->icon_sd);
  }
}

/* ---------------- 프리뷰 ---------------- */

static void log_preview_fps(void) {
  static uint32_t frames = 0;
  static uint32_t last_ms = 0;

  frames++;
  const uint32_t now = millis();
  if (last_ms == 0) {
    last_ms = now;
    return;
  }
  if (now - last_ms >= 5000) {
    uint32_t wait_us = 0, rot_us = 0, n = 0;
    app_camera_take_profile(&wait_us, &rot_us, &n);
    if (n == 0) n = 1;
    Serial.printf("[APP] preview %.1f fps (sensor wait %.1fms, rotate %.1fms)\n",
                  frames * 1000.0f / (now - last_ms),
                  wait_us / 1000.0f / n, rot_us / 1000.0f / n);
    frames = 0;
    last_ms = now;
  }
}

static void preview_step(void) {
  cam_frame_t frame;
  if (!app_camera_get_frame(&frame)) {
    vTaskDelay(pdMS_TO_TICKS(10));
    return;
  }

  s_preview_dsc.data = frame.data;
  s_preview_dsc.data_size = frame.len;
  s_preview_dsc.header.w = frame.w;
  s_preview_dsc.header.h = frame.h;

  if (lvgl_lock(-1)) {
    ui_set_preview_image(&s_preview_dsc);
    lvgl_unlock();
  }

  /* 새 프레임을 화면에 물린 뒤에 이전 프레임을 반납 */
  release_held_fb();
  s_held = frame;

  log_preview_fps();

  /*
   * AI 변환이 도는 동안에는 프리뷰 갱신을 늦춘다.
   * 전체 화면 갱신(150KB 복사 + SPI 전송)이 core 1 을 거의 독점해서
   * 네트워크 태스크가 CPU 를 못 받으면 다운로드가 몇 배로 느려진다.
   * 멈추지는 않으므로 화면은 계속 살아 있다.
   */
  if (app_ai_pending() > 0) {
    vTaskDelay(pdMS_TO_TICKS(120));
  }
}

/* ---------------- 촬영 ---------------- */

static void handle_capture(void) {
  if (!app_camera_is_ready()) {
    set_status(LV_SYMBOL_WARNING " Camera not ready");
    return;
  }
  if (!storage_ensure_ready()) {
    set_status(LV_SYMBOL_WARNING " No SD card");
    return;
  }

  /* 프레임버퍼를 반납하기 전에 LVGL 의 참조부터 끊는다 */
  if (lvgl_lock(-1)) {
    ui_preview_clear_image();
    lvgl_unlock();
  }
  release_held_fb();

  uint8_t *jpg = NULL;
  size_t len = 0;
  if (!app_camera_capture_jpeg(&jpg, &len)) {
    toast(LV_SYMBOL_WARNING " Capture failed", 3000);
    return;
  }

  char name[PHOTO_NAME_LEN] = { 0 };
  const bool saved = storage_save_jpeg(jpg, len, name, sizeof(name));
  if (!saved) {
    app_camera_free_jpeg(jpg);
    toast(LV_SYMBOL_WARNING " SD write failed", 3000);
    return;
  }

  /*
   * 셔터를 눌렀으면 뭔가 반응이 있어야 한다. 정보 패널은 평소에 숨어 있으므로
   * 저장 결과는 짧은 토스트로 알린다 (프리뷰를 오래 가리지 않게 1.5초).
   */
  char saved_msg[64];
  snprintf(saved_msg, sizeof(saved_msg), LV_SYMBOL_OK " %s (%uKB)", name, (unsigned)(len / 1024));
  toast(saved_msg, 1500);

  const int style = app_style_selected();
  if (!app_style_uses_ai(style)) {
    app_camera_free_jpeg(jpg);
    set_status(saved_msg);
    return;
  }

  /*
   * AI 경로: 원본 버퍼 소유권을 app_ai 태스크에 넘기고 즉시 리턴한다.
   * 변환은 백그라운드에서 진행되므로 프리뷰·촬영·스타일 변경이 멈추지 않는다.
   */
  if (!app_ai_submit(jpg, len, app_style_get(style)->prompt, (uint8_t)style, name)) {
    app_camera_free_jpeg(jpg);
    if (lvgl_lock(-1)) {
      ui_toast(LV_SYMBOL_WARNING " AI queue full", 2500);
      lvgl_unlock();
    }
    return;
  }

  if (lvgl_lock(-1)) {
    char b[48];
    snprintf(b, sizeof(b), "AI %d  %s", app_ai_pending(), name);
    ui_set_ai_text(b);
    lvgl_unlock();
  }
  Serial.printf("[APP] queued %s for AI (style %d)\n", name, style);
}

/* AI 태스크가 변환을 끝냈다. 저장은 SD 담당인 이 태스크에서 한다. */
static void handle_ai_result(int slot) {
  ai_job_t *job = app_ai_take_result(slot);
  if (job == NULL) return;

  char msg[80];
  if (job->err == AI_OK && job->out && job->out_len > 0) {
    char vname[PHOTO_NAME_LEN];
    storage_variant_name(job->base_name, job->style_index, vname, sizeof(vname));

    if (storage_ensure_ready() && storage_save_jpeg_named(job->out, job->out_len, vname)) {
      snprintf(msg, sizeof(msg), LV_SYMBOL_OK " %s (%uKB, %.0fs)", vname,
               (unsigned)(job->out_len / 1024), job->elapsed_ms / 1000.0f);
    } else {
      snprintf(msg, sizeof(msg), LV_SYMBOL_WARNING " SD write failed");
    }
  } else {
    snprintf(msg, sizeof(msg), LV_SYMBOL_WARNING " AI: %s", job->detail);
    Serial.printf("[APP] AI failed: %s (http %d)\n", job->detail, job->http_status);
  }

  app_ai_release(slot);

  if (lvgl_lock(-1)) {
    ui_toast(msg, 3500);
    if (app_ai_pending() == 0) {
      ui_set_ai_text("");
    } else {
      char b[32];
      snprintf(b, sizeof(b), "AI %d left", app_ai_pending());
      ui_set_ai_text(b);
    }
    lvgl_unlock();
  }
  if (s_mode == MODE_PREVIEW) report_idle_status();
}

/* ---------------- 갤러리 ---------------- */

static void show_photo(int index) {
  const int total = storage_count();
  if (total <= 0) {
    if (lvgl_lock(-1)) {
      ui_gallery_clear_image();
      ui_gallery_set_info("No photos");
      lvgl_unlock();
    }
    s_index = -1;
    return;
  }

  /* 순환 이동 */
  if (index < 0) index = total - 1;
  if (index >= total) index = 0;

  /*
   * 디코딩 버퍼는 storage 모듈이 재사용/해제한다.
   * 해제 전에 LVGL이 이전 버퍼를 더 이상 그리지 않도록 먼저 떼어낸다.
   */
  if (lvgl_lock(-1)) {
    ui_gallery_clear_image();
    lvgl_unlock();
  }

  photo_bitmap_t bm;
  if (!storage_decode_photo(index, BSP_LCD_WIDTH, BSP_LCD_HEIGHT, &bm)) {
    if (lvgl_lock(-1)) {
      ui_gallery_set_info(LV_SYMBOL_WARNING " Load failed");
      lvgl_unlock();
    }
    return;
  }

  s_index = index;
  s_photo_dsc.header.always_zero = 0;
  s_photo_dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
  s_photo_dsc.header.w = bm.width;
  s_photo_dsc.header.h = bm.height;
  s_photo_dsc.data_size = bm.size;
  s_photo_dsc.data = bm.data;

  if (lvgl_lock(-1)) {
    ui_gallery_set_photo(&s_photo_dsc, storage_name(index), index, storage_count());
    lvgl_unlock();
  }
}

static void handle_delete(void) {
  if (s_mode != MODE_GALLERY || s_index < 0 || storage_count() == 0) return;

  const int deleted = s_index;

  /* 디코딩 버퍼 참조를 먼저 끊는다 */
  if (lvgl_lock(-1)) {
    ui_gallery_clear_image();
    lvgl_unlock();
  }

  if (!storage_delete(deleted)) {
    if (lvgl_lock(-1)) {
      ui_gallery_set_info(LV_SYMBOL_WARNING " Delete failed");
      lvgl_unlock();
    }
    show_photo(deleted);  /* 실패했으면 원래 사진을 다시 띄운다 */
    return;
  }

  const int total = storage_count();
  if (total == 0) {
    if (lvgl_lock(-1)) {
      ui_gallery_clear_image();
      ui_gallery_set_info("No photos");
      lvgl_unlock();
    }
    s_index = -1;
    return;
  }

  /* 지운 자리에 밀려온 다음 사진을 보여준다 (마지막이었다면 이전 사진) */
  show_photo(deleted >= total ? total - 1 : deleted);
}

static void handle_open_gallery(void) {
  s_mode = MODE_GALLERY;
  release_held_fb();

  storage_ensure_ready();  /* 부팅 때 실패했거나 카드를 나중에 꽂았을 수 있다 */
  storage_scan();
  if (storage_count() == 0) {
    if (lvgl_lock(-1)) {
      ui_gallery_clear_image();
      ui_gallery_set_info(storage_is_ready() ? "No photos" : LV_SYMBOL_WARNING " No SD card");
      lvgl_unlock();
    }
    s_index = -1;
    return;
  }
  show_photo(storage_count() - 1);  /* 가장 최근 사진부터 */
}

static void handle_close_gallery(void) {
  s_mode = MODE_PREVIEW;
  if (lvgl_lock(-1)) {
    ui_gallery_clear_image();  /* 디코딩 버퍼 참조 해제 */
    lvgl_unlock();
  }
  report_idle_status();
}

/* ---------------- 태스크 ---------------- */

static void handle_request(app_req_t req, int32_t arg) {
  switch (req) {
    case APP_REQ_CAPTURE:       handle_capture(); break;
    case APP_REQ_OPEN_GALLERY:  handle_open_gallery(); break;
    case APP_REQ_CLOSE_GALLERY: handle_close_gallery(); break;
    case APP_REQ_PHOTO_PREV:    if (s_mode == MODE_GALLERY) show_photo(s_index - 1); break;
    case APP_REQ_PHOTO_NEXT:    if (s_mode == MODE_GALLERY) show_photo(s_index + 1); break;
    case APP_REQ_PHOTO_DELETE:  handle_delete(); break;
    case APP_REQ_STYLE_CHANGED: report_idle_status(); break;
    case APP_REQ_STATUS_REFRESH: report_idle_status(); break;
    case APP_REQ_AI_RESULT:     handle_ai_result((int)arg); break;
    default: break;
  }
}

static void app_core_task(void *arg) {
  LV_UNUSED(arg);
  load_style_icons();
  report_idle_status();

  uint32_t last_net_check = 0;
  bool last_online = app_ai_is_online();

  for (;;) {
    /* 전원 버튼 / 자동 절전 판정. 별도 태스크를 두지 않고 이 루프에 얹는다
     * (프리뷰 중 약 80ms, 갤러리에서 200ms 주기 - 롱프레스 판정에 충분하다) */
    bsp_power_poll();

    app_msg_t msg;
    /* 프리뷰 중에는 논블로킹, 갤러리에서는 요청이 올 때까지 대기 */
    const TickType_t wait = (s_mode == MODE_PREVIEW) ? 0 : pdMS_TO_TICKS(200);
    if (xQueueReceive(s_queue, &msg, wait) == pdTRUE) {
      handle_request(msg.req, msg.arg);
      continue;
    }

    /* WiFi 상태가 바뀌면 상태줄을 갱신한다 (별도 태스크를 두지 않기 위해) */
    const uint32_t now = millis();
    if (now - last_net_check > 2000) {
      last_net_check = now;
      const bool online = app_ai_is_online();
      if (online != last_online) {
        last_online = online;
        /* 접속 로그는 SSID 까지 아는 app_ai 가 남긴다. 여기서는 끊김만 알린다
         * (이 감시의 본래 목적은 로그가 아니라 상태 표시 갱신이다) */
        if (!online) Serial.println("[WIFI] disconnected");
        if (s_mode == MODE_PREVIEW) report_idle_status();
      }
    }

    if (s_mode == MODE_PREVIEW && app_camera_is_ready()) {
      preview_step();
    } else {
      vTaskDelay(pdMS_TO_TICKS(20));
    }
  }
}

void app_core_init(void) {
  s_queue = xQueueCreate(8, sizeof(app_msg_t));

  memset(&s_preview_dsc, 0, sizeof(s_preview_dsc));
  s_preview_dsc.header.always_zero = 0;
  s_preview_dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
  s_preview_dsc.header.w = CAM_OUT_WIDTH;
  s_preview_dsc.header.h = CAM_OUT_HEIGHT;
  s_preview_dsc.data_size = (uint32_t)CAM_OUT_WIDTH * CAM_OUT_HEIGHT * 2;
  s_preview_dsc.data = NULL;

  memset(&s_photo_dsc, 0, sizeof(s_photo_dsc));
}

void app_core_run(void) {
  xTaskCreatePinnedToCore(app_core_task, "app_core", 1024 * 16, NULL, 3, NULL, 0);
}

void app_core_post(app_req_t req) {
  app_core_post_arg(req, 0);
}

void app_core_post_arg(app_req_t req, int32_t arg) {
  if (s_queue == NULL) return;
  const app_msg_t msg = { req, arg };
  xQueueSend(s_queue, &msg, 0);
}

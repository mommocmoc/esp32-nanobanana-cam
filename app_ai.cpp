#include "app_ai.h"

#define WIFI_AP_TABLE_OWNER  /* config.h 의 AP 표 실체를 이 파일이 갖는다 */
/*
 * config.h 가 없으면 여기서 멈춥니다.
 * 이 폴더의 config.h.example 을 복사해 config.h 로 이름을 바꾼 뒤
 * WiFi 정보와 API 키를 채우세요.  (cp config.h.example config.h)
 */
#if !__has_include("config.h")
#error "config.h 가 없습니다. config.h.example 을 복사해 config.h 로 만든 뒤 WiFi/API 키를 채우세요."
#endif
#include "config.h"
#include "app_style.h"
#include "app_core.h"
#include "app_ui.h"
#include "bsp_display.h"

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <mbedtls/base64.h>

/* ---------------- 작업 슬롯 ----------------
 * 슬롯 배열은 app_core 가 소유한다(할당/반납 모두 app_core 에서만).
 * app_ai 태스크는 이미 넘겨받은 슬롯의 내용만 채운다 → 별도 뮤텍스가 필요 없다.
 */
static ai_job_t s_jobs[AI_JOB_MAX];
static volatile bool s_used[AI_JOB_MAX];
static QueueHandle_t s_q_pending = NULL;

/*
 * ---------------- TLS 메모리 예약 ----------------
 *
 * mbedtls 는 핸드셰이크에 16KB 짜리 입출력 버퍼를 각각 '내부 RAM 에 연속으로' 잡는다.
 * 그런데 촬영(JPEG 인코딩 + SD 쓰기)을 한 번 하고 나면 내부 힙이 조각나서
 * 최대 연속 블록이 55KB -> 40KB 수준으로 떨어지고, 그 상태에서는 핸드셰이크가
 * 진행되지 못해 15초 타임아웃으로 실패한다. (부팅 직후에는 같은 요청이 성공한다)
 *
 * 그래서 힙이 깨끗한 부팅 시점에 필요한 크기를 미리 잡아두고,
 * TLS 연결 직전에 놓아준다. 방금 비운 자리가 가장 큰 빈 블록이므로
 * mbedtls 가 그 자리를 그대로 쓰게 된다.
 */
#define TLS_RESERVE_SIZE (17 * 1024)
static uint8_t *s_reserve[2] = { NULL, NULL };

static void tls_reserve_take(void) {
  for (int i = 0; i < 2; i++) {
    if (s_reserve[i] == NULL) {
      s_reserve[i] = (uint8_t *)heap_caps_malloc(TLS_RESERVE_SIZE,
                                                 MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
  }
  Serial.printf("[AI] tls reserve: %s/%s, largest %u\n",
                s_reserve[0] ? "ok" : "fail", s_reserve[1] ? "ok" : "fail",
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

static void tls_reserve_release(void) {
  for (int i = 0; i < 2; i++) {
    if (s_reserve[i]) {
      free(s_reserve[i]);
      s_reserve[i] = NULL;
    }
  }
}

/* 응답 수신용 고정 버퍼 (내부 RAM .bss - 태스크 스택을 아끼기 위해) */
static uint8_t s_rx[4096];
static char s_head[200];  /* 응답 앞부분 원문 - 실패 진단용 */
static size_t s_head_len = 0;

/* ---------------- 우선순위 부스트 ----------------
 *
 * 이 태스크는 core 1 의 우선순위 2 인데, 같은 코어의 LVGL 태스크(우선순위 4)가
 * 전체 화면 갱신으로 CPU 를 거의 독점한다. 그 상태에서는 TLS 핸드셰이크의
 * 공개키 연산이 진행되지 못해 10초 타임아웃으로 실패한다.
 * (실측: 우선순위 2 -> 14.3초 실패 / 우선순위 5 -> 0.7초 성공)
 *
 * 요청 구간에만 우선순위를 올린다. 수신 대기 중에는 vTaskDelay 로 잠들기 때문에
 * LVGL 이 그동안 CPU 를 충분히 가져가 화면은 계속 움직인다.
 */
#define AI_BOOST_PRIORITY 5

static UBaseType_t s_prio_saved = 2;

static void ai_boost_begin(void) {
  s_prio_saved = uxTaskPriorityGet(NULL);
  vTaskPrioritySet(NULL, AI_BOOST_PRIORITY);
}

static void ai_boost_end(void) {
  vTaskPrioritySet(NULL, s_prio_saved);
}

/* ---------------- 진행 표시 ---------------- */

/*
 * 진행 상황 갱신 (정보 패널 안에만 보인다 - 화면을 가리지 않기 위해).
 * lvgl_lock 을 '타임아웃과 함께' 잡는다.
 * 화면이 flush 중이라 락을 못 잡으면 그냥 건너뛴다 - 표시 하나 때문에
 * 소켓 수신이 지연되면 안 되기 때문이다.
 */
static void banner(const char *fmt, ...) {
  char buf[64];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);

  if (lvgl_lock(20)) {
    ui_set_ai_text(buf);
    lvgl_unlock();
  }
}

/* ---------------- WiFi ---------------- */

/* 상태줄에 쓰려고 붙은 AP 이름을 들고 있는다 (WiFi.SSID() 는 String 이라 매번 할당한다) */
static char s_ssid[33] = { 0 };

bool app_ai_is_online(void) {
  return WiFi.status() == WL_CONNECTED;
}

const char *app_ai_ssid(void) {
  return app_ai_is_online() ? s_ssid : "";
}

int app_ai_rssi(void) {
  return WiFi.RSSI();
}

/*
 * 마지막으로 붙었던 AP 번호. RTC 메모리라 딥슬립을 거쳐도 남는다.
 * 그래서 전원을 껐다 켜도 쓰던 곳에 바로 붙고, 없는 AP 를 먼저 8초씩
 * 기다리는 일이 생기지 않는다. (전원을 완전히 뽑으면 0 으로 돌아간다)
 */
RTC_DATA_ATTR static int s_last_ap = 0;

/* 표에서 실제로 쓸 수 있는 줄 수 */
static int wifi_ap_count(void) {
  int n = wifi_ap_table_count;
  if (n > WIFI_AP_MAX) n = WIFI_AP_MAX;
  return n;
}

static bool wifi_ap_usable(int idx) {
  return wifi_ap_table[idx].ssid != NULL && wifi_ap_table[idx].ssid[0] != 0;
}

/* AP 한 곳에 try_ms 동안 붙어 본다 */
static bool wifi_try_ap(int idx, uint32_t try_ms) {
  if (!wifi_ap_usable(idx)) return false;

  const wifi_ap_t *ap = &wifi_ap_table[idx];
  Serial.printf("[WIFI] trying \"%s\" (%.1fs)\n", ap->ssid, try_ms / 1000.0f);
  banner("WiFi: %s", ap->ssid);

  /* 다른 AP 로 갈아타려면 이전 시도를 확실히 끊어야 한다 */
  WiFi.disconnect(false, false);
  vTaskDelay(pdMS_TO_TICKS(100));
  WiFi.begin(ap->ssid, ap->pass);

  const uint32_t deadline = millis() + try_ms;
  while ((int32_t)(millis() - deadline) < 0) {
    if (WiFi.status() == WL_CONNECTED) {
      WiFi.setSleep(false);  /* 접속 과정에서 모뎀 슬립이 되살아나는 경우가 있다 */
      s_last_ap = idx;
      snprintf(s_ssid, sizeof(s_ssid), "%s", ap->ssid);
      Serial.printf("[WIFI] connected \"%s\" %s (%d dBm)\n", ap->ssid,
                    WiFi.localIP().toString().c_str(), WiFi.RSSI());
      return true;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  Serial.printf("[WIFI] \"%s\" failed (status %d)\n", ap->ssid, (int)WiFi.status());
  return false;
}

/*
 * 표에 적힌 AP 를 마지막 성공 지점부터 한 바퀴 돈다.
 * wait_ms 는 전체 예산이고, AP 하나당 WIFI_AP_TRY_MS 를 넘기지 않는다.
 */
static bool ensure_wifi(uint32_t wait_ms) {
  if (WiFi.status() == WL_CONNECTED) return true;

  const int n = wifi_ap_count();
  if (n <= 0) return false;
  if (s_last_ap < 0 || s_last_ap >= n) s_last_ap = 0;

  const uint32_t deadline = millis() + wait_ms;
  for (int i = 0; i < n; i++) {
    const int32_t remain = (int32_t)(deadline - millis());
    if (remain <= 0) break;

    uint32_t try_ms = (uint32_t)remain;
    if (try_ms > WIFI_AP_TRY_MS) try_ms = WIFI_AP_TRY_MS;

    if (wifi_try_ap((s_last_ap + i) % n, try_ms)) return true;
  }
  s_ssid[0] = 0;
  return false;
}

/* ---------------- 요청 조립 ---------------- */

/* JSON 문자열 이스케이프. UTF-8(0x80 이상)은 그대로 통과시킨다(JSON 에서 합법) */
static void json_escape_append(uint8_t *dst, size_t *pos, size_t cap, const char *src) {
  for (const uint8_t *p = (const uint8_t *)src; *p; p++) {
    if (*pos + 8 >= cap) return;
    switch (*p) {
      case '"':  dst[(*pos)++] = '\\'; dst[(*pos)++] = '"';  break;
      case '\\': dst[(*pos)++] = '\\'; dst[(*pos)++] = '\\'; break;
      case '\n': dst[(*pos)++] = '\\'; dst[(*pos)++] = 'n';  break;
      case '\r': dst[(*pos)++] = '\\'; dst[(*pos)++] = 'r';  break;
      case '\t': dst[(*pos)++] = '\\'; dst[(*pos)++] = 't';  break;
      default:
        if (*p < 0x20) {
          *pos += snprintf((char *)dst + *pos, cap - *pos, "\\u%04x", *p);
        } else {
          dst[(*pos)++] = *p;
        }
        break;
    }
  }
}

#define REQ_PREFIX_A "{\"model\":\"" GEMINI_MODEL "\",\"input\":[{\"type\":\"text\",\"text\":\""
#define REQ_PREFIX_B "\"},{\"type\":\"image\",\"mime_type\":\"image/jpeg\",\"data\":\""
#define REQ_SUFFIX   "\"}],\"response_format\":{\"type\":\"image\",\"mime_type\":\"image/jpeg\"" \
                     ",\"aspect_ratio\":\"" GEMINI_ASPECT_RATIO "\"" \
                     ",\"image_size\":\"" GEMINI_IMAGE_SIZE "\"}}"

/* 요청 본문을 PSRAM 에 조립한다. 성공 시 호출자가 free 해야 한다. */
static uint8_t *build_request(const uint8_t *jpg, size_t jpg_len, const char *prompt,
                              size_t *out_len) {
  const size_t b64_len = 4 * ((jpg_len + 2) / 3);
  const size_t esc_max = 6 * strlen(prompt) + 8;
  const size_t cap = sizeof(REQ_PREFIX_A) + esc_max + sizeof(REQ_PREFIX_B) +
                     b64_len + 1 /* mbedtls 가 NUL 을 쓴다 */ + sizeof(REQ_SUFFIX) + 8;

  uint8_t *req = (uint8_t *)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (req == NULL) return NULL;

  size_t pos = 0;
  memcpy(req + pos, REQ_PREFIX_A, strlen(REQ_PREFIX_A));
  pos += strlen(REQ_PREFIX_A);

  json_escape_append(req, &pos, cap, prompt);

  memcpy(req + pos, REQ_PREFIX_B, strlen(REQ_PREFIX_B));
  pos += strlen(REQ_PREFIX_B);

  size_t olen = 0;
  if (mbedtls_base64_encode(req + pos, cap - pos, &olen, jpg, jpg_len) != 0) {
    free(req);
    return NULL;
  }
  pos += olen;  /* mbedtls 가 쓴 NUL 은 아래 memcpy 로 덮인다 */

  memcpy(req + pos, REQ_SUFFIX, strlen(REQ_SUFFIX));
  pos += strlen(REQ_SUFFIX);

  *out_len = pos;
  return req;
}

/* ---------------- 응답 스캐너 ----------------
 *
 * 550KB 짜리 base64 문자열을 통째로 메모리에 올린 뒤 파싱하면 낭비가 크다.
 * 수신하는 대로 흘려보내며 "data" 키의 값만 뽑아 즉시 base64 디코딩한다.
 *
 * 다른 "data" 키에 잘못 걸리는 것은 두 가지로 걸러낸다.
 *   1) 디코딩 2바이트째에 JPEG 시작표식(FF D8)이 아니면 즉시 폐기
 *   2) 값이 끝났는데 3KB 미만이면 폐기
 */
typedef enum {
  SCAN_SEEK_KEY = 0,
  SCAN_EXPECT_COLON,
  SCAN_EXPECT_QUOTE,
  SCAN_IN_B64,
  SCAN_DONE,
} scan_state_t;

static const char SCAN_KEY[] = "\"data\"";

static scan_state_t s_scan;
static uint8_t s_key_pos;
static uint8_t *s_img;
static size_t s_img_pos;
static uint32_t s_b64_acc;
static uint8_t s_b64_cnt;
static bool s_overflow;

static int b64_val(uint8_t c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+' || c == '-') return 62;  /* '-'/'_' 는 URL-safe 변형 대비 */
  if (c == '/' || c == '_') return 63;
  return -1;
}

static void scan_reset_image(void) {
  s_img_pos = 0;
  s_b64_acc = 0;
  s_b64_cnt = 0;
  s_scan = SCAN_SEEK_KEY;
  s_key_pos = 0;
}

static void scan_init(uint8_t *img_buf) {
  s_img = img_buf;
  s_overflow = false;
  s_head_len = 0;
  scan_reset_image();
}

static void scan_flush_group(void) {
  /* 4 심볼 -> 3 바이트 */
  if (s_b64_cnt < 2) return;
  const uint8_t n = s_b64_cnt - 1;  /* 2->1, 3->2, 4->3 바이트 */
  const uint32_t v = s_b64_acc << (6 * (4 - s_b64_cnt));
  for (uint8_t i = 0; i < n; i++) {
    if (s_img_pos >= AI_IMG_MAX_BYTES) {
      s_overflow = true;
      return;
    }
    s_img[s_img_pos++] = (uint8_t)(v >> (16 - 8 * i));
  }
  s_b64_acc = 0;
  s_b64_cnt = 0;
}

static void scan_feed(const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n && s_scan != SCAN_DONE && !s_overflow; i++) {
    const uint8_t c = p[i];
    switch (s_scan) {
      case SCAN_SEEK_KEY:
        s_key_pos = (c == SCAN_KEY[s_key_pos]) ? (s_key_pos + 1)
                                               : (c == SCAN_KEY[0] ? 1 : 0);
        if (s_key_pos == sizeof(SCAN_KEY) - 1) {
          s_key_pos = 0;
          s_scan = SCAN_EXPECT_COLON;
        }
        break;

      case SCAN_EXPECT_COLON:
        if (c == ':') s_scan = SCAN_EXPECT_QUOTE;
        else if (c != ' ' && c != '\t' && c != '\n' && c != '\r') s_scan = SCAN_SEEK_KEY;
        break;

      case SCAN_EXPECT_QUOTE:
        if (c == '"') {
          s_img_pos = 0;
          s_b64_acc = 0;
          s_b64_cnt = 0;
          s_scan = SCAN_IN_B64;
        } else if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
          s_scan = SCAN_SEEK_KEY;
        }
        break;

      case SCAN_IN_B64:
        if (c == '"') {
          scan_flush_group();
          if (s_img_pos >= 3072) {
            s_scan = SCAN_DONE;
          } else {
            scan_reset_image();  /* 이미지가 아니었다 - 계속 찾는다 */
          }
        } else if (c == '=') {
          scan_flush_group();
        } else {
          const int v = b64_val(c);
          if (v < 0) break;  /* 개행/공백 등은 무시 */
          s_b64_acc = (s_b64_acc << 6) | (uint32_t)v;
          if (++s_b64_cnt == 4) {
            scan_flush_group();
            /* JPEG 시작표식 확인 - 아니면 즉시 폐기 */
            if (s_img_pos >= 2 && (s_img[0] != 0xFF || s_img[1] != 0xD8)) {
              scan_reset_image();
            }
          }
        }
        break;

      default:
        break;
    }
  }
}

/* ---------------- 수신 루프 ----------------
 *
 * HTTPClient::writeToStream() 을 쓰지 않는 이유:
 * 청크가 끊길 때 delay(0) 으로 도는데, vTaskDelay(0) 은 우선순위 0 인 IDLE 태스크에
 * CPU 를 넘기지 못한다. 태스크 워치독(5초, PANIC)이 그대로 터진다.
 * 그래서 tick 단위로 재우는 수신 루프를 직접 만든다.
 */
static int net_read_some(WiFiClient *c, uint8_t *dst, size_t max, uint32_t deadline) {
  for (;;) {
    const int n = c->read(dst, max);
    if (n > 0) return n;
    if (!c->connected() && c->available() <= 0) return 0;  /* EOF */
    if ((int32_t)(millis() - deadline) >= 0) return -1;    /* timeout */
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

static int read_exact(WiFiClient *c, uint8_t *dst, size_t want, uint32_t deadline) {
  size_t got = 0;
  while (got < want) {
    const int n = net_read_some(c, dst + got, want - got, deadline);
    if (n <= 0) return n;
    got += (size_t)n;
  }
  return (int)got;
}

/* 청크 헤더 한 줄 읽기 (짧아서 1바이트씩 읽어도 부담 없다) */
static bool read_line(WiFiClient *c, char *buf, size_t cap, uint32_t deadline) {
  size_t len = 0;
  for (;;) {
    uint8_t ch;
    const int n = net_read_some(c, &ch, 1, deadline);
    if (n <= 0) return false;
    if (ch == '\n') {
      buf[len] = 0;
      return true;
    }
    if (ch != '\r' && len + 1 < cap) buf[len++] = (char)ch;
  }
}

static void head_capture(const uint8_t *p, size_t n) {
  while (n-- && s_head_len + 1 < sizeof(s_head)) {
    const uint8_t c = *p++;
    s_head[s_head_len++] = (c >= 0x20 && c < 0x7F) ? (char)c : '.';
  }
  s_head[s_head_len] = 0;
}

/* 본문을 끝까지 읽으며 스캐너에 흘려보낸다 */
static bool read_body(WiFiClient *stream, bool chunked, int content_len,
                      bool scan, uint32_t deadline, size_t *total_out) {
  size_t total = 0;
  uint32_t last_report = 0;
  bool result = true;

#define BODY_RETURN(v) do { *total_out = total; return (v); } while (0)

  for (;;) {
    size_t want;
    if (chunked) {
      char line[32];
      if (!read_line(stream, line, sizeof(line), deadline)) BODY_RETURN(false);
      const long sz = strtol(line, NULL, 16);
      if (sz <= 0) BODY_RETURN(true);  /* 마지막 청크 */
      want = (size_t)sz;
    } else {
      if (content_len > 0 && total >= (size_t)content_len) BODY_RETURN(true);
      want = (content_len > 0) ? ((size_t)content_len - total) : sizeof(s_rx);
    }

    while (want > 0) {
      const size_t chunk = (want < sizeof(s_rx)) ? want : sizeof(s_rx);
      const int n = net_read_some(stream, s_rx, chunk, deadline);
      if (n < 0) BODY_RETURN(false);
      if (n == 0) BODY_RETURN(!chunked);  /* identity 는 EOF 가 정상 종료 */

      if (total < sizeof(s_head)) head_capture(s_rx, (size_t)n);
      if (scan) scan_feed(s_rx, (size_t)n);

      total += (size_t)n;
      want -= (size_t)n;

      const uint32_t now = millis();
      if (now - last_report > 1000) {
        last_report = now;
        banner("Receiving %uKB", (unsigned)(total / 1024));
      }
      if (s_scan == SCAN_DONE || s_overflow) BODY_RETURN(true);
      vTaskDelay(1);  /* IDLE 태스크에 CPU 를 넘긴다 */
    }

    if (chunked) {
      char crlf[4];
      if (!read_line(stream, crlf, sizeof(crlf), deadline)) BODY_RETURN(false);
    }
  }
  LV_UNUSED(result);
#undef BODY_RETURN
}

/* ---------------- 변환 본체 ---------------- */

#if AI_SELFTEST
static void http_selftest(void);  /* 아래 자가진단 절에 정의 */
static void tls_selftest(const char *host);
#endif

static void set_err(ai_job_t *job, ai_err_t err, const char *detail) {
  job->err = err;
  snprintf(job->detail, sizeof(job->detail), "%s", detail ? detail : app_ai_err_text(err));
}

static void process_job(ai_job_t *job) {
  const uint32_t t0 = millis();
  job->out = NULL;
  job->out_len = 0;
  job->err = AI_OK;
  job->http_status = 0;
  job->detail[0] = 0;

  banner("AI connecting...");
  if (!ensure_wifi(AI_WIFI_WAIT_MS)) {
    set_err(job, AI_ERR_NO_WIFI, NULL);
    return;
  }

  /* 예약해 둔 자리를 mbedtls 에 내주고 나서 여유를 판단한다 (순서가 중요하다).
   * 이 아래로는 어느 경로로 빠져나가든 반드시 tls_reserve_take() 로 되돌려야 한다.
   * 한 번이라도 놓치면 다음 촬영부터 단편화된 힙에서 핸드셰이크가 실패한다. */
  tls_reserve_release();

  const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  Serial.printf("[AI] internal free %u, largest block %u\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)largest);
  /* mbedtls 는 16KB 짜리 in/out 버퍼를 각각 잡는다. 하나의 큰 덩이가 필요한 게 아니다. */
  if (largest < 20 * 1024 || heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 60 * 1024) {
    set_err(job, AI_ERR_NO_MEM, "Low internal RAM");
    tls_reserve_take();
    return;
  }

  size_t req_len = 0;
  uint8_t *req = build_request(job->src, job->src_len, job->prompt, &req_len);
  if (req == NULL) {
    set_err(job, AI_ERR_NO_MEM, "Request alloc failed");
    tls_reserve_take();
    return;
  }

  uint8_t *img = (uint8_t *)heap_caps_malloc(AI_IMG_MAX_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (img == NULL) {
    free(req);
    set_err(job, AI_ERR_NO_MEM, "Image buffer alloc failed");
    tls_reserve_take();
    return;
  }
  scan_init(img);

  /* DNS 부터 확인한다 - 연결 실패 원인을 좁히기 위해 */
  {
    IPAddress ip;
    const char *host = "generativelanguage.googleapis.com";
    if (WiFi.hostByName(host, ip)) {
      Serial.printf("[AI] dns %s -> %s (rssi %d, sleep %d)\n", host, ip.toString().c_str(),
                    WiFi.RSSI(), (int)WiFi.getSleep());
    } else {
      Serial.printf("[AI] dns lookup failed for %s\n", host);
      free(req);
      free(img);
      set_err(job, AI_ERR_CONNECT, "DNS failed");
      tls_reserve_take();
      return;
    }
  }

  int status = 0;
  /*
   * TLS 핸드셰이크는 왕복이 여러 번이라 신호가 약하면 곧잘 깨진다.
   * 실패하면 몇 번 더 시도한다.
   */
  ai_boost_begin();
  for (int attempt = 1; attempt <= 3 && status <= 0; attempt++) {
    if (attempt > 1) {
      banner("Retry %d/3...", attempt);
      Serial.printf("[AI] retry %d/3\n", attempt);
      vTaskDelay(pdMS_TO_TICKS(1500));
      scan_init(img);  /* 스캐너 상태 초기화 */
    }

    /* client 를 스코프 안에 두어, 나갈 때 mbedtls 버퍼가 곧바로 반납되게 한다 */
    WiFiClientSecure client;
#if AI_TLS_INSECURE
    client.setInsecure();
#else
    client.setCACert(GEMINI_ROOT_CA);
#endif
    client.setHandshakeTimeout(AI_HANDSHAKE_TIMEOUT_S);  /* 초 단위 */

    HTTPClient http;
    http.setReuse(false);
    http.setConnectTimeout(AI_CONNECT_TIMEOUT_MS);
    http.setTimeout(AI_HTTP_TIMEOUT_MS);  /* 기본 5초로는 생성 대기 중 반드시 실패한다 */

    static const char *collect[] = { "Transfer-Encoding", "Content-Length" };
    http.collectHeaders(collect, 2);

    if (!http.begin(client, GEMINI_ENDPOINT)) {
      set_err(job, AI_ERR_CONNECT, "begin() failed");
      continue;
    }
    http.addHeader("Content-Type", "application/json");
    http.addHeader("x-goog-api-key", GEMINI_API_KEY);

    banner("Uploading %uKB", (unsigned)(req_len / 1024));
    Serial.printf("[AI] POST %u bytes\n", (unsigned)req_len);

    /* POST() 는 업로드 + 생성 대기(10~20초)까지 포함해 헤더가 올 때까지 돌아오지 않는다 */
    const uint32_t t_post = millis();
    status = http.POST(req, req_len);
    Serial.printf("[AI] POST returned %d after %lums\n", status,
                  (unsigned long)(millis() - t_post));
    job->http_status = status;

    if (status <= 0) {
      char tls_err[128] = { 0 };
      client.lastError(tls_err, sizeof(tls_err));
      Serial.printf("[AI] POST failed: %d (%s) tls=%s\n", status,
                    HTTPClient::errorToString(status).c_str(),
                    tls_err[0] ? tls_err : "-");
      http.end();
      Serial.printf("[AI] after fail: internal free %u, largest %u\n",
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
      set_err(job, (status == HTTPC_ERROR_READ_TIMEOUT) ? AI_ERR_TIMEOUT : AI_ERR_CONNECT,
              (status == HTTPC_ERROR_READ_TIMEOUT) ? "Timeout" : "Connect failed");
      continue;
    }

    banner("Receiving...");
    const bool chunked =
        http.header("Transfer-Encoding").equalsIgnoreCase("chunked") || http.getSize() < 0;
    const int content_len = http.getSize();
    const uint32_t deadline = millis() + AI_HTTP_TIMEOUT_MS;

    size_t total = 0;
    const bool ok = read_body(http.getStreamPtr(), chunked, content_len,
                              (status == 200), deadline, &total);
    http.end();

    Serial.printf("[AI] HTTP %d, body %u bytes, head: %s\n",
                  status, (unsigned)total, s_head);

    if (status != 200) {
      char msg[64];
      snprintf(msg, sizeof(msg), "HTTP %d", status);
      set_err(job, AI_ERR_HTTP, msg);
      break;  /* 서버가 거절한 것이므로 재시도해도 같다 */
    }
    if (s_overflow) {
      set_err(job, AI_ERR_TOO_LARGE, "Image too large");
      break;
    }
    if (!ok && s_scan != SCAN_DONE) {
      set_err(job, AI_ERR_TIMEOUT, "Response cut off");
      break;
    }
    if (s_scan != SCAN_DONE || s_img_pos < 3072) {
      set_err(job, AI_ERR_NO_IMAGE, "No image in response");
      break;
    }
    job->err = AI_OK;
  }

  ai_boost_end();
  free(req);
  req = NULL;

  tls_reserve_take();

  if (job->err != AI_OK || s_scan != SCAN_DONE) {
    free(img);
    if (job->err == AI_OK) set_err(job, AI_ERR_CONNECT, "Connect failed");
    return;
  }

  /* 1.5MB 짜리 버퍼를 실제 크기로 줄여 PSRAM 을 돌려준다 */
  uint8_t *shrunk = (uint8_t *)heap_caps_realloc(img, s_img_pos,
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  job->out = shrunk ? shrunk : img;
  job->out_len = s_img_pos;
  job->err = AI_OK;
  job->elapsed_ms = millis() - t0;

  Serial.printf("[AI] done: %u bytes in %.1fs\n",
                (unsigned)job->out_len, job->elapsed_ms / 1000.0f);
}

/* ---------------- 태스크 / 공개 API ---------------- */

bool app_ai_tls_probe(const char *tag) {
  tls_reserve_release();

  ai_boost_begin();

  WiFiClientSecure c;
  c.setInsecure();
  c.setHandshakeTimeout(10);

  const uint32_t t0 = millis();
  const int ok = c.connect("generativelanguage.googleapis.com", 443);
  const uint32_t dt = millis() - t0;

  char err[128] = { 0 };
  c.lastError(err, sizeof(err));
  Serial.printf("[PROBE] %-22s %s (%lums) heap=%u/%u rssi=%d %s\n", tag, ok ? "OK" : "FAIL",
                (unsigned long)dt, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                WiFi.RSSI(), (!ok && err[0]) ? err : "");
  c.stop();
  ai_boost_end();
  tls_reserve_take();
  return ok != 0;
}

#if AI_SELFTEST
/*
 * TLS 연결만 시험한다 (요청은 보내지 않는다).
 * 여러 호스트를 시험하면 "이 기기의 TLS 가 안 되는지" 와
 * "특정 호스트만 막히는지" 를 구분할 수 있다.
 */
static void tls_selftest(const char *host) {
  WiFiClientSecure c;
  c.setInsecure();
  c.setHandshakeTimeout(15);

  const uint32_t t0 = millis();
  const int ok = c.connect(host, 443);
  const uint32_t dt = millis() - t0;

  char err[128] = { 0 };
  c.lastError(err, sizeof(err));
  Serial.printf("[AI] tls %-40s %s (%lums) heap=%u/%u %s\n", host, ok ? "OK" : "FAIL",
                (unsigned long)dt,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                err[0] ? err : "-");
  c.stop();
}

/*
 * 실제 POST 를 아주 작은 본문으로 한 번 보낸다.
 * 서버는 400 을 돌려줄 것이고(입력이 없으므로), 그걸 받으면
 * 요청/응답 경로 자체는 정상이라는 뜻이다 -> 남는 원인은 본문 크기/메모리.
 */
static void http_selftest(void) {
  WiFiClientSecure c;
  c.setInsecure();
  c.setHandshakeTimeout(15);

  HTTPClient http;
  http.setReuse(false);
  http.setConnectTimeout(15000);
  http.setTimeout(20000);

  if (!http.begin(c, GEMINI_ENDPOINT)) {
    Serial.println("[AI] http selftest: begin() failed");
    return;
  }
  http.addHeader("Content-Type", "application/json");
  http.addHeader("x-goog-api-key", GEMINI_API_KEY);

  static const char body[] = "{\"model\":\"" GEMINI_MODEL "\"}";
  const int st = http.POST((uint8_t *)body, strlen(body));

  char err[128] = { 0 };
  c.lastError(err, sizeof(err));
  Serial.printf("[AI] http selftest: POST %u bytes -> %d (%s) tls=%s\n",
                (unsigned)strlen(body), st, HTTPClient::errorToString(st).c_str(),
                err[0] ? err : "-");
  if (st > 0) {
    const String resp = http.getString();
    Serial.printf("[AI] http selftest body: %.160s\n", resp.c_str());
  }
  http.end();
}

/*
 * 업로드 크기별 시험.
 * 일부러 서버가 400 으로 즉시 거절할 본문을 쓰되 크기만 키운다.
 * (생성 대기 없이 업로드 성공 여부만 가려내기 위해)
 */
static void size_selftest(size_t pad_len) {
  const size_t cap = pad_len + 128;
  char *body = (char *)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (body == NULL) return;

  int n = snprintf(body, cap, "{\"model\":\"" GEMINI_MODEL "\",\"zz\":\"");
  memset(body + n, 'A', pad_len);
  n += pad_len;
  n += snprintf(body + n, cap - n, "\"}");

  WiFiClientSecure c;
  c.setInsecure();
  c.setHandshakeTimeout(15);

  HTTPClient http;
  http.setReuse(false);
  http.setConnectTimeout(15000);
  http.setTimeout(20000);
  if (!http.begin(c, GEMINI_ENDPOINT)) {
    free(body);
    return;
  }
  http.addHeader("Content-Type", "application/json");
  http.addHeader("x-goog-api-key", GEMINI_API_KEY);

  const uint32_t t0 = millis();
  const int st = http.POST((uint8_t *)body, (size_t)n);
  const uint32_t dt = millis() - t0;

  char err[128] = { 0 };
  c.lastError(err, sizeof(err));
  Serial.printf("[AI] size test %6u bytes -> %4d (%lums) %s\n", (unsigned)n, st,
                (unsigned long)dt, (st <= 0 && err[0]) ? err : "");
  http.end();
  free(body);
}

/*
 * 실제 생성 요청을 작은 본문으로 보낸다 (입력 이미지 없이 텍스트만).
 * 서버가 10~20초 생각한 뒤 큰 응답을 돌려주는 구간을 그대로 재현하므로,
 * 여기서 실패하면 "긴 대기 + 큰 응답" 이 원인이고, 성공하면 요청 본문 쪽이 원인이다.
 * 덤으로 스트리밍 스캐너와 base64 디코더도 실제 응답으로 검증된다.
 */
__attribute__((unused)) static void generate_selftest(void) {
  uint8_t *img = (uint8_t *)heap_caps_malloc(AI_IMG_MAX_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (img == NULL) {
    Serial.println("[AI] gen selftest: no psram");
    return;
  }
  scan_init(img);

  static const char body[] =
      "{\"model\":\"" GEMINI_MODEL "\",\"input\":[{\"type\":\"text\",\"text\":"
      "\"a simple red circle on white background\"}],"
      "\"response_format\":{\"type\":\"image\",\"mime_type\":\"image/jpeg\""
      ",\"aspect_ratio\":\"" GEMINI_ASPECT_RATIO "\",\"image_size\":\"" GEMINI_IMAGE_SIZE "\"}}";

  WiFiClientSecure c;
  c.setInsecure();
  c.setHandshakeTimeout(AI_HANDSHAKE_TIMEOUT_S);

  HTTPClient http;
  http.setReuse(false);
  http.setConnectTimeout(AI_CONNECT_TIMEOUT_MS);
  http.setTimeout(AI_HTTP_TIMEOUT_MS);
  static const char *collect[] = { "Transfer-Encoding", "Content-Length" };
  http.collectHeaders(collect, 2);

  if (!http.begin(c, GEMINI_ENDPOINT)) {
    free(img);
    Serial.println("[AI] gen selftest: begin failed");
    return;
  }
  http.addHeader("Content-Type", "application/json");
  http.addHeader("x-goog-api-key", GEMINI_API_KEY);

  const uint32_t t0 = millis();
  const int st = http.POST((uint8_t *)body, strlen(body));
  const uint32_t t_hdr = millis() - t0;

  char err[128] = { 0 };
  c.lastError(err, sizeof(err));
  Serial.printf("[AI] gen selftest: POST %u -> %d after %lums %s\n",
                (unsigned)strlen(body), st, (unsigned long)t_hdr,
                (st <= 0 && err[0]) ? err : "");

  if (st == 200) {
    const bool chunked =
        http.header("Transfer-Encoding").equalsIgnoreCase("chunked") || http.getSize() < 0;
    size_t total = 0;
    const bool ok = read_body(http.getStreamPtr(), chunked, http.getSize(), true,
                              millis() + AI_HTTP_TIMEOUT_MS, &total);
    Serial.printf("[AI] gen selftest: body %u bytes (%s), image %u bytes, scan=%d, %lums\n",
                  (unsigned)total, ok ? "ok" : "cut", (unsigned)s_img_pos, (int)s_scan,
                  (unsigned long)(millis() - t0));
    if (s_img_pos > 4) {
      Serial.printf("[AI] gen selftest: soi %02x%02x eoi %02x%02x\n",
                    img[0], img[1], img[s_img_pos - 2], img[s_img_pos - 1]);
    }
  }
  http.end();
  free(img);
}

static void run_selftest(void) {
  if (!ensure_wifi(20000)) {
    Serial.println("[AI] selftest skipped - no wifi");
    return;
  }
  Serial.println("[AI] --- TLS selftest ---");
  tls_reserve_release();  /* 자가진단도 같은 자리를 쓴다 */
  tls_selftest("www.google.com");
  tls_selftest("generativelanguage.googleapis.com");
  http_selftest();
  size_selftest(2 * 1024);
  size_selftest(8 * 1024);
  size_selftest(16 * 1024);
#if AI_SELFTEST_GENERATE
  generate_selftest();
#endif
  tls_reserve_take();
  Serial.println("[AI] --- selftest done ---");


}
#endif

static void ai_task(void *arg) {
  LV_UNUSED(arg);

  /*
   * 부팅 직후 한 번은 표를 끝까지 돌아본다.
   * app_ai_init() 은 1순위만 걸어두고 나오므로, 그 AP 가 없는 자리에서는
   * 여기서 다음 줄로 넘어가야 촬영 전에 미리 붙어 있게 된다.
   */
  ensure_wifi(AI_WIFI_WAIT_MS);

#if AI_SELFTEST
  run_selftest();
#endif
#if AI_SELFTEST_CAPTURE
  /* 사람이 셔터를 누르지 않아도 전체 흐름을 한 번 돌려 본다 (개발용) */
  if (ensure_wifi(AI_WIFI_WAIT_MS) && app_style_count() > 1) {
    app_style_select(1);
    Serial.println("[AI] auto capture with style 1");
    app_core_post(APP_REQ_CAPTURE);
  }
#endif
  for (;;) {
    int slot = -1;
    if (xQueueReceive(s_q_pending, &slot, portMAX_DELAY) != pdTRUE) continue;
    if (slot < 0 || slot >= AI_JOB_MAX) continue;

    process_job(&s_jobs[slot]);

    /* 원본 버퍼는 여기서 해제 (SD 저장은 이미 끝나 있다) */
    if (s_jobs[slot].src) {
      free(s_jobs[slot].src);
      s_jobs[slot].src = NULL;
    }
    app_core_post_arg(APP_REQ_AI_RESULT, slot);
  }
}

void app_ai_init(void) {
  memset(s_jobs, 0, sizeof(s_jobs));
  memset((void *)s_used, 0, sizeof(s_used));
  s_q_pending = xQueueCreate(AI_JOB_MAX, sizeof(int));

  tls_reserve_take();  /* 힙이 깨끗할 때 미리 잡아둔다 */

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);  /* 모뎀 슬립은 왕복 지연을 크게 늘린다 */

  /*
   * 여기서는 begin() 을 부르지 않는다. 접속은 ai 태스크가 표를 돌며 전담한다.
   * (여기서 미리 걸어두면 태스크가 곧바로 같은 AP 에 다시 begin() 을 걸게 되고,
   *  드라이버가 "sta is connecting, cannot set config" 에러를 뱉는다)
   */
  const int n = wifi_ap_count();
  if (s_last_ap < 0 || s_last_ap >= n) s_last_ap = 0;

  int usable = 0;
  for (int i = 0; i < n; i++) {
    if (wifi_ap_usable(i)) usable++;
  }
  if (usable > 0) {
    Serial.printf("[WIFI] %d AP(s) configured\n", usable);
  } else {
    Serial.println("[WIFI] no AP configured - config.h 의 wifi_ap_table 을 채우세요");
  }
}

void app_ai_run(void) {
  /* TLS 핸드셰이크 + HTTPClient 의 String 처리로 스택을 꽤 쓴다.
   * core 1 / prio 2 : LVGL(prio 4)에 선점되고, core 0 의 프리뷰 루프를 방해하지 않는다. */
  xTaskCreatePinnedToCore(ai_task, "app_ai", 1024 * 16, NULL, 2, NULL, 1);
}

int app_ai_pending(void) {
  int n = 0;
  for (int i = 0; i < AI_JOB_MAX; i++) {
    if (s_used[i]) n++;
  }
  return n;
}

bool app_ai_submit(uint8_t *jpg, size_t len, const char *prompt,
                   uint8_t style_index, const char *base_name) {
  int slot = -1;
  for (int i = 0; i < AI_JOB_MAX; i++) {
    if (!s_used[i]) {
      slot = i;
      break;
    }
  }
  if (slot < 0) return false;

  ai_job_t *job = &s_jobs[slot];
  memset(job, 0, sizeof(*job));
  job->src = jpg;
  job->src_len = len;
  job->prompt = prompt;
  job->style_index = style_index;
  snprintf(job->base_name, sizeof(job->base_name), "%s", base_name);

  s_used[slot] = true;
  if (xQueueSend(s_q_pending, &slot, 0) != pdTRUE) {
    s_used[slot] = false;
    return false;
  }
  return true;
}

ai_job_t *app_ai_take_result(int slot) {
  if (slot < 0 || slot >= AI_JOB_MAX || !s_used[slot]) return NULL;
  return &s_jobs[slot];
}

void app_ai_release(int slot) {
  if (slot < 0 || slot >= AI_JOB_MAX) return;
  if (s_jobs[slot].out) {
    free(s_jobs[slot].out);
    s_jobs[slot].out = NULL;
  }
  if (s_jobs[slot].src) {
    free(s_jobs[slot].src);
    s_jobs[slot].src = NULL;
  }
  s_used[slot] = false;
}

const char *app_ai_err_text(ai_err_t err) {
  switch (err) {
    case AI_OK:           return "OK";
    case AI_ERR_NO_WIFI:  return "No WiFi";
    case AI_ERR_NO_MEM:   return "Out of memory";
    case AI_ERR_CONNECT:  return "Connect failed";
    case AI_ERR_HTTP:     return "Server error";
    case AI_ERR_NO_IMAGE: return "No image";
    case AI_ERR_TOO_LARGE:return "Image too large";
    case AI_ERR_TIMEOUT:  return "Timeout";
    default:              return "Unknown";
  }
}

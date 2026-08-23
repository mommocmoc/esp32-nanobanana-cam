#include "app_storage.h"
#include "bsp_spi.h"

#include <FS.h>
#include <SD.h>
#include <string.h>
#include <stdlib.h>
#include "jpeg_decoder.h"

/*
 * 디코딩된 RGB565의 바이트 순서.
 * LVGL이 LV_COLOR_16_SWAP=1 로 빌드돼 있으므로 상위 바이트가 먼저 와야 한다.
 * tjpgd 출력은 리틀엔디언이라 스왑이 필요하다.
 * 갤러리 사진 색이 이상하게(붉은/푸른 톤이 뒤바뀐) 보이면 0으로 바꿔 볼 것.
 */
#define PHOTO_SWAP_COLOR_BYTES 1

/* SD SPI 클럭. 카드에 따라 불안정하면 10000000 이하로 낮춘다. */
#define SD_SPI_FREQ_HZ 20000000

static bool s_ready = false;
static uint32_t s_size_mb = 0;
static char s_names[PHOTO_MAX_COUNT][PHOTO_NAME_LEN];
static int  s_count = 0;
static photo_bitmap_t s_bitmap = { NULL, 0, 0, 0 };

bool storage_is_ready(void) { return s_ready; }
uint32_t storage_size_mb(void) { return s_size_mb; }
int storage_count(void) { return s_count; }

const char *storage_name(int index) {
  if (index < 0 || index >= s_count) return "";
  return s_names[index];
}

static bool mount_sd(void) {
  bool ok = false;
  if (!bsp_spi_lock(-1)) return false;

  if (SD.begin(BSP_PIN_SD_CS, bsp_spi, SD_SPI_FREQ_HZ)) {
    if (SD.cardType() == CARD_NONE) {
      Serial.println("[SD] no card");
      SD.end();
    } else {
      s_size_mb = (uint32_t)(SD.cardSize() / (1024 * 1024));
      if (!SD.exists(PHOTO_DIR)) {
        SD.mkdir(PHOTO_DIR);
      }
      ok = true;
    }
  }
  bsp_spi_unlock();
  return ok;
}

bool storage_init(void) {
  s_ready = false;

  /*
   * 첫 시도가 실패해도 몇 번 더 해본다.
   * LCD 와 SPI 버스를 공유하다 보니 리셋 직후 카드가 준비되기 전에
   * 접근해서 한 번씩 실패하는 경우가 있다.
   */
  for (int attempt = 1; attempt <= 3; attempt++) {
    if (mount_sd()) {
      s_ready = true;
      break;
    }
    Serial.printf("[SD] mount failed (attempt %d/3)\n", attempt);
    if (bsp_spi_lock(-1)) {
      SD.end();
      bsp_spi_unlock();
    }
    delay(150);
  }

  if (!s_ready) return false;

  Serial.printf("[SD] mounted, %luMB\n", (unsigned long)s_size_mb);
  storage_scan();
  return true;
}

void storage_deinit(void) {
  if (!s_ready) return;
  if (bsp_spi_lock(-1)) {
    SD.end();
    bsp_spi_unlock();
  }
  s_ready = false;
  Serial.println("[SD] unmounted");
}

bool storage_ensure_ready(void) {
  if (s_ready) return true;
  if (!mount_sd()) return false;

  s_ready = true;
  Serial.printf("[SD] mounted (late), %luMB\n", (unsigned long)s_size_mb);
  storage_scan();
  return true;
}

static bool has_jpg_ext(const char *name) {
  const char *dot = strrchr(name, '.');
  if (!dot) return false;
  return (strcasecmp(dot, ".jpg") == 0) || (strcasecmp(dot, ".jpeg") == 0);
}

static int name_cmp(const void *a, const void *b) {
  return strcasecmp((const char *)a, (const char *)b);
}

int storage_scan(void) {
  s_count = 0;
  if (!s_ready) return 0;
  if (!bsp_spi_lock(-1)) return 0;

  File dir = SD.open(PHOTO_DIR);
  if (dir && dir.isDirectory()) {
    File f = dir.openNextFile();
    while (f && s_count < PHOTO_MAX_COUNT) {
      if (!f.isDirectory()) {
        /* f.name() 은 코어 3.x 에서 경로 없는 파일명을 돌려준다 */
        const char *n = f.name();
        const char *slash = strrchr(n, '/');
        if (slash) n = slash + 1;
        if (n[0] != '.' && has_jpg_ext(n)) {
          strlcpy(s_names[s_count], n, PHOTO_NAME_LEN);
          s_count++;
        }
      }
      f.close();
      f = dir.openNextFile();
    }
    if (f) f.close();
  }
  if (dir) dir.close();
  bsp_spi_unlock();

  /* FAT 디렉터리 순서는 정렬돼 있지 않으므로 파일명 기준으로 정렬 */
  qsort(s_names, s_count, PHOTO_NAME_LEN, name_cmp);
  Serial.printf("[SD] %d photo(s) in %s\n", s_count, PHOTO_DIR);
  return s_count;
}

/* 기존 파일명 중 가장 큰 번호 + 1 */
static int next_photo_number(void) {
  int max_num = 0;
  const size_t prefix_len = strlen(PHOTO_PREFIX);
  for (int i = 0; i < s_count; i++) {
    if (strncasecmp(s_names[i], PHOTO_PREFIX, prefix_len) != 0) continue;
    const int num = atoi(s_names[i] + prefix_len);
    if (num > max_num) max_num = num;
  }
  return max_num + 1;
}

bool storage_save_jpeg(const uint8_t *jpg, size_t len, char *out_name, size_t out_name_len) {
  if (!s_ready || jpg == NULL || len == 0) return false;

  char name[PHOTO_NAME_LEN];
  char path[PHOTO_NAME_LEN + sizeof(PHOTO_DIR) + 2];
  snprintf(name, sizeof(name), PHOTO_PREFIX "%04d.JPG", next_photo_number());
  snprintf(path, sizeof(path), "%s/%s", PHOTO_DIR, name);

  bool ok = false;
  if (bsp_spi_lock(-1)) {
    File f = SD.open(path, FILE_WRITE);
    if (f) {
      ok = (f.write(jpg, len) == len);
      f.close();
    }
    bsp_spi_unlock();
  }

  if (!ok) {
    Serial.printf("[SD] write failed: %s\n", path);
    return false;
  }
  Serial.printf("[SD] saved %s (%u bytes)\n", path, (unsigned)len);

  /* 전체 재스캔 없이 목록 끝에 추가 (파일명이 항상 증가하므로 정렬 유지) */
  if (s_count < PHOTO_MAX_COUNT) {
    strlcpy(s_names[s_count], name, PHOTO_NAME_LEN);
    s_count++;
  }
  if (out_name && out_name_len) strlcpy(out_name, name, out_name_len);
  return true;
}

bool storage_delete(int index) {
  if (!s_ready || index < 0 || index >= s_count) return false;

  char path[PHOTO_NAME_LEN + sizeof(PHOTO_DIR) + 2];
  snprintf(path, sizeof(path), "%s/%s", PHOTO_DIR, s_names[index]);

  bool ok = false;
  if (bsp_spi_lock(-1)) {
    ok = SD.remove(path);
    bsp_spi_unlock();
  }
  if (!ok) {
    Serial.printf("[SD] delete failed: %s\n", path);
    return false;
  }
  Serial.printf("[SD] deleted %s\n", path);

  /* 목록에서 제거 (뒤쪽을 한 칸씩 당긴다) */
  for (int i = index; i < s_count - 1; i++) {
    memcpy(s_names[i], s_names[i + 1], PHOTO_NAME_LEN);
  }
  s_count--;
  return true;
}

/* 정렬 순서를 지켜 목록에 삽입한다 (전체 재스캔 없이 즉시 반영) */
static void insert_name_sorted(const char *name) {
  if (s_count >= PHOTO_MAX_COUNT) return;
  int pos = s_count;
  for (int i = 0; i < s_count; i++) {
    if (strcasecmp(name, s_names[i]) < 0) {
      pos = i;
      break;
    }
  }
  for (int i = s_count; i > pos; i--) {
    memcpy(s_names[i], s_names[i - 1], PHOTO_NAME_LEN);
  }
  strlcpy(s_names[pos], name, PHOTO_NAME_LEN);
  s_count++;
}

bool storage_save_jpeg_named(const uint8_t *jpg, size_t len, const char *name) {
  if (!s_ready || jpg == NULL || len == 0 || name == NULL) return false;

  char path[PHOTO_NAME_LEN + sizeof(PHOTO_DIR) + 2];
  snprintf(path, sizeof(path), "%s/%s", PHOTO_DIR, name);

  bool ok = false;
  if (bsp_spi_lock(-1)) {
    File f = SD.open(path, FILE_WRITE);
    if (f) {
      ok = (f.write(jpg, len) == len);
      f.close();
    }
    bsp_spi_unlock();
  }

  if (!ok) {
    Serial.printf("[SD] write failed: %s\n", path);
    return false;
  }
  Serial.printf("[SD] saved %s (%u bytes)\n", path, (unsigned)len);
  insert_name_sorted(name);
  return true;
}

bool storage_variant_name(const char *base_name, int style_index, char *out, size_t out_len) {
  if (base_name == NULL || out == NULL) return false;

  char stem[PHOTO_NAME_LEN];
  strlcpy(stem, base_name, sizeof(stem));
  char *dot = strrchr(stem, '.');
  if (dot) *dot = '\0';

  return snprintf(out, out_len, "%s_S%d.JPG", stem, style_index) < (int)out_len;
}

int storage_index_of(const char *name) {
  if (name == NULL) return -1;
  for (int i = 0; i < s_count; i++) {
    if (strcasecmp(s_names[i], name) == 0) return i;
  }
  return -1;
}

static uint8_t *read_file_psram(const char *path, size_t *out_len) {
  uint8_t *buf = NULL;
  size_t len = 0;

  if (!bsp_spi_lock(-1)) return NULL;
  File f = SD.open(path, FILE_READ);
  if (f) {
    len = f.size();
    if (len > 0) {
      buf = (uint8_t *)heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (buf == NULL) buf = (uint8_t *)malloc(len);
      if (buf && f.read(buf, len) != (int)len) {
        free(buf);
        buf = NULL;
      }
    }
    f.close();
  }
  bsp_spi_unlock();

  if (buf == NULL) {
    Serial.printf("[SD] read failed: %s\n", path);
    return NULL;
  }
  *out_len = len;
  return buf;
}

bool storage_decode_jpeg_path(const char *path, uint16_t max_w, uint16_t max_h,
                              photo_bitmap_t *out) {
  if (!s_ready || path == NULL || out == NULL) return false;

  size_t jpg_len = 0;
  uint8_t *jpg = read_file_psram(path, &jpg_len);
  if (jpg == NULL) return false;

  esp_jpeg_image_cfg_t cfg = {};
  cfg.indata = jpg;
  cfg.indata_size = jpg_len;
  cfg.out_format = JPEG_IMAGE_FORMAT_RGB565;
  cfg.flags.swap_color_bytes = PHOTO_SWAP_COLOR_BYTES;

  /*
   * 원본이 UXGA(1600x1200) 이상일 수 있으므로 화면의 2배 이내로 줄어드는
   * 가장 큰 배율을 고른다. 남은 확대/축소는 LVGL zoom 이 처리한다.
   */
  const esp_jpeg_image_scale_t scales[] = {
    JPEG_IMAGE_SCALE_0, JPEG_IMAGE_SCALE_1_2, JPEG_IMAGE_SCALE_1_4, JPEG_IMAGE_SCALE_1_8
  };
  esp_jpeg_image_output_t info = {};
  bool picked = false;
  for (size_t i = 0; i < sizeof(scales) / sizeof(scales[0]); i++) {
    cfg.out_scale = scales[i];
    if (esp_jpeg_get_image_info(&cfg, &info) != ESP_OK) break;
    if ((info.width <= max_w * 2 && info.height <= max_h * 2) ||
        i == (sizeof(scales) / sizeof(scales[0])) - 1) {
      picked = true;
      break;
    }
  }
  if (!picked) {
    Serial.printf("[JPG] header parse failed: %s\n", path);
    free(jpg);
    return false;
  }

  uint8_t *rgb = (uint8_t *)heap_caps_malloc(info.output_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (rgb == NULL) {
    Serial.println("[JPG] out buffer alloc failed");
    free(jpg);
    return false;
  }

  cfg.outbuf = rgb;
  cfg.outbuf_size = info.output_len;
  esp_jpeg_image_output_t decoded = {};
  const esp_err_t err = esp_jpeg_decode(&cfg, &decoded);
  free(jpg);

  if (err != ESP_OK) {
    Serial.printf("[JPG] decode failed (0x%x): %s\n", err, path);
    free(rgb);
    return false;
  }

  out->data = rgb;   /* 소유권이 호출자에게 넘어간다 */
  out->width = decoded.width;
  out->height = decoded.height;
  out->size = decoded.output_len;
  return true;
}

bool storage_decode_photo(int index, uint16_t max_w, uint16_t max_h, photo_bitmap_t *out) {
  if (!s_ready || index < 0 || index >= s_count || out == NULL) return false;

  char path[PHOTO_NAME_LEN + sizeof(PHOTO_DIR) + 2];
  snprintf(path, sizeof(path), "%s/%s", PHOTO_DIR, s_names[index]);

  photo_bitmap_t bm;
  if (!storage_decode_jpeg_path(path, max_w, max_h, &bm)) return false;

  /* 이전 비트맵은 새 사진이 준비된 뒤에 해제 (표시 중 dangling 방지) */
  if (s_bitmap.data) free(s_bitmap.data);
  s_bitmap = bm;
  *out = s_bitmap;

  Serial.printf("[JPG] %s -> %ux%u\n", s_names[index], bm.width, bm.height);
  return true;
}

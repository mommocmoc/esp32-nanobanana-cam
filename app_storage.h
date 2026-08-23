/*
 * app_storage.h - SD 카드 마운트 / 사진 목록 / 저장 / JPEG 디코딩
 *
 * 모든 SD 접근은 내부에서 bsp_spi_lock() 으로 감싼다. (LCD와 버스 공유)
 * 이 모듈은 LVGL API를 직접 호출하지 않는다. (락 순서 규칙 유지)
 */
#pragma once

#include <Arduino.h>

#define PHOTO_DIR       "/DCIM"
#define PHOTO_PREFIX    "IMG_"
#define PHOTO_MAX_COUNT 500
#define PHOTO_NAME_LEN  24

/* 디코딩 결과. data 는 storage 모듈이 소유하며 다음 디코딩 때 해제된다. */
typedef struct {
  uint8_t *data;   /* RGB565 픽셀 (PSRAM) */
  uint16_t width;
  uint16_t height;
  size_t   size;
} photo_bitmap_t;

bool storage_init(void);
bool storage_is_ready(void);

/* 딥슬립 직전 SD 를 내린다 (카드 전원은 그대로지만 파일시스템은 정리된다) */
void storage_deinit(void);

/*
 * 마운트가 안 된 상태면 한 번 더 시도한다.
 * 부팅 직후 일시적으로 실패했거나, 카드를 나중에 꽂은 경우를 위해
 * 촬영/갤러리 진입 시점에 호출한다.
 */
bool storage_ensure_ready(void);
uint32_t storage_size_mb(void);

/* PHOTO_DIR 안의 .jpg 파일을 이름순으로 다시 읽어들인다. 반환값 = 사진 개수 */
int  storage_scan(void);
int  storage_count(void);
const char *storage_name(int index);

/* JPEG 버퍼를 PHOTO_DIR/IMG_xxxx.JPG 로 저장. 성공 시 out_name 에 파일명 기록 */
bool storage_save_jpeg(const uint8_t *jpg, size_t len, char *out_name, size_t out_name_len);

/* 파일명을 직접 지정해 저장한다 (AI 변환본용). 목록에는 정렬 위치를 지켜 삽입한다 */
bool storage_save_jpeg_named(const uint8_t *jpg, size_t len, const char *name);

/*
 * "IMG_0007.JPG" + style 1  ->  "IMG_0007_S1.JPG"
 * '.'(0x2E) < '_'(0x5F) 이므로 정렬하면 원본 바로 뒤에 변환본이 온다.
 * atoi("0007_S1.JPG") == 7 이라 다음 사진 번호 계산도 영향받지 않는다.
 */
bool storage_variant_name(const char *base_name, int style_index, char *out, size_t out_len);

/* 파일명으로 목록 인덱스를 찾는다. 없으면 -1 */
int storage_index_of(const char *name);

/*
 * 임의 경로의 JPEG 를 RGB565 로 디코딩한다 (아이콘 로딩용).
 * storage_decode_photo 와 달리 결과 버퍼 소유권이 호출자에게 넘어간다(free 필요).
 */
bool storage_decode_jpeg_path(const char *path, uint16_t max_w, uint16_t max_h,
                              photo_bitmap_t *out);

/* index 번째 사진을 SD 에서 지우고 목록에서도 제거한다 */
bool storage_delete(int index);

/*
 * index 번째 사진을 읽어 RGB565로 디코딩한다.
 * max_w/max_h 의 2배를 넘지 않는 범위에서 가장 큰 배율을 자동 선택한다.
 */
bool storage_decode_photo(int index, uint16_t max_w, uint16_t max_h, photo_bitmap_t *out);

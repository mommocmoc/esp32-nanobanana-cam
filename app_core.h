/*
 * app_core.h - 앱 상태 머신 (프리뷰 루프 / 촬영 / 갤러리 탐색)
 *
 * 카메라와 SD 접근은 전부 이 태스크 한 곳에서만 일어난다.
 * UI 이벤트는 app_core_post() 로 요청만 넘긴다.
 */
#pragma once

#include <Arduino.h>

typedef enum {
  APP_REQ_CAPTURE = 0,   /* 촬영 후 SD 저장 */
  APP_REQ_OPEN_GALLERY,  /* 갤러리 진입 (재스캔 + 최신 사진 표시) */
  APP_REQ_CLOSE_GALLERY, /* 프리뷰 복귀 */
  APP_REQ_PHOTO_PREV,    /* 이전 사진 */
  APP_REQ_PHOTO_NEXT,    /* 다음 사진 */
  APP_REQ_PHOTO_DELETE,  /* 현재 사진 삭제 (UI 에서 확인을 받은 뒤에만 보낸다) */
  APP_REQ_STYLE_CHANGED, /* 스타일 버튼을 눌렀다 (상태 갱신용) */
  APP_REQ_STATUS_REFRESH,/* 정보 패널을 열기 직전 - 내용을 새로 채운다 */
  APP_REQ_AI_RESULT,     /* AI 변환 완료 (arg = 슬롯 번호) - app_ai 태스크가 보낸다 */
} app_req_t;

void app_core_init(void);
void app_core_run(void);
void app_core_post(app_req_t req);

/* 인자를 함께 보낸다 (다른 태스크에서 호출해도 안전) */
void app_core_post_arg(app_req_t req, int32_t arg);

/*
 * app_style.h - AI 변환 스타일 정의
 *
 * 스타일 표의 실제 내용은 config.h 에 있다. 워크숍에서 손대는 곳은 config.h 뿐이다.
 * 이 파일은 표의 "형식"만 정의하므로 config.h 를 include 하지 않는다(순환 방지).
 */
#pragma once

#include <Arduino.h>
#include <lvgl.h>

/*
 * 스타일 버튼 개수 상한.
 * 320x240 가로 화면의 왼쪽 세로 스트립에 48px 버튼을 넣는 구조라
 * 4 * 48 + 3 * 8(간격) = 216px 로 240 안에 여유 있게 들어간다.
 * 5개로 늘리려면 버튼을 40px 로 줄여야 하는데, CST816 터치 오차와 손가락 폭을
 * 감안하면 오터치가 늘어나므로 4를 권장한다.
 */
#define AI_STYLE_MAX 4

typedef struct {
  const char *label;           /* 상태줄/로그용 짧은 ASCII 이름 (예: "Crayon") */
  const char *prompt;          /* Gemini 프롬프트. "" 이면 AI 를 쓰지 않고 원본만 저장 */
  const lv_img_dsc_t *icon_c;  /* (a) 컴파일 타임 LVGL 이미지. 없으면 NULL */
  const char *icon_sd;         /* (b) SD 카드 아이콘 경로 "/ICONS/xxx.jpg". 없으면 "" */
  const char *icon_text;       /* (c) 위 둘이 없을 때 버튼에 찍히는 글자 (2~3자) */
  uint32_t color;              /* 버튼 배경색 0xRRGGBB */
} ai_style_t;

void app_style_init(void);              /* 표 검증 + 로그. setup() 에서 1회 */
int  app_style_count(void);             /* min(표 길이, AI_STYLE_MAX) */
const ai_style_t *app_style_get(int index);
int  app_style_selected(void);
void app_style_select(int index);       /* LVGL 콜백에서 호출 가능 (int 대입뿐) */
bool app_style_uses_ai(int index);      /* prompt 가 비어 있지 않은가 */

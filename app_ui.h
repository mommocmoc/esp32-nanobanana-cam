/*
 * app_ui.h - LVGL 화면(프리뷰 / 갤러리) 구성
 *
 * 이벤트 콜백은 SD/카메라 작업을 직접 하지 않는다. app_core 에 요청만 보내고
 * 바로 리턴해서 화면이 멈추지 않도록 한다.
 *
 * 폰트가 ASCII(Montserrat 14)뿐이라 UI 문자열은 영문/기호만 사용한다.
 */
#pragma once

#include <Arduino.h>
#include <lvgl.h>

void ui_init(void);

/* --- 프리뷰 화면 --- */
void ui_show_preview_screen(void);
void ui_set_preview_image(const lv_img_dsc_t *dsc);
void ui_set_status(const char *text);

/* 프레임버퍼를 반납하기 전에 호출해 LVGL 의 참조를 끊는다 */
void ui_preview_clear_image(void);

/* --- 스타일 스트립 (왼쪽 세로) --- */
void ui_style_set_selected(int index);
void ui_style_set_icon(int index, const lv_img_dsc_t *dsc);  /* SD 아이콘이 늦게 준비됐을 때 */

/* --- AI 진행 배너 / 토스트 (비모달) ---
 * 배너는 터치를 가로막지 않는다. 변환 중에도 촬영·스타일 변경·갤러리가 모두 동작해야 하므로
 * 모달 팝업을 쓰지 않는다. 두 함수 모두 호출자가 lvgl_lock 을 잡고 있어야 한다. */
void ui_banner_show(void);
void ui_banner_update(const char *text);
void ui_banner_hide(void);
void ui_toast(const char *text, uint32_t ms);

/* --- 갤러리 화면 --- */
void ui_show_gallery_screen(void);
void ui_gallery_set_info(const char *text);
void ui_gallery_clear_image(void);
void ui_gallery_set_photo(const lv_img_dsc_t *dsc, const char *name, int index, int total);

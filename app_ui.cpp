#include "app_ui.h"
#include "app_core.h"
#include "app_style.h"
#include "bsp_display.h"

/* ---------------- 팔레트 ----------------
 *
 * 순수 검정/원색 대신 딥 네이비 + 파스텔 조합을 쓴다.
 * 대비를 조금 낮추고 모서리를 크게 굴려 딱딱한 느낌을 덜어낸다.
 */
#define UI_BG        0x1B1D2A  /* 딥 네이비 (검정보다 부드럽다) */
#define UI_INK       0x2A2E42  /* 오버레이 배경 */
#define UI_TEXT      0xF2F3F7
#define UI_CORAL     0xFF8FA3  /* 셔터 */
#define UI_SKY       0xA8C7FA  /* 보조 버튼 */
#define UI_MINT      0x9EE6C7  /* 진행 표시 */
#define UI_BUTTER    0xF6C177  /* 강조 */

static lv_obj_t *scr_preview = NULL;
static lv_obj_t *img_preview = NULL;
static lv_obj_t *lbl_status  = NULL;

/* 스타일 스트립 */
static lv_obj_t *btn_style[AI_STYLE_MAX] = { NULL };
static lv_obj_t *img_style[AI_STYLE_MAX] = { NULL };
static lv_obj_t *lbl_style[AI_STYLE_MAX] = { NULL };

/* AI 배너 / 토스트 (화면 전환과 무관하게 보이도록 top layer 에 만든다) */
static lv_obj_t *banner = NULL;
static lv_obj_t *lbl_banner = NULL;
static lv_obj_t *toast = NULL;
static lv_timer_t *toast_timer = NULL;

static lv_obj_t *scr_gallery = NULL;

static void build_banner(void);
static lv_obj_t *img_photo   = NULL;
static lv_obj_t *lbl_info    = NULL;

/* ---------------- 공통 스타일 헬퍼 ---------------- */

static void style_overlay_label(lv_obj_t *lbl) {
  lv_obj_set_style_text_color(lbl, lv_color_hex(UI_TEXT), 0);
  lv_obj_set_style_bg_color(lbl, lv_color_hex(UI_INK), 0);
  lv_obj_set_style_bg_opa(lbl, LV_OPA_70, 0);
  lv_obj_set_style_pad_hor(lbl, 9, 0);
  lv_obj_set_style_pad_ver(lbl, 6, 0);
  lv_obj_set_style_radius(lbl, 12, 0);  /* 알약 모양 */
}

static lv_obj_t *make_round_btn(lv_obj_t *parent, const char *symbol, lv_color_t color,
                                int size, lv_align_t align, int x, int y,
                                lv_event_cb_t cb, void *user_data) {
  lv_obj_t *btn = lv_btn_create(parent);
  lv_obj_set_size(btn, size, size);
  lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(btn, color, 0);
  lv_obj_set_style_bg_opa(btn, LV_OPA_90, 0);
  lv_obj_set_style_border_width(btn, 0, 0);
  /* 테두리 대신 은은한 그림자로 사진 위에서도 뜨게 한다 */
  lv_obj_set_style_shadow_width(btn, 10, 0);
  lv_obj_set_style_shadow_opa(btn, LV_OPA_30, 0);
  lv_obj_set_style_shadow_color(btn, lv_color_black(), 0);
  lv_obj_align(btn, align, x, y);
  lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);

  lv_obj_t *lbl = lv_label_create(btn);
  lv_label_set_text(lbl, symbol);
  lv_obj_set_style_text_color(lbl, lv_color_hex(UI_INK), 0);  /* 파스텔 위에는 짙은 글자 */
  lv_obj_center(lbl);
  return btn;
}

/* ---------------- 이벤트 핸들러 ---------------- */

static void on_style_btn(lv_event_t *e) {
  const int idx = (int)(intptr_t)lv_event_get_user_data(e);
  app_style_select(idx);      /* int 대입뿐이라 락이 필요 없다 */
  ui_style_set_selected(idx); /* 이미 LVGL 태스크 안이다 */
  app_core_post(APP_REQ_STYLE_CHANGED);
}

static void on_shutter(lv_event_t *e) {
  LV_UNUSED(e);
  ui_set_status("Saving...");
  app_core_post(APP_REQ_CAPTURE);
}

static void on_open_gallery(lv_event_t *e) {
  LV_UNUSED(e);
  ui_show_gallery_screen();
  ui_gallery_set_info("Loading...");
  app_core_post(APP_REQ_OPEN_GALLERY);
}

static void on_back_to_camera(lv_event_t *e) {
  LV_UNUSED(e);
  ui_show_preview_screen();
  app_core_post(APP_REQ_CLOSE_GALLERY);
}

static void on_prev(lv_event_t *e) {
  LV_UNUSED(e);
  ui_gallery_set_info("Loading...");
  app_core_post(APP_REQ_PHOTO_PREV);
}

static void on_next(lv_event_t *e) {
  LV_UNUSED(e);
  ui_gallery_set_info("Loading...");
  app_core_post(APP_REQ_PHOTO_NEXT);
}

/*
 * 삭제 확인 팝업.
 * 사진 삭제는 되돌릴 수 없으므로 한 번 더 묻는다.
 * 실제 삭제는 app_core 태스크가 수행한다(이벤트 콜백에서 SD 를 만지지 않는다).
 */
static void on_delete_confirm(lv_event_t *e) {
  lv_obj_t *mbox = lv_event_get_current_target(e);
  const uint16_t btn_id = lv_msgbox_get_active_btn(mbox);

  if (btn_id == 0) {  /* Delete */
    ui_gallery_set_info("Deleting...");
    app_core_post(APP_REQ_PHOTO_DELETE);
  }
  lv_msgbox_close_async(mbox);
}

static void on_delete(lv_event_t *e) {
  LV_UNUSED(e);
  if (lv_label_get_text(lbl_info) == NULL) return;

  static const char *btns[] = { "Delete", "Cancel", "" };
  lv_obj_t *mbox = lv_msgbox_create(NULL, "Delete photo?",
                                    lv_label_get_text(lbl_info), btns, false);
  lv_obj_add_event_cb(mbox, on_delete_confirm, LV_EVENT_VALUE_CHANGED, NULL);
  lv_obj_center(mbox);
}

/* 갤러리에서 좌우 스와이프로도 넘길 수 있게 한다 */
static void on_gallery_gesture(lv_event_t *e) {
  LV_UNUSED(e);
  const lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_get_act());
  if (dir == LV_DIR_LEFT) {
    ui_gallery_set_info("Loading...");
    app_core_post(APP_REQ_PHOTO_NEXT);
  } else if (dir == LV_DIR_RIGHT) {
    ui_gallery_set_info("Loading...");
    app_core_post(APP_REQ_PHOTO_PREV);
  }
}

/* ---------------- 화면 구성 ---------------- */

/*
 * 왼쪽 세로 스트립. 48px 버튼 최대 4개 = 4*48 + 3*8 = 216px (240 안에 들어간다).
 * 아이콘이 버튼 면을 꽉 채우도록 라운드 사각으로 만든다 - 그래서 SD JPG 처럼
 * 투명도가 없는 이미지를 써도 어색하지 않다.
 */
static void build_style_strip(lv_obj_t *parent) {
  const int count = app_style_count();
  const int total_h = count * 48 + (count - 1) * 8;
  const int y0 = (BSP_LCD_HEIGHT - total_h) / 2;

  for (int i = 0; i < count; i++) {
    const ai_style_t *st = app_style_get(i);

    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_set_size(btn, 48, 48);
    lv_obj_set_style_radius(btn, 16, 0);  /* 스퀘어클 - 각진 느낌을 없앤다 */
    lv_obj_set_style_bg_color(btn, lv_color_hex(st->color), 0);
    lv_obj_set_style_shadow_width(btn, 8, 0);
    lv_obj_set_style_shadow_opa(btn, LV_OPA_20, 0);
    lv_obj_set_style_shadow_color(btn, lv_color_black(), 0);
    lv_obj_set_style_pad_all(btn, 0, 0);
    lv_obj_align(btn, LV_ALIGN_TOP_LEFT, 4, y0 + i * 56);
    lv_obj_add_event_cb(btn, on_style_btn, LV_EVENT_CLICKED, (void *)(intptr_t)i);

    /* (a)(b) 이미지 아이콘 자리 - 없으면 숨겨둔다 */
    lv_obj_t *img = lv_img_create(btn);
    lv_img_set_antialias(img, true);
    lv_obj_center(img);
    lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
    img_style[i] = img;

    /* (c) 텍스트 폴백 */
    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, st->icon_text ? st->icon_text : st->label);
    lv_obj_set_style_text_color(lbl, lv_color_hex(UI_INK), 0);
    lv_obj_center(lbl);
    lbl_style[i] = lbl;

    btn_style[i] = btn;

    if (st->icon_c) ui_style_set_icon(i, st->icon_c);
  }
  ui_style_set_selected(app_style_selected());
}

static void build_preview_screen(void) {
  scr_preview = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(scr_preview, lv_color_hex(UI_BG), 0);
  lv_obj_clear_flag(scr_preview, LV_OBJ_FLAG_SCROLLABLE);

  img_preview = lv_img_create(scr_preview);
  lv_obj_align(img_preview, LV_ALIGN_CENTER, 0, 0);

  /* 왼쪽은 스타일 스트립이 쓰므로 상태 라벨을 오른쪽으로 밀고 줄바꿈을 허용한다 */
  lbl_status = lv_label_create(scr_preview);
  style_overlay_label(lbl_status);
  lv_obj_set_width(lbl_status, 190);
  lv_label_set_long_mode(lbl_status, LV_LABEL_LONG_WRAP);
  lv_obj_align(lbl_status, LV_ALIGN_TOP_LEFT, 58, 4);
  lv_label_set_text(lbl_status, "Starting...");

  /* 셔터 (오른쪽 가운데) - 흰 링 안에 코랄 원 */
  lv_obj_t *btn_shutter = make_round_btn(scr_preview, "", lv_color_white(),
                                         62, LV_ALIGN_RIGHT_MID, -10, -22, on_shutter, NULL);
  lv_obj_t *dot = lv_obj_create(btn_shutter);
  lv_obj_set_size(dot, 46, 46);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot, lv_color_hex(UI_CORAL), 0);
  lv_obj_set_style_border_width(dot, 0, 0);
  lv_obj_set_style_shadow_width(dot, 0, 0);
  lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);  /* 터치는 버튼이 받는다 */
  lv_obj_center(dot);

  /* 갤러리 진입 (오른쪽 아래) */
  make_round_btn(scr_preview, LV_SYMBOL_IMAGE, lv_color_hex(UI_SKY),
                 44, LV_ALIGN_BOTTOM_RIGHT, -18, -6, on_open_gallery, NULL);

  build_style_strip(scr_preview);
}

static void build_gallery_screen(void) {
  scr_gallery = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(scr_gallery, lv_color_hex(UI_BG), 0);
  lv_obj_clear_flag(scr_gallery, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(scr_gallery, on_gallery_gesture, LV_EVENT_GESTURE, NULL);

  img_photo = lv_img_create(scr_gallery);
  lv_obj_align(img_photo, LV_ALIGN_CENTER, 0, 0);
  lv_img_set_antialias(img_photo, true);

  lbl_info = lv_label_create(scr_gallery);
  style_overlay_label(lbl_info);
  lv_obj_align(lbl_info, LV_ALIGN_TOP_MID, 0, 6);
  lv_label_set_text(lbl_info, "Gallery");

  /* 카메라로 돌아가기 (왼쪽 위) */
  make_round_btn(scr_gallery, LV_SYMBOL_CLOSE, lv_color_hex(UI_SKY),
                 38, LV_ALIGN_TOP_LEFT, 6, 6, on_back_to_camera, NULL);

  /* 삭제 (오른쪽 아래) - 실수로 누르지 않도록 이전/다음 버튼과 떨어뜨린다 */
  make_round_btn(scr_gallery, LV_SYMBOL_TRASH, lv_color_hex(UI_CORAL),
                 38, LV_ALIGN_BOTTOM_RIGHT, -6, -6, on_delete, NULL);

  /* 이전 / 다음 (사진 위에 반투명으로 겹친다) */
  make_round_btn(scr_gallery, LV_SYMBOL_LEFT, lv_color_white(),
                 46, LV_ALIGN_LEFT_MID, 8, 14, on_prev, NULL);
  make_round_btn(scr_gallery, LV_SYMBOL_RIGHT, lv_color_white(),
                 46, LV_ALIGN_RIGHT_MID, -8, 14, on_next, NULL);
}

void ui_init(void) {
  build_preview_screen();
  build_gallery_screen();
  build_banner();
  lv_scr_load(scr_preview);
}

/* ---------------- 외부 갱신 API ---------------- */

void ui_show_preview_screen(void) {
  lv_scr_load(scr_preview);
}

void ui_show_gallery_screen(void) {
  lv_scr_load(scr_gallery);
}

void ui_set_preview_image(const lv_img_dsc_t *dsc) {
  static lv_coord_t last_w = 0, last_h = 0;

  lv_img_set_src(img_preview, dsc);

  /*
   * 프레임은 app_camera 가 이미 화면 크기로 회전/크롭해서 넘겨주므로
   * 확대/축소(변환 경로)가 필요 없다. 크기 지정은 해상도가 바뀔 때만 한다.
   */
  if (last_w != (lv_coord_t)dsc->header.w || last_h != (lv_coord_t)dsc->header.h) {
    last_w = dsc->header.w;
    last_h = dsc->header.h;
    lv_obj_set_size(img_preview, last_w, last_h);
    lv_obj_align(img_preview, LV_ALIGN_CENTER, 0, 0);
  }
  lv_obj_invalidate(img_preview); /* 포인터가 같아도 내용이 바뀌므로 강제 갱신 */
}

void ui_set_status(const char *text) {
  lv_label_set_text(lbl_status, text);
}

void ui_preview_clear_image(void) {
  lv_img_set_src(img_preview, NULL);
  lv_obj_invalidate(img_preview);
}

/* ---------------- 스타일 스트립 ---------------- */

void ui_style_set_icon(int index, const lv_img_dsc_t *dsc) {
  if (index < 0 || index >= AI_STYLE_MAX || img_style[index] == NULL || dsc == NULL) return;

  lv_img_set_src(img_style[index], dsc);
  lv_obj_set_size(img_style[index], dsc->header.w, dsc->header.h);

  /* 48px 버튼 면에 맞춘다 (256 = 100%) */
  const uint32_t zw = 48u * 256u / (dsc->header.w ? dsc->header.w : 1);
  const uint32_t zh = 48u * 256u / (dsc->header.h ? dsc->header.h : 1);
  uint32_t zoom = (zw < zh) ? zw : zh;
  if (zoom < 32) zoom = 32;
  if (zoom > 1024) zoom = 1024;
  lv_img_set_zoom(img_style[index], (uint16_t)zoom);

  lv_obj_center(img_style[index]);
  lv_obj_clear_flag(img_style[index], LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(lbl_style[index], LV_OBJ_FLAG_HIDDEN);  /* 텍스트 폴백은 감춘다 */
}

void ui_style_set_selected(int index) {
  for (int i = 0; i < AI_STYLE_MAX; i++) {
    if (btn_style[i] == NULL) continue;
    const bool on = (i == index);
    /* 선택은 흰 테두리 + 불투명으로, 비선택은 옅게 물러나게 */
    lv_obj_set_style_border_width(btn_style[i], on ? 3 : 0, 0);
    lv_obj_set_style_border_color(btn_style[i], lv_color_white(), 0);
    lv_obj_set_style_bg_opa(btn_style[i], on ? LV_OPA_COVER : LV_OPA_50, 0);
    lv_obj_set_style_shadow_opa(btn_style[i], on ? LV_OPA_40 : LV_OPA_10, 0);
  }
}

/* ---------------- AI 배너 / 토스트 ----------------
 * 화면(scr_preview/scr_gallery) 이 아니라 top layer 에 만들어서
 * 갤러리로 이동해도 진행 상황이 계속 보이게 한다.
 */

static void build_banner(void) {
  banner = lv_obj_create(lv_layer_top());
  lv_obj_set_size(banner, 210, 30);
  lv_obj_align(banner, LV_ALIGN_TOP_MID, 0, 2);
  lv_obj_set_style_radius(banner, 15, 0);
  lv_obj_set_style_bg_color(banner, lv_color_hex(UI_MINT), 0);
  lv_obj_set_style_bg_opa(banner, LV_OPA_90, 0);
  lv_obj_set_style_border_width(banner, 0, 0);
  lv_obj_set_style_pad_all(banner, 0, 0);
  /* 터치를 가로막지 않아야 한다 - 변환 중에도 촬영/조작이 가능해야 하므로 */
  lv_obj_clear_flag(banner, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(banner, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *sp = lv_spinner_create(banner, 1000, 60);
  lv_obj_set_size(sp, 20, 20);
  lv_obj_align(sp, LV_ALIGN_LEFT_MID, 6, 0);
  lv_obj_set_style_arc_width(sp, 3, LV_PART_MAIN);
  lv_obj_set_style_arc_width(sp, 3, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(sp, lv_color_hex(UI_INK), LV_PART_INDICATOR);
  lv_obj_set_style_arc_opa(sp, LV_OPA_30, LV_PART_MAIN);

  lbl_banner = lv_label_create(banner);
  lv_obj_set_style_text_color(lbl_banner, lv_color_hex(UI_INK), 0);
  lv_obj_align(lbl_banner, LV_ALIGN_LEFT_MID, 32, 0);
  lv_label_set_text(lbl_banner, "AI ...");

  lv_obj_add_flag(banner, LV_OBJ_FLAG_HIDDEN);
}

void ui_banner_show(void) {
  if (banner) lv_obj_clear_flag(banner, LV_OBJ_FLAG_HIDDEN);
}

void ui_banner_update(const char *text) {
  if (!banner) return;
  lv_obj_clear_flag(banner, LV_OBJ_FLAG_HIDDEN);
  lv_label_set_text(lbl_banner, text);
}

void ui_banner_hide(void) {
  if (banner) lv_obj_add_flag(banner, LV_OBJ_FLAG_HIDDEN);
}

static void toast_timer_cb(lv_timer_t *t) {
  LV_UNUSED(t);
  if (toast) {
    lv_obj_del(toast);
    toast = NULL;
  }
  if (toast_timer) {
    lv_timer_del(toast_timer);
    toast_timer = NULL;
  }
}

void ui_toast(const char *text, uint32_t ms) {
  if (toast_timer) {
    lv_timer_del(toast_timer);
    toast_timer = NULL;
  }
  if (toast) {
    lv_obj_del(toast);
    toast = NULL;
  }

  toast = lv_label_create(lv_layer_top());
  style_overlay_label(toast);
  lv_obj_set_style_bg_opa(toast, LV_OPA_80, 0);
  lv_obj_set_style_pad_all(toast, 6, 0);
  lv_label_set_text(toast, text);
  lv_obj_align(toast, LV_ALIGN_BOTTOM_MID, 0, -6);

  toast_timer = lv_timer_create(toast_timer_cb, ms, NULL);
  lv_timer_set_repeat_count(toast_timer, 1);
}

void ui_gallery_set_info(const char *text) {
  lv_label_set_text(lbl_info, text);
}

void ui_gallery_clear_image(void) {
  lv_img_set_src(img_photo, NULL);
  lv_obj_invalidate(img_photo);
}

void ui_gallery_set_photo(const lv_img_dsc_t *dsc, const char *name, int index, int total) {
  lv_img_set_src(img_photo, dsc);
  lv_obj_set_size(img_photo, dsc->header.w, dsc->header.h);

  /* 화면에 꽉 차도록(비율 유지) 확대/축소. 256 = 100% */
  uint32_t zoom_w = (uint32_t)BSP_LCD_WIDTH * 256 / (dsc->header.w ? dsc->header.w : 1);
  uint32_t zoom_h = (uint32_t)BSP_LCD_HEIGHT * 256 / (dsc->header.h ? dsc->header.h : 1);
  uint32_t zoom = (zoom_w < zoom_h) ? zoom_w : zoom_h;
  if (zoom < 32) zoom = 32;
  if (zoom > 1024) zoom = 1024;
  lv_img_set_zoom(img_photo, (uint16_t)zoom);

  lv_obj_align(img_photo, LV_ALIGN_CENTER, 0, 0);
  lv_obj_invalidate(img_photo);

  lv_label_set_text_fmt(lbl_info, "%d/%d  %s", index + 1, total, name);
}

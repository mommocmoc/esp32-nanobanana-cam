#include "app_style.h"

/*
 * 스타일 표의 실체는 이 파일에서만 만들어진다.
 * (다른 파일이 config.h 를 include 해도 매크로만 가져가고 배열은 중복 정의되지 않는다)
 */
#define AI_STYLE_TABLE_OWNER
/*
 * config.h 가 없으면 여기서 멈춥니다.
 * 이 폴더의 config.h.example 을 복사해 config.h 로 이름을 바꾼 뒤
 * WiFi 정보와 API 키를 채우세요.  (cp config.h.example config.h)
 */
#if !__has_include("config.h")
#error "config.h 가 없습니다. config.h.example 을 복사해 config.h 로 만든 뒤 WiFi/API 키를 채우세요."
#endif
#include "config.h"

/* LVGL 콜백(화면 태스크)에서 쓰고 app_core 태스크에서 읽는다.
 * int 대입/읽기는 Xtensa 에서 원자적이라 별도 락이 필요 없다. */
static volatile int s_selected = 0;
static int s_count = 0;

void app_style_init(void) {
  s_count = ai_style_table_count;
  if (s_count > AI_STYLE_MAX) {
    Serial.printf("[STYLE] table has %d entries, using first %d (AI_STYLE_MAX)\n",
                  s_count, AI_STYLE_MAX);
    s_count = AI_STYLE_MAX;
  }
  if (s_count <= 0) {
    Serial.println("[STYLE] table is empty!");
    return;
  }

  for (int i = 0; i < s_count; i++) {
    const ai_style_t *s = &ai_style_table[i];
    Serial.printf("[STYLE] %d: %-8s %s icon=%s\n", i, s->label,
                  (s->prompt && s->prompt[0]) ? "AI" : "--",
                  s->icon_c ? "c-array" : ((s->icon_sd && s->icon_sd[0]) ? s->icon_sd : "text"));
  }
}

int app_style_count(void) {
  return s_count;
}

const ai_style_t *app_style_get(int index) {
  if (index < 0 || index >= s_count) index = 0;
  return &ai_style_table[index];
}

int app_style_selected(void) {
  return s_selected;
}

void app_style_select(int index) {
  if (index < 0 || index >= s_count) return;
  s_selected = index;
}

bool app_style_uses_ai(int index) {
  const ai_style_t *s = app_style_get(index);
  return (s->prompt != NULL && s->prompt[0] != '\0');
}

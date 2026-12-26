# esp32-nanobanana-cam

A palm-sized ESP32 camera that takes a photo and restyles it with **Google Gemini Nano Banana**. The original and the restyled image are saved side by side on the SD card, and you can flip through them on the device.

**Change one line of the prompt and the whole art style changes.** It was built as a workshop example that participants can experiment with themselves.

## Features

- Capture a photo on a 2-inch touch LCD camera and send it to Gemini for restyling.
- Choose an art style on the device; styles are defined by editable prompts.
- Keep shooting while a previous photo is being transformed.
- Store originals and results side by side on a MicroSD card and browse them on the device.

## Hardware

| Part | Notes |
|---|---|
| Waveshare ESP32-S3-Touch-LCD-2 | 2.0-inch touch LCD, 8MB PSRAM |
| OV5640 or OV2640 camera module | 24-pin FPC |
| MicroSD card | FAT32 |
| 2.4GHz Wi-Fi | ESP32 does not support 5GHz |
| Gemini API key | Free from [aistudio.google.com/apikey](https://aistudio.google.com/apikey) |

Built with Arduino (ESP32 core 3.3.11+) and LVGL 8.4.0. Setup steps, controls, measured performance, and troubleshooting are in Korean below.

---

## 한국어 설명

손바닥만 한 ESP32 카메라로 사진을 찍으면, **Google Gemini 나노바나나 2 라이트**가
지정한 화풍으로 바꿔 줍니다. 원본과 변환본이 SD 카드에 나란히 저장되고
기기 안에서 바로 넘겨 볼 수 있습니다.

**프롬프트 한 줄만 바꾸면 화풍이 통째로 달라집니다.** 워크숍에서 참가자가
직접 실험하도록 만든 예제입니다.

## 준비물

| 항목 | 비고 |
|---|---|
| Waveshare ESP32-S3-Touch-LCD-2 | 2.0인치 터치 LCD, 8MB PSRAM |
| OV5640 또는 OV2640 카메라 모듈 | 24핀 FPC |
| MicroSD 카드 | FAT32 |
| 2.4GHz WiFi | ESP32는 5GHz를 지원하지 않습니다 |
| Gemini API 키 | [aistudio.google.com/apikey](https://aistudio.google.com/apikey) 무료 발급 |

## 시작하기

### 1. ESP32 보드 패키지

Arduino IDE > 환경설정 > 추가 보드 관리자 URL 에 아래를 넣고,
보드 매니저에서 **esp32 (3.3.11 이상)** 를 설치합니다.

```
https://espressif.github.io/arduino-esp32/package_esp32_index.json
```

### 2. 라이브러리 설치 (저장소에 들어 있습니다)

라이브러리 4개가 필요합니다. 그중 **3개는 검증된 버전으로 `libraries/` 에 동봉**돼 있고,
터치 드라이버 1개만 직접 받으시면 됩니다.

**macOS / Linux**

```bash
./install_libraries.sh
```

**Windows** — `install_libraries.bat` 더블클릭

직접 복사해도 됩니다. `libraries/` 안의 3개 폴더를 아래 위치에 넣으세요.

| OS | 붙여넣을 위치 |
|---|---|
| macOS | `~/Documents/Arduino/libraries/` |
| Windows | `C:\Users\<사용자명>\Documents\Arduino\libraries\` |
| Linux | `~/Arduino/libraries/` |

복사한 뒤 **Arduino IDE를 껐다 켜세요.**

| 라이브러리 | 버전 | 비고 |
|---|---|---|
| lvgl | **8.4.0** | 9.x 는 호환되지 않습니다. 이미 9.x 가 깔려 있으면 설치 스크립트가 `.backup` 으로 밀어냅니다 |
| GFX Library for Arduino | **1.6.7** | 1.5.0 은 ESP32 코어 3.x 에서 컴파일되지 않습니다 |
| OneButton | 2.6.1 | BOOT 버튼 길게 누르기(전원 끄기) 처리 |
| bsp_cst816 | - | **직접 받아야 합니다** (아래 참고) |

**bsp_cst816 (터치 드라이버)** 는 라이선스가 명시돼 있지 않아 동봉하지 않았습니다.
[Waveshare 위키](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-2) 에서 Demo codes 를
받아 압축을 풀고, `Arduino/libraries/bsp_cst816` 폴더를 위 표의 위치에 복사하세요.
파일 2개짜리 작은 폴더입니다.

> 라이브러리 매니저에서 직접 받고 싶다면 lvgl 은 **8.4.0 을 명시적으로 선택**하세요.
> 자세한 내용과 원본 출처는 [`libraries/README.md`](libraries/README.md) 에 있습니다.

### 3. 설정 파일 만들기

`config.h.example` 을 같은 폴더에 **`config.h`** 라는 이름으로 복사한 뒤, 복사본을 고칩니다.

```bash
cp config.h.example config.h
```

`config.h` 는 `.gitignore` 에 들어 있어서 WiFi 비밀번호와 API 키가 실수로 공개되지 않습니다.

### 4. 세 줄 채우기

```c
#define WIFI_SSID      "..."      // 2.4GHz 만 됩니다
#define WIFI_PASS      "..."
#define GEMINI_API_KEY "AQ..."    // aistudio.google.com/apikey
```

### 5. 업로드

Arduino IDE 설정은 아래 "빌드 & 업로드" 항목을 그대로 따라 하세요.
**PSRAM: OPI PSRAM** 만 빠뜨리지 않으면 됩니다.

업로드가 끝나면 왼쪽 스타일 버튼에서 **CRYN** 을 고르고 셔터를 누르세요.
변환에는 1분 남짓 걸리고, 그동안에도 계속 촬영할 수 있습니다.

## 조작

| 화면 | 조작 | 동작 |
|---|---|---|
| 프리뷰 | 왼쪽 세로 버튼 (최대 4개) | 변환 스타일 선택. 선택된 버튼은 노란 테두리 |
| 프리뷰 | 오른쪽 가운데 빨간 셔터 | 원본 저장 + (AI 스타일이면) 변환 요청 |
| 프리뷰 | 오른쪽 아래 이미지 아이콘 | 갤러리 진입 |
| 갤러리 | 좌/우 버튼, 좌우 스와이프 | 이전 / 다음 사진 |
| 갤러리 | 오른쪽 아래 🗑 | 현재 사진 삭제 (확인 팝업) |
| 갤러리 | 왼쪽 위 ✕ | 프리뷰 복귀 |
| 아무 때나 | BOOT 버튼 길게 누르기 | 전원 끄기(딥슬립). RESET 으로 켭니다 |

전원 스위치가 없는 보드라 **딥슬립으로 "끈 것처럼"** 동작합니다. 3분간 아무 조작이
없어도 자동으로 꺼지고(1분 뒤 화면이 먼저 어두워집니다), 자는 동안에도 USB 충전은
그대로 됩니다. 시간은 `config.h` 의 `PWR_SLEEP_MS` 로 바꿉니다.

WiFi 는 `config.h` 에 여러 개를 적어두면 **위에서부터 차례로 시도**하고 성공한 곳을
기억합니다. 핸드폰 핫스팟과 교육장 WiFi 를 같이 적어두면 장소가 바뀌어도 알아서 붙습니다.

저장 파일:

```
/DCIM/IMG_0007.JPG      원본 (320x240, 화면에서 본 그대로)
/DCIM/IMG_0007_S1.JPG   1번 스타일로 변환한 결과 (1K)
```

`.`(0x2E) < `_`(0x5F) 이라 정렬하면 원본 바로 뒤에 변환본이 옵니다. 갤러리에서 나란히 보입니다.

## 반드시 알아야 할 것: AI 태스크 우선순위

**이 예제에서 가장 오래 헤맨 문제이고, 값을 잘못 두면 AI 변환이 통째로 실패합니다.**

`app_ai` 태스크는 core 1 에서 도는데, 같은 코어의 LVGL 태스크(우선순위 4)가 전체 화면
갱신으로 CPU 를 거의 독점합니다. TLS 핸드셰이크는 공개키 연산에 CPU 가 필요한데,
우선순위 2 로는 CPU 를 못 받아 **핸드셰이크가 타임아웃**됩니다.

실측 (같은 코드, 같은 순간, 우선순위만 다름):

| 우선순위 | TLS 연결 결과 |
|---|---|
| 2 (LVGL 아래) | **14.3초 후 실패** (`SSL - The connection indicated an EOF`) |
| 5 (LVGL 위) | **0.7초 성공** |

그래서 `app_ai.cpp` 는 요청 구간에만 우선순위를 5 로 올리고(`ai_boost_begin/end`)
끝나면 되돌립니다. 수신 대기 중에는 `vTaskDelay` 로 잠들기 때문에 LVGL 이 그동안
CPU 를 가져가 **화면은 계속 움직입니다.**

증상이 애매해서 오진하기 쉽습니다 — TCP 연결과 DNS 는 정상이고, 작은 요청(39바이트)은
성공하며, 메모리도 충분한데 실제 요청만 실패합니다. 비슷한 증상을 만나면
**우선순위부터 의심하세요.**

## 변환 중에도 계속 촬영할 수 있습니다

AI 왕복은 10~20초 걸립니다. 그동안 화면이 멈추면 쓸 수 없으므로 **네트워크 작업만 별도 태스크**로
분리했습니다.

```
 [LVGL   core1 prio4]  화면 / 터치
 [core   core0 prio3]  카메라 + SD 전담   <- 프리뷰·촬영·갤러리 계속 동작
 [ai     core1 prio2]  WiFi + TLS + base64 만 (요청 중에만 prio 5)
```

핵심은 **`app_ai` 가 SD를 직접 건드리지 않는 것**입니다. 변환 결과를 PSRAM에 만들어 두고
슬롯 번호만 `app_core` 큐로 돌려주면, `app_core` 가 저장합니다. 덕분에 "SD는 app_core 전담"
규칙이 유지돼 `app_storage` 에 뮤텍스를 추가할 필요가 없고, `app_ai` 는 SPI 락을 잡지 않으므로
데드락 가능성도 없습니다.

- 슬롯 4개(`AI_JOB_MAX`) — 변환 중에도 4장까지 연속 촬영, 순차 처리
- 알림은 **비모달**: 상단 배너(스피너 + 진행 상태) + 하단 토스트(완료/실패, 3.5초)
  모달 팝업을 쓰면 촬영이 막히기 때문입니다
- 변환 중에도 프리뷰는 11~12fps 로 계속 돕니다 (실측). 네트워크 태스크에 CPU 를 양보하려고
  변환 중에만 프레임 간격을 늘리지만, 화면이 멈추지는 않습니다.

## 스타일 추가하기

`config.h` 의 표에 줄을 추가하면 버튼이 자동으로 늘어납니다. **최대 4개**입니다.

```c
const ai_style_t ai_style_table[] = {
  /* label      prompt         icon_c  icon_sd               icon_text  color     */
  {  "Off",     "",            NULL,   "",                   "OFF",     0x455A64 },
  {  "Crayon",  STYLE1_PROMPT, NULL,   "/ICONS/crayon.jpg",  "S1",      0xF9A825 },
  {  "Toon",    STYLE2_PROMPT, NULL,   "",                   "S2",      0x1E88E5 },
};
```

- `prompt` 가 `""` 이면 AI를 쓰지 않고 원본만 저장합니다. 0번은 이 용도로 남겨두세요.
- `label` 은 상태줄에 표시되므로 **영문/숫자만** 씁니다 (한글 폰트가 없습니다).

### 왜 4개인가

320×240 가로 화면에서 왼쪽 세로 스트립에 48px 버튼을 넣는 구조입니다.
4 × 48 + 3 × 8(간격) = **216px** 로 240 안에 여유 있게 들어갑니다.
5개로 늘리려면 40px로 줄여야 하는데(236px), CST816 터치 오차와 손가락 폭을 감안하면
오터치가 눈에 띄게 늘어납니다. 버튼 크기를 바꾸려면 `app_ui.cpp` 의 `build_style_strip()` 을
수정하고 `app_style.h` 의 `AI_STYLE_MAX` 를 함께 올리세요.

## 버튼 아이콘 넣기

아무것도 안 하면 `icon_text` 글자가 찍힙니다. 그림을 넣는 방법은 두 가지입니다.

### 방법 A — C배열 (SD 카드 리더가 없어도 된다, 투명 PNG 가능)

1. 48×48 PNG 준비 (배경 투명 OK)
2. [lvgl.io/tools/imageconverter](https://lvgl.io/tools/imageconverter) 접속
3. 상단에서 **반드시 "LVGL v8" 선택** — v9로 만들면 컴파일되지 않습니다
4. Color format `CF_TRUE_COLOR_ALPHA`, Output format `C array` → Convert → `.c` 다운로드
5. 받은 `.c` 를 이 폴더에 **그대로 복사** (파일 내용은 수정할 필요 없습니다)
6. `config.h` 에서 `LV_IMG_DECLARE(icon_crayon);` 주석을 풀고, 표의 `icon_c` 에 `&icon_crayon` 을 넣기

두 가지가 자동으로 처리됩니다:

- **색상 바이트 순서** — 이 프로젝트는 `LV_COLOR_16_SWAP 1` 인데, v8 컨버터 출력은
  `#if LV_COLOR_DEPTH == 16 && LV_COLOR_16_SWAP != 0` 블록을 포함하고 있어 알아서 맞습니다.
- **include 경로** — 컨버터 출력은 `#include "lvgl/lvgl.h"` 로 시작해 Arduino 경로에선 실패하는데,
  이 폴더의 `build_opt.h` 가 `-DLV_LVGL_H_INCLUDE_SIMPLE` 를 넘겨줘서 그대로 컴파일됩니다.

비용은 아이콘 1개당 플래시 약 7KB입니다.

### 방법 B — SD 카드 JPG (재빌드 없이 교체 가능)

48×48 JPG를 SD의 `/ICONS/` 에 넣고 표의 `icon_sd` 에 경로를 적습니다.
부팅 시 읽어서 버튼에 올리고, 파일이 없으면 조용히 글자 폴백으로 돌아갑니다.

JPEG에는 투명도가 없지만, 아이콘이 버튼 면(48×48)을 꽉 채우도록 그리므로 문제되지 않습니다.
모양이 잘린 아이콘(원형 캐릭터 등)을 쓰고 싶다면 방법 A를 쓰세요.

## 동작 흐름

```
셔터
 └ app_core: 촬영 → IMG_0007.JPG 저장
    ├ 스타일 0 (Off)  → 끝
    └ AI 스타일       → 원본 버퍼 소유권을 app_ai 에 넘기고 즉시 복귀 (프리뷰 재개)
                          │
                          └ app_ai: WiFi 확인 → 요청 조립(PSRAM) → HTTPS POST
                                     → 응답 스트리밍 스캔 + base64 디코딩
                                     → 슬롯에 결과 기록 → app_core 큐로 알림
                                                            │
                                                            └ app_core: IMG_0007_S1.JPG 저장
                                                                        → 완료 토스트
```

### API 요청

```
POST https://generativelanguage.googleapis.com/v1beta/interactions
x-goog-api-key: <KEY>

{"model":"gemini-3.1-flash-lite-image",
 "input":[{"type":"text","text":"<프롬프트>"},
          {"type":"image","mime_type":"image/jpeg","data":"<base64>"}],
 "response_format":{"type":"image","mime_type":"image/jpeg",
                    "aspect_ratio":"4:3","image_size":"1K"}}
```

**출력을 JPEG로 지정하는 것이 중요합니다.** 기기에 PNG 디코더가 없어서 PNG로 받으면
갤러리에 표시할 수 없습니다.

응답에서 이미지는 `steps[].content[]` 의 `"type":"image"` 블록 안 `data`(base64)에 옵니다.
550KB짜리 base64 문자열을 통째로 메모리에 올리지 않으려고, 수신하는 대로 흘려보내며
`"data"` 키의 값만 뽑아 즉시 디코딩합니다. 다른 `"data"` 키에 잘못 걸리는 것은
**JPEG 시작표식(FF D8) 확인**과 **3KB 미만 폐기**로 걸러냅니다.

## 실측 성능

응답이 매우 큽니다. 실제 측정값:

| 항목 | 값 |
|---|---|
| 요청(원본 320×240 JPEG + 프롬프트) | 15~25 KB |
| 서버 생성 대기 | 7~10초 |
| **응답 총량** | **0.7~3.6 MB** |
| 그중 실제 이미지 | 100 KB ~ 940 KB |
| 다운로드 (핫스팟, -60~-80dBm) | 60~90초 |
| **총 소요** | **80~100초/장** |

응답의 상당 부분은 `steps[0].signature` 라는 **thought signature 블롭**이고 우리는 쓰지 않지만,
이미지가 그 뒤에 오므로 건너뛸 수 없습니다. `thinking_level` 을 낮춰도 줄지 않았습니다
(오히려 늘었습니다). **WiFi 신호가 소요 시간을 좌우합니다** — 공유기/핫스팟을 보드 가까이 두세요.

워크숍 진행 시 이 대기 시간을 감안하세요. 변환 중에도 촬영은 계속 되므로, 여러 장 찍어두고
순차로 처리되게 하는 편이 자연스럽습니다.

## 조정 포인트

| 위치 | 매크로 | 기본값 | 설명 |
|---|---|---|---|
| `config.h` | `GEMINI_MODEL` | `gemini-3.1-flash-lite-image` | 라이트=가장 빠름. `gemini-3.1-flash-image`(나노바나나 2), `gemini-3-pro-image`(프로)도 가능 |
| `config.h` | `GEMINI_IMAGE_SIZE` | `1K` | 라이트는 1K만 지원. 다른 모델은 512px/2K/4K도 가능 |
| `config.h` | `AI_HTTP_TIMEOUT_MS` | 60000 | **기본값(5초)으로는 생성 대기 중 반드시 실패합니다** |
| `config.h` | `AI_JOB_MAX` | 4 | 변환 중 연속 촬영 가능 장수 |
| `config.h` | `AI_IMG_MAX_BYTES` | 1.5MB | 응답 JPEG 상한 (실측 최대 940KB) |
| `config.h` | `AI_TLS_INSECURE` | 1 | 1=인증서 검증 생략(아래 보안 항목 참고) |
| `config.h` | `AI_SELFTEST` | 0 | 1이면 부팅 시 TLS/HTTP 연결을 시험해 로그를 남긴다 |
| `config.h` | `AI_SELFTEST_CAPTURE` | 0 | 1이면 부팅 후 자동으로 한 장 촬영·변환한다 (개발용) |
| `app_ai.cpp` | `AI_BOOST_PRIORITY` | 5 | 요청 중 태스크 우선순위. 낮추면 TLS 가 실패한다 |
| `app_camera.h` | `CAM_ROTATION` | 3 | 카메라 실장 방향 보정 (0/1/2/3 = 0/90/180/270도) |

## 보안 주의

- **API 키가 소스에 그대로 들어갑니다.** 스케치를 공유하거나 저장소에 올릴 때 `config.h` 를
  빼거나 키를 지우세요. 워크숍 후에는 키를 폐기하는 것을 권합니다.
- `AI_TLS_INSECURE 1` 은 서버 인증서를 검증하지 않습니다. 같은 WiFi에 있는 중간자에게
  키가 노출될 수 있습니다. 검증하려면 `0` 으로 바꾸고 `GEMINI_ROOT_CA` 에 루트 인증서
  PEM 문자열을 넣으세요.

## 빌드 & 업로드

| 항목 | 값 |
|---|---|
| Board | `ESP32S3 Dev Module` |
| USB CDC On Boot | `Enabled` |
| Flash Size | `16MB (128Mb)` |
| PSRAM | `OPI PSRAM` **(필수)** |
| Partition Scheme | `Huge APP (3MB No OTA/1MB SPIFFS)` |

```bash
# 저장소를 클론한 폴더의 상위에서 실행합니다
arduino-cli compile --fqbn esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=huge_app esp32-nanobanana-cam
arduino-cli upload -p /dev/cu.usbmodemXXXX --fqbn esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=huge_app esp32-nanobanana-cam
```

업로드 전 Arduino IDE의 시리얼 모니터를 닫으세요 (포트를 잡고 있으면 실패합니다).

빌드 크기: Flash 1.37MB(43%), 전역 RAM 111KB(33%).

부팅 로그 예시:

```
[LCD] 320x240 ready (rotation 1)
[STYLE] 0: Off      -- icon=text
[STYLE] 1: Crayon   AI icon=/ICONS/crayon.jpg
[SD] mounted, 14910MB
[CAM] ready: sensor 480x320 -> rot 270 deg -> crop 320x240
[WIFI] connected 172.20.10.2 (-66 dBm)
[APP] preview 11.7 fps (sensor wait 74.3ms, rotate 11.3ms)
```

변환 성공 로그 (실측):

```
[SD] saved /DCIM/IMG_0023.JPG (15551 bytes)
[APP] queued IMG_0023.JPG for AI (style 1)
[AI] POST 15551 bytes
[AI] POST returned 200 after 8119ms
[AI] HTTP 200, body 3575853 bytes
[AI] done: 939176 bytes in 79.9s
[SD] saved /DCIM/IMG_0023_S1.JPG (939176 bytes)
```

## 문제 해결

| 증상 | 확인 |
|---|---|
| 토스트에 `AI: No WiFi` | `config.h` 의 SSID/PW. 2.4GHz 인지 (ESP32는 5GHz 미지원) |
| `AI: Server error` + 로그에 `HTTP 400/403` | API 키, 모델명 오타. 로그의 `head:` 줄에 서버 메시지가 찍힙니다 |
| `AI: Timeout` | `AI_HTTP_TIMEOUT_MS` 를 늘리세요. WiFi 신호가 약해도 발생합니다 |
| `AI: No image` | 응답에 이미지가 없음(안전 필터 등). 로그 `head:` 줄에서 `status` 를 확인 |
| `AI: Out of memory` | TLS는 내부 RAM 40KB 이상을 연속으로 요구합니다. 로그의 `largest block` 확인 |
| 스타일 버튼이 안 보임 | `ai_style_table` 이 비었는지, `AI_STYLE_MAX` 를 넘겼는지 로그 확인 |
| 아이콘이 글자로만 나옴 | 방법 A는 `LV_IMG_DECLARE` + `icon_c`, 방법 B는 SD 경로/파일명 확인 |
| 아이콘 색이 반대(빨강↔파랑) | LVGL **v9** 컨버터로 만든 파일입니다. v8로 다시 변환하세요 |
| 변환 중 화면이 멈춤 | 정상이 아닙니다. `app_ai` 태스크가 SPI 락을 잡는 코드가 추가됐는지 확인 |
| 재부팅 반복 | 태스크 워치독. 수신 루프에서 `vTaskDelay` 를 없애면 IDLE0가 굶어 발생합니다 |
| `AI: Connect failed` 인데 WiFi는 정상 | 우선순위 문제일 가능성이 큽니다. 위 "AI 태스크 우선순위" 항목 참고 |
| 원인 파악이 안 될 때 | `config.h` 의 `AI_SELFTEST` 를 1로 두면 부팅 시 TLS → 작은 POST → 크기별 POST 순으로 시험해 어느 단계가 깨지는지 로그로 보여줍니다 |

## 만들면서 알게 된 것들

이 예제를 굴러가게 만들기까지 실제로 부딪힌 문제들입니다. 비슷한 것을 만든다면
같은 곳에서 막힐 가능성이 큽니다.

- **LCD와 SD가 SPI 버스를 공유합니다.** 뮤텍스로 직렬화하지 않으면 화면이 깨집니다.
  락 순서는 `lvgl → spi` 한 방향으로 고정했습니다.
- **카메라 모듈이 패널 기준 90도 돌아가 실장돼 있습니다.** 화면 rotation 으로는 고칠 수
  없고(UI와 영상이 같이 돌기 때문), 프레임을 소프트웨어로 돌려야 합니다.
- **AI 태스크 우선순위가 낮으면 TLS 핸드셰이크가 통째로 실패합니다.** 위의 별도 항목을
  꼭 읽어보세요. 가장 오래 헤맨 문제입니다.
- **`HTTPClient` 기본 타임아웃 5초로는 이미지 생성 대기를 못 버팁니다.**

## 라이선스

MIT — `LICENSE` 참고.

Waveshare 예제 코드(`bsp_*`)를 바탕으로 했습니다.

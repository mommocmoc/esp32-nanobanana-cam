# 번들 라이브러리

이 폴더의 3개를 Arduino 라이브러리 폴더로 **복사**하면 바로 빌드됩니다.
저장소를 내려받은 그대로 쓸 수 있도록 검증된 버전만 담았습니다.

| 라이브러리 | 버전 | 라이선스 | 동봉 |
|---|---|---|---|
| lvgl | 8.4.0 | MIT | O |
| GFX Library for Arduino | 1.6.7 | BSD (Adafruit 파생) | O |
| OneButton | 2.6.1 | BSD-3-Clause | O |
| bsp_cst816 (터치) | - | 명시 없음 | **X - 직접 받으세요** |

## bsp_cst816 은 직접 받아야 합니다

터치 드라이버는 Waveshare 데모 코드인데 **라이선스가 명시돼 있지 않아** 재배포하지
않습니다. 아래에서 받아 나머지와 같은 위치에 넣으세요.

1. [Waveshare ESP32-S3-Touch-LCD-2 위키](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-2) 에서
   **Demo codes** (Arduino 예제 묶음) 를 내려받습니다
2. 압축을 풀고 `Arduino/libraries/bsp_cst816` 폴더를 통째로 복사합니다
3. 아래 "설치" 항목의 위치에 붙여넣습니다 (파일 2개, 8KB)

이 폴더가 없으면 `bsp_cst816.h: No such file or directory` 로 컴파일이 멈춥니다.

## 설치

동봉된 3개는 스크립트로 설치합니다 (bsp_cst816 은 위 안내대로 직접 넣으세요).

**macOS / Linux** — 저장소 폴더에서:

```bash
./install_libraries.sh
```

**Windows** — 저장소 폴더에서 `install_libraries.bat` 을 더블클릭하세요.

**직접 복사해도 됩니다.** 이 폴더 안의 3개를 아래 위치에 넣으면 됩니다:

| OS | 붙여넣을 위치 |
|---|---|
| macOS | `~/Documents/Arduino/libraries/` |
| Windows | `C:\Users\<사용자명>\Documents\Arduino\libraries\` |
| Linux | `~/Arduino/libraries/` |

복사한 뒤 **Arduino IDE를 껐다 켜세요.**

## 원본에서 덜어낸 것

저장소 용량을 줄이려고 빌드에 쓰이지 않는 파일을 뺐습니다 (184MB → 14MB).

- lvgl: `demos/`, `examples/`, `docs/`, `tests/`, 폰트 원본(.ttf/.woff)
- GFX: `examples/`, 대용량 CJK 폰트 헤더 (`u8g2_font_*`)

원본이 필요하면 아래에서 받으세요.

- lvgl 8.4.0 — https://github.com/lvgl/lvgl/releases/tag/v8.4.0
- GFX Library for Arduino — https://github.com/moononournation/Arduino_GFX

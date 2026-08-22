#!/usr/bin/env bash
# 번들 라이브러리를 Arduino 라이브러리 폴더로 복사합니다.
set -e
cd "$(dirname "$0")"

if [ -d "$HOME/Documents/Arduino/libraries" ]; then
  DEST="$HOME/Documents/Arduino/libraries"      # macOS / Windows(Git Bash)
elif [ -d "$HOME/Arduino/libraries" ]; then
  DEST="$HOME/Arduino/libraries"                # Linux
else
  DEST="$HOME/Documents/Arduino/libraries"
  mkdir -p "$DEST"
fi

echo "설치 위치: $DEST"
for LIB in lvgl GFX_Library_for_Arduino bsp_cst816; do
  if [ -d "$DEST/$LIB" ]; then
    echo "  [백업] $LIB -> $LIB.backup"
    rm -rf "$DEST/$LIB.backup"
    mv "$DEST/$LIB" "$DEST/$LIB.backup"
  fi
  cp -R "libraries/$LIB" "$DEST/$LIB"
  echo "  [설치] $LIB"
done

echo ""
echo "완료. Arduino IDE 를 껐다 켜세요."
echo "이미 다른 버전이 있었다면 .backup 으로 남겨 두었습니다."

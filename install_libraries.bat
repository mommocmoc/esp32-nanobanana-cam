@echo off
chcp 65001 >nul
cd /d "%~dp0"
set DEST=%USERPROFILE%\Documents\Arduino\libraries
echo 설치 위치: %DEST%
if not exist "%DEST%" mkdir "%DEST%"

for %%L in (lvgl GFX_Library_for_Arduino bsp_cst816) do (
  if exist "%DEST%\%%L" (
    echo   [백업] %%L -^> %%L.backup
    if exist "%DEST%\%%L.backup" rmdir /s /q "%DEST%\%%L.backup"
    move "%DEST%\%%L" "%DEST%\%%L.backup" >nul
  )
  xcopy "libraries\%%L" "%DEST%\%%L" /E /I /Q >nul
  echo   [설치] %%L
)

echo.
echo 완료. Arduino IDE 를 껐다 켜세요.
pause

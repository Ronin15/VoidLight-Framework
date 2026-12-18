@echo off
:: Copyright (c) 2025 Hammer Forged Games, MIT License
set "FOUND_BINARY="
set "VL_ROOT=%~1"
set "VL_NAME=%~2"
if /i not "%VL_NAME:~-4%"==".exe" set "VL_NAME=%VL_NAME%.exe"

for /f "delims=" %%F in ('dir /b /s /a-d /o-d "%VL_ROOT%\bin\%VL_NAME%" 2^>nul') do (
    if not defined FOUND_BINARY (
        echo %%~dpF.| findstr /i /c:"\bin\debug\." /c:"\bin\release\." /c:"\bin\profile\." /c:"\bin\releasesafe\." >nul
        if not errorlevel 1 set "FOUND_BINARY=%%F"
    )
)

if not defined FOUND_BINARY (
    echo Executable not found: %~2
    exit /b 1
)
exit /b 0

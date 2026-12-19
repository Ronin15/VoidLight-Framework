@echo off
:: Copyright (c) 2025 Hammer Forged Games, MIT License
set "FOUND_BINARY="
set "VL_ROOT=%~1"
set "VL_NAME=%~2"
if /i not "%VL_NAME:~-4%"==".exe" set "VL_NAME=%VL_NAME%.exe"

for /f "usebackq delims=" %%F in (`powershell -NoProfile -ExecutionPolicy Bypass -Command "$best = $null; foreach ($dir in @('debug','release','profile','releasesafe')) { $path = Join-Path $env:VL_ROOT ('bin\' + $dir + '\' + $env:VL_NAME); if (Test-Path -LiteralPath $path) { $item = Get-Item -LiteralPath $path; if ($null -eq $best -or $item.LastWriteTimeUtc -gt $best.LastWriteTimeUtc) { $best = $item } } }; if ($null -ne $best) { $best.FullName }"`) do (
    set "FOUND_BINARY=%%F"
)

if not defined FOUND_BINARY (
    echo Executable not found: %~2
    exit /b 1
)
exit /b 0

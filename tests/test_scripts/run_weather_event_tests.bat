@echo off
rem Weather Event Test Runner
rem Copyright 2025 Hammer Forged Games

setlocal enabledelayedexpansion

rem Navigate to script directory for correct relative paths
cd /d "%~dp0"

rem Enable ANSI escape sequences (Windows 10+)
for /F %%a in ('echo prompt $E ^| cmd') do set "ESC=%%a"
rem Color codes for Windows
set "RED=%ESC%[91m"
set "GREEN=%ESC%[92m"
set "YELLOW=%ESC%[93m"
set "BLUE=%ESC%[94m"
set "NC=%ESC%[0m"

rem Process command line arguments
set VERBOSE=false

:parse_args
if "%~1"=="" goto done_parsing
if /i "%~1"=="--verbose" (
    set VERBOSE=true
    shift
    goto parse_args
)
if /i "%~1"=="--help" (
    echo Weather Event Test Runner
    echo Usage: run_weather_event_tests.bat [options]
    echo.
    echo Options:
    echo   --verbose      Run tests with verbose output
    echo   --help         Show this help message
    exit /b 0
)
shift
goto parse_args

:done_parsing

echo !BLUE!Running Weather Event Tests!NC!

rem Track overall result
set OVERALL_RESULT=0

call :run_single_test weather_event_tests

goto show_summary

:run_single_test
set test_name=%~1

rem Check if test executable exists
call "%~dp0find_built_binary.bat" "%~dp0..\.." "%test_name%"
if errorlevel 1 exit /b 1
set "TEST_EXECUTABLE=%FOUND_BINARY%"

if not exist "!TEST_EXECUTABLE!" (
call "%~dp0find_built_binary.bat" "%~dp0..\.." "%test_name%"
if errorlevel 1 exit /b 1
set "TEST_EXECUTABLE=%FOUND_BINARY%"

    if not exist "!TEST_EXECUTABLE!" (
        echo !RED!Error: Test executable not found: %test_name%!NC!
        set OVERALL_RESULT=1
        goto :eof
    )
)

rem Set test options
set TEST_OPTS=--log_level=test_suite --catch_system_errors=no
if "%VERBOSE%"=="true" (
    set TEST_OPTS=--log_level=all --report_level=detailed
)

rem Create test results directory
if not exist "..\..\test_results" mkdir "..\..\test_results"

rem Run the test
echo Running %test_name%...
if "%VERBOSE%"=="true" (
    "!TEST_EXECUTABLE!" !TEST_OPTS!
) else (
    "!TEST_EXECUTABLE!" !TEST_OPTS! > "..\..\test_results\%test_name%_output.txt" 2>&1
)

set TEST_RESULT=!ERRORLEVEL!

if !TEST_RESULT! neq 0 (
    echo !RED!%test_name% failed with exit code !TEST_RESULT!!NC!
    set OVERALL_RESULT=1
) else (
    echo !GREEN!%test_name% completed successfully!NC!
)

goto :eof

:show_summary
if !OVERALL_RESULT! neq 0 (
    echo.
    echo !RED!Some weather event tests failed!!NC!
    exit /b 1
) else (
    echo.
    echo !GREEN!All weather event tests completed successfully!!NC!
    exit /b 0
)
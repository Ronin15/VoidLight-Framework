@echo off
rem CollisionManager EDM Integration Test Runner
rem Copyright 2025 Hammer Forged Games

setlocal enabledelayedexpansion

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
    echo !BLUE!CollisionManager EDM Integration Test Runner!NC!
    echo Usage: run_collision_manager_edm_integration_tests.bat [options]
    echo.
    echo Options:
    echo   --verbose      Run tests with verbose output
    echo   --help         Show this help message
    exit /b 0
)
shift
goto parse_args

:done_parsing

echo !BLUE!Running CollisionManager EDM Integration Tests!NC!

rem Track overall result
set OVERALL_RESULT=0

rem Check if test executable exists
call "%~dp0find_built_binary.bat" "%~dp0..\.." "collision_manager_edm_integration_tests"
if errorlevel 1 exit /b 1
set "TEST_EXECUTABLE=%FOUND_BINARY%"

if not exist "!TEST_EXECUTABLE!" (
call "%~dp0find_built_binary.bat" "%~dp0..\.." "collision_manager_edm_integration_tests"
if errorlevel 1 exit /b 1
set "TEST_EXECUTABLE=%FOUND_BINARY%"

    if not exist "!TEST_EXECUTABLE!" (
        echo !RED!Error: Test executable not found: collision_manager_edm_integration_tests!NC!
        exit /b 1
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
echo Running collision_manager_edm_integration_tests...
if "%VERBOSE%"=="true" (
    "!TEST_EXECUTABLE!" !TEST_OPTS!
) else (
    "!TEST_EXECUTABLE!" !TEST_OPTS! > "..\..\test_results\collision_manager_edm_integration_tests_output.txt" 2>&1
)

set TEST_RESULT=!ERRORLEVEL!

if !TEST_RESULT! neq 0 (
    echo !RED!collision_manager_edm_integration_tests failed with exit code !TEST_RESULT!!NC!
    set OVERALL_RESULT=1
) else (
    echo !GREEN!collision_manager_edm_integration_tests completed successfully!NC!
)

rem Show summary
if !OVERALL_RESULT! neq 0 (
    echo.
    echo !RED!CollisionManager EDM Integration tests failed!!NC!
    exit /b 1
) else (
    echo.
    echo !GREEN!All CollisionManager EDM Integration tests completed successfully!!NC!
    exit /b 0
)

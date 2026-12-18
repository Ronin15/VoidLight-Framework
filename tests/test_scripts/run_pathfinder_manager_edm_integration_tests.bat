@echo off
rem PathfinderManager EDM Integration Test Runner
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
    echo !BLUE!PathfinderManager EDM Integration Test Runner!NC!
    echo Usage: run_pathfinder_manager_edm_integration_tests.bat [options]
    echo.
    echo Options:
    echo   --verbose      Run tests with verbose output
    echo   --help         Show this help message
    exit /b 0
)
shift
goto parse_args

:done_parsing

echo !BLUE!Running PathfinderManager EDM Integration Tests!NC!

rem Track overall result
set OVERALL_RESULT=0

rem Check if test executable exists
call "%~dp0find_built_binary.bat" "%~dp0..\.." "pathfinder_manager_edm_integration_tests"
if errorlevel 1 exit /b 1
set "TEST_EXECUTABLE=%FOUND_BINARY%"

if not exist "!TEST_EXECUTABLE!" (
call "%~dp0find_built_binary.bat" "%~dp0..\.." "pathfinder_manager_edm_integration_tests"
if errorlevel 1 exit /b 1
set "TEST_EXECUTABLE=%FOUND_BINARY%"

    if not exist "!TEST_EXECUTABLE!" (
        echo !RED!Error: Test executable not found: pathfinder_manager_edm_integration_tests!NC!
        exit /b 1
    )
)

rem Set test options
set TEST_OPTS=--log_level=test_suite --catch_system_errors=no
if "%VERBOSE%"=="true" (
    set TEST_OPTS=--log_level=all --report_level=detailed
)

rem Create test results directory
if not exist "%~dp0..\..\test_results" mkdir "%~dp0..\..\test_results"

rem Run the test from the project root so resource-relative paths resolve correctly
echo Running pathfinder_manager_edm_integration_tests...
pushd "%~dp0..\.."
if "%VERBOSE%"=="true" (
    "!TEST_EXECUTABLE!" !TEST_OPTS!
) else (
    "!TEST_EXECUTABLE!" !TEST_OPTS! > "%~dp0..\..\test_results\pathfinder_manager_edm_integration_tests_output.txt" 2>&1
)
set TEST_RESULT=!ERRORLEVEL!
popd

if !TEST_RESULT! neq 0 (
    echo !RED!pathfinder_manager_edm_integration_tests failed with exit code !TEST_RESULT!!NC!
    set OVERALL_RESULT=1
) else (
    echo !GREEN!pathfinder_manager_edm_integration_tests completed successfully!NC!
)

rem Show summary
if !OVERALL_RESULT! neq 0 (
    echo.
    echo !RED!PathfinderManager EDM Integration tests failed!!NC!
    exit /b 1
) else (
    echo.
    echo !GREEN!All PathfinderManager EDM Integration tests completed successfully!!NC!
    exit /b 0
)

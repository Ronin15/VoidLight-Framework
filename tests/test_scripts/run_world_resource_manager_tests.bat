@echo off
:: Script to run the WorldResourceManager tests

setlocal EnableDelayedExpansion

:: Enable ANSI escape sequences (Windows 10+)
for /F %%a in ('echo prompt $E ^| cmd') do set "ESC=%%a"
:: Set up colored output
set "RED=%ESC%[91m"
set "GREEN=%ESC%[92m"
set "YELLOW=%ESC%[93m"
set "BLUE=%ESC%[94m"
set "NC=%ESC%[0m"

:: Navigate to script directory
cd /d "%~dp0" 2>nul

:: Process command line arguments
set VERBOSE=false

:parse_args
if "%~1"=="" goto :done_parsing
if /i "%~1"=="--verbose" (
    set VERBOSE=true
    shift
    goto :parse_args
)
if /i "%~1"=="--help" (
    echo !BLUE!WorldResourceManager Test Runner!NC!
    echo Usage: run_world_resource_manager_tests.bat [options]
    echo.
    echo Options:
    echo   --verbose    Run tests with verbose output
    echo   --help       Show this help message
    exit /b 0
)
shift
goto :parse_args

:done_parsing

echo !BLUE!Running WorldResourceManager tests...!NC!

:: Locate test executable
call "%~dp0find_built_binary.bat" "%~dp0..\.." "world_resource_manager_tests"
if errorlevel 1 exit /b 1
set "TEST_EXECUTABLE=%FOUND_BINARY%"

if not exist "!TEST_EXECUTABLE!" (
    echo !RED!Test executable not found: !TEST_EXECUTABLE!!NC!
    exit /b 1
)

:: Create test_results directory if it doesn't exist
if not exist "..\..\test_results" mkdir "..\..\test_results"

:: Set up test environment
set SDL_VIDEODRIVER=dummy

:: Run the test from project root for resource file access
echo !GREEN!Running tests...!NC!
for %%f in ("!TEST_EXECUTABLE!") do set "ABS_TEST_EXECUTABLE=%%~ff"
cd /d "%~dp0..\.."
if "%VERBOSE%"=="true" (
    "!ABS_TEST_EXECUTABLE!" --log_level=all --report_level=detailed
) else (
    "!ABS_TEST_EXECUTABLE!" --log_level=error --report_level=short
)

set TEST_RESULT=!ERRORLEVEL!
cd /d "%~dp0" 2>nul
if !TEST_RESULT! equ 0 (
    echo !GREEN!✓ WorldResourceManager tests passed!!NC!
) else (
    echo !RED!✗ WorldResourceManager tests failed with exit code !TEST_RESULT!!NC!
)

exit /b !TEST_RESULT!
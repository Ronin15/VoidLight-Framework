@echo off
REM Helper script to run Buffer Utilization tests on Windows
setlocal

REM Enable ANSI escape sequences (Windows 10+)
for /F %%a in ('echo prompt $E ^| cmd') do set "ESC=%%a"
REM Set up colored output (basic Windows support)
set "RED=%ESC%[91m"
set "GREEN=%ESC%[92m"
set "YELLOW=%ESC%[93m"
set "BLUE=%ESC%[94m"
set "NC=%ESC%[0m"

REM Process command line arguments
set VERBOSE=false

:parse_args
if "%~1"=="" goto end_parse
if "%~1"=="--verbose" (
    set VERBOSE=true
    shift
    goto parse_args
)
if "%~1"=="--help" (
    echo %BLUE%Buffer Utilization Test Runner%NC%
    echo Usage: run_buffer_utilization_tests.bat [options]
    echo.
    echo Options:
    echo   --verbose    Run tests with verbose output
    echo   --help       Show this help message
    echo.
    echo Description:
    echo   Tests WorkerBudget buffer thread utilization system
    echo   Validates dynamic scaling based on workload thresholds
    echo   Verifies correct allocation on various hardware tiers
    exit /b 0
)
shift
goto parse_args
:end_parse

echo %BLUE%Running Buffer Utilization tests...%NC%

REM Get the directory where this script is located and find project root
set "SCRIPT_DIR=%~dp0"
for %%i in ("%SCRIPT_DIR%..\..") do set "PROJECT_ROOT=%%~fi"

REM Always execute from the script folder so relative paths are stable
pushd "%SCRIPT_DIR%" >nul 2>&1

REM Check if test executable exists
call "%~dp0find_built_binary.bat" "%~dp0..\.." "buffer_utilization_tests"
if errorlevel 1 exit /b 1
set "TEST_EXECUTABLE=%FOUND_BINARY%"

if not exist "%TEST_EXECUTABLE%" (
    echo %RED%Test executable not found at %TEST_EXECUTABLE%%NC%
    exit /b 1
)

REM Run the tests
echo %GREEN%Running WorkerBudget buffer utilization tests...%NC%
echo %BLUE%================================================%NC%

REM Create test_results directory if it doesn't exist
if not exist "%PROJECT_ROOT%\test_results" mkdir "%PROJECT_ROOT%\test_results"
set "OUTPUT_LOG=%PROJECT_ROOT%\test_results\buffer_utilization_test_output.txt"

REM Run with appropriate options
if "%VERBOSE%"=="true" (
    "%TEST_EXECUTABLE%" --log_level=all > "%OUTPUT_LOG%" 2>&1
) else (
    "%TEST_EXECUTABLE%" > "%OUTPUT_LOG%" 2>&1
)

set TEST_RESULT=%ERRORLEVEL%
echo %BLUE%================================================%NC%

REM Save test results
echo %YELLOW%Saving test results and allocation metrics...%NC%
if exist "%OUTPUT_LOG%" (
    type "%OUTPUT_LOG%"
)

REM Report test results
if %TEST_RESULT% equ 0 (
    echo %GREEN%All buffer utilization tests passed!%NC%
    echo %BLUE%Buffer thread system working correctly across all hardware tiers%NC%
) else (
    echo %RED%Tests failed with exit code %TEST_RESULT%. Please check the output above.%NC%
    echo %YELLOW%Check saved results in test_results\ directory for detailed analysis%NC%
)

popd >nul 2>&1
exit /b %TEST_RESULT%

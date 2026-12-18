@echo off
:: Script to run BackgroundSimulationManager benchmarks
:: Times mixed middle / far tracked / far anonymous coarse-step load,
:: production frame dt, middle-band processed count, far cadence,
:: threading threshold detection, and WorkerBudget adaptive tuning

setlocal EnableDelayedExpansion

set "SCRIPT_DIR=%~dp0"
set "PROJECT_DIR=%SCRIPT_DIR%..\.."
set "VERBOSE=false"

:parse_args
if "%~1"=="" goto :done_parsing
if /i "%~1"=="--verbose" set "VERBOSE=true"& shift& goto :parse_args
if /i "%~1"=="--help" (
    echo BackgroundSimulationManager Benchmark
    echo Usage: run_background_simulation_manager_benchmark.bat [--verbose] [--help]
    echo.
    echo Options:
    echo   --verbose    Run benchmarks with verbose output
    echo   --help       Show this help message
    echo.
    echo Benchmark Coverage:
    echo   - Forced coarse-step scaling: mixed middle / far tracked / far anonymous, 100 to 10,000 including 256
    echo   - Production frame scaling: same mixed counts at dt=1/60
    echo   - Middle-band processed count: middle-only 1000 and 5000
    echo   - Far cadence: tracked individuals advance, anonymous far creatures freeze
    echo   - Threading Threshold: SystemType::BackgroundSim crossover detection
    echo   - Adaptive Tuning: WorkerBudget BackgroundSim batch sizing and throughput tracking
    echo.
    echo Estimated Runtime: 5-8 minutes
    exit /b 0
)
shift
goto :parse_args

:done_parsing

cd /d "%SCRIPT_DIR%" 2>nul

set "BENCHMARK_EXEC=%PROJECT_DIR%\bin\debug\background_simulation_manager_benchmark.exe"

if not exist "!BENCHMARK_EXEC!" (
    echo Error: Benchmark executable not found: !BENCHMARK_EXEC!
    echo Make sure you have built the project with tests enabled.
    echo Run: cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug ^&^& ninja -C build
    exit /b 1
)

if not exist "%PROJECT_DIR%\test_results" mkdir "%PROJECT_DIR%\test_results"
set "OUTPUT_FILE=%PROJECT_DIR%\test_results\background_simulation_benchmark_output.txt"

echo ======================================================
echo      BackgroundSimulationManager Benchmark
echo ======================================================
echo Timing mixed middle-band and far-band coarse-step load
echo Running BackgroundSimulationManager benchmarks...

if "!VERBOSE!"=="true" (
    "!BENCHMARK_EXEC!" --log_level=all
    set RESULT=!ERRORLEVEL!
) else (
    "!BENCHMARK_EXEC!" --log_level=test_suite > "!OUTPUT_FILE!" 2>&1
    set RESULT=!ERRORLEVEL!
)

echo.
echo ======================================================
if !RESULT! equ 0 (
    echo All BackgroundSimulationManager benchmarks completed successfully!
    echo.
    echo Benchmark Coverage:
    echo   [OK] Forced coarse-step scaling ^(mixed 100-10K, including 256^)
    echo   [OK] Production frame scaling ^(dt=1/60^)
    echo   [OK] Middle-band processed count
    echo   [OK] Far cadence ^(tracked advance, anonymous freeze^)
    echo   [OK] Threading Threshold Detection ^(SystemType::BackgroundSim^)
    echo   [OK] WorkerBudget Adaptive Tuning ^(SystemType::BackgroundSim^)
    echo.
    echo Performance Targets:
    echo   * Forced coarse-step rows are dt=0.1, not a frame
    echo   * Frame-scaling rows are production dt=1/60
    echo   * Middle-band processed count equals the middle-band population
    echo   * Far tracked individuals advance; anonymous far creatures stay frozen
    echo   * Batch sizing convergence verified
    echo   * Throughput tracking active
    echo   * The script does not fail on elapsed time
) else (
    echo Some benchmarks failed or encountered issues
    echo Check the detailed results in: !OUTPUT_FILE!
)
echo.
echo Results saved to: !OUTPUT_FILE!
echo ======================================================

exit /b !RESULT!

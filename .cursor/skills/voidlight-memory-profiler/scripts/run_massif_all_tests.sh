#!/bin/bash

# VoidLight-Framework Memory Profiler - Run Massif on All Tests
# Part of voidlight-memory-profiler skill

set -e

# Configuration
BASE_DIR="${BASE_DIR:-$(pwd)}"
OUTPUT_DIR="${OUTPUT_DIR:-$BASE_DIR/test_results/memory_profiles}"
TEST_DIR="${TEST_DIR:-}"

# Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

# Usage
if [ "$1" = "-h" ] || [ "$1" = "--help" ]; then
    cat << EOF
Usage: $0 [OPTIONS]

Run valgrind massif on all VoidLight-Framework *tests executables
(device-dependent gpu_* tests are skipped). Slow: expect tens of minutes.

OPTIONS:
    -h, --help          Show this help message
    -o, --output DIR    Output directory (default: test_results/memory_profiles)
    -t, --tests DIR     Test executables directory (default: newest under bin/{debug,release,profile,releasesafe})
    -v, --verbose       Verbose output

ENVIRONMENT:
    BASE_DIR            Project root directory
    OUTPUT_DIR          Where to save massif outputs
    TEST_DIR            Where to find test executables

EXAMPLES:
    # Run all tests with defaults
    $0

    # Specify custom output
    $0 --output test_results/memory_profiles

    # Verbose mode
    $0 --verbose
EOF
    exit 0
fi

# Parse arguments
VERBOSE=0
while [[ $# -gt 0 ]]; do
    case $1 in
        -o|--output)
            OUTPUT_DIR="$2"
            shift 2
            ;;
        -t|--tests)
            TEST_DIR="$2"
            shift 2
            ;;
        -v|--verbose)
            VERBOSE=1
            shift
            ;;
        *)
            echo "Unknown option: $1"
            echo "Use -h or --help for usage information"
            exit 1
            ;;
    esac
done

# valgrind/ms_print are Linux-only. AGENTS.md ("Sanitizers") documents the
# AddressSanitizer build used where valgrind is unavailable.
if ! command -v valgrind >/dev/null 2>&1; then
    echo -e "${RED}Error: valgrind not found (unavailable on macOS/darwin).${NC}"
    echo -e "${YELLOW}massif requires valgrind. Use the AddressSanitizer build from AGENTS.md instead:${NC}"
    echo '  cmake -B build/ -G Ninja -DCMAKE_BUILD_TYPE=Debug \'
    echo '    -DCMAKE_CXX_FLAGS="-D_GLIBCXX_DEBUG -fsanitize=address -fno-omit-frame-pointer -g" \'
    echo '    -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address" -DUSE_MOLD_LINKER=OFF && ninja -C build'
    exit 1
fi

if [ -n "$TEST_DIR" ] && [ ! -d "$TEST_DIR" ]; then
    echo -e "${RED}Error: Test directory not found: $TEST_DIR${NC}"
    exit 1
fi

# Create output directory
mkdir -p "$OUTPUT_DIR"

# Find all test executables
# GPU/device tests need a display/device and produce driver noise under
# valgrind (tests/valgrind/README.md) - profile those manually if needed.
source "$BASE_DIR/tests/test_scripts/find_built_binary.sh"

if [ -n "$TEST_DIR" ]; then
    mapfile -t TEST_EXECUTABLES < <(find "$TEST_DIR" -maxdepth 1 -name "*tests" ! -name 'gpu_*' -type f -executable | sort)
else
    declare -A seen=()
    names=()
    for dir in debug release profile releasesafe; do
        [ -d "$BASE_DIR/bin/$dir" ] || continue
        while IFS= read -r path; do
            name="$(basename "$path")"
            if [ -z "${seen[$name]:-}" ]; then
                seen[$name]=1
                names+=("$name")
            fi
        done < <(find "$BASE_DIR/bin/$dir" -maxdepth 1 -name "*tests" ! -name 'gpu_*' -type f -executable)
    done
    TEST_EXECUTABLES=()
    if [ ${#names[@]} -gt 0 ]; then
        mapfile -t names < <(printf '%s\n' "${names[@]}" | sort)
        for name in "${names[@]}"; do
            TEST_EXECUTABLES+=("$(find_built_binary "$BASE_DIR" "$name")")
        done
    fi
fi

if [ ${#TEST_EXECUTABLES[@]} -eq 0 ]; then
    echo -e "${RED}Error: No test executables found${NC}"
    exit 1
fi

TOTAL_TESTS=${#TEST_EXECUTABLES[@]}
CURRENT=0
FAILED=0
START_TIME=$(date +%s)

echo "=========================================="
echo "VoidLight-Framework Memory Profiler"
echo "=========================================="
if [ -n "$TEST_DIR" ]; then
    echo "Test directory: $TEST_DIR"
else
    echo "Test directory: newest under bin/{debug,release,profile,releasesafe}"
fi
echo "Output directory: $OUTPUT_DIR"
echo "Total tests: $TOTAL_TESTS"
echo "Started: $(date)"
echo "=========================================="
echo ""

# Run massif on each test
for TEST_PATH in "${TEST_EXECUTABLES[@]}"; do
    CURRENT=$((CURRENT + 1))
    TEST_NAME=$(basename "$TEST_PATH")

    # Progress calculation
    PERCENT=$((CURRENT * 100 / TOTAL_TESTS))
    ELAPSED=$(($(date +%s) - START_TIME))

    if [ $CURRENT -gt 1 ]; then
        AVG_TIME=$((ELAPSED / (CURRENT - 1)))
        REMAINING=$(( (TOTAL_TESTS - CURRENT) * AVG_TIME ))
        TIME_INFO="Elapsed: ${ELAPSED}s | Est. remaining: ${REMAINING}s"
    else
        TIME_INFO="Starting..."
    fi

    echo -e "${GREEN}[$CURRENT/$TOTAL_TESTS - $PERCENT%]${NC} $TEST_NAME"
    echo "  $TIME_INFO"

    # Run massif. Test the command directly: under `set -e` a bare failing
    # command would abort the whole loop before any `$?` check ran.
    MASSIF_ARGS=(
        --tool=massif
        --massif-out-file="$OUTPUT_DIR/${TEST_NAME}_massif.out"
        --time-unit=ms
        --detailed-freq=1
        --max-snapshots=100
        --threshold=0.1
    )
    if [ $VERBOSE -eq 1 ]; then
        RUN_OK=0
        valgrind "${MASSIF_ARGS[@]}" "$TEST_PATH" --log_level=test_suite || RUN_OK=$?
    else
        RUN_OK=0
        valgrind "${MASSIF_ARGS[@]}" "$TEST_PATH" --log_level=test_suite \
            > "$OUTPUT_DIR/${TEST_NAME}_run.log" 2>&1 || RUN_OK=$?
    fi

    if [ $RUN_OK -eq 0 ]; then
        # Generate text report
        ms_print "$OUTPUT_DIR/${TEST_NAME}_massif.out" > "$OUTPUT_DIR/${TEST_NAME}_massif_report.txt" 2>&1
        echo -e "  ${GREEN}✅ Complete${NC}"
    else
        echo -e "  ${RED}❌ Failed (exit $RUN_OK)${NC}"
        FAILED=$((FAILED + 1))
    fi

    echo ""
done

END_TIME=$(date +%s)
TOTAL_TIME=$((END_TIME - START_TIME))

echo "=========================================="
echo "Memory Profiling Complete"
echo "=========================================="
echo "Tests profiled: $((TOTAL_TESTS - FAILED))/$TOTAL_TESTS"
echo "Failed: $FAILED"
echo "Total time: ${TOTAL_TIME}s ($((TOTAL_TIME / 60))m $((TOTAL_TIME % 60))s)"
echo "Output: $OUTPUT_DIR"
echo "=========================================="

if [ $FAILED -eq 0 ]; then
    echo -e "${GREEN}✅ All tests profiled successfully${NC}"
    exit 0
else
    echo -e "${YELLOW}⚠️  $FAILED test(s) failed${NC}"
    exit 1
fi

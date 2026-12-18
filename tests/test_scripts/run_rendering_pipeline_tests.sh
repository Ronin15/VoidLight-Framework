#!/bin/bash
# Script to run the Rendering Pipeline Tests
# Copyright (c) 2025 Hammer Forged Games, MIT License

GREEN='\033[0;32m'
YELLOW='\033[1;33m'
RED='\033[0;31m'
NC='\033[0m'

echo -e "${YELLOW}Running Rendering Pipeline Tests...${NC}"

VERBOSE=false

while [[ $# -gt 0 ]]; do
  case $1 in
    --verbose) VERBOSE=true; shift ;;
    --help)
      echo "Usage: $0 [--verbose] [--help]"
      exit 0
      ;;
    *) echo "Unknown option: $1"; exit 1 ;;
  esac
done

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
source "${SCRIPT_DIR}/find_built_binary.sh"

  TEST_EXECUTABLE="$(find_built_binary "$PROJECT_ROOT" "rendering_pipeline_tests")" || exit 1

mkdir -p "$PROJECT_ROOT/test_results"
OUTPUT_FILE="$PROJECT_ROOT/test_results/rendering_pipeline_tests_output.txt"

TEST_OPTS="--log_level=all --catch_system_errors=no"
if [ "$VERBOSE" = true ]; then
  TEST_OPTS="$TEST_OPTS --report_level=detailed"
fi

"$TEST_EXECUTABLE" $TEST_OPTS 2>&1 | tee "$OUTPUT_FILE"
TEST_RESULT=${PIPESTATUS[0]}

if [ $TEST_RESULT -ne 0 ] || grep -Eq '\*\*\* [0-9]+ failures detected|[0-9]+ test cases out of [0-9]+ failed|fatal error' "$OUTPUT_FILE"; then
  echo -e "${RED}❌ Some tests failed! See $OUTPUT_FILE for details.${NC}"
  exit 1
else
  echo -e "${GREEN}✅ All Rendering Pipeline tests passed!${NC}"
  exit 0
fi

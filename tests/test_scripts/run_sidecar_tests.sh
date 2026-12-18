#!/bin/bash
# Script to run sidecar storage and integration tests
# Copyright (c) 2025 Hammer Forged Games, MIT License

GREEN='\033[0;32m'
YELLOW='\033[1;33m'
RED='\033[0;31m'
NC='\033[0m'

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

TEST_EXECUTABLES=(
  "sparse_sidecar_tests"
  "knockback_sidecar_tests"
)

mkdir -p "$PROJECT_ROOT/test_results"

TEST_OPTS="--catch_system_errors=no"
if [ "$VERBOSE" = true ]; then
  TEST_OPTS="$TEST_OPTS --log_level=all --report_level=detailed"
else
  TEST_OPTS="$TEST_OPTS --report_level=short"
fi

FINAL_RESULT=0
echo -e "${YELLOW}Running sidecar tests...${NC}"

for EXEC in "${TEST_EXECUTABLES[@]}"; do
  TEST_EXECUTABLE="$(find_built_binary "$PROJECT_ROOT" "$EXEC")" || exit 1
  OUTPUT_FILE="$PROJECT_ROOT/test_results/${EXEC}_output.txt"

  "$TEST_EXECUTABLE" $TEST_OPTS 2>&1 | tee "$OUTPUT_FILE"
  TEST_RESULT=${PIPESTATUS[0]}

  if [ $TEST_RESULT -ne 0 ] || grep -q "failure\|test cases failed\|fatal error" "$OUTPUT_FILE"; then
    echo -e "${RED}❌ Some tests failed in $EXEC! See $OUTPUT_FILE for details.${NC}"
    FINAL_RESULT=1
  else
    echo -e "${GREEN}✅ $EXEC passed!${NC}"
  fi
done

exit $FINAL_RESULT

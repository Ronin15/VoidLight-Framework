#!/bin/bash

# Helper script to run SaveGameManager tests

# Set up colored output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[0;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

# Process command line arguments
VERBOSE=false
TEST_FILTER=""

for arg in "$@"; do
  case $arg in
    --verbose)
      VERBOSE=true
      shift
      ;;
    --help)
      echo -e "${BLUE}SaveGameManager Test Runner${NC}"
      echo -e "Usage: ./run_save_tests.sh [options]"
      echo -e "\nOptions:"
      echo -e "  --verbose    Run tests with verbose output"
      echo -e "  --save-test  Run only save/load tests"
      echo -e "  --slot-test  Run only slot operations tests"
      echo -e "  --error-test Run only error handling tests"
      echo -e "  --serialization-test Run only new serialization system tests"
      echo -e "  --performance-test Run only performance comparison tests"
      echo -e "  --integration-test Run only BinarySerializer integration tests"
      echo -e "  --help       Show this help message"
      exit 0
      ;;
    --save-test)
      TEST_FILTER="--run_test=TestSaveAndLoad"
      shift
      ;;
    --slot-test)
      TEST_FILTER="--run_test=TestSlotOperations"
      shift
      ;;
    --error-test)
      TEST_FILTER="--run_test=TestErrorHandling"
      shift
      ;;
    --serialization-test)
      TEST_FILTER="--run_test=TestNewSerializationSystem"
      shift
      ;;
    --performance-test)
      TEST_FILTER="--run_test=TestPerformanceComparison"
      shift
      ;;
    --integration-test)
      TEST_FILTER="--run_test=TestBinarySerializerIntegration"
      shift
      ;;
  esac
done

echo -e "${BLUE}Running SaveGameManager tests...${NC}"

# Get the directory where this script is located and find project root
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
source "${SCRIPT_DIR}/find_built_binary.sh"

# Create test_data directory if it doesn't exist with user feedback
if [ ! -d "$PROJECT_ROOT/tests/test_data" ]; then
  echo -e "${YELLOW}Creating missing test_data directory...${NC}"
  mkdir -p "$PROJECT_ROOT/tests/test_data"
  if [ -d "$PROJECT_ROOT/tests/test_data" ]; then
    echo -e "${GREEN}test_data directory created successfully${NC}"
  else
    echo -e "${RED}Failed to create test_data directory${NC}"
    exit 1
  fi
else
  echo -e "${GREEN}test_data directory already exists${NC}"
fi

TEST_EXECUTABLE="$(find_built_binary "$PROJECT_ROOT" "save_manager_tests")" || exit 1

# Run the tests
echo -e "${GREEN}Running tests...${NC}"
echo -e "${BLUE}====================================${NC}"

# Change to project root directory before running tests
cd "$PROJECT_ROOT"

# Run with appropriate options
if [ "$VERBOSE" = true ]; then
  "$TEST_EXECUTABLE" $TEST_FILTER --log_level=all 2>&1 | tee "$PROJECT_ROOT/test_output.log"
else
  "$TEST_EXECUTABLE" $TEST_FILTER 2>&1 | tee "$PROJECT_ROOT/test_output.log"
fi

TEST_RESULT=${PIPESTATUS[0]}
echo -e "${BLUE}====================================${NC}"

# Create test_results directory if it doesn't exist
mkdir -p "$PROJECT_ROOT/test_results"

# Save test results with timestamp
TIMESTAMP=$(date +"%Y%m%d_%H%M%S")
cp "$PROJECT_ROOT/test_output.log" "$PROJECT_ROOT/test_results/save_manager_test_output_${TIMESTAMP}.txt"
# Also save to the standard location for compatibility
cp "$PROJECT_ROOT/test_output.log" "$PROJECT_ROOT/test_results/save_manager_test_output.txt"

# Extract performance metrics, BinarySerializer test info and test cases run
echo -e "${YELLOW}Saving test results...${NC}"
grep -E "time:|performance|microseconds|BinarySerializer|serialization|New serialization system|Binary writer/reader" "$PROJECT_ROOT/test_output.log" > "$PROJECT_ROOT/test_results/save_manager_performance_metrics.txt" || true

# Extract test cases that were run
echo -e "\n=== Test Cases Executed ===" > "$PROJECT_ROOT/test_results/save_manager_test_cases.txt"
grep -E "Entering test case|Test case.*passed" "$PROJECT_ROOT/test_output.log" >> "$PROJECT_ROOT/test_results/save_manager_test_cases.txt" || true

# Extract just the test case names for easy reporting
grep -E "Entering test case" "$PROJECT_ROOT/test_output.log" | sed 's/.*Entering test case "\([^"]*\)".*/\1/' > "$PROJECT_ROOT/test_results/save_manager_test_cases_run.txt" || true

# Clean up temporary file
rm "$PROJECT_ROOT/test_output.log"

# Report test results
if [ $TEST_RESULT -eq 0 ]; then
  echo -e "${GREEN}All tests passed!${NC}"
  echo -e "${BLUE}Test results saved to:${NC} test_results/save_manager_test_output_${TIMESTAMP}.txt"
  
  # Print summary of test cases run
  echo -e "\n${BLUE}Test Cases Run:${NC}"
  if [ -f "$PROJECT_ROOT/test_results/save_manager_test_cases_run.txt" ] && [ -s "$PROJECT_ROOT/test_results/save_manager_test_cases_run.txt" ]; then
    while read -r testcase; do
      echo -e "  - ${testcase}"
    done < "$PROJECT_ROOT/test_results/save_manager_test_cases_run.txt"
  else
    echo -e "${YELLOW}  No test case details found.${NC}"
  fi
else
  echo -e "${RED}Some tests failed. Please check the output above.${NC}"
  echo -e "${YELLOW}Test results saved to:${NC} test_results/save_manager_test_output_${TIMESTAMP}.txt"
  
  # Print a summary of failed tests if available
  echo -e "\n${YELLOW}Failed Test Summary:${NC}"
  grep -E "FAILED|ASSERT" "$PROJECT_ROOT/test_results/save_manager_test_output.txt" || echo -e "${YELLOW}No specific failure details found.${NC}"
  
  # Print summary of test cases run
  echo -e "\n${BLUE}Test Cases Run:${NC}"
  if [ -f "$PROJECT_ROOT/test_results/save_manager_test_cases_run.txt" ] && [ -s "$PROJECT_ROOT/test_results/save_manager_test_cases_run.txt" ]; then
    while read -r testcase; do
      echo -e "  - ${testcase}"
    done < "$PROJECT_ROOT/test_results/save_manager_test_cases_run.txt"
  else
    echo -e "${YELLOW}  No test case details found.${NC}"
  fi
fi

exit $TEST_RESULT
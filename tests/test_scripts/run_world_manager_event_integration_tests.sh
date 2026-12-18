#!/bin/bash

# Script to run the WorldManager event integration tests

# Set up colored output
RED='\033[0;31m'
GREEN='\033[0;32m'
NC='\033[0m' # No Color

# Directory where this script is located
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/find_built_binary.sh"

# Path to the test executable
TEST_EXECUTABLE="$(find_built_binary "$PROJECT_ROOT" "world_manager_event_integration_tests")" || exit 1

# Check if the test executable exists

# Run the test
$TEST_EXECUTABLE

#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

BUILD_DIR="$PROJECT_ROOT/build-tests/velib"

cmake -S "$PROJECT_ROOT/velib/tests" -B "$BUILD_DIR" -DENABLE_COVERAGE=ON

cmake --build "$BUILD_DIR" --parallel

lcov --zerocounters --directory "$BUILD_DIR" --quiet

# Extra arguments are forwarded, e.g. --gtest_filter='PowerGuardTest.write*'
"$BUILD_DIR/powerguard-tests" "$@"

lcov --capture --directory "$BUILD_DIR" --output-file "$BUILD_DIR/coverage.info" --rc branch_coverage=1 --include '*/velib/src/powerguard*.c' --ignore-errors inconsistent,unsupported,format --quiet

lcov --summary "$BUILD_DIR/coverage.info" --rc branch_coverage=1

if [[ "${WITH_HTML_COVERAGE-0}" == "1" ]]; then
    genhtml "$BUILD_DIR/coverage.info" --output-directory "$PROJECT_ROOT/coverage/velib" --ignore-errors empty,inconsistent,unsupported --branch-coverage --quiet
    echo "HTML report: $PROJECT_ROOT/coverage/velib/index.html"
fi

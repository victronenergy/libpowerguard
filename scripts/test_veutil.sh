#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

BUILD_DIR="$PROJECT_ROOT/build-tests/veutil"

mkdir -p "$BUILD_DIR"

cd "$BUILD_DIR"

qmake6 "$PROJECT_ROOT/veutil/tests/tests.pro"

make -C "$BUILD_DIR" -j"$(nproc)"

lcov --zerocounters --directory "$BUILD_DIR" --quiet

# Extra arguments are forwarded, e.g. --gtest_filter='PowerGuardTest.Write*'
"$BUILD_DIR/powerguard-tests" "$@"

lcov --capture --directory "$BUILD_DIR" --output-file "$BUILD_DIR/coverage.info" --rc branch_coverage=1 --filter branch --include '*/veutil/src/powerguard*.cpp' --ignore-errors inconsistent,unsupported,format --quiet

lcov --summary "$BUILD_DIR/coverage.info" --rc branch_coverage=1

if [[ "${WITH_HTML_COVERAGE-0}" == "1" ]]; then
    genhtml "$BUILD_DIR/coverage.info" --output-directory "$PROJECT_ROOT/coverage/veutil" --ignore-errors empty,inconsistent,unsupported --branch-coverage --demangle-cpp --quiet
    echo "HTML report: $PROJECT_ROOT/coverage/veutil/index.html"
fi

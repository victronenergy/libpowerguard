#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

BUILD_DIR="$PROJECT_ROOT/build-tests/aiovelib"

# Needs dbus-fast (or dbus-next) and coverage, e.g. PYTHON=~/venv/bin/python
PYTHON="${PYTHON:-python3}"

mkdir -p "$BUILD_DIR"

export COVERAGE_FILE="$BUILD_DIR/.coverage"

# The tests use a real aiovelib Service, run them on a throwaway session bus
# Extra arguments are forwarded, e.g. -k write
dbus-run-session -- "$PYTHON" -m coverage run --branch --include='*/aiovelib/powerguard*.py' \
    -m unittest discover -s "$PROJECT_ROOT/aiovelib/tests" "$@"

"$PYTHON" -m coverage report --show-missing

if [[ "${WITH_HTML_COVERAGE-0}" == "1" ]]; then
    "$PYTHON" -m coverage html --directory "$PROJECT_ROOT/coverage/aiovelib" --quiet
    echo "HTML report: $PROJECT_ROOT/coverage/aiovelib/index.html"
fi

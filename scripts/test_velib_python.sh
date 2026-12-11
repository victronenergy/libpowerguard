#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

BUILD_DIR="$PROJECT_ROOT/build-tests/velib_python"

# Needs dbus-python, PyGObject and coverage, e.g. PYTHON=~/venv/bin/python
PYTHON="${PYTHON:-python3}"

mkdir -p "$BUILD_DIR"

export COVERAGE_FILE="$BUILD_DIR/.coverage"

# The tests use a real VeDbusService, run them on a throwaway session bus
# Extra arguments are forwarded, e.g. -k write
dbus-run-session -- "$PYTHON" -m coverage run --branch --include='*/velib_python/powerguard*.py' \
    -m unittest discover -s "$PROJECT_ROOT/velib_python/tests" "$@"

"$PYTHON" -m coverage report --show-missing

if [[ "${WITH_HTML_COVERAGE-0}" == "1" ]]; then
    "$PYTHON" -m coverage html --directory "$PROJECT_ROOT/coverage/velib_python" --quiet
    echo "HTML report: $PROJECT_ROOT/coverage/velib_python/index.html"
fi

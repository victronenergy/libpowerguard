#!/bin/bash

# fff.h is vendored, keep it as upstream
echo "Checking code formatting..."
find ./velib ./veutil \( -name "*.h" -o -name "*.c" -o -name "*.cpp" -o -name "*.hpp" \) -not -name "fff.h" | clang-format --dry-run --files=/dev/stdin -Werror

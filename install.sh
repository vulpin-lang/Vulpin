#!/usr/bin/env sh
set -eu
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$SCRIPT_DIR"
PREFIX=${PREFIX:-/usr/local}
BUILD_DIR=${BUILD_DIR:-build}

cmake -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX"
cmake --build "$BUILD_DIR" --config Release
ctest --test-dir "$BUILD_DIR" -C Release --output-on-failure

if [ -w "$PREFIX" ] || [ -w "$(dirname "$PREFIX")" ]; then
    cmake --install "$BUILD_DIR" --prefix "$PREFIX"
elif command -v sudo >/dev/null 2>&1; then
    sudo cmake --install "$BUILD_DIR" --prefix "$PREFIX"
else
    printf 'Build and tests succeeded. Install with elevated permissions:\n' >&2
    printf '  cmake --install "%s" --prefix "%s"\n' "$BUILD_DIR" "$PREFIX" >&2
    exit 1
fi
printf 'Vulpin is installed :) Verify with: vulpin --version\n'

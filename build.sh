#!/usr/bin/env sh
set -eu
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
printf '\nBuilt and tested: build/vulpin (or build/Release/vulpin.exe on Windows)\n'

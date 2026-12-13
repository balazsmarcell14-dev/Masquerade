#!/bin/sh
# Builds ./masquerade on Linux / macOS (g++ 10+ or clang++ 12+).
set -e
cd "$(dirname "$0")"
CXX="${CXX:-$(command -v clang++ || command -v g++)}"
ARCH="-march=native"
# Apple clang on Apple Silicon does not accept -march=native on older versions.
if [ "$(uname -s)" = "Darwin" ] && [ "$(uname -m)" = "arm64" ]; then ARCH="-mcpu=apple-m1"; fi
echo "Building with $CXX..."
"$CXX" -std=c++20 -O3 $ARCH -flto -DNDEBUG -pthread src/*.cpp -o masquerade
echo "Built ./masquerade"

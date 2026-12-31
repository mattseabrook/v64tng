#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
test_dir=$(mktemp -d /tmp/v64tng-engine-tests.XXXXXX)
trap 'rm -rf "$test_dir"' EXIT
"${CXX:-g++}" -std=c++23 -O1 -g -pthread -fsanitize=address,undefined \
    -fno-omit-frame-pointer -Iinclude tests/engine_regressions.cpp tests/headless_log.cpp \
    src/lzss.cpp src/bitmap.cpp src/delta.cpp src/simd_pixels.cpp src/vdx_decode.cpp src/vdx_stream.cpp \
    src/grv_runtime.cpp src/basement.cpp src/rl.cpp src/gjd.cpp src/cell_puzzle.cpp src/assets.cpp \
    -o "$test_dir/engine_regressions"
"$test_dir/engine_regressions" "$test_dir/assets"

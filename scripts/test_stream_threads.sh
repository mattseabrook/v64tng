#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
test_dir=$(mktemp -d /tmp/v64tng-thread-tests.XXXXXX)
trap 'rm -rf "$test_dir"' EXIT
"${CXX:-g++}" -std=c++23 -O1 -g -pthread -fsanitize=thread \
    -fno-omit-frame-pointer -Iinclude tests/stream_stress.cpp tests/headless_log.cpp \
    src/lzss.cpp src/bitmap.cpp src/delta.cpp src/simd_pixels.cpp src/vdx_stream.cpp -o "$test_dir/stream_stress"
"$test_dir/stream_stress"

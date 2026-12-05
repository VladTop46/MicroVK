#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
cxx=${CXX:-g++}
flags=(-std=c++14 -O2 -Iinclude)
for src in microvk simd shader_vm sampler raytrace rt_pipeline; do
    "$cxx" "${flags[@]}" -c "src/$src.cpp" -o "$build/$src.o"
done
for test in tests/*.cpp; do
    name=$(basename "$test" .cpp)
    "$cxx" "${flags[@]}" "$test" "$build/"*.o -o "$build/$name"
    echo "=== $name ==="
    "$build/$name"
done

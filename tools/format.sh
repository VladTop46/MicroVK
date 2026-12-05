#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."

formatter=${CLANG_FORMAT:-clang-format}
args=(-i)
case "${1:-}" in
    "") ;;
    --check) args=(--dry-run --Werror) ;;
    -h|--help)
        echo "Usage: bash tools/format.sh [--check]"
        exit 0
        ;;
    *)
        echo "Usage: bash tools/format.sh [--check]" >&2
        exit 2
        ;;
esac
if (( $# > 1 )); then
    echo "Usage: bash tools/format.sh [--check]" >&2
    exit 2
fi
if ! command -v "$formatter" >/dev/null 2>&1; then
    echo "clang-format is required. Set CLANG_FORMAT to choose its executable." >&2
    exit 1
fi

files=()
for file in src/*.cpp include/*.hpp tests/*.cpp; do
    case "$file" in
        include/model.hpp|include/teto.hpp|include/rt_sphere.hpp) continue ;;
    esac
    files+=("$file")
done
"$formatter" --style=file "${args[@]}" "${files[@]}"

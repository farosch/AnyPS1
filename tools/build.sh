#!/usr/bin/env bash
set -euo pipefail

target="${1:-linux}"
configuration="${2:-Debug}"
skip_tests="${3:-0}"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

verify_args=()
if [[ "${ANYPS1_ALLOW_SYSTEM_TOOLCHAIN:-0}" == "1" ]]; then
    verify_args=(--allow-newer)
fi
python3 "$root/tools/verify_toolchain.py" "${verify_args[@]}"

case "$target" in
    linux) preset_base="linux-clang-lld" ;;
    windows) preset_base="linux-clang-lld" ;;
    *) echo "target must be linux or windows" >&2; exit 2 ;;
esac

if [[ "$configuration" == "Release" ]]; then
    preset="${preset_base}-release"
elif [[ "$configuration" == "Debug" ]]; then
    preset="$preset_base"
else
    echo "configuration must be Debug or Release" >&2
    exit 2
fi

cmake --preset "$preset"
cmake --build --preset "$preset" --parallel
if [[ "$skip_tests" != "1" ]]; then
    if [[ "$target" == "windows" ]]; then
        ctest --preset "$preset" -R '^pe_'
    else
        ctest --preset "$preset"
    fi
fi

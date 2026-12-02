#!/usr/bin/env bash
set -euo pipefail

target="${1:-linux}"
configuration="${2:-Debug}"
skip_tests="${3:-0}"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
image="anyps1-toolchain:18.1.8"

if ! command -v docker >/dev/null 2>&1; then
    echo "docker is required; AnyPS1 does not use host compilers" >&2
    exit 2
fi
if ! docker image inspect "$image" >/dev/null 2>&1; then
    echo "toolchain image $image is missing; run tools/bootstrap.sh" >&2
    exit 2
fi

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

command="python3 tools/verify_toolchain.py && cmake --preset $preset && cmake --build --preset $preset --parallel"
if [[ "$skip_tests" != "1" ]]; then
   if [[ "$target" == "windows" ]]; then
       command+=" && ctest --preset $preset -L windows-target"
   else
       command+=" && ctest --preset $preset"
   fi
fi

docker run --rm \
   --user "$(id -u):$(id -g)" \
   -e HOME=/tmp \
   -v "$root:$root" \
   -w "$root" \
   "$image" \
   bash -lc "$command"

#!/usr/bin/env bash
set -euo pipefail

target="${1:-linux}"
configuration="${2:-Debug}"
skip_tests="${3:-0}"
reconfigure=0
for argument in "${@:4}"; do
    case "$argument" in
        --reconfigure) reconfigure=1 ;;
        *) echo "unknown build argument: $argument" >&2; exit 2 ;;
    esac
done
test_jobs="${ANYPS1_TEST_JOBS:-8}"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
image="anyps1-toolchain:18.1.8"
if [[ ! "$test_jobs" =~ ^[1-9][0-9]*$ ]] || (( test_jobs > 64 )); then
    echo "ANYPS1_TEST_JOBS must be an integer from 1 to 64" >&2
    exit 2
fi

if ! command -v docker >/dev/null 2>&1; then
    echo "docker is required; AnyPS1 does not use host compilers" >&2
    exit 2
fi
"$root/tools/bootstrap.sh" --fast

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

build_directory="$root/build/linux-x64/${configuration,,}"
cache="$build_directory/CMakeCache.txt"
if [[ "$reconfigure" -ne 0 ||
      ! -f "$cache" ||
      "$root/CMakePresets.json" -nt "$cache" ]]; then
    command="cmake --preset $preset && "
else
    command=""
fi
command+="cmake --build --preset $preset --parallel"
if [[ "$skip_tests" != "1" ]]; then
   if [[ "$target" == "windows" ]]; then
       command+=" && ctest --preset $preset -L windows-target --parallel $test_jobs"
   else
       command+=" && ctest --preset $preset --parallel $test_jobs"
   fi
fi

docker run --rm \
   -e HOME=/tmp \
   -v "$root:/work" \
   -w /work \
   "$image" \
   bash -lc "$command"

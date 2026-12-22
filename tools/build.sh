#!/usr/bin/env bash
set -euo pipefail

target="linux"
configuration="Debug"
skip_tests=0
reconfigure=0
relink_package=""
disable_relink_cache=0
relink_jobs="${ANYPS1_RELINK_JOBS:-8}"
while [[ $# -gt 0 ]]; do
    argument="$1"
    shift
    case "$argument" in
        linux|windows) target="$argument" ;;
        Debug|Release) configuration="$argument" ;;
        0|1) skip_tests="$argument" ;;
        --skip-tests) skip_tests=1 ;;
        --reconfigure) reconfigure=1 ;;
        --relink-package)
            [[ $# -gt 0 ]] || {
                echo "--relink-package requires a package path" >&2
                exit 2
            }
            relink_package="$1"
            shift
            ;;
        --disable-relink-cache) disable_relink_cache=1 ;;
        --relink-jobs)
            [[ $# -gt 0 ]] || {
                echo "--relink-jobs requires a job count" >&2
                exit 2
            }
            relink_jobs="$1"
            shift
            ;;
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
if [[ ! "$relink_jobs" =~ ^[1-9][0-9]*$ ]] ||
   (( relink_jobs > 64 )); then
    echo "ANYPS1_RELINK_JOBS/--relink-jobs must be an integer from 1 to 64" >&2
    exit 2
fi
if [[ "$disable_relink_cache" -ne 0 && -z "$relink_package" ]]; then
    echo "--disable-relink-cache requires --relink-package" >&2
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
fingerprint="$(
    cat "$root/.devcontainer/Dockerfile" "$root/tools/toolchain.lock.json" |
        tr -d '\r' | sha256sum | cut -d ' ' -f 1
)"
fingerprint_marker="$build_directory/.toolchain-fingerprint"
toolchain_changed=1
if [[ -f "$fingerprint_marker" ]] &&
   [[ "$(tr -d '\r\n' < "$fingerprint_marker")" == "$fingerprint" ]]; then
    toolchain_changed=0
fi
if [[ "$reconfigure" -ne 0 ||
      ! -f "$cache" ||
      "$root/CMakePresets.json" -nt "$cache" ]]; then
    command="cmake --preset $preset && "
else
    command=""
fi
if [[ "$toolchain_changed" -ne 0 && -f "$cache" ]]; then
    command+="(cmake --build --preset $preset --target clean || true) && "
fi
command+="cmake --build --preset $preset --parallel"
if [[ "$skip_tests" != "1" ]]; then
   if [[ "$target" == "windows" ]]; then
       command+=" && ctest --preset $preset -L windows-target --parallel $test_jobs"
   else
       command+=" && ctest --preset $preset --parallel $test_jobs"
   fi
fi

docker_options=(
    -e HOME=/tmp
    -e "ANYPS1_TOOLCHAIN_FINGERPRINT=$fingerprint"
)
if [[ -n "$relink_package" ]]; then
    package_path="$(realpath "$relink_package")"
    case "$package_path" in
        "$root"/*) ;;
        *) echo "--relink-package must be inside the repository" >&2; exit 2 ;;
    esac
    package_relative="${package_path#"$root"/}"
    if [[ "$package_relative" == *"'"* ]]; then
        echo "--relink-package cannot contain an apostrophe" >&2
        exit 2
    fi
    relinker="./build/linux-x64/${configuration,,}/anyps1"
    command+=" && $relinker --target $target '/work/$package_relative'"
    docker_options+=(-e "ANYPS1_RELINK_JOBS=$relink_jobs")
fi
if [[ "$disable_relink_cache" -ne 0 ]]; then
    docker_options+=(-e ANYPS1_DISABLE_CACHE=1)
fi

docker run --rm \
   "${docker_options[@]}" \
   -v "$root:/work" \
   -w /work \
   "$image" \
   bash -lc "$command"
printf '%s\n' "$fingerprint" > "$fingerprint_marker"

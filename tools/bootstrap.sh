#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
image="anyps1-toolchain:18.1.8"
fingerprint="$(
    cat "$root/.devcontainer/Dockerfile" "$root/tools/toolchain.lock.json" |
        tr -d '\r' | sha256sum | cut -d ' ' -f 1
)"

if ! command -v docker >/dev/null 2>&1; then
    echo "docker is required; AnyPS1 does not install host compilers" >&2
    exit 2
fi

force_rebuild=0
verify_only=0
fast=0
for argument in "$@"; do
    case "$argument" in
        --rebuild) force_rebuild=1 ;;
        --verify-only) verify_only=1 ;;
        --fast) fast=1 ;;
        *) echo "usage: $0 [--verify-only] [--rebuild] [--fast]" >&2; exit 2 ;;
    esac
done

echo "Checking AnyPS1 submodules..."
if [[ "$fast" -eq 0 ]]; then
    git -C "$root" submodule sync --recursive
    git -C "$root" submodule foreach --recursive \
        "git fetch --force --tags origin"
fi
if git -C "$root" submodule status --recursive |
   grep -qE '^[+\\-U]'; then
    git -C "$root" submodule update --init --recursive --jobs 8
fi

image_exists=0
image_fingerprint=""
if docker image inspect "$image" >/dev/null 2>&1; then
    image_exists=1
    image_fingerprint="$(docker image inspect "$image" \
        --format '{{ index .Config.Labels "org.anyps1.toolchain-fingerprint" }}')"
fi
if [[ "$verify_only" -ne 0 && "$image_fingerprint" != "$fingerprint" ]]; then
    echo "toolchain image is stale; run tools/bootstrap.sh" >&2
    exit 2
fi
if [[ "$verify_only" -eq 0 ]] &&
   [[ "$force_rebuild" -ne 0 || "$image_exists" -eq 0 ||
      "$image_fingerprint" != "$fingerprint" ]]; then
    docker build \
        --load \
        --label "org.anyps1.toolchain-fingerprint=$fingerprint" \
        -f "$root/.devcontainer/Dockerfile" \
        -t "$image" \
        "$root"
fi

if ! docker image inspect "$image" >/dev/null 2>&1; then
    echo "toolchain image $image is missing; run tools/bootstrap.sh" >&2
    exit 2
fi

if [[ "$fast" -eq 0 ]]; then
    docker run --rm \
        --user "$(id -u):$(id -g)" \
        -e HOME=/tmp \
        -v "$root:$root" \
        -w "$root" \
        "$image" \
        python3 tools/verify_toolchain.py
fi

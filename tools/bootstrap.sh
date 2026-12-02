#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
image="anyps1-toolchain:18.1.8"

if ! command -v docker >/dev/null 2>&1; then
    echo "docker is required; AnyPS1 does not install host compilers" >&2
    exit 2
fi

case "${1:-}" in
    "")
        docker build \
            -f "$root/.devcontainer/Dockerfile" \
            -t "$image" \
            "$root"
        ;;
    --verify-only)
        ;;
    *)
        echo "usage: $0 [--verify-only]" >&2
        exit 2
        ;;
esac

docker run --rm \
    --user "$(id -u):$(id -g)" \
    -e HOME=/tmp \
    -v "$root:$root" \
    -w "$root" \
    "$image" \
    python3 tools/verify_toolchain.py

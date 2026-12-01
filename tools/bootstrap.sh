#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ "${1:-}" != "--verify-only" ]] && command -v apt-get >/dev/null 2>&1; then
    sudo apt-get update
    sudo apt-get install -y \
        clang-18 lld-18 llvm-18 cmake ninja-build python3 git \
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev \
        libxfixes-dev libxrender-dev libwayland-dev libxkbcommon-dev \
        libdecor-0-dev libglib2.0-dev libpulse-dev libasound2-dev
fi

if command -v docker >/dev/null 2>&1; then
    docker build -f "$root/.devcontainer/Dockerfile" -t anyps1-toolchain:18.1.8 "$root"
fi

python3 "$root/tools/verify_toolchain.py"

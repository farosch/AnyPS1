FROM ubuntu:24.04@sha256:2cdbdced2e493da98397988c0b9d4da21e8d4e4294a9bda51ee17d2df95e246a

ARG LLVM_VERSION=18
ENV ANYPS1_TOOLCHAIN_CONTAINER=1
LABEL org.opencontainers.image.title="AnyPS1 pinned toolchain"
LABEL org.opencontainers.image.version="18.1.8"

RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y \
    clang-${LLVM_VERSION}=1:18.1.3-1ubuntu1 \
    lld-${LLVM_VERSION}=1:18.1.3-1ubuntu1 \
    llvm-${LLVM_VERSION}=1:18.1.3-1ubuntu1 \
    ninja-build=1.11.1-2 cmake=3.28.3-1build7 \
    python3=3.12.3-0ubuntu2.1 python3-jsonschema=4.10.3-2ubuntu1 \
    git=1:2.43.0-1ubuntu7.5 \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev \
    libxfixes-dev libxrender-dev libxss-dev libxtst-dev \
    libwayland-dev libxkbcommon-dev libdecor-0-dev \
    libglib2.0-dev libdbus-1-dev libibus-1.0-dev libudev-dev \
    libgl-dev libegl-dev libdrm-dev libgbm-dev \
    libfribidi-dev libthai-dev libpulse-dev libasound2-dev \
    spirv-tools=2025.1~rc1-1~ubuntu0.24.04.2 \
    clang-tidy=1:18.0-59~exp2 cppcheck=2.13.0-2ubuntu3 \
    && ln -sf /usr/bin/clang-${LLVM_VERSION} /usr/local/bin/clang \
    && ln -sf /usr/bin/clang++-${LLVM_VERSION} /usr/local/bin/clang++ \
    && ln -sf /usr/bin/ld.lld-${LLVM_VERSION} /usr/local/bin/ld.lld \
    && ln -sf /usr/bin/llvm-ar-${LLVM_VERSION} /usr/local/bin/llvm-ar \
    && ln -sf /usr/bin/llvm-ranlib-${LLVM_VERSION} /usr/local/bin/llvm-ranlib \
    && ln -sf /usr/bin/lld-link-${LLVM_VERSION} /usr/local/bin/lld-link \
    && ln -sf /usr/bin/llvm-dlltool-${LLVM_VERSION} /usr/local/bin/llvm-dlltool \
    && rm -rf /var/lib/apt/lists/*

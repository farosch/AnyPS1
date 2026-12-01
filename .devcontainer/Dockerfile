FROM ubuntu:24.04

ARG LLVM_VERSION=18

RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y \
    clang-${LLVM_VERSION} lld-${LLVM_VERSION} llvm-${LLVM_VERSION} \
    ninja-build cmake python3 python3-jsonschema git \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev \
    libxfixes-dev libxrender-dev libwayland-dev libxkbcommon-dev \
    libdecor-0-dev libglib2.0-dev libpulse-dev libasound2-dev \
    && ln -sf /usr/bin/clang-${LLVM_VERSION} /usr/local/bin/clang \
    && ln -sf /usr/bin/clang++-${LLVM_VERSION} /usr/local/bin/clang++ \
    && ln -sf /usr/bin/ld.lld-${LLVM_VERSION} /usr/local/bin/ld.lld \
    && ln -sf /usr/bin/llvm-ar-${LLVM_VERSION} /usr/local/bin/llvm-ar \
    && ln -sf /usr/bin/llvm-ranlib-${LLVM_VERSION} /usr/local/bin/llvm-ranlib \
    && ln -sf /usr/bin/lld-link-${LLVM_VERSION} /usr/local/bin/lld-link \
    && ln -sf /usr/bin/llvm-dlltool-${LLVM_VERSION} /usr/local/bin/llvm-dlltool \
    && rm -rf /var/lib/apt/lists/*

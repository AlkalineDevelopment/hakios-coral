FROM debian:trixie-slim
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    ca-certificates build-essential git curl clang-19 lld-19 llvm-19 clang lld python3 perl xz-utils \
    flex bison m4 autoconf automake gawk shellcheck zlib1g-dev libssl-dev libncurses-dev uuid-dev pyflakes3 \
    qemu-system-arm qemu-efi-aarch64 qemu-user qemu-utils ipxe-qemu device-tree-compiler \
    python3-pil time file bc rsync unzip && rm -rf /var/lib/apt/lists/*
ENV XNU_CLANG_DIR=/usr/lib/llvm-19/bin PATH="/usr/lib/llvm-19/bin:${PATH}"
WORKDIR /lab

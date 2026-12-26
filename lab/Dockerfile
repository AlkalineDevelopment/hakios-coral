FROM debian:trixie-slim
RUN sed 's/^Types: deb$/Types: deb deb-src/' /etc/apt/sources.list.d/debian.sources > /tmp/sources \
    && mv /tmp/sources /etc/apt/sources.list.d/debian.sources \
    && apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    ca-certificates build-essential git curl clang-19 lld-19 llvm-19 clang lld python3 perl xz-utils \
    flex bison m4 autoconf automake gawk shellcheck zlib1g-dev libssl-dev libncurses-dev uuid-dev pyflakes3 \
    qemu-system-arm qemu-efi-aarch64 qemu-user qemu-utils ipxe-qemu device-tree-compiler \
    ninja-build pkgconf libglib2.0-dev libpixman-1-dev python3-venv meson python3-packaging \
    python3-pip libfdt-dev python3-pil time file bc rsync unzip \
    && mkdir /opt/coral-qemu && cd /opt/coral-qemu \
    && apt-get source --download-only qemu=1:10.0.13+ds-0+deb13u1 && rm -rf /var/lib/apt/lists/*
ENV XNU_CLANG_DIR=/usr/lib/llvm-19/bin PATH="/usr/lib/llvm-19/bin:${PATH}"
WORKDIR /lab

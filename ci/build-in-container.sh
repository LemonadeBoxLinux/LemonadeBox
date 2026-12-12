#!/bin/bash
set -euo pipefail

ARCH="${ARCH:?ARCH nao definida}"
export DEBIAN_FRONTEND=noninteractive

apt-get update
apt-get install -y --no-install-recommends \
    ca-certificates curl wget git \
    xz-utils zstd cpio rsync file \
    build-essential bc bison flex libssl-dev libelf-dev libdw-dev libncurses-dev \
    dwarves kmod fakeroot dpkg-dev debhelper python3 perl \
    live-build debootstrap xorriso squashfs-tools mtools dosfstools \
    apt-utils dctrl-tools gpgv

cd /work
./build.sh all "$ARCH"

if [ -n "${HOST_UID:-}" ] && [ -n "${HOST_GID:-}" ]; then
    chown -R "$HOST_UID:$HOST_GID" output
fi

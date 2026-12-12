#!/bin/bash
set -euo pipefail

ARCH="${1:-}"
REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="${VERSION:-1}"

KERNEL_LOCALVERSION="-lemonadebox"
KERNEL_SOURCE_PKG="linux-source-7.3"
KERNEL_CONFIG_PKG="linux-config-7.3"
KERNEL_DEB_GLOB="linux-image-7.3.*-lemonade*_*.deb"

case "$ARCH" in
    amd64) KERNEL_CONFIG="amd64_none_amd64"; KERNEL_ARCH="x86" ;;
    arm64) KERNEL_CONFIG="arm64_none_arm64"; KERNEL_ARCH="arm64" ;;
    *) echo "Uso: $0 <amd64|arm64>" >&2; exit 1 ;;
esac

if [ "$(id -u)" -ne 0 ]; then
    echo "Este script precisa de root (apt-get, dpkg-buildpackage)." >&2
    exit 1
fi

HOST_ARCH="$(dpkg --print-architecture 2>/dev/null || uname -m)"
case "$HOST_ARCH" in
    x86_64) HOST_ARCH=amd64 ;;
    aarch64) HOST_ARCH=arm64 ;;
esac
if [ "$HOST_ARCH" != "$ARCH" ]; then
    echo "Compilacao cruzada nao suportada: host $HOST_ARCH, alvo $ARCH." >&2
    exit 1
fi

OUT_DIR="${OUTPUT_DIR:-$REPO_DIR/output}/kernel/$ARCH"
WORK_DIR="${BUILD_DIR:-$REPO_DIR/build}/kernel-$ARCH"
mkdir -p "$OUT_DIR" "$WORK_DIR"

if compgen -G "$OUT_DIR/${KERNEL_DEB_GLOB}" >/dev/null; then
    echo "Kernel 7.3.x-lemonade ja compilado em $OUT_DIR"
    exit 0
fi

export DEBIAN_FRONTEND=noninteractive

if ! apt-cache show "$KERNEL_SOURCE_PKG" >/dev/null 2>&1; then
    mkdir -p /etc/apt/sources.list.d
    echo "deb http://deb.debian.org/debian trixie-backports main" \
        > /etc/apt/sources.list.d/lemonadebox-backports.list
    apt-get update
fi

apt-get install -y --no-install-recommends \
    build-essential bc bison flex \
    libssl-dev libelf-dev libdw-dev libncurses-dev \
    dwarves kmod fakeroot dpkg-dev debhelper \
    rsync cpio xz-utils zstd bzip2 gzip \
    ca-certificates python3 perl \
    "$KERNEL_SOURCE_PKG" "$KERNEL_CONFIG_PKG"

KERNEL_UPSTREAM="$(dpkg-query -W -f='${Version}' "$KERNEL_SOURCE_PKG" 2>/dev/null | cut -d- -f1)"
[ -n "$KERNEL_UPSTREAM" ] || {
    echo "Nao foi possivel determinar a versao de $KERNEL_SOURCE_PKG." >&2
    exit 1
}
KERNEL_RELEASE="${KERNEL_UPSTREAM}${KERNEL_LOCALVERSION}"
KDEB_PKGVERSION="${KERNEL_UPSTREAM}-lemonade1"
echo "Compilando kernel ${KERNEL_RELEASE} (pacote ${KDEB_PKGVERSION})"

SOURCE_TARBALL="/usr/src/${KERNEL_SOURCE_PKG}.tar.xz"
CONFIG_FILE="/usr/src/${KERNEL_CONFIG_PKG}/config.${KERNEL_CONFIG}.xz"

[ -f "$SOURCE_TARBALL" ] || {
    echo "Tarball do kernel nao encontrado: $SOURCE_TARBALL" >&2
    exit 1
}
[ -f "$CONFIG_FILE" ] || {
    echo "Configuracao do kernel nao encontrada: $CONFIG_FILE" >&2
    exit 1
}

rm -rf "${WORK_DIR:?}"/*
tar -xf "$SOURCE_TARBALL" -C "$WORK_DIR"
SRC_DIR="$(find "$WORK_DIR" -maxdepth 1 -type d -name "${KERNEL_SOURCE_PKG}*" | head -n1)"
[ -n "$SRC_DIR" ] || {
    echo "Fonte do kernel nao extraida." >&2
    exit 1
}

if [ -d "$SRC_DIR/debian" ]; then
    mv "$SRC_DIR/debian" "$SRC_DIR/debian.upstream"
fi

xz -dc "$CONFIG_FILE" > "$SRC_DIR/.config"

CONFIG_TOOL="$SRC_DIR/scripts/config"
"$CONFIG_TOOL" --file "$SRC_DIR/.config" --set-str LOCALVERSION "$KERNEL_LOCALVERSION"
"$CONFIG_TOOL" --file "$SRC_DIR/.config" --disable LOCALVERSION_AUTO
"$CONFIG_TOOL" --file "$SRC_DIR/.config" --disable DEBUG_INFO
"$CONFIG_TOOL" --file "$SRC_DIR/.config" --enable DEBUG_INFO_NONE
"$CONFIG_TOOL" --file "$SRC_DIR/.config" --disable DEBUG_INFO_BTF
"$CONFIG_TOOL" --file "$SRC_DIR/.config" --disable DEBUG_INFO_BTF_MODULES
"$CONFIG_TOOL" --file "$SRC_DIR/.config" --disable MODULE_SIG
"$CONFIG_TOOL" --file "$SRC_DIR/.config" --disable MODULE_SIG_ALL
"$CONFIG_TOOL" --file "$SRC_DIR/.config" --disable MODULE_SIG_FORCE
"$CONFIG_TOOL" --file "$SRC_DIR/.config" --disable SYSTEM_TRUSTED_KEYRING
"$CONFIG_TOOL" --file "$SRC_DIR/.config" --set-str SYSTEM_TRUSTED_KEYS ""
"$CONFIG_TOOL" --file "$SRC_DIR/.config" --set-str SYSTEM_REVOCATION_KEYS ""

make -C "$SRC_DIR" ARCH="$KERNEL_ARCH" olddefconfig
make -C "$SRC_DIR" ARCH="$KERNEL_ARCH" -j"$(nproc)" bindeb-pkg \
    LOCALVERSION="$KERNEL_LOCALVERSION" \
    KDEB_PKGVERSION="$KDEB_PKGVERSION"

shopt -s nullglob
IMAGE_DEBS=("$WORK_DIR"/linux-image-"${KERNEL_RELEASE}"_*.deb)
if [ "${#IMAGE_DEBS[@]}" -eq 0 ]; then
    echo "Nenhum pacote linux-image-${KERNEL_RELEASE} foi gerado." >&2
    exit 1
fi

cp "${IMAGE_DEBS[@]}" "$OUT_DIR/"
rm -rf "${SRC_DIR:?}"
apt-get clean

echo "Kernel ${KERNEL_RELEASE} gerado em $OUT_DIR"
ls -1 "$OUT_DIR"

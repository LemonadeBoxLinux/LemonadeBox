#!/bin/bash
set -euo pipefail

ARCH="${1:-}"
REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="${VERSION:-1}"
KERNEL_DEB_GLOB="linux-image-7.3.*-lemonade*_*.deb"

case "$ARCH" in
    amd64) BOOTLOADERS="grub-efi grub-pc" ;;
    arm64) BOOTLOADERS="grub-efi" ;;
    *) echo "Uso: $0 <amd64|arm64>" >&2; exit 1 ;;
esac

if [ "$(id -u)" -ne 0 ]; then
    echo "Este script precisa de root (debootstrap, chroot, mount)." >&2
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

for tool in lb debootstrap xorriso mksquashfs python3; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "Ferramenta ausente: $tool" >&2
        exit 1
    }
done

BUILD_ROOT="${BUILD_DIR:-$REPO_DIR/build}"
OUT_DIR="${OUTPUT_DIR:-$REPO_DIR/output}"
KERNEL_OUT="$OUT_DIR/kernel/$ARCH"
BUILD_DIR="$BUILD_ROOT/iso-$ARCH"

mapfile -t KERNEL_DEBS < <(
    find "$KERNEL_OUT" -maxdepth 1 -type f \
        -name "$KERNEL_DEB_GLOB" 2>/dev/null | sort -V
)
if [ "${#KERNEL_DEBS[@]}" -eq 0 ]; then
    echo "Kernel 7.3.x-lemonade nao encontrado em $KERNEL_OUT." >&2
    echo "Rode scripts/build-kernel.sh $ARCH primeiro." >&2
    exit 1
fi
if [ "${#KERNEL_DEBS[@]}" -gt 1 ]; then
    echo "Mais de um kernel encontrado em $KERNEL_OUT:" >&2
    printf '  %s\n' "${KERNEL_DEBS[@]##*/}" >&2
    echo "Remova os antigos antes de gerar a ISO." >&2
    exit 1
fi
KERNEL_RELEASE="$(basename "${KERNEL_DEBS[0]}")"
KERNEL_RELEASE="${KERNEL_RELEASE#linux-image-}"
KERNEL_RELEASE="${KERNEL_RELEASE%%_*}"

rm -rf "${BUILD_DIR:?}"
mkdir -p "$BUILD_DIR" "$OUT_DIR"
cd "$BUILD_DIR"

lb config \
    --mode debian \
    --distribution trixie \
    --architectures "$ARCH" \
    --binary-images iso-hybrid \
    --bootloaders "$BOOTLOADERS" \
    --uefi-secure-boot disable \
    --debian-installer none \
    --memtest none \
    --initramfs live-boot \
    --initsystem systemd \
    --linux-packages linux-image \
    --linux-flavours "$KERNEL_RELEASE" \
    --archive-areas "main contrib non-free non-free-firmware" \
    --backports false \
    --apt-recommends true \
    --mirror-bootstrap "http://deb.debian.org/debian/" \
    --mirror-chroot "http://deb.debian.org/debian/" \
    --mirror-chroot-security "http://security.debian.org/debian-security/" \
    --mirror-binary "http://deb.debian.org/debian/" \
    --mirror-binary-security "http://security.debian.org/debian-security/" \
    --debconf-frontend noninteractive \
    --debconf-priority critical \
    --bootappend-live "boot=live components quiet splash" \
    --checksums sha256 \
    --image-name "lemonadebox" \
    --iso-application "LemonadeBox GNU/Linux" \
    --iso-publisher "LemonadeBox Linux" \
    --iso-volume "LEMONADEBOX"

cp -a "$REPO_DIR/live/." config/

BRANDING_DIR="config/includes.chroot/etc/calamares/branding/lemonadebox"
PLYMOUTH_DIR="config/includes.chroot/usr/share/plymouth/themes/lemonadebox"
mkdir -p "$BRANDING_DIR" "$PLYMOUTH_DIR"
python3 "$REPO_DIR/scripts/gen-branding.py" "$BRANDING_DIR" "$PLYMOUTH_DIR"
cp "$PLYMOUTH_DIR/logo.png" "$BRANDING_DIR/lemonadebox-logo.png"
chmod 0644 "$BRANDING_DIR"/*.png "$PLYMOUTH_DIR"/*.png

mkdir -p config/packages.chroot
cp "${KERNEL_DEBS[@]}" config/packages.chroot/

chmod 0755 \
    config/includes.chroot/usr/local/bin/lemonadebox-session \
    config/includes.chroot/usr/local/bin/lemonade-installer-tui \
    config/includes.chroot/usr/share/calamares/helpers/calamares-sources-final \
    config/includes.chroot/usr/share/calamares/helpers/calamares-sources-media \
    config/hooks/normal/*.hook.chroot

lb build

ISO_FILE="$(find "$BUILD_DIR" -maxdepth 1 -type f -name '*.iso' | head -n1)"
if [ -z "$ISO_FILE" ]; then
    echo "A ISO nao foi gerada." >&2
    exit 1
fi

OUT_ISO="$OUT_DIR/lemonadebox-${VERSION}-${ARCH}.iso"
mv "$ISO_FILE" "$OUT_ISO"
( cd "$OUT_DIR" && sha256sum "$(basename "$OUT_ISO")" > "$(basename "$OUT_ISO").sha256" )

echo "ISO gerada: $OUT_ISO"

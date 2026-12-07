#!/bin/bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOTFS="$ROOT_DIR/lemonade"

echo "Setting up BusyBox variables..."
export BB_EXTRA_VERSION="-LemonadeBox-0.1"

echo "Verifying kernel..."
if [ "$(uname -s)" != "Linux" ]; then
    echo "Kernel is not Linux! Refusing to compile."
    exit 1
fi

echo "Building BusyBox..."
cd "$ROOT_DIR/external/busybox"

make defconfig
make clean
echo "Configuring BusyBox..."

set_config() {
    local option="$1"
    local value="$2"

    if grep -q "^CONFIG_${option}=" .config; then
        sed -i "s/^CONFIG_${option}=.*/CONFIG_${option}=${value}/" .config
    else
        sed -i "/^# CONFIG_${option} is not set/d" .config
        echo "CONFIG_${option}=${value}" >> .config
    fi
}

set_config STATIC y
set_config WGET y
set_config FEATURE_WGET_HTTPS y
set_config FEATURE_WGET_OPENSSL y
set_config FEATURE_WGET_TIMEOUT y
set_config SHA1_HWACCEL n
set_config TC n

grep -q '^CONFIG_STATIC=y' .config || {
    echo "Static binary not enabled!"
    exit 1
}

make oldconfig
make -j"$(nproc)"

echo "Building OpenSSL..."

OPENSSL_ARCH="${OPENSSL_ARCH:-linux-aarch64}"

cd "$ROOT_DIR/external/openssl"
OPENSSL_PREFIX="$PWD/install"

echo "Target architecture: $OPENSSL_ARCH"

./Configure "$OPENSSL_ARCH" \
    -static \
    no-tests \
    --prefix="$OPENSSL_PREFIX" \
    --libdir=lib

make clean
make -j"$(nproc)"
make install_sw

echo "Creating LemonadeBox rootfs..."

mkdir -p "$ROOTFS"/{bin,lib,include,tmp,root,etc,dev,proc,sys}

echo "Installing OpenSSL..."

cp "$OPENSSL_PREFIX/bin/openssl" "$ROOTFS/bin/"
cp "$OPENSSL_PREFIX"/lib/*.a "$ROOTFS/lib/"
cp -r "$OPENSSL_PREFIX/include/openssl" "$ROOTFS/include/"

echo "OpenSSL completed!"

echo "Building curl..."

cd "$ROOT_DIR/external/curl"
CURL_PREFIX="$PWD/install"

./configure \
    --prefix="$CURL_PREFIX" \
    --disable-shared \
    --enable-static \
    --with-openssl="$OPENSSL_PREFIX" \
    --with-ca-bundle=/etc/ssl/certs/ca-certificates.crt \
    --with-ca-path=/etc/ssl/certs \
    --without-zlib \
    --without-brotli \
    --without-gssapi \
    --without-zstd \
    --without-libpsl \
    --without-libidn2 \
    --without-libssh2 \
    --without-nghttp2 \
    --without-ngtcp2 \
    --without-nghttp3 \
    --without-quiche \
    --without-libgsasl \
    --disable-ldap \
    --disable-ldaps \
    --disable-rtsp \
    --disable-dict \
    --disable-telnet \
    --disable-tftp \
    --disable-pop3 \
    --disable-imap \
    --disable-smtp \
    --disable-gopher \
    --disable-mqtt \
    --disable-manual \
    LDFLAGS="-static"

make clean
make -j"$(nproc)" CURL_LDFLAGS_BIN="-all-static"
make install

if command -v readelf >/dev/null 2>&1 &&
   readelf -l "$CURL_PREFIX/bin/curl" | grep -q 'INTERP'; then
    echo "curl is not statically linked!"
    exit 1
fi

echo "Installing curl..."

cp "$CURL_PREFIX/bin/curl" "$ROOTFS/bin/"
cp "$CURL_PREFIX"/lib/*.a "$ROOTFS/lib/"
cp -r "$CURL_PREFIX/include/curl" "$ROOTFS/include/"

echo "curl completed!"

echo "Compilling Lemon Package Manager..."
cd "$ROOT_DIR/external/lpm"
make clean && make LDFLAGS=-static STATIC=1
echo "Installing Lemon Package Manager..."
mv lpm "$ROOTFS/bin/lpm"
echo "Lemon Package Manager completed!"

echo "Installing BusyBox..."

cp "$ROOT_DIR/external/busybox/busybox" "$ROOTFS/bin/busybox"

(
    cd "$ROOTFS/bin"

    ./busybox --list | while IFS= read -r applet; do
        [ "$applet" = "busybox" ] && continue
        ln -sf busybox "$applet"
    done
)

echo "BusyBox applets installed!"

echo "Putting os-release on rootfs..."

cat > "$ROOTFS/etc/os-release" <<EOF
NAME="LemonadeBox"
PRETTY_NAME="LemonadeBox 0.1"
ID=lemonadebox
ID_LIKE=linux
VERSION="0.1"
VERSION_ID="0.1"
VERSION_CODENAME=lemonjuice
HOME_URL="https://github.com/rebangkkuser/LemonadeBox"
SUPPORT_URL="https://github.com/rebangkkuser/LemonadeBox/issues"
BUG_REPORT_URL="https://github.com/rebangkkuser/LemonadeBox/issues"
LOGO=lemonadebox
EOF

echo "Adding shadow, group and passwd..."

cat > "$ROOTFS/etc/passwd" <<EOF
root:x:0:0:root:/root:/bin/sh
nobody:x:65534:65534:nobody:/nonexistent:/bin/false
EOF

cat > "$ROOTFS/etc/group" <<EOF
root:x:0:
nogroup:x:65534:
EOF

cat > "$ROOTFS/etc/shadow" <<EOF
root:x:0:
EOF

chmod 600 "$ROOTFS/etc/shadow"

echo "Adding resolv.conf on the chroot..."
cat <<EOF >"$ROOTFS/etc/resolv.conf"
nameserver 1.1.1.1
nameserver 8.8.8.8
EOF

echo "Installing CA certificates..."

mkdir -p "$ROOTFS/etc/ssl/certs"

CA_BUNDLE="$ROOTFS/etc/ssl/certs/ca-certificates.crt"
CA_TMP="$ROOTFS/etc/ssl/certs/.cacert.pem.tmp"

if command -v curl >/dev/null 2>&1 &&
   curl -fsSL https://curl.se/ca/cacert.pem -o "$CA_TMP"; then
    mv "$CA_TMP" "$CA_BUNDLE"
    echo "Downloaded CA certificates"
elif [ -f /etc/ssl/certs/ca-certificates.crt ]; then
    rm -f "$CA_TMP"
    cp /etc/ssl/certs/ca-certificates.crt "$CA_BUNDLE"
    echo "Using local CA certificates as fallback"
else
    rm -f "$CA_TMP"
    echo "CA certificates not found!"
    exit 1
fi

ln -sf ca-certificates.crt \
    "$ROOTFS/etc/ssl/certs/ca-certificates.pem"

echo "Compressing rootfs..."

tar -cJf "$ROOT_DIR/lemonadebox.tar.xz" \
    -C "$ROOT_DIR" lemonade/

echo "Done!"
exit 0

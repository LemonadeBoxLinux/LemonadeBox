#!/bin/bash
set -euo pipefail

REPO_DIR="$(cd "$(dirname "$0")" && pwd)"
VERSION="${VERSION:-1}"

usage() {
    cat <<EOF
Uso: $0 <comando> [arquitetura]

Comandos:
  kernel [amd64|arm64]   Compila o kernel 7.3.x-lemonadebox
  iso    [amd64|arm64]   Gera a ISO instalavel da LemonadeBox
  all    [amd64|arm64]   Compila o kernel e gera a ISO
  clean                  Remove build/ e output/

A arquitetura padrao e a do host. A compilacao precisa ser nativa
(nenhum cross-compile nesta versao).
EOF
}

host_arch() {
    case "$(uname -m)" in
        x86_64) echo amd64 ;;
        aarch64|arm64) echo arm64 ;;
        *) echo "Arquitetura de host nao suportada: $(uname -m)" >&2; exit 1 ;;
    esac
}

COMMAND="${1:-}"
ARCH="${2:-$(host_arch)}"

case "$ARCH" in
    amd64|arm64) ;;
    *) echo "Arquitetura invalida: $ARCH" >&2; exit 1 ;;
esac

export REPO_DIR VERSION ARCH

case "$COMMAND" in
    kernel)
        "$REPO_DIR/scripts/build-kernel.sh" "$ARCH"
        ;;
    iso)
        "$REPO_DIR/scripts/build-iso.sh" "$ARCH"
        ;;
    all)
        "$REPO_DIR/scripts/build-kernel.sh" "$ARCH"
        "$REPO_DIR/scripts/build-iso.sh" "$ARCH"
        ;;
    clean)
        rm -rf "$REPO_DIR/build" "$REPO_DIR/output"
        ;;
    *)
        usage
        exit 1
        ;;
esac

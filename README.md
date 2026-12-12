# LemonadeBox

LemonadeBox é uma distribuição Linux instalável baseada em **Debian trixie**, com kernel próprio da série `7.3.x-lemonadebox` e dois instaladores:

- **Calamares**: instalador gráfico com a configuração padrão do Debian.
- **TUI**: instalador em texto, sem interface gráfica.

A ISO é somente instalador: não há sessão desktop live. A escolha entre **Xfce** e **LXQt** é feita durante a instalação.

O boot usa um splash do **Plymouth** com a marca LemonadeBox, tanto na mídia live quanto no sistema instalado.

## Requisitos

- Host Linux nativo `amd64` ou `arm64` (não há cross-compile).
- Acesso root para `debootstrap`, `chroot` e montagens.
- Ferramentas: `live-build`, `debootstrap`, `xorriso`, `squashfs-tools`, `python3`, além do ambiente de compilação do kernel.
- Recomendado: construir dentro de um container Debian trixie `--privileged`.

## Como compilar

```bash
./build.sh all amd64     # kernel + ISO para amd64
./build.sh all arm64     # kernel + ISO para arm64
./build.sh kernel amd64  # apenas o kernel
./build.sh iso amd64     # apenas a ISO (usa o kernel já compilado)
./build.sh clean         # remove build/ e output/
```

Os artefatos são gravados em:

```
output/kernel/<arch>/linux-image-7.3.*-lemonadebox_*.deb
output/lemonadebox-1-<arch>.iso
output/lemonadebox-1-<arch>.iso.sha256
```

## Build em container

O script `ci/build-in-container.sh` instala as dependências e executa o build completo dentro de um Debian trixie. Exemplo:

```bash
docker run --privileged --rm \
  -v "$PWD:/work" -w /work \
  -e ARCH=arm64 -e VERSION=1 \
  -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" \
  debian:trixie bash ci/build-in-container.sh
```

## Integração contínua

O workflow `.github/workflows/build-iso.yml` compila as ISOs `amd64` e `arm64` no GitHub Actions e publica os arquivos como artifacts. Tags `v*` também geram uma release com as ISOs e seus checksums.

## Estrutura

```
build.sh                    orquestrador do build
scripts/build-kernel.sh     compila o kernel 7.3.x-lemonadebox
scripts/build-iso.sh        gera a ISO com live-build
scripts/gen-branding.py     gera as imagens de branding
ci/build-in-container.sh    build dentro de Debian trixie
live/                       configuração do live-build e do Calamares
```

## Observações

- O Secure Boot fica **desabilitado**: o kernel e o GRUB não são assinados.
- O kernel é compilado a partir de `linux-source-7.3` do `trixie-backports`.
- A mídia live inclui os pacotes de Xfce e LXQt para permitir a instalação offline, além de um repositório APT local apontando para a própria ISO.
- O instalador TUI pode ser aberto pelo menu do GRUB ou com o parâmetro de kernel `lemonade.installer=tui`.
- Após a instalação, as fontes APT do sistema apontam para `trixie`, `trixie-updates`, `trixie-security` e `trixie-backports`.

## Licença

GPL-3.0. Consulte `LICENSE`.

# LemonPM

LemonPM (`lpm`) is the package manager for LemonadeBox Linux. It is written in C, has an APT-inspired command line, and uses its own `.lbp` package format. It does not depend on APT, dpkg, or any other package manager.

## Build

Requires a C compiler and libcurl development headers (`libcurl4-openssl-dev` or equivalent).

```sh
make
```

The resulting executable is `./lpm`.

Install it as `/bin/lpm`:

```sh
make install
```

Use `DESTDIR` when packaging:

```sh
make install DESTDIR=/path/to/rootfs
```

## Commands

```sh
lpm install <package>...
lpm remove <package>...
lpm update
lpm upgrade [package]...
```

Options:

```sh
-y, --yes
-h, --help
-v, --version
```

`-y` automatically confirms install, remove, and upgrade operations. Without it, `lpm` asks for confirmation.

## Configuration and records

```text
/etc/lpm/
├── packages.in
├── packages.txt
├── packagesver.txt
├── pkginfo/
│   └── <package>/
│       ├── LEMONADE/
│       │   ├── pkginfo
│       │   ├── exec
│       │   └── execrm
│       ├── files
│       └── dirs
└── mirrors/
    └── main.l
```

- `packages.in` is the repository package index. It contains one package name per line.
- `packages.txt` contains the names of installed packages, one per line.
- `packagesver.txt` contains installed versions as `<package> <version>`, one per line.
- `pkginfo/<package>/LEMONADE/` stores the installed metadata and scripts.
- `pkginfo/<package>/files` stores files owned by the package.
- `pkginfo/<package>/dirs` stores directories created by the package.
- `mirrors/*.l` contains one repository URL per file.

## Package format

A `.lbp` package is a directory:

```text
git.lbp/
├── LEMONADE/
│   ├── pkginfo
│   ├── exec
│   └── execrm
├── bin/
└── lib/
```

`LEMONADE/pkginfo` is required. `LEMONADE/exec` and `LEMONADE/execrm` are optional. Every other top-level directory is payload and is copied to the system root.

Example `LEMONADE/pkginfo`:

```text
Package: git
Maintainer: bangkkuser
Version: 2.56.1
Updated: 2026-11-30
Depends:
```

`Depends` is a comma-separated or whitespace-separated list of package names. Version constraints are accepted syntactically but only package names are resolved.

Files under `bin/`, `sbin/`, `usr/bin/`, `usr/sbin/`, `usr/libexec/`, `usr/local/bin/`, and `usr/local/sbin/` are installed as executable (`0755`). Other payload files are installed as `0644`.

## Repository format

Each `.l` file in `/etc/lpm/mirrors/` contains one repository URL:

```text
https://lemonadeboxlinux.github.io/main.lpmrepo/
```

An example is provided in `examples/main.l`.

`lpm update` downloads `<repository>/index` from every configured repository and rebuilds `/etc/lpm/packages.in`. The index format is one package name per line:

```text
git
```

Packages are expected at:

```text
<repository>/packages/<arch>/<package>.lbp/
```

Architecture names follow the target, for example `arm64` or `x86_64`. `LPM_ARCH` can override architecture detection.

Package trees are downloaded from local directories, `file://` URLs, HTTP directory listings, or GitHub repositories. GitHub Pages and `github.com` URLs use the GitHub API for package trees and raw file fallback for metadata.

## Installation behavior

`lpm install`:

- Resolves `Depends` recursively.
- Detects dependency cycles.
- Refuses to overwrite a file owned by another installed package.
- Copies payload files while preserving relative paths.
- Rejects absolute paths, `..` components, unsafe symlinks, and writes to `/etc/lpm`.
- Stores installed metadata, owned files, and created directories.
- Runs `LEMONADE/exec` after installation.
- Rolls back the package files and records if installation fails.

`lpm remove`:

- Refuses to remove a package required by another installed package.
- Runs `LEMONADE/execrm` before deleting files.
- Deletes only files recorded as owned by the package.
- Skips files shared with another installed package.
- Removes created directories only when empty.

`lpm upgrade`:

- Compares installed versions with repository versions.
- Installs missing dependencies of new versions.
- Runs the old `execrm` before replacing files.
- Removes files that no longer belong to the new version.
- Runs the new `exec` after the upgrade.

## Testing without touching the host

Set `LPM_ROOT` to a sandbox directory:

```sh
LPM_ROOT=/tmp/lpm-root LPM_ARCH=arm64 ./lpm install -y git
```

All filesystem operations then use `<LPM_ROOT>/etc/lpm` and install payload under `<LPM_ROOT>`.

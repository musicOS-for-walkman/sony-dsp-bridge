#!/bin/sh
# SPDX-License-Identifier: MIT
# Usage: package.sh BUILD_DIR OUTPUT_DIR VERSION BUILDROOT_VERSION
# BUILD_DIR holds stock-dsp.bin and lib/.  Makes dsp-stock-dsp.tar.gz, the add-on archive that musicOS installs.
set -eu
[ $# -eq 4 ] || { echo "usage: $0 BUILD_DIR OUTPUT_DIR VERSION BUILDROOT_VERSION" >&2; exit 2; }
in=$1 out=$2 version=$3 buildroot=$4
here=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT

mkdir "$stage/bin" "$stage/lib"
cp "$in/stock-dsp.bin" "$stage/bin/stock-dsp.bin"
cp "$in"/lib/*.so.1 "$stage/lib/"
cp "$in/lib/LICENSE.llvm" "$stage/LICENSE.llvm"
cp "$here/packaging/stock-dsp.sh" "$stage/bin/stock-dsp"
cp "$here/LICENSE" "$here/NOTICE" "$stage/"
cat >"$stage/manifest.env" <<EOF
ADDON_SCHEMA=1
ADDON_KIND=dsp
PROVIDER_ID=stock-dsp
ABI_MODE=buildroot
BUILDROOT_VERSION=$buildroot
EOF
cat >"$stage/provider.json" <<EOF
{
  "id": "stock-dsp",
  "name": "Stock DSP Bridge (unofficial)",
  "version": "$version",
  "vendor": "musicOS contributors",
  "exec": "bin/stock-dsp"
}
EOF
chmod 0755 "$stage" "$stage/bin" "$stage/lib" "$stage/bin/"*
chmod 0644 "$stage/manifest.env" "$stage/provider.json" "$stage/NOTICE" "$stage/"LICENSE* "$stage/lib/"*

# Same input, same archive: fixed order, owner and time.
mkdir -p "$out"
tar -C "$stage" --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 -cf - \
	LICENSE LICENSE.llvm NOTICE bin lib manifest.env provider.json | gzip -n9 >"$out/dsp-stock-dsp.tar.gz"
(cd "$out" && sha256sum dsp-stock-dsp.tar.gz >dsp-stock-dsp.tar.gz.sha256)
ls -l "$out/dsp-stock-dsp.tar.gz"

#!/bin/sh
# SPDX-License-Identifier: MIT
# Usage: update-wire.sh MUSICOS_CHECKOUT
# Copies the MIT protocol files again and records the commit they came from.
set -eu
[ $# -eq 1 ] || { echo "usage: $0 MUSICOS_CHECKOUT" >&2; exit 2; }
src=$1/player/shared/wire
dst=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)/third_party/musicos-wire
commit=$(git -C "$1" rev-parse HEAD)
if ! git -C "$1" diff --quiet HEAD -- player/shared/wire; then
	echo "$src has uncommitted changes" >&2
	exit 1
fi
for f in LICENSE json.c json.h dsp_proto.c dsp_proto.h dsp_shm.c dsp_shm.h; do cp "$src/$f" "$dst/$f"; done
for f in json.h dsp_proto.h dsp_shm.h; do cp "$src/include/wire/$f" "$dst/include/wire/$f"; done
sed "s/^Commit: .*/Commit: \`$commit\`/" "$dst/README.md" >"$dst/README.tmp"
mv "$dst/README.tmp" "$dst/README.md"
echo "updated to $commit"

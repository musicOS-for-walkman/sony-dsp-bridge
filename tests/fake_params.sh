#!/bin/sh
# SPDX-License-Identifier: MIT
# Writes made-up tuning files for fake_stock_lib.c into the given folder.
set -eu
printf '\013\0\0\0\014\0\0\0\015\0\0\0\016\0\0\0\017\0\0\0' >"$1/DseeHxCustom_HP_ICX1277.dcfg"
printf '\013\0\0\0\014\0\0\0\015\0\0\0\016\0\0\0\020\0\0\0' >"$1/DseeHxCustom_HP_ICX1278.dcfg"
printf 'name=musicOS\nboard=NW-WM1A (MT8590)\ndevice=wm1a\n' >"$1/wm1a-release"
printf 'name=musicOS\nboard=NW-WM1Z (MT8590)\ndevice=wm1z\n' >"$1/wm1z-release"
for mode in 0 1 2 3 4; do
	{ printf "$mode"; head -c 1535 /dev/zero; } >"$1/DseeHxCustom_Mode_$mode.bin"
done
echo fake >"$1/vinylcoeff.csv"

#!/bin/sh
# SPDX-License-Identifier: MIT
# Usage: fetch-libcxx.sh OUTPUT_DIR
# Gets LLVM's C++ runtime for the player from Debian, which the stock library
# needs and musicOS does not have.  Run as root on Debian 13 (or in its
# container).  apt checks the packages' signatures.
#   LLVM=19  CROSS_CC=arm-linux-gnueabihf-gcc
set -eu
[ $# -eq 1 ] || { echo "usage: $0 OUTPUT_DIR" >&2; exit 2; }
llvm=${LLVM:-19} cc=${CROSS_CC:-arm-linux-gnueabihf-gcc}
mkdir -p "$1"
out=$(CDPATH= cd -- "$1" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
chmod 755 "$tmp"

dpkg --add-architecture armhf
apt-get -qq update
cd "$tmp"
apt-get -qq -o APT::Sandbox::User=root download \
	"libc++1-$llvm:armhf" "libc++abi1-$llvm:armhf" "libunwind-$llvm:armhf"
for deb in *.deb; do
	dpkg-deb -x "$deb" root
	dpkg-deb -f "$deb" Package Version
done
for lib in libc++ libc++abi libunwind; do
	found=$(find root -name "$lib.so.1" | head -n 1)
	cp -L "$found" "$out/$lib.so.1"
done
cp "root/usr/share/doc/libc++1-$llvm/copyright" "$out/LICENSE.llvm"
{ printf '\n\n==== Apache License 2.0, full text ====\n\n'; cat /usr/share/common-licenses/Apache-2.0; } >>"$out/LICENSE.llvm"

# The stock library asks for its C++ support code under another name.  This
# empty library has that name and passes the request on to libc++abi.
echo 'typedef int empty;' | "$cc" -x c -shared -fPIC -nostdlib -s -Wl,--no-as-needed \
	-Wl,-soname,libcxxrt.so.1 -o "$out/libcxxrt.so.1" - -x none "$out/libc++abi.so.1" -Wl,--allow-shlib-undefined
chmod 644 "$out"/*

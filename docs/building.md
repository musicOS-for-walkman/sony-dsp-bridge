# Building

Tests need Linux and a C compiler. They need no Walkman and no Sony file.

```sh
make test
make test SANITIZE=address,undefined
make test SANITIZE=thread
```

The add-on needs an ARM hard-float compiler, such as Debian's `gcc-arm-linux-gnueabihf`:

```sh
make package
```

This must run as root on Debian 13, or in a `debian:trixie` container, because it gets
LLVM's C++ runtime from Debian (`scripts/fetch-libcxx.sh`).

The result is `build/dsp-stock-dsp.tar.gz`. Use `CROSS_CC=` for another compiler. Its
glibc must not be newer than the one on the player (2.42 in Buildroot 2026.02.3).

## Matching the musicOS version

The add-on uses musicOS's own C library, so it declares the Buildroot release it was
made for. musicOS refuses to load it on any other release. Look for `buildroot=` in
`/etc/musicos-release` on the player, and set it if it is not the default:

```sh
make package BUILDROOT_VERSION=2026.02.3
```

## Checking it against the original library

These need a player, and nothing from it may be added to this repository.

```sh
host_test --play /opt3/musicOS/addons/dsp/stock-dsp/bin/stock-dsp 44100 both standard standard in.s32 out.s32
```

`in.s32` is raw stereo, 32-bit integer. The program reports how long each block took.

# sony-dsp-bridge (unofficial)

> **This is an unofficial community project. It is not made by, affiliated with or
> endorsed by Sony.** It contains no Sony software. DSEE HX and Vinyl Processor are
> Sony's features, and this add-on only works if Sony's library is already on your
> player. See [NOTICE](NOTICE).

An optional add-on for [musicOS](https://github.com/musicOS-for-walkman/musicOS)
that runs two sound effects from a Walkman's original firmware, DSEE HX and Vinyl
Processor, using the copy that is already on the player.

**Status: in development.** Both effects work on the NW-ZX300A and give the same output as
the original library called directly. The NW-WM1A (stock 3.02) library build is also
whitelisted, with DSEE HX tuning selected via `/etc/musicos-release` (`ICX1277` for
ZX300/ZX300A/WM1A, `ICX1278` for WM1Z). Battery use, sleep and other models are not tested.
The bridge only loads a library build that has been tested (currently NW-ZX300A 2.02 and
NW-WM1A/WM1Z 3.02). With any other, the effects are listed as unavailable and music passes
through unchanged.

| Effect | Works on | Output |
|---|---|---|
| DSEE HX | 44.1 and 48 kHz, headphone jacks | 176.4 / 192 kHz |
| Vinyl Processor | 44.1 to 192 kHz, headphone jacks | same rate |

Each effect has its own settings:

- **DSEE HX:** Standard, Female Vocal, Male Vocal, Percussion, Strings
- **Vinyl Processor:** Standard, Arm Resonance, Turntable, Surface Noise

## Contributions

This repository holds only independently written code and the interface details needed to
call the library. Please do not add Sony binaries, tuning data, disassembly, decompiler
output, or descriptions of how the effects work inside.

## Install

1. Build `dsp-stock-dsp.tar.gz`: see [docs/building.md](docs/building.md).
2. Copy it to `musicOS/addons/` in the player's internal storage.
3. Confirm the installation on the player, then choose **Stock DSP Bridge (unofficial)**
   in the DSP settings.

To remove it, create an empty file `musicOS/addons/dsp-stock-dsp.remove` and confirm.

## How it works

musicOS starts the bridge as a separate program with no special rights and sends it
audio through shared memory. If the bridge crashes or answers late, musicOS plays on
without it. See [docs/design.md](docs/design.md), and
[docs/interface-notes.md](docs/interface-notes.md) for how the original library is called.

## License

MIT, see [LICENSE](LICENSE). That covers this project's code only, not Sony's library.
`third_party/musicos-wire` is copied from musicOS, also MIT.
The add-on archive also contains LLVM's libc++, libc++abi and libunwind, unmodified from
Debian, under the Apache License 2.0 with LLVM exceptions (`LICENSE.llvm` in the archive).

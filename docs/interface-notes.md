# How the original library is called

`libSoundServiceFw.so` is part of the player's original firmware. This describes, in our
own words, the small part of its interface that the bridge uses. It is an unofficial
description, not made or endorsed by Sony.

## Where this comes from

There is no public documentation. The block sizes, structures, buffer sizes and order of
calls were worked out by disassembling the library, then confirmed by running it on an
NW-ZX300A. This repository contains no disassembly, no Sony code and no tuning data.

## Calls

Each effect has five C functions, `Effect<Verb><Name>`. The name is `DSX` for DSEE HX and
`RealVinyl` for Vinyl Processor. The order is Init, SetParam, Reset, Execute for each
block, Finalize. A result is a success when its low 16 bits are zero.

| | DSEE HX | Vinyl Processor |
|---|---|---|
| First field of the handle | 6000 | 0 |
| Work / scratch memory | 0x56CC / 0x4000 | 0xC340 / 0x14010 |
| Settings | 0x648 bytes | 0x1048 bytes |
| Settings come from | `.dcfg` and `DseeHxCustom_Mode_<n>.bin` | `vinylcoeff.csv`, read by the library |
| Output rate | 4x | unchanged |
| Delay | 156 output frames | none reported |

- Init of Vinyl writes past the work size it is given. The bridge leaves 128 KB after
  every buffer.
- Vinyl's table is read with the library's own C++ class `VinylParamReader`. That takes
  two `std::string` arguments in the layout of LLVM's libc++.
- SetParam of DSEE HX clears its memory of the sound. SetParam of Vinyl does not.
- At 88.2 kHz and above, DSEE HX leaves the sound unchanged, so it is not offered there.

## DSEE HX tuning file

The original firmware chooses it by model. The files differ in one value, and on a test
clip the two of them that were compared differed by about 72 dB below full scale.

| File | Models |
|---|---|
| `DseeHxCustom_HP_ICX1277.dcfg` | NW-ZX300, NW-ZX300A, NW-WM1A |
| `DseeHxCustom_HP_ICX1278.dcfg` | NW-WM1Z |
| `DseeHxCustom_HP_ICX1280.dcfg` | NW-A30 and NW-A40 series |

The bridge reads `/etc/musicos-release` and selects `DseeHxCustom_HP_ICX1278.dcfg`
when `device=wm1z` (or `board=` contains `WM1Z`), and `DseeHxCustom_HP_ICX1277.dcfg`
otherwise. This handles the NW-WM1A and NW-WM1Z sharing the same `libSoundServiceFw.so`
build without requiring NVP access from the unprivileged provider process.

## Not known

- Codec: 16 (lossless) is always sent, because musicOS does not say what it is playing.
- The names of the five DSEE HX modes follow the order in the original app. That each
  name belongs to the file with the same number is likely, not proven.

## Libraries it needs

The library was built for glibc 2.23 and libc++. It works with musicOS's glibc 2.42 and
LLVM 19's libc++, with identical output. It also needs `/system/vendor/sony/lib` and
`/system/lib` on the library path, which `packaging/stock-dsp.sh` adds.

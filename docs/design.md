# Design

The bridge speaks version 1 of the
[musicOS DSP Provider Protocol](https://github.com/musicOS-for-walkman/musicOS/blob/main/docs/dsp-provider-protocol.md).

| File | Job |
|---|---|
| `src/main.c` | Requests from musicOS, and the answers |
| `src/session.c` | The audio thread |
| `src/plan.c` | Which effects run for a stream, and why not |
| `src/catalog.c` | Names, choices and limits of the effects |
| `src/effect.h` | What an effect implementation must provide |
| `src/dsee.c`, `src/vinyl.c` | The two effects |
| `src/stock_lib.c` | Loads and checks the original library |
| `tests/fake_stock_lib.c` | A stand-in for that library, with predictable results |
| `tests/host_test.c` | Plays the part of musicOS |
| `tests/effect_run.c` | Runs one effect on a file, without musicOS |

## Rules

1. **Load everything before connecting.** musicOS waits 4 seconds for the connection,
   but only 1 second for the answer to `dsp.hello`.
2. **The audio thread never allocates, reads a file or waits for the control thread**,
   except for a short copy of new settings. A block that takes 50 ms ends the session.
3. **Never promise a higher output rate that cannot be delivered.** musicOS opens the
   output from what `dsp.hello` says. An unavailable effect therefore declares none.
4. **A running session keeps its output rate.** Switching DSEE HX answers
   `needs_reopen`, and the session plays on as it was until musicOS opens a new one.
5. **Missing files are not an error.** The effects are reported as `unavailable` and
   the music passes through. Exiting would make musicOS restart the bridge repeatedly.
6. **With every effect off, output is bit-exact.** Audio is only converted to floating
   point when an effect is running.
7. **Only tested library builds are used.** The program compares the library's SHA-256
   with a list in `src/stock_lib.c`. Another build may use other structures, which could
   crash or make loud noise.

## Changing settings while playing

Vinyl takes new settings at once, without a click. DSEE HX forgets the sound so far, which
is heard as a click. So the bridge keeps two copies of it: the idle one gets the new mode,
runs unheard for one block, and is faded in over the next. Those two blocks cost double.

## Order and levels

DSEE HX runs first, then Vinyl at the higher rate. Each effect's input is lowered by its
headroom (2 dB and 0.5 dB), and anything still above full scale is clamped. Vinyl fades
in and out over one block when it is switched.

Blocks are 512 frames up to 48 kHz, 1024 at 88.2 and 96 kHz, and 2048 at 176.4 and
192 kHz. When no effect could be switched on in a session, any block size is accepted.

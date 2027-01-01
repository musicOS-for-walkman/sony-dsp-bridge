#!/bin/sh
# SPDX-License-Identifier: MIT
# Starts the bridge with the player's own libraries on the search path.  They
# come after the add-on's lib/ directory.  `exec` matters: musicOS checks that
# the process which connects is the one it started.
here=${0%/*}
LD_LIBRARY_PATH="$here/../lib:/system/vendor/sony/lib:/system/lib"
export LD_LIBRARY_PATH
exec "$here/stock-dsp.bin" "$@"

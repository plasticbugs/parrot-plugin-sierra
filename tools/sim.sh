#!/bin/sh
# tools/sim.sh [the simulator's options] -- the plugin in the kit's
# simulator (docs/simulator.md), with the engines' sources
# (vendor/frank-quest-sources.txt) and definitions as CMakeLists.txt has
# them. For example:
#
#   tools/sim.sh --card ~/sierra-card --open "/SIERRA/KQ1/VOL.0"
#   tools/sim.sh --headless --ms 20000 --card DIR --open PATH --shot kq1.png
#
# The simulator copies what the plugin writes (its saves) back into the
# --card folder at the end: give it a copy of your games, not the only one.
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
cd "$here"
set --  --include ../vendor/frank-quest/src --include ../vendor/frank-quest/src/engines \
        --define PARROTCART=1 --define __RP2350__=1 --define CABAL_HAVE_STDINT_H=1 \
        --define ENABLE_AGI=1 --define ENABLE_SCI=1 --define CABAL_LOW_MEMORY=1 --define DISABLE_GUI=1 \
        --define DISABLE_DEFAULT_AUDIOCD_MANAGER=1 --define CABAL_MINIMAL_AUDIO=1 \
        --define CABAL_SCREEN_WIDTH=320 --define CABAL_SCREEN_HEIGHT=200 \
        --define 'CABAL_VERSION="frank-quest-949301b"' "$@"
for f in $(grep '^src/' vendor/frank-quest-sources.txt); do
    set -- --vendor "../vendor/frank-quest/$f" "$@"
done
exec sim/run.sh src "$@"

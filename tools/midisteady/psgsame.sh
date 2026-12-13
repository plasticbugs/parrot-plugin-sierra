#!/bin/sh
# tools/midisteady/psgsame.sh GAME_DIR FILE [GAME_DIR FILE ...] -- the
# sound without a computer is the same as before: each game in the
# simulator with a hub on the USB port (--usb host: no MIDI, the music on
# the PSG), in this tree and in BEFORE (default fde8541, 0.2.1), for MS ms
# (default 120000) from a cold start. The lists the console was sent
# (lists.bin) and the sound (--wav) must be the same, byte for byte. With
# SCRIPT, the simulator's --script (a USB keyboard's keydown=, a mouse's
# mouse= ...), so that the keyboard and mouse are checked too.
#
#   tools/midisteady/psgsame.sh ~/games/KQ5 RESOURCE.MAP ~/games/KQ1 VOL.0
#
# Output in $OUT (default $TMPDIR/sierra-psgsame). Exit 1 if any differ.
set -e
here=$(cd "$(dirname "$0")/../.." && pwd)
out=${OUT:-${TMPDIR:-/tmp}/sierra-psgsame}
out=${out%/}
before=${BEFORE:-fde8541}
ms=${MS:-120000}
mkdir -p "$out"

# both trees in $out, so that neither shares a simulator build with a run
# elsewhere
rm -rf "$out/before" "$out/now"
mkdir -p "$out/before" "$out/now"
git -C "$here" archive "$before" | tar -x -C "$out/before"
(cd "$here" && tar -c --exclude ./build-sim --exclude ./.git .) | tar -x -C "$out/now"

fail=0
while [ $# -ge 2 ]; do
    game=$1 file=$2
    shift 2
    name=$(basename "$game")
    for tree in before now; do
        rm -rf "$out/card-$tree-$name"          # a fresh card each run (saves)
        mkdir -p "$out/card-$tree-$name/SIERRA"
        cp -R "$game" "$out/card-$tree-$name/SIERRA/$name"
        "$out/$tree/tools/sim.sh" --no-sanitize --headless --usb host --ms "$ms" --lists \
            --card "$out/card-$tree-$name" --open "/SIERRA/$name/$file" --out "$out/$tree-$name" \
            --wav "$out/$tree-$name.wav" ${SCRIPT:+--script "$SCRIPT"} > "$out/$tree-$name.txt" 2>&1 ||
            { echo "$name: the simulator failed ($out/$tree-$name.txt)"; exit 1; }
    done
    s=$(tail -2 "$out/now-$name.txt" | head -1)
    if cmp -s "$out/before-$name/lists.bin" "$out/now-$name/lists.bin" && cmp -s "$out/before-$name.wav" "$out/now-$name.wav"; then
        echo "$name: the same ($(wc -c < "$out/now-$name/lists.bin" | tr -d ' ') bytes of lists, $(wc -c < "$out/now-$name.wav" | tr -d ' ') of WAV)$s"
    else
        echo "$name: DIFFERENT$s"
        fail=1
    fi
done
exit $fail

#!/bin/sh
# tools/midisteady/midisteady.sh -- the MIDI's timing while the engine is
# busy (0.2.2: src/midiq.c, and CartPsgDriver::stamp() in src/sound.cpp).
#
#   KQ5=path/to/KQ5 tools/midisteady/midisteady.sh
#   KQ5=path/to/KQ5 ROMDIR=path/to/roms tools/midisteady/midisteady.sh   (and WAVs)
#
# King's Quest V (the floppy version, its MT-32 music to a computer) in the
# simulator, from a cold start to the end of the owl's talk (330 s; the talk
# is 160 to 300 s). Twice: as this tree has it, and as 0.2.1 had it (BEFORE,
# default fde8541, with hooks-0.2.1.patch: the same records, the music sent
# as 0.2.1 sent it). From 155 s on, the engine is kept away from service()
# (src/testhooks.c):
#   none     not at all
#   cart     after each of its stretches, this computer's CPU time for it
#            CART_X times over (default 150, from the SCUMM plugin: Fate of
#            Atlantis's longest stretch is then the 95 ms its console showed)
#   gapN     N ms every EVERY ms: 40/200, 95/250, 140/300, and 200/400 (more
#            than the lead)
# jitter.py gives each message's send time against the time it was meant
# for, for the messages meant for 160 to 300 s. With ROMDIR (CM32L_*.ROM),
# midi2wav.c renders the talk's music for the cart and gap95 cases.
# Output in $OUT (default $TMPDIR/sierra-midisteady): <tree>-<case>.midi
# (--midi-log), .stamps, .txt, the WAVs, and summary.txt. Exit 1 if this
# tree's MIDI isn't what the engine made, or is more than 20 ms off with
# gaps shorter than its lead.
set -e
here=$(cd "$(dirname "$0")/../.." && pwd)
kq5=${KQ5:?KQ5=the King\'s Quest V folder, with its RESOURCE.MAP}
out=${OUT:-${TMPDIR:-/tmp}/sierra-midisteady}
out=${out%/}
before=${BEFORE:-fde8541}
x=${CART_X:-150}
lead=$(sed -n 's/^#define MIDI_LEAD_MS \([0-9]*\).*/\1/p' "$here/src/sound.cpp")
mkdir -p "$out"

# a card with a copy of the game: the simulator writes to its card
rm -rf "$out/card"
mkdir -p "$out/card/SIERRA"
cp -R "$kq5" "$out/card/SIERRA/KQ5"

# 0.2.1, with the records
rm -rf "$out/before"
mkdir -p "$out/before"
git -C "$here" archive "$before" | tar -x -C "$out/before"
cp "$here/src/testhooks.c" "$here/src/testhooks.h" "$out/before/src/"
(cd "$out/before" && patch -s -p1 < "$here/tools/midisteady/hooks-0.2.1.patch")

run() {     # tree name lead case [env ...]
    tree=$1 name=$2 l=$3 case=$4
    shift 4
    env "$@" SIERRA_MIDI_STAMPS="$out/$name-$case.stamps" "$tree/tools/sim.sh" --no-sanitize --headless --ms 330000 \
        --card "$out/card" --open /SIERRA/KQ5/RESOURCE.MAP --out "$out/$name-$case" --midi-log "$out/$name-$case.midi" \
        > "$out/$name-$case.txt" 2>&1 || { echo "$name $case: the simulator failed ($out/$name-$case.txt)"; tail -5 "$out/$name-$case.txt"; exit 1; }
    r=$(python3 "$here/tools/midisteady/jitter.py" "$out/$name-$case.stamps" "$out/$name-$case.midi" 160000 300000 "$l") || bad=1
    note=$(grep -o 'note "[^"]*"' "$out/$name-$case.txt" | tail -1)
    printf '%-6s %-7s %s %s\n' "$name" "$case" "$r" "$note" | tee -a "$out/summary.txt"
}

: > "$out/summary.txt"
echo "KQ5, the owl's talk (messages meant for 160-300 s); this tree's lead $lead ms" | tee -a "$out/summary.txt"
fail=0
for case in none cart gap40 gap95 gap140 gap200; do
    case $case in
        none) set -- ;;
        cart) set -- SIERRA_CART_X=$x SIERRA_CART_FROM=155000 ;;
        gap40) set -- SIERRA_GAPS=155000,200,40 ;;
        gap95) set -- SIERRA_GAPS=155000,250,95 ;;
        gap140) set -- SIERRA_GAPS=155000,300,140 ;;
        gap200) set -- SIERRA_GAPS=155000,400,200 ;;
    esac
    bad=0
    run "$out/before" 0.2.1 0 "$case" "$@"
    bad=0
    run "$here" now "$lead" "$case" "$@"
    [ "$bad" = 0 ] || { echo "FAIL: now $case: the MIDI sent isn't what the engine made" | tee -a "$out/summary.txt"; fail=1; }
    case $case in none|gap40|gap95|gap140)
        w=$(sed -n 's/.*jitter worst \([0-9.]*\) ms.*/\1/p' "$out/summary.txt" | tail -1)
        awk -v w="$w" 'BEGIN { exit !(w > 20) }' && { echo "FAIL: now $case: jitter $w ms" | tee -a "$out/summary.txt"; fail=1; } ;;
    esac
done

if [ -n "$ROMDIR" ]; then
    cc -O2 -o "$out/midi2wav" "$here/tools/midisteady/midi2wav.c" -I/opt/homebrew/include -L/opt/homebrew/lib -lmt32emu
    for case in cart gap95; do
        "$out/midi2wav" "$out/0.2.1-$case.midi" "$ROMDIR" "$out/kq5-owl-$case-0.2.1.wav" cm32l 300 160 > /dev/null
        "$out/midi2wav" "$out/now-$case.midi" "$ROMDIR" "$out/kq5-owl-$case-now.wav" cm32l 300 "$(echo "160 + $lead / 1000" | bc -l)" > /dev/null
    done
    echo "WAVs: $out/kq5-owl-*.wav"
fi
echo "summary: $out/summary.txt"
exit $fail

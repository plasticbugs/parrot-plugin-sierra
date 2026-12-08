# vendor/frank-quest

ScummVM's AGI and SCI engines and the parts of ScummVM they need, from
[FRANK Quest](https://github.com/rh1tech/frank-quest) (Mikhail Matveev),
commit 949301b6ef87a5482340167378cd102fcdb82ef2 (2026-05-12). FRANK Quest
is ScummVM for the RP2350, by way of [Cabal](https://github.com/project-cabal/cabal),
a fork of [ScummVM](https://www.scummvm.org/).

Only `src/` was taken, and of it only the files this plugin builds: the
sources in `../frank-quest-sources.txt` and the headers they include. The
other engines (SCUMM among them), FRANK Quest's drivers and its board code
are left out. The license texts are kept as they came: `COPYING` (GPL-2.0,
ScummVM's), `COPYING.LGPL`, `COPYING.BSD`, `COPYING.FREEFONT`, `COPYRIGHT`
(ScummVM's and Cabal's contributors) and `LICENSE` (GPL-3.0, FRANK Quest's
own code). Each file's header says which applies to it.

## Changes

Most are marked `PARROTCART` (the plugin's build defines it):

| File | Change |
|---|---|
| `src/engines/plugins_table.h` | links the SCI engine (`LINK_PLUGIN(SCI)` under `ENABLE_SCI`) |
| `src/base/plugins.cpp` | links none of the music plugins (AdLib, PC speaker, PCjr): the cart's music is its own (`src/sound.cpp`) |
| `src/engines/agi/sound.cpp` | the sound generator is the cart's PSG (`createCartSoundGen`); only PCjr 4-channel sounds are loaded |
| `src/engines/agi/preagi.cpp` | the speaker notes of the pre-AGI games go to the PSG (`cartsound_beep`) |
| `src/engines/agi/saveload.cpp` | a save's 31-byte description is copied into a buffer first: the original read past the end of a shorter string |
| `src/engines/agi/cycle.cpp` | counts game cycles (`g_cartCycles`) for the plugin's note |
| `src/engines/sci/engine/kmisc.cpp` | counts game cycles in `kGameIsRestarting` (once per cycle) |
| `src/engines/sci/sound/music.cpp` | the music driver is the cart's (`MidiPlayer_Cart_create`) |
| `src/engines/sci/sound/drivers/mididriver.h` | declares `MidiPlayer_Cart_create` |
| `src/engines/sci/resource_audio.cpp` | a song with no track for the PSG plays another device's track (`g_cartTrackFallback`), never a digital one |
| `src/engines/sci/resource.cpp`, `src/engines/sci/sound/soundcmd.cpp`, `src/engines/sci/engine/kgraphics.cpp` | FRANK Quest's five `printf` traces go through `debug(1, ...)`, which is off unless debugging is turned on |
| `src/common/math.h`, `src/audio/rate.h`, `src/engines/agi/graphics.cpp` | `register` taken out of declarations (C++17 doesn't allow it; clang stops on it) |

The plugin supplies what was left out and is still referred to: the
QuickTime sound reader and the save thumbnails (`src/stubs.cpp`: none here),
the saves (`src/saves.cpp`), the file system behind `frank_quest_fs.h`
(`src/cardfs.c`) and the system layer (`src/cart.cpp`).

To compare with the original: clone FRANK Quest at that commit and diff
its `src/` against this one.

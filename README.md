# Sierra

Sierra's AGI and SCI adventure games on the ColecoVision: King's Quest 1 to 6, Space Quest 1 to 4, Police Quest, Leisure Suit Larry 1 to 5, Gold Rush and others. It runs ScummVM's AGI and SCI engines on the cart. SCI32 games (King's Quest 7, Space Quest 6 and later) aren't supported.

The games aren't included. Use your own copies.

## Putting games on the card

Each game goes in a folder of its own, with all its files, as they came on its disks. `/SIERRA` is the plugin's home folder:

```
/SIERRA/KQ1/VOL.0, VOL.1, VOL.2, LOGDIR, PICDIR, VIEWDIR, SNDDIR, WORDS.TOK, OBJECT ...
/SIERRA/KQ5/RESOURCE.MAP, RESOURCE.000, RESOURCE.001 ...
```

In the menu, open the game's `VOL.0` (AGI games; for some it's `KQ4VOL.0` or `GRVOL.0`) or its `RESOURCE.MAP` (SCI games).

Some games ask a question from their manual at the start. That's the game's own check.

## Controls

The stick walks in games you type into, and moves the pointer in games you click in. Keypad 0 swaps the two.

- Walking: the left fire button is Enter and the right one is Esc (the menu bar)
- Pointer: the fire buttons are the left and right mouse buttons. The pointer speeds up as you hold the stick.
- Keypad: 1 Esc, 2 Tab, 3 F2 (sound), 5 Enter, 7 F5 (save), 8 F3 (repeat the last command), 9 F7 (restore), # F1 (help)
- Keypad \*: types words with the controller. Up and down switch between letters and common words, left and right pick one, the left fire button types it, the right one presses Enter, # deletes and \* closes it.
- A USB keyboard and mouse work as on a PC, and USB game pads work as the console's controller. They need a powered USB hub between them and the cart.
- RESET, or both fire buttons and \* held for 2 seconds: back to the cart's menu

## Saves

The games save with their own save and restore screens. Saves go in the game's folder as `SIERRA.S01`, `SIERRA.S02` and so on.

## Sound

The music and sound effects play on the console's sound chip, from the parts the games wrote for the PCjr and Tandy, which have the same chip. When a song has no such part, its notes come from another one, three at a time. Speech and sampled sounds aren't played.

With a computer on the cart's USB port instead of a hub, SCI games also send their music to it as MIDI (General MIDI in SCI1 games), on a MIDI port called Sierra. Plug it in before you start Sierra.

## Speed

The cart runs the games more slowly than a PC does. The cart's menu shows how many game cycles a second the last game ran at.

## Credits

- [ScummVM](https://www.scummvm.org/), by the ScummVM team, GPL-2.0-or-later: the AGI and SCI engines
- [FRANK Quest](https://github.com/rh1tech/frank-quest), by Mikhail Matveev, GPL-3.0-or-later, by way of [Cabal](https://github.com/project-cabal/cabal): ScummVM on the RP2350, which this is ported from
- Parrot Cart plugin template and SDK, by the Parrot Cart contributors, MIT: <https://github.com/plasticbugs/parrot-plugin-template>
- TinyUSB, by Ha Thach and contributors, MIT: <https://github.com/hathach/tinyusb>
- Raspberry Pi Pico SDK, BSD 3-Clause: <https://github.com/raspberrypi/pico-sdk>

`THIRD-PARTY.md` and `vendor/VENDORED.md` list what came from where.

Sierra, King's Quest, Space Quest, Police Quest, Leisure Suit Larry and Gold Rush are trademarks of their owners. This plugin isn't made or approved by them.

Source: <https://github.com/plasticbugs/parrot-plugin-sierra>

## License

GPL-3.0-or-later (`LICENSE`). The engines in `vendor/frank-quest` keep their own licenses, mostly GPL-2.0-or-later, as each file says.

## Building

```sh
cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
ninja -C build
```

makes `build/SIERRA.CVP`. `tools/sim.sh --card FOLDER --open /SIERRA/KQ1/VOL.0` plays a game in the kit's simulator, and `test/run.sh sierra sierra-nogame sierra-game` checks it (`SIERRA_GAME=folder` names a game of yours for the last one). The kit's `docs/` folder has the rest.

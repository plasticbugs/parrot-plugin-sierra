# Sierra 0.2.2

- Music over MIDI keeps its timing when the game is busy, as when characters talk. It now plays 0.15 seconds after the picture.

# Sierra 0.2.1

- The Switch 2 Pro Controller works, plugged in with a cable.
- New USB pads work as soon as the cart's firmware knows them (firmware 1.17 and later), without a new version of this plugin.
- When the cart's light is turned off in the menu (firmware 1.18), it stays off while you play.

# Sierra 0.2.0

- With a computer on the USB port, SCI games send their Roland MT-32 music, with the game's instruments and its MT-32 display message, for Parrot Cart MIDI. A game with only General MIDI music sends that.
- While a computer takes the music, SCI games' sampled sound effects play on the console's sound chip. The CD versions' speech should play the same way, but it hasn't been tried.
- SCI games show text boxes and dialogs at full size, so small text can be read. Keypad 3 swaps that view and the whole picture, and 4 and 6 move it. With no box up, the full-size view follows the walker or the pointer.
- Fixed: SCI1.1 games such as Leisure Suit Larry 6 read past the end of a string at their title screens.

# Sierra 0.1.0

The first version: Sierra's AGI and SCI games (SCI0, SCI1 and SCI1.1) on the cart, with the controller, a USB keyboard and mouse, music on the console's sound chip, MIDI out to a computer in SCI games, and saves on the card.

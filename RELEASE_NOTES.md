The first release. Sierra plays Sierra's AGI and SCI adventure games, such as King's Quest 1 to 6, Space Quest 1 to 4, Police Quest, Leisure Suit Larry 1 to 5 and Gold Rush. It runs ScummVM's AGI and SCI engines on the cart. SCI32 games, such as King's Quest 7, aren't supported.

- No games come with it. Put each game in a folder of its own in `/Sierra` on the card, with all its files, and open its `VOL.0` (AGI games) or `RESOURCE.MAP` (SCI games) in the menu.
- Play with the controller, a USB keyboard and mouse, or a USB pad. The keypad has the game's keys, and keypad * types words with the controller.
- The music plays on the console's sound chip, from the parts the games wrote for the PCjr and Tandy.
- With a computer running Parrot Cart MIDI on the USB port, SCI games send it their MT-32 music and play their sampled sound effects on the sound chip. The music plays 0.15 seconds after the picture, so it keeps its timing when the game is busy.
- SCI games show text boxes at full size, so small text can be read. Keypad 3 swaps that view and the whole picture.
- The games save with their own save screens, in the game's folder.
- The Switch 2 Pro Controller works, plugged in with a cable, and new USB pads work as soon as the cart's firmware knows them (firmware 1.17 and later).

Source: https://github.com/plasticbugs/parrot-plugin-sierra/tree/v0.2.2

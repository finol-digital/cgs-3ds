# Development

How to build the 3DS client (`app/`) and run it in an emulator or on hardware.

## Toolchain

The client is built with devkitPro: devkitARM, libctru and citro2d/citro3d.

**Option A: Docker (no install).** If `DEVKITARM` is not set, the Makefile compiles in the
`devkitpro/devkitarm` image, which is also what CI uses:

```sh
make -C app
```

**Option B: native install.** Follow the
[devkitPro getting-started guide](https://devkitpro.org/wiki/Getting_Started) to install
`dkp-pacman`. Then:

```sh
sudo dkp-pacman -S 3ds-dev
export DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM   # add to your shell profile
make -C app
```

**Option C: native, copied from the Docker image.** Needs Docker only once, no root access, and gives
exactly the tools CI uses. To update, delete the folder, `docker pull devkitpro/devkitarm` and repeat.

```sh
id=$(docker create devkitpro/devkitarm)
docker cp $id:/opt/devkitpro ~/.local/share/devkitpro && docker rm $id
export DEVKITPRO=~/.local/share/devkitpro DEVKITARM=~/.local/share/devkitpro/devkitARM   # add to your shell profile
```

Run `make -C app clean` when switching between Docker and native builds.

Any option produces `app/cgs-3ds.3dsx`. Every push to `main` and every pull request also builds it in
GitHub Actions; download it from the run's **Artifacts**.

## Versions

Versions work as in Card Game Simulator. Tags are `vMAJOR.MINOR`, and every commit after a tag is a
new patch version: the third commit after `v0.1` is 0.1.3. Before the first tag, it is `0.0.` and the
number of commits. The major version stays 0 until we decide on a first full release. To start a new
minor version, tag a commit on `main`:

```sh
git tag v0.1 && git push origin v0.1
```

The main menu shows the version, with `-dev` added if there were uncommitted changes. The `.cia` has
to have a single number, so it uses the total number of commits. HOME Menu may keep showing an old
icon if that number stays the same, so commit an icon change before installing it.

## Emulator (Azahar)

Development happens on the emulator first (PLAN.md, D5).

1. Download Azahar from its [releases page](https://github.com/azahar-emu/azahar/releases)
   (`azahar.AppImage` on Linux) and `chmod +x` it.
2. Run the app: `./azahar.AppImage app/cgs-3ds.3dsx`, or use **File > Load File**.
3. The app shows the game packs on the SD card (see [Game packs](#game-packs)). Buttons are shown on
   screen, and the mouse is the stylus. Azahar's default keyboard mapping is in
   **Emulation > Configure > Controls**.

Azahar has no system files by default. That is fine for `.3dsx` homebrew, which uses only
emulated (HLE) services.

**GPU problems on Linux:** if Azahar crashes on start (e.g. `nouveau: kernel rejected pushbuf`),
use Mesa's software renderer:

```sh
LIBGL_ALWAYS_SOFTWARE=1 ./azahar.AppImage app/cgs-3ds.3dsx
```

Or switch the renderer to Vulkan or Software in **Emulation > Configure > Graphics**.

## Development console

A development unit that boots into CTR DevMenu can install dev-signed `.cia` files directly. No
custom firmware is needed. This was confirmed on the New 2DS XL dev unit on 2026-12-22.

`make cia` needs [makerom](https://github.com/3DSGuy/Project_CTR/releases) on your `PATH` (tested
with 0.19.0). It contains Nintendo development keys. Install it yourself: never commit it or a `.cia` to
this repo, and do not add it to CI.

```sh
make -C app cia
```

Copy `app/cgs-3ds-dev.cia` to the SD card (or send it over Wi-Fi, below), install it from DevMenu's **SDMC** tab, then launch it
from the **Program** tab.

### Sending builds over Wi-Fi

CGS Receiver (`receiver/`) saves builds to the SD card over the local network, so the card can stay
in the console. The console needs a saved Wi-Fi connection (2.4 GHz, WPA2 or older).

1. Once: build it with `make -C receiver cia`, copy `receiver/cgs-receiver-dev.cia` to the SD card
   and install it from DevMenu.
2. For each build: launch **CGS Receiver**, then run `make -C app send IP=<address it shows>`.
3. Press **START** to return to DevMenu and install `cgs-3ds-dev.cia` from **SDMC**.

It accepts uploads from anyone on the network while it is open, so close it when done. It only
writes `.cia` files to the SD card root and game packs to `cgs-3ds/`, and never installs anything.

The receiver can also update itself: with it open, run `make -C receiver send IP=<address>`, then
install `cgs-receiver-dev.cia` the same way.

### If imports fail

If DevMenu says "This cia is invalid" (seen with `0xC8A04573` and `0xC8804478`), first check that the
file on the card matches the one on the PC (`sha256sum`). If it does, try a build that installed
before. If that fails too, suspect the SD card: back it up and reformat it as FAT32, which fixed
this on our unit. The exact cause was not found, but the card had once been swapped while the
console was on, so always power the console off before removing or inserting it.

### Banner and limits

Images in `app/gfx` become textures in the program. `background.png` is the background of CGS
(`Table.png` in the Card-Game-Simulator repo), made smaller. The mat of games without a play mat image looks like the
default one of CGS, and is drawn by `app/source/playdraw.c`.

The HOME Menu icon is `app/meta/icon.png` (48×48). The banner is prebuilt: to change it, edit
`app/meta/banner.png` (256×128) and regenerate it with
[bannertool](https://github.com/carstene1ns/3ds-bannertool):
`bannertool makebanner -i app/meta/banner.png -a app/meta/silence.wav -o app/meta/banner.bnr`.
Both are made from the logo in the Card-Game-Simulator repo. CGS Receiver has its own plain banner
in `receiver/meta/` and devkitPro's default icon, so the two apps are easy to tell apart.

These builds use a pre-signed permission set (`app:4`) that cannot be extended. It limits the app
to 64 MB of memory, and does not allow the service that libctru reads **ZL** and **ZR** from, so
`app/source/triggers.c` reads them like those of a Circle Pad Pro.

## Homebrew Launcher consoles

Consoles running custom firmware use the `.3dsx` instead:

- Copy `cgs-3ds.3dsx` to `sdmc:/3ds/` and start it from the Homebrew Launcher, or
- Open the Homebrew Launcher, press **Y** to wait for 3dslink, then run `make -C app run`
  (or `3dslink app/cgs-3ds.3dsx -a <console IP>`) on the PC. The PC and console must be on the
  same network.

## Game packs

The app [downloads games](#adding-games) itself. To convert one from a folder on a PC instead, use the
converter here. It needs the [.NET 10 SDK](https://dotnet.microsoft.com/download). Give it a game folder
as CGS stores it (with `cgs.json`, `AllCards.json`, images and decks). The built-in games are in
`Assets/StreamingAssets` of the
[Card-Game-Simulator](https://github.com/finol-digital/Card-Game-Simulator) repo:

```sh
dotnet run --project tools/converter -- "<StreamingAssets>/Standard Playing Cards@www.cardgamesimulator.com"
```

This writes `packs/Standard-Playing-Cards.cgspack`. Missing images and unknown deck cards are
reported as warnings. Games using features that are not supported yet are refused, with the reason.
Do not commit packs or game images to this repo.

To play a pack, put it in the SD card's `cgs-3ds` folder. CGS Receiver does that when you send one:

```sh
curl -T packs/Standard-Playing-Cards.cgspack http://<console IP>:8000/
```

In Azahar, the SD card is `~/.local/share/azahar-emu/sdmc` on Linux.

Run the tests with `dotnet test tools/converter.tests`. Set `CGS_GAMES_DIR` to the
`StreamingAssets` folder to include the ones that convert the built-in games.

## Playing

The main menu works like the one in CGS: the bottom screen has a carousel with the card back of each
game, and the top screen shows the banner of the selected one. Swipe, tap a card at the side, or use
**Left**/**Right** or **L**/**R** to select a game. **A**, **Single-player** or a tap on the middle
card plays it, **X** opens the [Deck Editor](#deck-editor), and **Y** the [Cards Explorer](#cards-explorer).
**B** opens [Multiplayer](#multiplayer). **START** or the bar with the game's name opens Games
Management. To exit, use the **HOME** button. The next time, the app starts with the game that was
selected last.

Games Management lists the games, here and in the Cards Explorer. **A** switches to a game, **Y**
[adds games](#adding-games), and **X** updates the focused game: it downloads it again, which needs Wi-Fi, and keeps
your decks for it. **X** is gray if it is not known where the game came from. **R** or the trash can at the top right
deletes a game's pack, saved table and your decks for it from the SD card, after asking. **B** or the arrow at the
top left goes back.

### The table

Single-player has the table of CGS, for one player. When a new game starts, you are asked whether to load the
game's start decks (**Always** remembers that for this game), whether to play the cards that start in play, and how
many cards to deal. The bottom screen has a bar with buttons, the table, a tab for each hand, and the cards of the
current hand. The top screen shows the selected card and what the buttons do. **Help** in the menu lists the controls.

- **Drag** a card to move it. This takes the top card off a stack. Drop it on another card to stack
  them, or at the bottom of the screen to hold it in your hand. Cards snap to the game's grid.
- **Hold** a stack for half a second and then drag to move the whole stack.
- **Double tap** does what the game or zone says to a card: flip, rotate, tap, move or delete it. On a stack it shows
  the cards, where you can take any of them out or put cards in between. On a die it rolls it.
- With a card selected, in the hand or on the table, **A** moves it to the table, a hand, zone or stack, **Y** flips it and **X**
  deletes it. On the table, **L** taps it and **R** rotates it. The bar has buttons for the same. A card can lie face down in
  the hand, and is put on the table like that. Cards that are drawn come face up.
- With a stack selected, **A** moves its top card, **Y** flips the stack, **X** deletes it, **L** shows its cards and **R**
  shuffles it. The bar has buttons for the same. A stack is face up or face down as a whole: its top card always lies like
  that, whichever it is, and the order stays when it is flipped. In the view of its cards, they can be moved and deleted,
  but not flipped, rotated or tapped, as they lie like their stack.
- **Circle Pad** moves the card, stack, die or counter that is selected on the table, and the view follows only when it
  reaches an edge. Let go to put it down, as if it was dragged there. With nothing selected on the table, it moves the
  view, as dragging an empty place does. Hold **L** or **R** and use the Circle Pad left and
  right to turn what is selected on the table, and up and down to scroll the card's text on the top screen. With nothing
  selected, that turns and zooms the view.
- Tap a hand's tab to switch to it, or the current one to hide the hand. **+** adds a second hand. Cards can
  be dropped on tabs.
- **Draw 1** and **Draw X**, which asks how many (**L** and **R** or the D-Pad change the number), take cards from the active deck, which is shown beside them. It is the one that was loaded last,
  until you tap it to choose another. Cards dropped on it go on top of that deck.
- Cards dropped into a row or column of the game (`gamePlayZones`) line up there. Tap a dice zone to roll the dice in
  it; it shows their sum. Shaking the console rolls all dice if you turn that on in the play settings.
- Dice and counters have a color and a value you can set. With one selected, **R** adds one to it and **L** takes one (when you
  let go of them), **Y** changes the color and **X** deletes it. **A** rolls a die, or sets the value of a counter. **ZL** sets
  the number of sides of a die, and **ZR** its value. The bar has buttons for the same, with the value between **-** and **+**;
  tap it to enter another. A counter dropped on another one is added to it.
- With nothing selected, the bar has your points (tap the number to enter them), **Cards**, which puts the cards you
  find on the table, and **Decks**, which adds another deck.
- With nothing selected, **A** is Draw 1, **B** Draw X, **Y** Cards and **X** Decks. **R** adds a point, and **L** takes one,
  when you let go of them without having used them for something else.
- **ZL** and **ZR** (New 3DS and 2DS XL only) tap the tabs of the first and second hand, with nothing or a card selected.
  **ZR** adds the second hand if there is only one.
- **B** deselects what is selected, and closes the view of a stack. **START** opens the menu, which has the rest, such as
  the play settings, restarting, and leaving.

Where decks go, extra decks, boards, the play mat and the grid follow the game's `cgs.json`. Differences from CGS:
cards do not fly from place to place, the address of the rules is shown but not opened, the table has at most 1000 cards
and 64 dice and counters, and the whole table is kept when you leave.

The game is saved when you leave, and whenever you pause for a moment, to `cgs-3ds/saves` on the SD
card. Picking the game again continues it. A saved game only fits the exact pack it was played with:
after converting a game again with changes, a new game starts.

Packs converted before 2027 lack boards, `cardRotationIdentifier`, and translated names of zones and extra decks.

### Multiplayer

Up to 10 consoles in the same network can share a table. All need the app and the pack of the game, with the same cards.

- **Host** starts a game with the one selected in the main menu. The others find it in their list and join, or enter the address
  that the host's top screen shows while nothing is selected.
- Everybody sees the table from their own side, and can move, turn, flip, shuffle or delete everything on it. A name is shown on
  what somebody else is moving. If two do something with the same cards at once, the first one wins and the other's
  change is undone.
- Hands are private. With nothing selected, the top screen lists all players with their points and how many cards they hold.
- As the game says (`deckSharePreference`), players use the deck of the host, are asked, or load their own.
- **Restart** clears the table and hands of all players. A player who leaves takes the hand along, and the game ends when the host
  leaves. It is not saved, and does not touch the saved game of Single-player.

Multiplayer needs the console to stay awake, so closing the lid does not put it to sleep. While the host uses the keyboard or
the HOME Menu, the others wait. After two minutes, they are disconnected.

It uses TCP and UDP port 17777. Some routers keep devices in a Wi-Fi apart (often called client or AP isolation); then nobody can
join. The protocol is described in [protocol/README.md](../protocol/README.md).

### Cross-play with CGS

A 3DS cannot join games of CGS on other platforms by itself, as those use Unity's network. `tools/bridge` does it for all 3DS
players in the network of a PC. It needs the .NET 10 SDK, and a host with CGS 1.175 or newer.

```sh
dotnet run --project tools/bridge -- ABC123                      # an Internet game, by its room code
dotnet run --project tools/bridge -- ABC123 --password "secret"
dotnet run --project tools/bridge -- --lan                       # a game in the same network, or --lan 192.168.0.5
```

Leave it running, and choose **Multiplayer** on the 3DS. The game shows up there as if a 3DS hosted it; if not, enter the address
that the bridge shows. The 3DS needs the pack of the game, with the same cards. A 3DS app that supports multiplayer is enough.

- Internet games go through the rooms and the relay that CGS uses already (Unity Lobby and Unity Relay). The bridge signs in
  anonymously, as CGS does. There is no server of our own, and the PC needs no open ports to the Internet.
- With `--lan`, the bridge waits until there is a game, and when that ends, for the next one. An Internet room needs a new start of
  the bridge, with the new code.
- Each 3DS player is a player of their own in CGS, with a name, points, seat, current deck and hand. CGS shows one hand for a 3DS
  player who has two.
- The host has to be CGS. CGS cannot join a game that a 3DS hosts.
- For a moment at the start, the bridge joins as *Nintendo 3DS*, to find out which game it is.
- It is for games between people who were invited: like any player of CGS, it can change everything on the table.

The bridge speaks the network format of Netcode for GameObjects and Unity Transport, only as far as it needs it. That code is our
own, written from what goes over the wire. What it relies on is in `World.cs` (objects and their variables) and `CgsClient.cs`
(methods and their parameters). **When CGS changes the multiplayer variables or methods, or updates Netcode, the bridge may have to
follow.** The numbers in `WireTests.cs` come from a build of CGS: those of the methods are in `Cgs.dll`, and
`NetworkConfig.GetConfig()` gives the one of the settings.

`dotnet test tools/bridge.tests` tests all but the connections. To try those, host a game in CGS, start the bridge, and let
`app/tests/online_peer.c` join `127.0.0.1`.

## Deck Editor

It makes decks like the Deck Editor of CGS, without printing and sharing. The bottom screen has the deck
above, and the cards to add below. The top screen shows the selected card. If there are decks to load, it
starts by listing them.

- **Double tap** a card, or select it and press **A**, to add it to the deck or remove it from there.
- **Drag** a card into the deck to add it at that place, within the deck to move it, or out to remove it.
- The **D-Pad** selects cards, also between the deck and the cards below. **L** and **R** turn the pages of
  the latter. **Y** searches and **X** filters them, as in the Cards Explorer.
- The **Circle Pad** scrolls the selected card's text on the top screen.
- **START** or **Menu** opens a menu to start a new deck, load or save one, or show the deck in columns or rows.
- **B** goes back to the main menu. A `*` after the deck's name means it has changes, and you are asked
  whether to save them before they are lost.

When saving, **Y** changes the deck's name and **X** its text. The deck in the editor then follows the text.

When loading, **A** loads a deck, **X** deletes one of yours, **Y** edits one as text, and **START** writes a
new one as text. While editing a text, **R** clears it. The game's own decks cannot be deleted or replaced; saving one makes your own copy.

Decks are text files in `cgs-3ds/decks/<pack name>/<deck name>.txt` on the SD card, in the format of CGS, so
they can be copied from and to it. Each line is a card, such as `4 Ace of Spades`, optionally with its
`[id]`, `(set)` or `<back>`. Cards the game does not have are reported and left out. A deck can have up to
1000 cards. Only `.txt` decks are supported, which are also the only ones the converter accepts.

Packs converted before 2026-12-31 lack two settings which some games use for decks (`deckFileTxtId` and
`extras`). The built-in games do not use them.

## Adding games

**Y** in Games Management has these choices. The first two need Wi-Fi.

- **Browse cgs.games** lists the newest 100 public games of [CGS Games](https://cgs.games) by name. **A** downloads one.
  **L** and **R** skip a page. The top screen shows the banner of the focused game.
- **Enter the URL of a game** takes the `autoUpdateUrl` of any game: the address of a `cgs.json` anywhere on the
  web, which is the URL that CGS asks for too. `https://` can be left out. The page of a game on
  cgs.games works as well, also for private games.
- **Look for new packs on the SD card**, for those copied to it while the app is running.

CGS Games converts the game for the console, which can take a minute. Then the images follow, a few per second. So
a game with 50 cards takes less than a minute, and one with thousands of cards may take an hour or more and a
gigabyte of the SD card. **B** stops. The next download continues where the last one stopped if it is of the same
game, and the game has not changed meanwhile. A download that fails says why. If it says that the connection is not
secure, check the date and time in the console's settings.

Decks of a game that are not in the `txt`, `dec` or `ydk` format are left out, and so are images after the first 2 GB.

## Cards Explorer

It shows the cards of a game like the Cards Explorer of CGS. The bottom screen has the cards found, and
the top screen the selected card with all its properties.

- Tap a card to select it. **A** flips it.
- Cards are on pages that fit the screen. The arrows at the bottom, **L** and **R** turn them, as does
  moving past the first or last row with the **D-Pad**. The **Circle Pad** scrolls the card's text
  on the top screen.
- **B** or the arrow at the top left goes back to the main menu.
- **Y** or the search bar searches. Queries are those of CGS: words in the name, `id:`, `set:`,
  `property:text`, `property>=1`, `property<=5`, `is:property`, `not:property`, and `property=flags` for
  enums. Use quotes around spaces, as in `"Card Type:Dragon"`.
- **X** or the funnel opens the filters, which write such a query for you. Here you can also show
  reprints: more cards with the same name, and the same card with another back.
- **START** or **Games** opens Games Management, to browse another game.
- Properties inside objects have names such as `stats.power`, in queries too.

Games that have translations are shown in the console's language, or the closest one they have. The
filters have buttons to choose another, for all games. Searching finds both the translated and the
original text. The app itself is in English. Korean and Chinese need a font from the console's system,
which emulators may lack; the game then stays in English.

These choices, the selected game and the play settings are kept in `cgs-3ds/settings.json` on the SD card.

Packs converted before 2026-12-31 have no enum values to choose from, translations or properties inside
objects. Convert the game again to get them.

## Testing the app

- `app/tests/pack_test.c` tests the pack reader on the PC, including with damaged packs,
  `app/tests/table_test.c` the rules of the card table and saved games, `app/tests/search_test.c`
  searching, `app/tests/online_test.c` multiplayer, and `app/tests/deck_test.c` reading and writing decks and setting up the table with them. The files say
  how to run them.
- `make -C app clean && make -C app SELFTEST=1` builds a version that plays a fixed script with the
  three built-in games, saves screenshots to `cgs-3ds/shot-*.ppm` on the SD card, then exits. Delete
  `cgs-3ds/selftest`, its saved games, decks and settings, before each run. Run
  `make -C app clean` again afterwards.
- `SELFTEST=table` instead tests the table with the made-up game in `app/tests/table-game`, which has zones, boards,
  extra decks and so on. Convert that folder like any other game, and have no other pack in the `cgs-3ds` folder.
- `SELFTEST=online` tests multiplayer against `app/tests/online_peer.c`, a player for the PC. Run it twice: with `host 17778`, and with
  `join` and the PC's address. It is also useful to try multiplayer with only one console. Azahar cannot broadcast, so it
  only finds games on the same PC; enter the address for others.
- `app/tests/download_test.c` tests downloads on the PC, against `app/tests/download_server.py`, which fails on purpose now
  and then, or against a real server.
- `SELFTEST=download` tests the screens for that, with the three built-in games. By default, the app uses
  `https://cgs.games`. To try changes of the converter, run the
  [cgs-games](https://github.com/finol-digital/cgs-games) repo on the PC, and build with
  `make -C app clean && make -C app CGS_GAMES=http://<address of the PC>:3000`.
- `app/data/roots.pem` has the certificates that secure connections are checked with. If cgs.games gets its
  certificate from another authority one day, its root has to be added there.
- **SELECT** in the app shows frame times, image load time and free memory.

# XI on Anything: New 3DS and Switch

**A FINAL FANTASY XI client written for the New 3DS**, plus the Switch
work. This fork's default branch, `port/3ds`, holds the 3DS client. The
Switch is [below](#nintendo-switch). The main project, which runs the
game's own code on Mac, Linux, Steam Deck, iPhone and more, is
[rubymatrix/xi-on-anything](https://github.com/rubymatrix/xi-on-anything).
Its README is [README.md](../README.md).

> [!IMPORTANT]
> The New 3DS is too slow to run the game's own code (about 4 fps before
> drawing, and too little address space). So this is a separate client,
> written in C for the 3DS. It reads your own game files, converted on
> your PC, and talks to a [LandSandBoat](https://github.com/LandSandBoat/server)
> server. Nothing from Square Enix is stored or shared here, and built
> files and packs must not be shared either.

The whole story, with every measurement, is in
[docs/platforms/3ds.md](../docs/platforms/3ds.md).

<p>
<img src="../docs/images/3ds_field.png" alt="In a field with a party, the cross hotbar and the compass" width="260">
<img src="../docs/images/3ds_map.png" alt="The map on the touch screen" width="260">
<img src="../docs/images/3ds_menu.png" alt="The main menu on the touch screen" width="260">
</p>
<p>
<img src="../docs/images/3ds_moghouse.png" alt="Laying out furniture in the Mog House" width="260">
<img src="../docs/images/3ds_dig.png" alt="Digging on a chocobo" width="260">
<img src="../docs/images/3ds_alliance.png" alt="An alliance's parties on the top screen" width="260">
</p>
<p>
<img src="../docs/images/3ds_fishing.png" alt="Fishing" width="260">
</p>

Screenshots from the Azahar emulator, signed in to a local test server.

## What works

Tested on a New 3DS and in Azahar, against a LandSandBoat server.

- **The world.** Nearly every zone, from the game's own geometry and textures,
  with collision, doors, lifts, zone lines, sky, sun, moon, clouds, fog
  and time-of-day light. Large zones stream in.
- **Characters.** Players, NPCs, monsters and trusts, built from the game's
  model files, with their gear and animation. Busy towns hold 60 fps in
  most views at the default draw distance.
- **Playing.** Sign-in with saved profiles, walking and running, fighting,
  magic and abilities, effects, events and NPC dialogue, trading, shops
  and guild shops, the auction house, bazaars, the delivery box, home
  point crystals, parties and alliances, linkshells (two at once),
  battlefields, emotes, fishing with the rod drawn, synthesis, widescan
  and the blacklist.
- **Cutscenes** at the script's pace: the actors' motions, emotes and
  appearances, child NPCs, and fades.
- **Mounts.** Call a chocobo or another mount and ride it, with the
  rider seated as on the PC, and dig with a chocobo.
- **Mog House.** Your room with its furniture. Lay out furniture, tend
  gardening pots, and visit a party member's Mog House (not yet tested
  on a server that allows visits).
- **Weather.** The sky and light follow the weather, and the sea takes
  its colour.
- **Character.** Merits and job points to spend, equipment sets and
  lockstyle, and Unity (Status → Unity, its chat on).
- **Menus** in the game's own art, laid out for the touch screen: gear and
  bags, items, magic, abilities, the map with pins and drawing, status,
  party, linkshell, synthesis, emotes, and chat with an on-screen
  keyboard.
- **Cross hotbar.** Hold ZL or ZR and press a D-pad or face button to use
  a slot, as console MMOs do. Tap a trigger twice for a second layer, so
  there are four layers of eight slots, and two more on R (held, or
  tapped twice and held) at the right of the top screen. The Main tab's
  **Bar** button shows the crossbar only while ZL or ZR is held. Slots
  hold spells, abilities, weapon skills, items and macros, and darken
  while on recast or short of MP or TP. Macros run several lines with waits and targets such as
  `<t>`, `<me>` and `<stpc>`, and a library of ready-made macros by job
  can be added.
- **Quest tracker with walkthroughs.** Quests, missions and Records of
  Eminence, with each story's and area's progress. Each entry opens a
  walkthrough page with its steps. The client follows what happens in
  the game (events, zone changes, key items, items, messages) and marks
  each step done, next or to do. SELECT pins an entry, with its next
  step, to the top screen.
- **Stereoscopic 3D.** The 3D slider draws a picture for each eye, with
  your character at the screen and the world behind it. The draw distance
  shortens to pay for the second eye, and at 0 nothing changes.
- **Sound.** The game's music and sound effects.

Not done yet: the Old 3DS (too slow) and sleep mode.

## Controls

| Button | Does |
| --- | --- |
| A | Confirm |
| B | Cancel |
| X | Main menu |
| Y | Map |
| L | Autorun (in a list: page up) |
| R | R's hotbars (in a list: page down) |
| ZL / ZR | Cross hotbar |
| Touch the log | Keyboard |
| SELECT | Next tab |
| START | Log out |
| D-pad | Targets and menus |
| Circle pad | Move |
| C-stick | Camera |

## What you need

- A New 3DS or New 2DS XL with custom firmware (Luma3DS), or the Azahar
  emulator.
- A Windows PC with Python 3.12 and about 20 GB free.
- Your own FINAL FANTASY XI install from a private server's launcher,
  of a [supported version](../docs/new-client-version.md#supported-builds).
  It has been tested with CatsEyeXI's, whose game folder is
  `catseyexi-launcher\catseyexi-client\Game\FINAL FANTASY XI`. A retail
  PlayOnline install has not been tried.
- A LandSandBoat server to play on, such as that private server.
- About 5 GB free on the SD card.

The setup installs the rest when it is missing: devkitPro's 3DS
compiler, and for the zone packs SDL3 and a C compiler (it uses Visual
Studio when you have it, else it downloads llvm-mingw).

## Install

1. Download this branch (**Code > Download ZIP**, or the
   [latest 3DS release](https://github.com/hasanzainul10/xi-on-3dswitch/releases?q=3ds))
   and unzip it somewhere with 20 GB free.
2. Put the 3DS's SD card in the PC.
3. Double-click `platforms\3ds\setup-3ds.bat`.
4. In the window, pick the game folder (the `FINAL FANTASY XI` folder
   inside your launcher's folder) and the SD card. The server is filled
   in from your launcher's settings when it can be found, as with
   CatsEyeXI's Ashita boot file.
5. Click **Build and install**.

<img src="../docs/images/3ds_setup.png" alt="The 3DS setup window" width="560">

It builds the app, converts the game's data, and makes the zone packs.
The zone packs need the PC client: the setup builds it, then a game
window opens and walks through the zones by itself, about 15 seconds
each. Then it copies what changed to the card.

**The first run takes a few hours**, most of it building the PC client
and dumping all the zones. Pick **Towns only** to try it sooner. After
a game update or a pull, run it again: it does only what changed.

On the 3DS, install `cias/xizone.cia` with FBI, or start `xizone` from
the Homebrew Launcher.

What the setup makes comes from your own game files. Keep it on your
own PC and console, and never share it.

### What goes where

| On the card | What |
| --- | --- |
| `cias/xizone.cia` | The app, to install with FBI |
| `3ds/xizone.3dsx` | The same app, for the Homebrew Launcher |
| `3ds/xizone/zone.xz3` | The zone shown before sign-in |
| `3ds/xinet/` | Models, gear, menus, sounds, zone packs and the rest |
| `3ds/xinet/net.txt` | The server, client version and loader version |
| `3ds/xinet/zone_log.txt` | The log, to send with a problem report |

### By hand

`tools/setup_3ds.py --help` lists the setup's options for a terminal.
Its steps are `tools/build_3ds.py zone` and `cia` for the app, the
`tools/*3ds.py` converters for the data, and `tools/zonedump3ds.py` for
the zone packs. The details are in
[docs/platforms/3ds.md](../docs/platforms/3ds.md).

## Nintendo Switch

Unlike the 3DS, the Switch runs the game's own code, as a homebrew `.nro`
for a console running Atmosphère. It is playable: sign-in, the world,
battles, menus and sound, drawn with deko3d. Busy towns run at about
50 to 60 fps with the CPU at 1785 MHz.

- **Branch:** [`switch/parallel`](https://github.com/hasanzainul10/xi-on-3dswitch/tree/switch/parallel), the
  latest speed work. Released work is in upstream's `main`.
- **Download:** [Switch v0.2](https://github.com/hasanzainul10/xi-on-3dswitch/releases/tag/switch-v0.2). It
  holds no game: it builds the `.nro` on your PC from your own files.
- **Set up:** run `platforms\switch\setup-switch.bat` on Windows, or
  `platforms/switch/setup-switch.sh` on Linux and macOS, with the SD card
  in the PC. It installs what is missing, builds, and copies it all to
  the card.
- **Guide:** [docs/platforms/switch.md](../docs/platforms/switch.md).

## Credits

This builds on other people's work, and took ideas from more.

- [rubymatrix/xi-on-anything](https://github.com/rubymatrix/xi-on-anything):
  the project this forks. Its PC client makes the zone packs, and its
  test servers are where the 3DS client was tried out.
- [LandSandBoat](https://github.com/LandSandBoat/server): the server the
  client plays on. Its source was the guide to the packets, messages,
  gear tables and zone data, and its `compress.dat` is downloaded for the
  card.
- [Chronicle](https://github.com/jintawk/ffxi-chronicle) by jintawk (BSD
  3-Clause): the quest and mission tracker, whose data, step rules and
  page layout the quest pages follow. Its walkthrough text is from
  [BG-wiki](https://www.bg-wiki.com). The code ported from it
  (`platforms/3ds/progress.c`, `chronicle.c`) keeps its license, in
  [platforms/3ds/LICENSE-chronicle](../platforms/3ds/LICENSE-chronicle),
  and so does an app built from them.
- [atom0s/XiEvents](https://github.com/atom0s/XiEvents): notes on the
  game's event scripts, used for events, cutscenes and actors' marks.
- [Windower](https://github.com/Windower/Lua): its packet field
  definitions, checked against LandSandBoat's.
- [WoW3DS](https://github.com/ponuno/WoW3DS): the idea of a client
  written for the 3DS instead of a port, once the game's own code proved
  too slow.
- [slashmacros.com](https://slashmacros.com): the macro library.
- [devkitPro](https://devkitpro.org) (devkitARM, libctru, citro3d,
  citro2d): the compiler and libraries.
- [makerom](https://github.com/3DSGuy/Project_CTR),
  [bannertool](https://github.com/diasurgical/bannertool) and
  [Steveice10's buildtools](https://github.com/Steveice10/buildtools)
  (MIT, the `.cia` spec's template): the `.cia`.
- [Azahar](https://github.com/azahar-emu/azahar): the emulator most of
  the testing ran in.

Developed with AI assistance (Claude).

## This fork

This README lives in `.github/README.md`, so GitHub shows it here while
the root `README.md` stays the same as upstream. Changes meant for
upstream go in their own branches off `main`.

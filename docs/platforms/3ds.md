# New 3DS (homebrew, experimental)

A FINAL FANTASY XI client for the New 3DS and New 2DS XL, as a homebrew
app (`.3dsx` or `.cia`). You build it on your Windows PC from your own
game files, and the setup copies it to the console's SD card.

Developer notes and every measurement: [3ds-dev.md](3ds-dev.md).
Releases and the latest work: the
[xi-on-3dswitch fork](https://github.com/hasanzainul10/xi-on-3dswitch)
([3DS releases](https://github.com/hasanzainul10/xi-on-3dswitch/releases?q=3ds)).

> [!IMPORTANT]
> **This is not the game's own code.** The New 3DS is too slow to run it
> (about 4 fps before drawing) and has too little address space. So this
> is a separate client, written in C for the 3DS. It reads your own game
> files, converted on your PC, and talks to a LandSandBoat server. Built
> files and packs come from your game files: never share them.

<p>
<img src="../images/3ds_moghouse.png" alt="Laying out furniture in the Mog House" width="260">
<img src="../images/3ds_dig.png" alt="Digging on a chocobo" width="260">
</p>

## What works

Tested on a New 3DS and in the Azahar emulator, on LandSandBoat servers.

- **The world:** nearly every zone, with collision, doors, lifts, zone
  lines, sky, weather and time-of-day light. Large zones stream in.
- **Characters:** players, NPCs, monsters and trusts, with their gear and
  animation.
- **Speed, on a New 3DS:** 60 fps in open zones and quiet towns, about
  30 in busy towns such as Bastok Mines, and 52 to 58 in a fight of 8
  players and 6 monsters.
- **Playing:** fighting, magic and abilities with their effects, events
  and cutscenes, trading, shops, the auction house, the delivery box,
  parties and alliances, linkshells, battlefields, mounts and digging,
  fishing, synthesis, the Mog House and its furniture, and Unity.
- **Menus** in the game's own art, laid out for the touch screen, a chat
  keyboard, a cross hotbar on ZL and ZR, and a quest tracker.
- **Stereoscopic 3D** and the game's music and sound.

Not done: the Old 3DS (too slow) and sleep mode.

## What you need

- A New 3DS or New 2DS XL with custom firmware (Luma3DS), or Azahar.
- A Windows PC with Python 3.12 and about 20 GB free.
- Your `FINAL FANTASY XI` folder, of a
  [supported version](../new-client-version.md#supported-builds). It has
  been tested with a private server launcher's install (CatsEyeXI's). A
  retail PlayOnline install has not been tried.
- A LandSandBoat server to play on.
- About 5 GB free on the SD card.

The setup installs the rest when it is missing: devkitPro's 3DS
compiler, and for the zone packs SDL3 and a C compiler (Visual Studio if
you have it, else llvm-mingw).

## Install

1. Put the 3DS's SD card in the PC.
2. Double-click `platforms\3ds\setup-3ds.bat`.
3. Pick the game folder and the SD card. The server is filled in from
   your launcher's settings when the setup can find them.
4. Click **Build and install**.

<img src="../images/3ds_setup.png" alt="The 3DS setup window" width="560">

The setup builds the app and converts the game's data. The zone packs
need the PC client: the setup builds it, then a game window walks
through the zones by itself, about 15 seconds each. Then it copies what
changed to the card.

**The first run takes a few hours**, most of it building the PC client
and making the zone packs. Pick **Towns only** to try it sooner. After a
game update or a pull, run it again: it redoes only what changed.

On the 3DS, install `cias/xizone.cia` with FBI, or start `xizone` from
the Homebrew Launcher.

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

`py -3.12 tools/setup_3ds.py --help` lists the setup's options. Its
steps are `tools/build_3ds.py zone` and `cia` for the app, the
`tools/*3ds.py` converters for the data, and `tools/zonedump3ds.py` for
the zone packs. [3ds-dev.md](3ds-dev.md) has the details.

## Controls

| Button | Does |
| --- | --- |
| A / B | Confirm / cancel |
| X | Main menu |
| Y | Map |
| L | Autorun (in a list: page up) |
| R | R's hotbars (in a list: page down) |
| ZL / ZR | Cross hotbar |
| Touch the log | Keyboard |
| SELECT | Next tab |
| START | Log out |
| D-pad | Targets and menus |
| Circle pad / C-stick | Move / camera |

## Credits

- [LandSandBoat](https://github.com/LandSandBoat/server): the server, and
  the guide to its packets, messages and tables.
- [Chronicle](https://github.com/jintawk/ffxi-chronicle) by jintawk (BSD
  3-Clause): the quest tracker's data, rules and layout. The code ported
  from it (`platforms/3ds/progress.c`, `chronicle.c`) keeps its license,
  in [platforms/3ds/LICENSE-chronicle](../../platforms/3ds/LICENSE-chronicle).
  Its walkthrough text is from [BG-wiki](https://www.bg-wiki.com).
- [atom0s/XiEvents](https://github.com/atom0s/XiEvents): notes on the
  game's event scripts.
- [Windower](https://github.com/Windower/Lua): packet field definitions.
- [WoW3DS](https://github.com/ponuno/WoW3DS): the idea of a client
  written for the 3DS.
- [slashmacros.com](https://slashmacros.com): the macro library.
- [devkitPro](https://devkitpro.org), [makerom](https://github.com/3DSGuy/Project_CTR),
  [bannertool](https://github.com/diasurgical/bannertool),
  [Steveice10's buildtools](https://github.com/Steveice10/buildtools)
  and [Azahar](https://github.com/azahar-emu/azahar).

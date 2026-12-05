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

## What works

Tested on a New 3DS and in Azahar, against a LandSandBoat server.

- **The world.** Nearly every zone, from the game's own geometry and textures,
  with collision, doors, lifts, zone lines, sky, sun, moon, clouds, fog
  and time-of-day light. Large zones stream in.
- **Characters.** Players, NPCs, monsters and trusts, built from the game's
  model files, with their gear and animation. Busy towns hold 60 fps in
  most views at the default draw distance.
- **Playing.** Sign-in with saved profiles, walking and running, fighting,
  magic and abilities, effects, events and NPC dialogue, cutscene fades,
  trading, shops, the auction house, the Mog House, home point crystals,
  party management, emotes, fishing and synthesis.
- **Menus** in the game's own art, laid out for the touch screen: gear and
  bags, items, magic, abilities, the map, status, quests and missions, a
  cross hotbar on ZL and ZR, macros and chat with an on-screen keyboard.
- **Sound.** The game's music and sound effects.
- **Stereoscopic 3D** with the slider.

Not done yet: the Old 3DS (too slow), a `.cia` build, and sleep mode.

## Controls

| Button | Does |
| --- | --- |
| A | Confirm |
| B | Cancel |
| X | Main menu |
| Y | Map |
| L | Autorun (in a list: page up) |
| R | Keyboard (in a list: page down) |
| ZL / ZR | Cross hotbar |
| SELECT | Next tab |
| START | Log out |
| D-pad | Targets and menus |
| Circle pad | Move |
| C-stick | Camera |

## What you need

- A New 3DS or New 2DS XL with custom firmware, or the Azahar emulator.
- Your own FINAL FANTASY XI install on a Windows PC.
- A LandSandBoat server to play on.
- [devkitPro](https://devkitpro.org/wiki/Getting_Started) with devkitARM
  and libctru, and Python 3.12.
- About 5 GB free on the SD card.

## Build it

From the repository root, on Windows:

```
py -3.12 tools/build_3ds.py zone <zone pack>
```

That makes `build/3ds/xizone.3dsx`. devkitPro is found through
`DEVKITPRO`. Put the `.3dsx` in `sdmc:/3ds/`.

## Make the data

Each converter reads your install and writes into `build/3ds/xinet/`,
which you copy to `sdmc:/3ds/xinet/` on the card:

```
py -3.12 tools/<converter>.py "<game folder>" --out build/3ds/xinet
```

| Converter | Writes |
| --- | --- |
| `model3ds.py` | Monsters, NPCs and trusts (about 1.2 GB, 30 minutes) |
| `gear3ds.py` | Gear, race and battle motions (about 1.9 GB) |
| `ui3ds.py` | Menu art and the font |
| `items3ds.py`, `skills3ds.py`, `status3ds.py`, `messages3ds.py` | Items, spells, abilities, icons, messages |
| `quests3ds.py`, `maps3ds.py` | Quest log, titles, maps |
| `collision3ds.py`, `events3ds.py`, `cutscenes3ds.py`, `lines3ds.py` | Zone collision, events, dialogue, zone lines |
| `effects3ds.py`, `sky3ds.py`, `audio3ds.py`, `sounds3ds.py` | Effects, sky, music and sound |

Zone packs come from the PC client itself: run `host64` with
`FFXI_ZONE_DUMP=<folder>` in each zone, then turn each dump into a pack
with `tools/zone3ds.py`. The details are in
[docs/platforms/3ds.md](../docs/platforms/3ds.md).

`sdmc:/3ds/xinet/net.txt` says which server to sign in to. The viewer
writes its log to `sdmc:/3ds/xinet/zone_log.txt`.

## Nintendo Switch

Unlike the 3DS, the Switch runs the game's own code, as a homebrew `.nro`
for a console running Atmosphère. It is playable: sign-in, the world,
battles, menus and sound, drawn with deko3d. Busy towns run at about
50 to 60 fps with the CPU at 1785 MHz.

- **Branch:** [`switch/parallel`](https://github.com/hasanzainul10/xi-on-anything/tree/switch/parallel), the
  latest speed work. Released work is in upstream's `main`.
- **Download:** [Switch v0.2](https://github.com/hasanzainul10/xi-on-anything/releases/tag/switch-v0.2). It
  holds no game: it builds the `.nro` on your PC from your own files.
- **Set up:** run `platforms\switch\setup-switch.bat` on Windows, or
  `platforms/switch/setup-switch.sh` on Linux and macOS, with the SD card
  in the PC. It installs what is missing, builds, and copies it all to
  the card.
- **Guide:** [docs/platforms/switch.md](../docs/platforms/switch.md).

## This fork

This README lives in `.github/README.md`, so GitHub shows it here while
the root `README.md` stays the same as upstream. Changes meant for
upstream go in their own branches off `main`.

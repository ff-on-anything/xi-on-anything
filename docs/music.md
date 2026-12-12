# Music packs

A music pack replaces the game's music with your own copies of it, such
as a soundtrack album you bought. The game's tracks are compressed
(4-bit ADPCM or ATRAC3). A pack holds the same tracks as plain 16-bit
PCM, with the game's loop points and volume.

`tools/music/musicpack.py` builds packs. It needs Python 3 with numpy,
and `ffmpeg` and `ffprobe` on the PATH. The pack holds only audio you
supply. Never share one.

## Build a pack from soundtrack files

1. Write a map: one line per track, the game's music id, a tab, and the
   path to your file. Paths are relative to the map. Any format ffmpeg
   reads works.

   ```
   # music_id	file
   101	FFXI OST/Disc 1/05 Ronfaure.flac
   107	FFXI OST/Disc 1/09 Bastok.flac
   ```

   `musicpack.py info --game G` lists the ids. A table of album, disc
   and track per id becomes a map once each row's file path is filled
   in.

2. Build:

   ```bash
   python3 tools/music/musicpack.py build \
       --game ~/FFXI/"FINAL FANTASY XI" --map map.tsv --out ~/music-pack
   ```

Soundtrack tracks usually play the loop twice and then fade out. The tool
finds the game's track inside your file, cuts one pass, and keeps the
game's loop points. It can fill up to one missing second at the start
from the game. The recording must reach the end of the first pass.
`--force` accepts a weak match but still requires a complete loop.

Check one file before building the pack.

```bash
python3 tools/music/musicpack.py align --game G --id 101 --src file.flac
```

It prints where the loop sits in the file, the match score, any drift
in tempo, and how clean the loop seam is.

## Build from looped files

`--from DIR` takes files named `music101.flac`, `music101.wav` and so on
that already loop. Loop points come from the file's `cue ` or `smpl`
chunk, or `LOOPSTART` and `LOOPEND` tags. Without them the game's loop
points are used. `extract` writes the game's own tracks in this form:

```bash
python3 tools/music/musicpack.py extract --game G --out tracks --ids 101
```

`--map` wins over `--from` when both have a track. The builder checks
all destinations before writing and refuses to replace installed music.
It skips files with loop points outside the recording.

## Use a pack

Start the client with the pack as a DAT overlay:

```bash
host64 --dats ~/music-pack
```

Or copy the pack to `<data dir>/music`. The pack has the install's
`sound`, `sound2`, ... folders, so each track replaces the right file.

## Loudness

`--loudness match`, the default, sets each new track to the same
loudness (ITU-R BS.1770) as the game track it replaces. The game's
volume for the track stays as it was. `--loudness -16` instead sets
every track to -16 LUFS, the game's own tracks included.

A gain never lifts a track's true peak above -1 dBFS. The game's tracks
are mastered loud, so a quiet recording may stay a little quieter than
the original. The build says so for each track it limits.

## Cleanup (experimental)

`--clean` reduces the hiss of the game's ADPCM tracks and puts the
result in the pack. It mostly takes hiss out of the top octave in quiet
passages, and the change is small. Listen before you keep it:
`--preview DIR` writes 20-second before and after clips.

# The game's sound engine

How FFXiMain plays music and sound effects, mapped from build 2025-11-12.
Addresses are for that build. The functions are named in
[FFXiMain.2025-11-12.names.json](../recomp/meta/FFXiMain.2025-11-12.names.json)
(`pc:Snd*`, `pc:Se*`, `pc:Music*`).

Not checked in a running game: anything marked *inferred*.

## Layers

1. **The engine** (`YmSoundElem`, `YmSepRes`, `YmMusicServer`, from the PS2
   code) decides what plays. It turns a sound's distance and direction into a
   volume (0–127) and a pan (0–127) in `YmSepRes::Calc3D` (`0x10036a80`).
2. **A bridge** at `0x10038xxx` checks the effect limit and calls the driver.
3. **The driver API** (`0x10243e00`–`0x102446f0`) runs on the game's
   threads. Each call posts a 32-byte command into a ring
   (`pc:SndPostCommand`, `0x10249ea0`). Playing an effect returns a handle.
4. **The tick thread** (`pc:SndTickThread`, `0x10243a60`) wakes every 16 ms.
   It steps volume and pan ramps, sets them on the buffers, reaps finished
   sounds, and runs the queued commands (`pc:SndTick`, `0x10249e60`).
5. **One streaming thread per playing sound** decodes into its own
   DirectSound buffer: `pc:SndSeThread` (`0x10245f00`) for an effect,
   `pc:SndMusicThread` (`0x10245780`) for music.

`pc:SndSystem_Start` (`0x10243c20`) calls `DirectSoundCreate8` and
`SetCooperativeLevel(DSSCL_PRIORITY)`, then starts the tick thread.

## Commands

| # | API call | Handler | What it does |
|---|---|---|---|
| 0 | `pc:SndSeStop` | `0x10248560` | Stops effects by handle or id |
| 1 | `pc:SndSePlay` | `0x10248990` | Plays an effect from memory: `SeWave`, else WAV or AIFF |
| 2 | `pc:SndSePlayId` | `0x102489c0` | Plays effect `id` from its `.spw` file |
| 3 | `pc:SndSeSetPan` | `0x10248c90` | Pan, ramped |
| 4 | `pc:SndSeSetVolume` | `0x10248a10` | Volume, ramped |
| 5 | `pc:SndSeFadeOut` | `0x10248b40` | Fades out, then stops |
| 6 | `pc:SndMusicStop` | `0x10248dc0` | Stops music |
| 7 | `pc:SndMusicPlayId` and others | `0x10248e00` | Opens a music file and starts its thread |
| 8 | `pc:SndMusicSetVolume` | `0x10249280` | Music volume, ramped |
| 9 | `pc:SndMusicFadeOut` | `0x10249320` | Fades music out, then stops |
| 10 | `pc:SndMusicSaveResume` | `0x10249730` | Saves the track's position |
| 11 | `pc:SndMusicClearResume` | `0x10249760` | Forgets saved positions |
| 12 | `pc:SndMusicSetStart` | `0x102497a0` | Start position for the next track |
| 13 | `pc:SndDebugSnapshot` | `0x102497c0` | Fills a status table |

The jump table is at `0x10386ae0`. Ramp times arrive in 1/60 s and become
ticks at ×50/60.

## Voices

- **20 effect voices**, `0xf4` bytes each, at `*0x10634320`. Handle at
  `+0xc0`, effect id at `+0xc4`, buffer (`IDirectSoundBuffer8`) at `+0x4`,
  playing flag at `+0x48`, volume ramp at `+0x6c`–`+0x74`, pan ramp at
  `+0x7c`–`+0x84`.
- **Music slots**, `0x1c0` bytes each, at `*0x10634310`. The handlers use
  the first two. Track id at `+0x94`, buffer at `+0x4`, file path at `+0xbc`.
- `pc:SndSeAllocVoice` (`0x10248190`) takes a free voice. When none is free,
  the driver checks priority at `+0xcc` and flags at `+0xd0` before
  stealing a voice.

The 20 voices are why registry key `0029` (effects at once) tops out at 20.
`pc:SePlayLimited` (`0x10038140`) drops a new effect once the count of
playing voices reaches the setting. Its default, 12, is set at `0x100177a2`.

## Buffers, as `dsound.c` sees them

| | Bytes | Flags |
|---|---|---|
| Effect | `0x30000` | `0x500c0`: `CTRLVOLUME`, `CTRLPAN`, `GETCURRENTPOSITION2`, `LOCDEFER` |
| Music | `0xc0000` | `0x50080`: the same without `CTRLPAN` |

A config value (`0x10454a4c`) adds `GLOBALFOCUS` (`0x8000`) to both.
It is *inferred* to be the "play sound in the background" option. The game never uses `CTRL3D` or `CTRLFREQUENCY`.

## Files and formats

- **Effects:** `<root>\se<id/1000>\se<id>.spw`, or `<root>\se<id>.spw`. They
  start with `SeWave`. A 22-entry cache keeps recent ones in memory
  (`pc:SeCacheLoad`, `0x10247c40`).
- **Music:** `<root>\music<id>.bgw` (`%s\music%3.3u.bgw`). It starts with
  `BGMStream`. Any other file is read as WAV, or as AIFF
  (`pc:PcmParse`, `0x10247910`).
- **Roots:** up to 16 sound folders, searched in order (`pc:SndSetRoot`).
- **Codecs** (`pc:SndMusicFill`, `0x10244b70`):
  - 0: 4-bit ADPCM with the PS2's filters (`pc:AdpcmDecode`, `0x102448f0`).
  - 1: WAV PCM, copied as is.
  - 2: AIFF PCM, byte-swapped.
  - 3: ATRAC3, in 192, 304 or 384-byte frames at 66, 105 or 132 kbps.
    Every installed file uses 384-byte frames, plain stereo. Each frame is
    XOR'd from the start of a 100-word keystream (`pc:SndStream_MakeKey`,
    `0x10244860`): `k[0] = rotl(seed, 11)`, `k[i+1] = k[i] + rotl(k[i], 3)`,
    the seed the header's word at `0x24`. `tools/music` decodes them this
    way.
- **`BGMStream` header** (`0x30` bytes): codec at `0x0c`, file size `0x10`,
  id `0x14`, loop end `0x18` and loop start `0x1c` (ADPCM blocks, else
  frames; -1 for no loop), the rate as the sum of the words at `0x20` and
  `0x24`, data offset `0x28`, the track's volume (0–127) at `0x2c`, bits
  `0x2d`, channels `0x2e`, and the ADPCM block or ATRAC3 mode at `0x2f`.
  ADPCM blocks are a byte (shift, filter) and then the samples, one block
  a channel in turn.
- **Loops:** `BGMStream` and `SeWave` store loop points in their headers. A
  WAV's `cue ` chunk gives them: the first cue point is the loop start, the
  second the loop end. An AIFF uses its `MARK` chunk.
- **Resume:** a 1024-entry table remembers where each `BGMStream` track
  stopped, and the track starts there next time. A WAV track gets id `0x400`
  and always starts over.

## Volume and pan

- Volume 0–127 indexes a nonlinear table at `0x103868b8`. The voice
  stores the table value shifted left 12 bits at `+0x70`.
- `pc:SndVolPanToDs` (`0x10246740`) turns pan 0–127 into a DirectSound pan.
  It is linear in 63 steps to ±10000, so a sound at the far left is silent on
  the right. A second table at `0x103867b8` lowers the volume as the pan moves
  off centre.

## What host64 builds on it

- **Reverb on effects only** (`host/sndfx.c`): `dsound.c` sends only
  buffers with `CTRLPAN` to the reverb, so music stays dry. The room comes
  from the zone's kind by id (`host/sndfx_zones.h`, from LandSandBoat's
  zone types), read from the zone-in packet, and whether its weather
  record has a sky.
- **Positional sound** (`host/sndfx.c`): the driver never sees a position,
  only volume and pan. Wraps on `YmSepRes::Calc3D` and the three bridges
  that follow it (`pc:SePlayLimited`, `pc:SeSetPan`, `pc:SeSetVolume`) tie
  each handle to its world position. Each frame, voice `+0xc0` (handle) and
  `+0x4` (buffer) lead to the `dsound.c` buffer, and the camera's view
  matrix gives the direction for its panner. The panner has a stereo,
  a headphone (KEMAR head responses) and a 5.1 or 7.1 output.
- **Walls** (`host/sndfx.c`, `host/sndgeo.c`): each placed effect's
  segment from the camera is tested every fourth frame; a hit eases its
  muffling in over a few frames. Every half second 16 rays from the camera
  measure the walls around it, which stretch or shorten the zone's room.
- **Effect priority** (`host/sndfx.c`): at the limit, `pc:SePlayLimited`
  drops a new effect. If it beats the quietest eligible voice by at
  least 8 volume steps, the wrapper retries with the limit one higher.
  Only when the game returns a handle does it stop the old voice, which
  counts until its thread ends.
- **Music crossfade** (`dsound.c`): the music handler stops a slot's
  buffer and starts the next track in it. At that Stop, the seconds of
  decoded sound ahead of the cursor are still in the streaming buffer, so
  `dsound.c` copies 1.5 s of them and fades them out under the new track.
  A track the game faded out itself leaves nothing to copy.
- **Background**: the game's buffers have no `GLOBALFOCUS` unless it asks,
  so `dsound.c` quiets them while the window is behind another app, as
  DirectSound does.
- **Music packs** ([music.md](music.md)): a `BGMStream` of codec 1 (PCM)
  plays with no code, keeps the track's id, so the game still resumes it
  where it stopped, and keeps its volume byte. `tools/music` writes them.
  `<data dir>/music` and `--dats` overlay them on the install. A WAV in
  place of a `.bgw` would play too, but as id `0x400`, which always starts
  over.

## Zone geometry for sound

`host/sndgeo.c` answers two questions for the mixer: is a wall between the
camera and a sound, and how big is the space around the camera. It uses the
zone's collision, the same data that keeps the camera out of walls.

- **The collision**: the zone object `*0x105fd17c` (`scene_mgr`) holds it
  at `+0x178`. Meshes sit in a grid of 4-unit cells: the grid at `+0x60`,
  `+0x48` cells across x, `+0x4c` across z, and the x and z added before
  the lookup at `+0x40` and `+0x44`. The grid is 0 outside a zone.
- **The ray** (`snd_ray`, `0x10167720`): a thiscall,
  `char cast(col, float *from, float *to, float *hit)`, `col` being the
  zone object `+ 0x178`. It returns 1 and the nearest hit point on a hit.
  It steps along the segment at most 4 units at a time across the ground
  plane. Each step calls `KO_LineCollision` (`0x10167ae0`), which tests
  the cells around the step's start. Only the zone's meshes count, not
  actors. It writes the hit's normal and surface to `+0x1807c` and
  `+0x3413c`–`+0x3415f`, which the game's callers read after a call.
- **The camera** (`snd_camera`, `0x1045474c`): the camera manager is
  `*(*0x1045474c + 0x50)`, the eye at `+0x44`, the point looked at at
  `+0x50`.

World y grows downward. The collision has floors and walls but no
ceilings: a ray straight up hits nothing, even in Gusgen Mines.

Called from host code, the game's ray costs up to 75 µs in a dense zone.
`sndgeo.c` does the same walk natively on the same data and agrees with it
on every cast checked, except a few where it finds a nearer hit the game's
steps miss. It tests each mesh once a cast and skips a mesh whose bounds
the segment misses: about 1 µs for a 20-unit segment in a town, 4 µs in a
dense dungeon. A room query (16 rays of 40 units) costs 20 to 110 µs.
`FFXI_SNDGEO_TEST=1` logs both checks and costs.

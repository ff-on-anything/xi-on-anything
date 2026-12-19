# The replay benchmark

This benchmark times the game's own translated code on another machine, a
New 3DS in particular, without porting the rest of the game there.

It works in two steps:

1. A capture build of the Windows host records calls to hot game functions.
   For each call it keeps the registers and every guest page the call
   touched, as they were before the call.
2. The benchmark loads each capture, runs the same call through that
   machine's translation, and checks that the call leaves its pages as it
   did on the PC. Then it times the call over many runs.

The file format is in `runtime/portable/xicap.h`.

Captures and built benchmarks hold the game's data and translated code.
Keep them on your own machines and never share them.

## Capture

Pick the functions from a profile (`FFXI_SAMPLE`,
`tools/debug/sample_report.py`), then build the capture host with them:

    XI_CAPTURE_FNS=1002efe0,1004a790,... py -3.12 tools/build.py host64-capture

Then play a scene with it:

    FFXI_CAPTURE=<folder> python tools/replay/replay.py run tools/replay/default.txt \
        --client build/host64-cap.exe --play "markets player-crowd" ...

| Setting | What it does |
| --- | --- |
| `FFXI_CAPTURE_AFTER` | Seconds to wait before the first capture (default 60) |
| `FFXI_CAPTURE_N` | Captures for each function (default 6) |
| `FFXI_CAPTURE_EVERY` | Calls to skip between captures (default 97) |

Some calls are dropped instead of written:
- **A call that reaches an import.** The benchmark has no shims to run it.
- **A call that touches more than 64 MB.**

Each dropped call is logged.

## Replay

Check the captures on the PC first:

    py -3.12 tools/build_3ds.py translate
    py -3.12 tools/build_3ds.py bench-pc
    build/3ds/replay_pc.exe <folder>

Then build the 3DS benchmark with the captures in its RomFS:

    py -3.12 tools/build_3ds.py bench <folder>

To run it on the console:
1. Open the Homebrew Launcher.
2. Press Y to wait for 3dslink.
3. Send the benchmark: `py -3.12 tools/build_3ds.py deploy <the 3DS's IP>`.

Or copy `build/3ds/xibench.3dsx` to `/3ds/` on the SD card.

Results are shown on the top screen and written to
`sdmc:/3ds/xibench/results.tsv`. There is one line per capture:

| Column | Meaning |
| --- | --- |
| function | The guest function |
| pages | Guest pages the call touched |
| check | `ok` when every byte above the dead stack, `eax` and `esp` end as captured |
| call us | One call's time: the fastest of 5 batches, with the time to put the pages back taken off |
| restore us | The time to put the pages back before a run |
| batch | Runs in a batch, doubled until a batch takes 2 ms |
| PC traced us | The call's time while it was traced, which page faults slow down |

On the 3DS, a capture is placed only if its pages lie within 64 MB of each
other, the heap area above the benchmark's own heap. One that doesn't is
reported and skipped. Most of the game's hot calls touch pages farther
apart than that (docs/platforms/3ds-dev.md).

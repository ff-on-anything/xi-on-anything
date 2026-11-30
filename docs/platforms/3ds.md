# New 3DS: is there room for the game?

There is no 3DS port yet. This page records the measurements that decide
whether one can work. The target is the New 3DS and New 2DS XL. An app there
gets about 178 MB in the `.cia` memory mode, or 124 MB as a `.3dsx`. The
Old 3DS is out of reach.

## How it was measured

`tools/build.py host64-watermark` builds `build/host64-wm.exe` with
`-DRT_WATERMARK` (`runtime/portable/watermark.c`). Every 10 s it logs:

- how much guest memory is committed
- how much of it is really in memory ("resident", from `QueryWorkingSetEx`
  on Windows or `mincore` elsewhere)
- the stack high-water marks

Each time the resident peak grows by 8 MB, it also logs the largest sites
that hold guest memory. A site is one of:

- a part of the runtime (image, thread stacks, heap runs, textures, buffers,
  sound, file views)
- the game's own call chain, as return addresses read off the guest stack

Two more settings, read by this build only, tell the game it runs on a small
machine. `FFXI_WM_RAM_MB` caps the RAM that `GlobalMemoryStatus` reports.
`FFXI_WM_VIRT_MB` caps the free address space it reports.

The scenes ran with `tools/replay/replay.py run` on Windows. There were
eight to nine scenes in a run, among them Bastok Markets, the Mines, North
Gustaberg, the Garden of Ru'Hmet, Kazham, the player and mob crowds, and the
effects and mob-spells scenes. The client was build 2025-12-26.

## Results

| | Normal | Told 128 MB RAM, 120–160 MB address space |
| --- | --- | --- |
| Guest committed, peak | 388 MB | 259 MB |
| Guest resident, peak | 99 MB | 101 MB |
| The game's main pool: committed / resident | 218 / 34 MB | 90 / 37 MB |
| Frame rate | same | same, and no allocation failures |

Where the resident guest memory goes, at its peak in the effects scene:

| Site | Resident | Committed |
| --- | --- | --- |
| The game's main pool (one block, asked for at `10015939` → `1002910d`) | 37 MB | 90–218 MB |
| Runs for small heap blocks | 31 MB | 36 MB |
| Other game blocks (2.5 MB each, from `1024914b` → `1024855a`) | 10 MB | 10 MB |
| FFXiMain and FFXi.dll images | 7.5 MB | 12 MB |
| d3d8 textures in guest memory | 5.5 MB | 5.5 MB |
| d3d8 vertex and index buffers | 2.3 MB | 2.3 MB |
| Sound buffers | 1.1 MB | 1.1 MB |
| Guest thread stacks (4 MB each) | 0.1 MB | 28 MB |

What the table shows:

- **The pool.** The game sizes it from the free address space it is told
  about. It stops shrinking at 90 MB.
- **Stacks.** The guest stack never went past 15 KB. The deepest host stack
  under translated code was 349 KB with MSVC.

## What this means for a 3DS

Code for the game is about 30 MB. The wasm32 build is 32.8 MB.

**Guest memory fits only if pages are committed when first touched.**
Committed memory peaks at 259 MB even with the smaller pool. The 3DS has no
overcommit, so committing it all is impossible. Only about 100 MB is ever
touched.

**What the 3DS needs**
- Commit on first touch, or a lazy commit for the pool and the heap runs.
- Guest stacks of 64–256 KB.
- A main thread stack of 1 MB or more.

**The budget in the `.cia` mode**

| Item | Size |
| --- | --- |
| Guest memory in use | ~100 MB |
| Game code | ~30 MB |
| Left for everything else | ~48 MB |

Everything else means our own heap, textures for the GPU in linear memory,
audio, sockets and the frame buffers.

The `.3dsx` mode (124 MB) does not fit.

Not measured yet:

- **Host-side memory.** The Windows process figure (about 470 MB) includes
  the D3D12 driver and is no guide to a 3DS. Our own C heap must be measured
  apart from it.
- **CPU.** The game thread's cost on an 804 MHz ARM11 is the next go/no-go
  check (Phase 3 of the port plan).

Verdict: memory is a conditional go for the `.cia` mode.

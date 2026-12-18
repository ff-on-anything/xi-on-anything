# Remaster plan

This document sets out the plan to modernize Final Fantasy XI visuals in
`xi-on-anything` without breaking the original art direction or forcing an
all-or-nothing rewrite.

## Three stacked layers

Instead of choosing one fixed visual tier, we build three layers on top of a
single renderer and override pack format:

1. **Layer 1 — Global PBR engine and shaders (all 200+ zones):** Linear HDR
   lighting, physical sky and bounce light, cascaded shadows, GTAO, hardware
   ray-traced water reflections, wet waterlines, and hash-keyed PBR material
   overrides with world-space anti-tiling. Gives every zone a cohesive modern
   baseline with zero per-zone modeling.
2. **Layer 2 — Shared hero and foliage overrides:** Replace reused skeletal
   models (player races, common armor, NPCs, monsters) and shared 3D trees and
   landmarks with `.glb` meshes keyed to FFXI model IDs. Reuse lifts most of
   the game at once.
3. **Layer 3 — 1:1 zone mesh rebuilds:** Export a zone's exact `.DAT` submeshes
   to `.glb` with original transforms and collision bounds, rebuild high-poly
   1:1 geometry (beveled stonework, sculpted walls, detailed architecture), and
   load them through the same override loader. Flagship zones can climb to
   modern remake fidelity incrementally, and community packs plug into the same
   format.

## Why this order

The Layer 1 engine carries straight into Layers 2 and 3. High-poly meshes need
the same linear PBR lighting, streaming, water, and multi-backend support.

By contrast, UV-locked 2002 texture reskins get replaced when a zone's geometry
is rebuilt with clean modern UVs. We therefore invest engineering time in the
Layer 1 renderer and pack loader, keep the global Layer 1 texture pass
automated, and put manual modeling effort into shared hero rigs (Layer 2) and
1:1 zone rebuilds (Layer 3).

## Unified override pack format

One pack directory layout serves all three layers so packs can mix textures,
shared models, and full zone rebuilds cleanly:

```text
<pack>/
  pack.json                  # Pack metadata, version, and priority
  materials/
    <tex_hash>.mat           # Material flags (roughness, metal, pom, antitile, wet, water)
    <tex_hash>_albedo.dds    # BC7 sRGB (PNG allowed during authoring)
    <tex_hash>_normal.dds    # BC5 tangent-space normal + height
    <tex_hash>_orm.dds       # BC7 occlusion / roughness / metallic
  zones/
    <zone_id>/
      zone.json              # Optional water heights, lighting tweaks, and hide bounds
      *.glb                  # 1:1 static zone mesh overrides in world space
  models/
    <model_id>.glb           # Skinned character, gear, NPC, or shared prop overrides
```

Packs layer in priority order. Any asset not overridden falls back cleanly to
the game's original data.

## Phases

### Phase 1 — Global PBR engine foundation

Turn the Bastok Markets prototype on `proto/pbr-scene` into a clean, general
engine subsystem:

1. **Time-of-day, weather, and indoor calibration:** Drive PBR sun, sky fill,
   ground bounce, water reflections, and fog from the game's live scene
   lighting so dawn, noon, dusk, midnight, rain/snow, and dark interiors
   (`garden`, `gusgen`, `kazham`, `qufim` in `tools/replay/default.txt`) all
   shade accurately without midday-only constants.
2. **Automatic water detection:** Replace manual `FFXI_PBR_WATER_Y` overrides
   with automatic water-plane tracking from `d->water` draws plus optional
   per-zone overrides in `zone.json` for quirks such as Bastok Markets' flat
   `Y = 8.00` canal tiles.
3. **Compressed async texture streaming:** Add BC7/BC5 `.dds` loading with
   precomputed mipmaps, background decoding, and VRAM LRU eviction on zone
   transitions so large cities and crowds stay within a predictable budget.
4. **Character PBR parity:** Finish matching PBR normal, roughness, metallic,
   and skin/cloth shading in `CHARS_GLSL`.
5. **Code hygiene and backend parity:** Split the PBR/override loader out of
   `gfx_vulkan.c` into dedicated module files, pass `python3 tools/lint.py`,
   add unit tests, and port the shader path to Metal (`gfx_metal.m`) and
   Direct3D 12 (`gfx_d3d12.c`) with a non-RT reflection fallback.

### Phase 2 — Automated global Layer 1 texture baseline

Give un-rebuilt zones a consistent baseline without manual zone walking:

1. **Offline `.DAT` texture extractor:** Parse zone and model `.DAT` files
   offline and hash each texture with the exact hash used at upload time.
2. **Material classifier:** Separate repeating ground/wall tiles (eligible for
   world-space anti-tiling) from trim sheets, architectural decals, alpha
   foliage, and UI.
3. **Local batch PBR builder:** Generate UV-faithful albedo, normal, height,
   and ORM maps in BC7/BC5 locally from the user's own `.DAT` files so packs do
   not redistribute original Square Enix art.

### Phase 3 — Shared hero and foliage overrides (Layer 2)

1. **Skinned `.glb` override in `gfx_chars_draw`:** Map FFXI's bone palette to
   `.glb` skin joints keyed by race, face, and equipment model IDs.
2. **Shared 3D foliage and landmarks:** Replace repeating 2D cross-card trees,
   lamps, and regional fixtures with 1:1 faithful 3D models.

### Phase 4 — 1:1 zone mesh rebuild pipeline (Layer 3)

1. **Zone `.DAT` / capture exporter to `.glb`:** Export exact submeshes,
   transforms, and bounding boxes for Blender authoring while keeping original
   collision aligned.
2. **Incremental zone rebuilds:** Rebuild flagship zones 1:1 (starting with
   Bastok Markets) with zero foreign clutter, proving the full pipeline for
   both built-in and community packs.

## Quality gates

Every engine change must pass:

- `python3 tools/lint.py` clean on all changed files.
- Zero Vulkan validation errors (`FFXI_VK_VALIDATION=1`).
- GPU frame-time checks via `tools/replay/replay.py prof` against the reference
  scenes in `tools/replay/default.txt`.
- Visual before/after captures covering daytime, dusk/night, water, and indoor
  dungeons.

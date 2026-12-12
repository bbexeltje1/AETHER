# Performance

Measured on the development sandbox: 2 vCPU, GCC 12.2, RelWithDebInfo, no GPU.
Every number here is from a real run of the build in this repository, not an
estimate. Re-measure with the commands shown when you change a hot path.

## Headline numbers

| Measurement | Value | How to reproduce |
|---|---|---|
| Full test suite (286 cases, 68 792 assertions) | **0.35 s** | `ctest --test-dir build/ci` |
| `AetherTests_Assets` alone | 0.01 s | `AetherTests_Assets` |
| `AetherTests_Physics` alone | 0.14 s | `AetherTests_Physics` |
| `AetherTests_Game` alone | 0.02 s | `AetherTests_Game` |
| `AetherTests_Renderer` alone | 0.04 s | `AetherTests_Renderer` |
| Headless simulation, 3600 s of world time (216 000 steps) | **384 ms** (1.8 µs/step) | `AetherGame --simulate 3600` |
| Terrain generation, 64 chunks / 128 × 128 m | ~9 ms (once at boot) | `AetherGame --simulate 0` |
| Terrain mesh rebuild, one dirtied 16 × 16 chunk | 512 triangles | reported as `last_rebuild_triangles()` |
| Render: full outpost, 1280×720, 2× supersample | **~365 ms** clear / ~410 ms storm | `AetherGame --render frame.png --simulate 60` |
| Render: 41 924 triangles submitted, 21 956 culled, 11 613 rasterised | 3.28 M pixels shaded | same run's report |
| Render: scene probe, 14 624 triangles after culling | ~330–370 ms | `/tmp/outpost.cpp` probe (see `RENDERING.md`) |
| Clean engine + game + 4 test binaries build | ~150 s on 2 cores | see README |

## Where a simulation step goes

One fixed step (1/60 s) currently performs:

1. `WorldSimulation::update` — O(1). Weather timer, wind lag, no allocation.
2. `ElectricalNetwork::update` — O(nodes + edges) per step for the bus rebuild,
   then O(nodes) energy distribution. The outpost has 10 nodes and 9 cables, so
   this is a few hundred nanoseconds. The rebuild happens every step on purpose:
   it is simpler and provably correct, and it makes player rewiring take effect
   immediately. **Known bottleneck at scale:** a 200-node network would rebuild
   200 components per step. The fix, when needed, is to invalidate the bus cache
   only when the graph changes, not on a timer.
3. `Terrain::apply_wind_erosion` — only when `storm_intensity() > 0.3`, and only
   every 30 steps in the game loop. It is O(vertices) over every chunk
   (64 × 81 ≈ 5 200 vertices here). This is the most expensive per-step work in a
   storm and the first thing to move to a job queue or a coarser cadence if it
   shows up in a profile.

## Allocations

* `Terrain::apply_brush` allocates no memory; it walks chunk-local arrays.
* `Terrain::relax_edges` allocates one copy of a chunk's heights per iteration
  (known, acceptable for editor use).
* `ElectricalNetwork::distribute_energy` builds four small `std::vector`s per bus
  per step. These are the obvious micro-optimisation target (fixed-capacity stack
  arrays or reuse) if physics ever becomes cheap enough for this to matter.
* Mesh generation allocates once per rebuild; there is no per-frame mesh churn
  because chunks rebuild only when dirty.

## Memory

| Item | Size |
|---|---|
| `Vertex` | 36 bytes (position 12 + normal 12 + colour 4 + uv 8) |
| Terrain chunk, 16 × 16 | 289 floats (1 156 B) + 256 material bytes + bookkeeping |
| Full 128 × 128 m terrain | 64 chunks ≈ 74 KB of CPU height/material data |
| Terrain render mesh, per chunk | 289 vertices (10.4 KB) + 1 536 indices |
| Terrain collision mesh, per chunk | duplicated world-space vertices, ~12.7 KB |

Terrain uses about 1.5 MB of GPU-ready vertex data for a 128 × 128 m area, which is
well inside budget for the outpost scale.

## Geometry budgets

Enforced by `Tests/Assets`; a generator that exceeds its class budget fails the
suite.

| Class | Budget (triangles) |
|---|---|
| Decor | 20–200 |
| Props | 100–800 |
| Complex equipment | 500–3 000 |
| Rover | 2 000–10 000 |
| Modular architecture | 100–1 500 |

## What is *not* optimised yet, deliberately

Premature optimisation here would cost correctness. These are known and tracked:

* No spatial partitioning for terrain edits: an edit walks the chunks its brush
  radius overlaps, which is correct and fine at this scale.
* No mesh LOD on terrain; the outpost fits in one screen-space budget.
* No multithreading outside Jolt.
* No GPU timings exist, because there is no renderer yet. Phase 1 adds a frame
  timer and Tracy zones; this document gains real frame numbers then, and this
  section will be replaced rather than extended.

## Regression policy

A change that makes the test suite slower than ~1 s, or the headless simulation
slower than ~5 µs/step, is treated as a regression worth investigating before
merging — those thresholds have >2× headroom over today's numbers.

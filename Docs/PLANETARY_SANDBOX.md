# AETHER Planetary Sandbox — Product and Engineering Direction

**Status: approved direction, architecture plan in progress. This is not an implementation-complete claim.**

This document supersedes the outpost-only product goal where it conflicts. It does not discard existing tested code: each module must be assessed and retained only when its behavior, coordinate assumptions, and performance model suit the new game.

## Product target

A grounded-sci-fi planetary exploration sandbox for Windows and Linux. The first release targets one explorable star system, built around a playable loop:

1. Pilot a spacecraft in space and approach a planet.
2. Descend through atmosphere and land.
3. Exit or otherwise interact with a local site, explore, gather resources, and mine/dig.
4. Use gathered resources for practical construction/repair.
5. Launch and return to space.

The initial experience should support first- and third-person viewpoints where appropriate, satisfying flight controls, and combat as a gameplay capability. A short, polished loop is the first acceptance target; it is not a claim that a whole star system, caves, combat AI, or all views ship in the first graphics milestone.

## Decisions and trade-offs

| Area | Direction | Reason / cost |
|---|---|---|
| Rendering | Vulkan, SDL3 host/input, VMA allocation, volk loader, Dear ImGui developer telemetry | Explicit compute, indirect drawing, and GPU control align with planetary rendering. Vulkan/driver coverage and bootstrap complexity are higher than bgfx. Do not duplicate renderer abstractions until a real cross-backend requirement exists. |
| Platforms | Windows and Linux | Both need CI/build gates; do not imply macOS support. |
| Hardware | Mid-range gaming PC baseline, scalable settings | Quality tiers must reduce terrain density, render scale, shadow/cloud cost, and vegetation count predictably. Define exact minimum GPU/VRAM after a prototype is measured. |
| World scope | One star system in the initial release | A galaxy is a later content/streaming expansion, not a first milestone. The architecture uses data-driven body/system definitions but does not generate galaxy-scale content prematurely. |
| Terrain | Hybrid: spherical heightfield/quadtree for broad planet terrain; local editable volumetric regions for mines/caves and gameplay edits | Planet-wide voxels make storage, meshing, collision, networking, and persistence expensive. Local volumes preserve meaningful excavation while bounding cost. The boundary between immutable/regenerable terrain and persistent edits must be explicit. |
| Multiplayer | Single-player first; data/persistence interfaces should leave room for server authority and later co-op | No networking, replication, or security costs in the first playable slice. Never promise multiplayer from interface stubs. |
| Existing AETHER | Reuse tested systems where appropriate; keep engine reusable and game rules in Game | Physics, procedural meshes, tests, fixed-step simulation, and local terrain editing are candidates, not automatic fits. Existing outpost gameplay remains only if it serves this product direction. |
| Simulation feel | Assisted, approachable space travel, with enough physical continuity to make momentum and orbital/atmospheric regimes meaningful | Avoid hard-simulation demands unless playtests show they help the core loop. Implement and test flight feel before choosing fine physical fidelity. |

## Architecture boundaries

- `Engine/`: reusable platform, renderer, spatial math, terrain representations, streaming, assets, physics adapters, and job execution. It must not depend on `Game/`.
- `Game/`: craft handling, first/third-person player experience, combat, mining tools, resource rules, crafting/construction, objectives, save orchestration, and HUD.
- `Tests/`: deterministic unit/math tests, headless simulations, persistence tests, and renderer/scene tests where practical. GPU-dependent tests must be separately labeled and must report skipped prerequisites honestly.
- `Docs/`: decisions, platform support, performance budgets, and measured gate evidence.

Core coordinates are 64-bit for system/body/world state. Rendering and physics use bounded camera-relative/local frames. Rebase events must be explicit, deterministic, and tested; no world gameplay state is stored only in a transient render-space float transform.

Terrain uses deterministic body seeds and stable chunk keys. Broad terrain is generated from body parameters and streamed by view/flight priority. Local edits are recorded as versioned edit data, not by serializing regenerated planet meshes. Local volumetric regions have explicit activation radii and memory limits. Collision detail is independent of render detail.

The renderer must progress from a verified SDL3/Vulkan window and minimal mesh to terrain compute, visible LOD transitions, and GPU-driven vegetation. GPU features require capability checks and a nonfatal diagnostic path; do not assume every Vulkan device supports a desired optional feature.

## Revised gates (one independently verifiable milestone at a time)

### Current implementation status

- **Gate 1 — Not started:** no SDL3/Vulkan application or GPU presentation path exists yet.
- **Gate 2 — Partial foundation:** `WorldPosition`/`FloatingOrigin`, stable seeded value/fractal noise, cube-face quadtree chunk keys, and a general worker pool are implemented with core tests. The general worker pool has an unbounded FIFO queue; a separate bounded, prioritized, deduplicating chunk-request queue is integrated with a planet-patch streamer that caps dispatched work to worker count and returns completed meshes. Queued work can be canceled; in-flight cancellation currently discards results after generation rather than interrupting CPU work. Planet/body registry, terrain cache/unload policy, and local-frame physics integration remain outstanding.
- **Gate 3 — CPU reference only:** deterministic spherical height sampling and cube-sphere patch mesh generation with outward winding and shared same-face edge samples exist for tests/reference use. No GPU terrain patch rendering, dynamic LOD selection, atmospheric renderer, or performance gate has been implemented.
- **Gates 4–8 — Not started:** no hybrid editable volumes, spacecraft loop, new mining/building game systems, or planetary persistence have been implemented.

This status is deliberately separate from the legacy outpost test status. The Gate 2 foundation does not satisfy Gate 2 until the remaining listed systems and acceptance tests are complete.

### Gate 1 — Platform and Vulkan vertical slice

- Preserve existing default/headless build and tests.
- Add a separate SDL3 + Vulkan app target; do not replace or break `AetherGame` during the initial renderer migration.
- Initialize SDL3, obtain required instance extensions, create Vulkan instance/device/surface/swapchain, present a cleared frame, handle resize/out-of-date swapchains, and shut down cleanly.
- Integrate volk and VMA on the Vulkan path. Add Dear ImGui Vulkan/SDL3 backend only after the basic frame lifecycle is stable; show FPS/frame timing and device information.
- Compile shader assets through a deterministic CMake target; fail clearly if the compiler is required but absent. Keep validation layers optional on systems without the SDK/layers, and make the selected validation mode visible in logs.
- Verify Linux and Windows configure/build/test in CI. Verify runtime rendering, resize, close, and validation-layer diagnostics on real Vulkan-capable machines. A software/headless CI runner cannot claim the visual/runtime portion.

### Gate 2 — Spatial foundation and deterministic streaming primitives

- Add tested double-precision world/body positions, robust origin rebasing, coordinate conversion, stable chunk/body identifiers, and deterministic PRNG/noise utilities.
- Add a general-purpose cancellable job/streaming scheduler only with queue-priority, shutdown, and failure tests. Do not conflate Jolt's internal worker pool with world streaming.
- Test large offsets, repeated rebases, exact local invariance, cancellation, bounded work, and reproducible chunk generation.

### Gate 3 — Planet rendering prototype

- Render a seeded spherical body from distant view to local terrain using a measured, bounded quadtree/patch scheme.
- Establish crack-free patch edges, screen-space LOD policy, frustum/horizon culling, local camera-relative transforms, and basic atmospheric/solar lighting.
- Measure CPU frame time, GPU frame time, memory, visible patches, and streaming latency; do not declare a performance target without reproducible measurements.

### Gate 4 — Landable region and hybrid editable terrain

- Land on a selected body region, collide against terrain, and activate a bounded editable local volume.
- Implement dig/deposit with material conservation, deterministic edit representation, persistence/reload, and safe unload/reload. Evaluate generated collision separately from visual meshes.
- Verify edits remain in place across chunk streaming, origin shifts, save/load, and process restart. Validate memory bounds for worst-case local edits.

### Gate 5 — Spacecraft travel and approach loop

- Implement input abstraction, controllable craft, assisted space flight, atmospheric flight regime, camera(s), approach/landing/takeoff states, HUD, and deterministic flight tests.
- Prove one complete space-to-surface-to-space route on a small test system. Add control responsiveness, landing safety, and frame-time acceptance criteria based on actual playtests.

### Gate 6 — Resource loop, first-person exploration, combat, and construction

- Add first-person local movement, mining tool interaction, resource inventory/processing, useful building/repair, and a compact combat encounter.
- Keep gameplay and mission logic in Game. Verify interactions and resource conservation headlessly; validate camera, aiming, collision, and readability in runtime sessions.

### Gate 7 — Content, atmosphere, population, and system scale

- Add biome/climate variation, oceans/clouds if appropriate, vegetation and settlements using instancing/LOD, and second/third bodies in the system.
- Profile low/mid/high quality settings on representative Windows and Linux hardware. Add streaming stress tests and verify fallback behavior.

### Gate 8 — Persistence hardening and co-op readiness review

- Version saves for player, craft, local terrain edits, and constructed objects; atomic writes, corruption handling, migration strategy, and backup/restore tests.
- Review stable IDs and ownership boundaries for possible authoritative server simulation. This gate does not itself implement multiplayer; implement co-op only after a separate scope and threat-model decision.

## Verification rules

- Each gate has a distinct checklist, clean configure/build, unit/integration tests, and platform-specific evidence. Continue to the next gate only when prior failures are fixed or documented as explicitly unsupported with a plan.
- Existing tests remain regression gates. A green legacy test suite does not prove new Vulkan rendering or planetary gameplay.
- For every performance claim, record hardware, resolution, build type, settings, scene/seed, capture method, and percentile frame timings. Keep CPU and GPU timings distinct.
- Test what can be tested in CI. Label GPU/driver/visual checks as manual when they cannot run headlessly; report the exact missing capability rather than marking them passed.
- Keep generated build products and large art/data out of Git unless the asset policy explicitly requires them.

## Existing code migration notes

- Keep the current deterministic tests and inspect existing physics, seed/RNG, terrain-edit, procedural geometry, and save code for reuse.
- Existing `Terrain` is a local heightfield system, not spherical terrain or a cave-capable volume. Reuse its edit/material invariants only if they can be expressed independently from its current bounded grid assumptions.
- `SoftwareRenderer` remains valuable for headless rendering tests and diagnostics, but it cannot satisfy the Vulkan renderer gate.
- Existing atmosphere/fog is local outpost shading, not physically based planetary atmospheric scattering.
- The current game's resource/electrical systems may supply reusable resource/construction behavior; they do not establish an orbital/flight game loop.
- Do not silently remove AETHER: OUTPOST functionality or turn on mandatory graphics dependencies for headless users during the bootstrap. Preserve the old target until the Vulkan path is verified on both desktop platforms.

# AETHER Planetary Sandbox — Product and Engineering Direction

**Status: approved direction. The spatial/celestial/LOD foundation and the first GPU terrain slice are implemented and tested; the editable-volume and gameplay gates remain open.**

This document supersedes the outpost-only product goal where it conflicts. It does not discard existing tested code: each module must be assessed and retained only when its behavior, coordinate assumptions, and performance model suit the new game.

**Running it:** see `Docs/RUNNING_PLANETARY.md`. The planetary frontend is *not*
built by `run.bat`; it needs `cmake --preset planetary` (or
`-DAETHER_BUILD_PLANETARY_APP=ON`) and a Vulkan SDK.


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

- **Gate 1 — Implemented, runtime verification pending:** an optional `AetherPlanetaryGame` target creates an SDL3 window, Vulkan instance/device/swapchain, VMA allocator, volk loader, and Dear ImGui overlay. Shaders compile through a CMake/glslang target. The target is opt-in (`AETHER_BUILD_PLANETARY_APP=ON`) so headless builds keep working. Real GPU/driver evidence still has to be recorded on Windows and Linux.
- **Gate 2 — Foundation complete:** `WorldPosition`, `FloatingOrigin`, `DVec3`/`DQuat`/`DTransform`, `LocalFrame`, `CelestialSystem`, stable body/chunk ids, deterministic noise, a bounded prioritized chunk queue, and a cancellation-aware planet streamer exist with 121 core test cases. `PhysicsWorld::shift_world` rebases Jolt bodies and hinge anchors without activating sleeping bodies. The general worker queue is still FIFO internally; the streaming queue on top of it is bounded and prioritized.
- **Gate 3 — First GPU slice implemented:** deterministic cube-sphere patches render with camera-relative transforms, per-body double-precision positions and quaternion rotation, view-dependent LOD with optional frustum/horizon culling and hysteresis, a procedural star/sun sky, dynamic sun direction, and separate planet/moon patch caches. Patches also carry sampled biome albedo/roughness/water, so climate and material transitions are visible without texture assets. The render pass now carries a D32 depth attachment that terrain depth-tests against; atmosphere, clouds, shadows, and GPU-driven vegetation are not implemented.
- **Gates 4–8 — Not started:** no hybrid editable volumes, spacecraft loop, new mining/building game systems, or planetary persistence have been implemented.

This status is deliberately separate from the legacy outpost test status. The GPU slice proves the coordinate/LOD/celestial architecture; it does not by itself satisfy the landable-volume or gameplay gates.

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
- Current implementation: skirted patches, 64-bit body-local vertices with a quaternion push constant, screen-space error selection, opt-in conservative frustum/horizon culling, deterministic hysteresis, a procedural star field with a sized sun disk, and sun direction from the analytic star.
- Implemented: a depth attachment (ADR-0021) and per-vertex geomorphing toward each patch's parent LOD (ADR-0022).
- Implemented: an exponential atmosphere with quadratic drag and terminal velocity (ADR-0026), a gravity/orbital-speed helper with Hohmann transfer budgets (ADR-0028, ADR-0031), and a fixed-step lander model with optional thrust (ADR-0027) covering descent, ascent and burnout, used by the sandbox lander.
- Still open: atmospheric *scattering* (visual), craft-level (multi-body) landing, staging/pitch-program ascent (a single vertical stage tops out near 33 km with realistic drag), and measured frame-time evidence.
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

## Implemented planetary path

The current code path, from authoritative state to pixels, is:

1. `CelestialSystem` resolves star, planet, and moon state as a pure function of
   simulation time (positions, orientations, tidal locking, sun direction).
2. `PlanetLodSelector` chooses body-local cube-sphere leaves from a camera
   position rotated into the body frame. Culling and hysteresis are opt-in and
   conservative; `PlanetLodState` makes refinement sticky per body.
3. `PlanetPatchCache`/`PlanetStreamer` generate bounded, cancellable patches at a
   caller-chosen resolution. Root patches are uploaded first so the planet is
   visible immediately; refined siblings replace them atomically.
4. `PlanetPatchBuilder` samples `PlanetTerrainBiomeSystem` per vertex when a
   biome system is installed, carrying height, albedo, roughness, and water into
   the patch. Water vertices are pinned to `radius_m + sea_level_m` and given a
   radial normal, so a water body renders a flat sea-level shell instead of a
   submerged copy of the seabed; the sampled seabed height stays in the vertex
   for shading and future bathymetry. Ocean-free bodies set
   `has_oceans = false` so airless moons do not render as water worlds.
5. `VulkanBootstrap` uploads vertices in body-local `float` relative to a double
   patch origin. At draw time it computes
   `body_position + body_rotation * patch_origin_body - camera_world` in double,
   narrows that small remainder, and passes the body quaternion plus sun direction
   as push constants. No vertex buffer is rebuilt when the body rotates.
6. `Sky.vert`/`Sky.frag` draw a direction-locked star field and a sun disk sized
   from `star_radius / orbit_radius`. `PlanetTerrain.vert` rotates positions,
   normals, and the local up direction; `PlanetTerrain.frag` shades per-vertex
   biome albedo plus a roughness-aware highlight for water/ice.
7. `CelestialCamera.h` carries a yaw/pitch camera from a previous body transform
   to the current one. The planetary app anchors within ten body radii, uses a
   one-frame hand-off when the nearest body changes, and marks the scene
   `override_camera` so the engine adopts the corrected pose. The same header
   provides `camera_surface_clearance`/`push_camera_above_surface`, so the floor
   follows the sampled height field instead of the body's worst-case relief; the
   engine applies that clamp after the callback (the callback is what moves the
   camera), in bounded radial steps so a cliff cannot be tunnelled.
8. `PlanetSurfaceContact.h` answers "what is under me": it samples the height
   field for altitude and an analytic normal (continuous across patches and LODs),
   and resolves contact by placing the point on the surface with only the inward
   velocity removed, so a fall stops, forward speed survives, and slopes steeper
   than the limit are reported as sliding. The sandbox runs a small lander through
   this path and shows its altitude, slope and rest time in the HUD.
9. `PhysicsWorld::shift_world` and `LocalFrame` are the local-physics bridge. A
   moon trip reuses the same `relative_position` + rebase path; it does not load a
   new scene.

**Geomorphing.** `PlanetPatchBuilder` also stores a per-vertex offset toward the
parent LOD's surface: the parent samples the same deterministic height function on
the child's even grid lines, so those vertices are already exact and only the
odd lines need an offset, computed by bilinear interpolation of the parent
lattice. The shader adds `morph_weight * morph_offset`; `patch_morph_weight`
drives that weight from the same projected-error metric that selects LOD, so a
patch becomes fully detailed exactly when it would be split again. This removes
the crack at LOD boundaries without a stitching pass. Odd resolutions cannot
express the parent lattice, so they keep `morphable = false` and fall back to
skirts.

**Camera floor.** The old floor was `radius + relief + 2 m`, i.e. the body's
highest possible peak, so a valley could never be entered and the camera hovered
far above visible ground. The floor now samples the height field along the camera's
own direction (rotated into the body frame) and pushes the camera out to a
3 m clearance with at most 8 m of correction per frame. Slopes converge over a few
frames rather than teleporting, and a sampling failure falls back to the old
conservative bound.

**Cost note:** analytic normals need four extra height samples per vertex, and the
geomorph offsets need none — they reuse the patch's own positions. A level-0 64x64
patch with skirts now builds in ~7.0 ms on one core (5.8 ms before the morph
pass); higher LODs have far fewer vertices, so the startup root set remains
around 70-90 ms. Flattening water
vertices costs one branch per vertex and no extra sampling, because the sea-level
sample comes from the same biome query.

**Depth.** The engine replaces the color-only render pass from the ImGui helper
with one that also carries a `VK_FORMAT_D32_SFLOAT` depth attachment; the pass,
framebuffers, and every dependent pipeline (ImGui, sky, terrain) are rebuilt
together on swap-chain resize. Terrain depth-tests and depth-writes with
`VK_COMPARE_OP_LESS_OR_EQUAL` against a 0..1 Vulkan-convention projection, so
inter-patch and future object occlusion no longer depend on draw order; patches
are still sorted near-to-far purely so early depth rejection saves shading. The
projection and its depth properties live in `PlanetaryProjection.h` and are unit
tested, because this build environment has no Vulkan ICD to run the pipeline.

**Known limits in this slice:** the depth attachment is not yet used for a
transparent water pass, shadow mapping, or a reverse-Z float depth buffer; the
sky is drawn first with depth test disabled and does not write depth. Terrain
generation is CPU-side, and planetary atmosphere/geomorphing are absent. Near a body the camera is now body-anchored (it spins and
translates with the body); above ten body radii it becomes free-flying, and the
hand-off deliberately waits one frame to avoid a teleport. Those are explicit
next steps, not hidden assumptions.

## Build and run the planetary slice

The default configure keeps the headless engine and game buildable without a
Vulkan SDK. To build the GPU sandbox:

```sh
cmake -S . -B build -G Ninja \
  -DAETHER_BUILD_PLANETARY_APP=ON \
  -DAETHER_BUILD_GAME=OFF
cmake --build build --target AetherPlanetaryGame
./build/bin/AetherPlanetaryGame
```

Requirements: Vulkan development headers/loader, a Vulkan-capable driver, SDL3
(fetched and pinned by CMake), and `glslangValidator` on `PATH` or supplied by the
Vulkan SDK. The target compiles `PlanetTerrain.vert`, `PlanetTerrain.frag`,
`Sky.vert`, and `Sky.frag` to SPIR-V as part of the build.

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

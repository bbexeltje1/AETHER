# AETHER — Roadmap

> **Product direction update:** The verified implementation status below describes the existing AETHER: OUTPOST foundation. The target product has shifted to the planetary sandbox defined in [Docs/PLANETARY_SANDBOX.md](Docs/PLANETARY_SANDBOX.md). Legacy phase numbers are retained as historical status; they do not map to the new planetary gates. The next implementation milestone is the new Gate 1 SDL3/Vulkan vertical slice, while keeping the existing headless game/tests working.

Honest status. An item is only marked **Done** when it is implemented, builds, and
is covered by a passing test. Anything else is marked as not started or partial.

Legend: **Done** = implemented + tested · **Partial** = real code, incomplete ·
**Not started** = no code yet.

---

## Phase 0 — Project foundation — **Done**

| Item | State | Notes |
|---|---|---|
| CMake build (Ninja + VS2022), presets | Done | `CMakePresets.json`, C++20 |
| Vendored pinned dependencies, offline build | Done | 9 libraries, licences kept |
| Logging (levels, sinks, ring buffer, compile-time strip) | Done | `Tests/Unit/Core/LogTests.cpp` |
| Clocks + fixed-step accumulator + interpolation alpha | Done | 60 Hz fixed step |
| JSON configuration with typed accessors | Done | `Assets/Config/Aether.World.json` |
| Math: transform, AABB, ray, frustum, camera | Done | `MathTests.cpp` |
| CI (Windows x64 + Linux) | Partial | Linux job green; Windows jobs pinned to `windows-2022` and run on every push |
| MSVC runtime consistency (`/MD` everywhere) | Done | `CMP0091` + `CMAKE_MSVC_RUNTIME_LIBRARY`; Jolt's `USE_STATIC_MSVC_RUNTIME_LIBRARY` forced `OFF`; configure-time verification; dedicated CI job |
| Docs: README, ROADMAP, ARCHITECTURE, ADRs, TESTING | Done | this repo |
| Docs: CHANGELOG, CONTRIBUTING, ASSETS, PERFORMANCE | Done | |

## Phase 1 — Renderer and window — **Partial**

> **Status note (MSVC).** The renderer itself is implemented and tested on Linux.
> The first native Windows/MSVC build exposed a linker configuration fault that
> had nothing to do with the renderer: Jolt compiled with the static MSVC runtime
> (`/MT`) while every AETHER target used the dynamic one (`/MD`), producing
> `LNK2038` and then `LNK2005`/`LNK1169`. The cause was Jolt's
> `USE_STATIC_MSVC_RUNTIME_LIBRARY`, which defaults to `ON` for MSVC and which the
> vendored integration never overrode.
>
> That is now fixed at the configuration level: the runtime is set once
> project-wide, the Jolt option is forced `OFF` before its subdirectory is added,
> and a configure-time check fails the build if any target disagrees. The fix was
> verified against Jolt's exact CMake logic — with the option `OFF`, Jolt no
> longer overrides the runtime, and both Jolt's and AETHER's targets resolve to
> `MultiThreadedDLL`. See `Docs/BUILD_WINDOWS.md`.
>
> **Verified on real MSVC.** There is no Windows toolchain in the development
> sandbox, so the verification runs on GitHub-hosted `windows-2022` runners. On
> commit `764f5fb` all three CI jobs pass end to end: `Windows MSVC runtime
> consistency` (Jolt's emitted flag is asserted, the game and all five test
> executables link, every suite runs, `--selftest`, `--simulate` and `--render`),
> `Windows x64 (MSVC Release)` (configure, build, `ctest`, self-test, rendered
> frame) and `Linux (GCC, RelWithDebInfo)`.
>
> A second, unrelated fault surfaced during that verification. `/GR-` and
> `/EHs-c-` were applied to the whole engine target to match Jolt, but only
> `PhysicsWorld.cpp` includes Jolt. `Config.cpp` parses JSON inside `try`/`catch`
> and, with unwinding disabled, a thrown `parse_error` left the frame without
> running destructors, so `AetherTests_Core` died with `0xc0000409` while the
> other four suites passed. The flags are now scoped to that one source file,
> which removed the crash. See `Docs/BUILD_WINDOWS.md`.

The renderer is real: a from-scratch software rasteriser with its own
framebuffer, depth buffer, PNG output, culling, fog and debug lines. The window
and a GPU backend are not built yet, so the game renders offline.

| Item | State | Notes |
|---|---|---|
| Framebuffer + depth buffer + resize | Done | `Framebuffer`, `DepthBuffer` |
| Perspective camera, view/projection | Done | `CameraParams`, `camera_view_projection` |
| Mesh upload from `MeshData`, instancing | Done | `SceneRenderer::add_mesh`; one mesh shared by many instances |
| Triangle rasteriser (edge functions, barycentrics, perspective-correct depth) | Done | `SoftwareRenderer` |
| Back-face culling, near/far clipping, frustum culling | Done | per-instance and per-triangle |
| Directional + sky/ambient lighting, tone mapping | Done | `srgb_to_linear` at the shading boundary |
| Directional shadow map for explicitly marked instances | Partial | Fixed 192x192 software reference map with filtered sampling; first-person hidden head retains its shadow; Vulkan backend owns production GPU resources |
| Terrain chunk rendering, wind-blown dust fog | Done | analytic height-integrated fog + uniform extinction |
| PNG frame output | Done | `PngCodec`, `save_frame_png` |
| Deterministic, seeded geometry per prop | Done | `generate_prop_mesh` |
| Debug draw (collision proxies, grid, AABBs) | Done | `debug_box`, `debug_grid` |
| Game-to-renderer scene glue | Done | `OutpostView` |
| SDL3 window + input, vendored | Not started | |
| bgfx GPU backend, shader pipeline | Not started | |
| Dear ImGui developer overlay (power, weather, perf) | Not started | |

Vertex-normal lighting is flat per triangle — sufficient for the blocky asset
style, and the next step for a GPU backend is to upload the same `MeshData`.

## Phase 2 — Asset pipeline — **Partial**

| Item | State |
|---|---|
| `MeshBuilder` (vertex/index/normal/UV/colour/material/bounds/submeshes) | Done |
| Deterministic procedural generators (~40 assets) | Done |
| Separate collision proxies (box/sphere/capsule/cylinder/convex/compound) | Done |
| Triangle-budget validation per asset class | Done |
| Mesh validation (finites, index range, degenerate removal, mass props) | Done |
| glTF/GLB loading via fastgltf | Not started |
| meshoptimizer vertex-cache/simplification/LOD | Not started |
| `AetherAssetTool` CLI (gen/validate/optimise/pack/stats) | Not started |
| Binary asset format + loader | Not started |

`Tests/Assets/*` covers 66 cases over the finished parts.

## Phase 3 — Physics — **Done (core) / Partial (gameplay bodies)**

| Item | State |
|---|---|
| Jolt integration behind an engine-only API | Done |
| Configurable gravity (moon 1.62 m/s² default) | Done |
| Static / kinematic / dynamic bodies, sleep, interpolation | Done |
| Layer filtering, sensors, raycasts, overlap queries | Done |
| Contact callbacks mapped to stable AETHER ids | Done |
| Kinematic doors and elevators with velocity limits | Done |
| Character controller (player capsule, step-up, slopes) | Done | Sprint, acceleration/air control, jump/gravity, stair traversal, and fixed-step interpolation; `Tests/Physics/PhysicsWorldTests.cpp` |
| Vehicle (Jolt wheeled vehicle: rover) | Not started |
| Spring-grab carry interaction | Partial — force model tested, needs a held body |

## Phase 4 — World simulation — **Partial**

| Item | State |
|---|---|
| Electrical network graph, power/charge/brownout model | Done |
| Cable plug/unplug interaction, switches, isolation | Done |
| Generators with load-scaled fuel burn | Done |
| Batteries: charge/discharge, round-trip losses, caps | Done |
| Weather state machine, deterministic per seed | Done |
| Weather → solar efficiency coupling (dust, shading, daylight) | Done |
| Time of day, day length, daylight curve | Done |
| Wind direction/speed with storm coupling | Done |
| Triggered doors/elevators/lights from power state | Partial — network state is real, the actors are not spawned yet |
| Outpost layout and prop placement | Not started |
| Rover driving + cargo | Not started |

## Phase 5 — Terrain — **Done (heightfield) / Not started (voxel)**

| Item | State |
|---|---|
| Chunked heightfield, seamless borders | Done |
| Procedural generation (deterministic, seeded) | Done |
| Dig / deposit / compact with material conservation | Done |
| Material transfer for digging, pads and tracks | Done |
| Persistent vehicle tracks | Done |
| Wind erosion tied to weather | Done |
| Per-chunk render meshes, dirty-only rebuild | Done |
| Per-chunk collision meshes (separate from render) | Done |
| Save/load of heights, materials, loose volume | Done |
| Voxel/volumetric terrain | Not started — storage is isolated for this purpose |

## Phase 6 — Persistence — **Partial**

| Item | State |
|---|---|
| Versioned, validated save format per system | Done (electrical, weather, terrain) |
| Corruption rejected with a reason, never a crash | Done |
| Atomic write (temp + rename) | Not started — needs the world save aggregator |
| Migration from older versions | Not started |
| Stable ids, no raw pointers in saved state | Done |

## Phase 7 — Game layer — **Not started**

**Partial:** on-foot player movement, a procedural articulated rig, and unified first-/third-person cameras are implemented and tested. Interaction raycast + held items, inventory, power HUD, objectives/tutorial, and save/load UI remain unimplemented.

---

## Test status (today)

| Suite | Cases | Assertions |
|---|---|---|
| `AetherTests_Core` | 36 | 131 |
| `AetherTests_Assets` | 66 | 62 654 |
| `AetherTests_Physics` | 38 | 286 |
| `AetherTests_Game` | 85 | 3 656 |
| **Total** | **225** | **66 727** |

All passing on Linux/GCC 12.2 (RelWithDebInfo). The Windows/MSVC configuration is
defined but has not been run in this environment.

## Next implementation steps, in order

1. SDL3 window + input + bgfx renderer, drawing a lit triangle from procedural data.
2. Mesh upload path and a visible outpost module.
3. Terrain chunk rendering with fog driven by `WorldSimulation::dust_density()`.
4. Dear ImGui overlay showing power buses, weather, timings.
5. Player capsule character controller over terrain collision.
6. Rover with Jolt vehicle constraints and terrain friction/tracks.
7. Spring-grab carry + battery/cable placement gameplay.
8. World save aggregator with atomic writes and migration.

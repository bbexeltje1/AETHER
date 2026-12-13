# AETHER `dev`: integrated build, merge summary and audit

Date: 2026-12-12
Branch: `dev`, branched from `arena/b1a5c30f-aether` (`6406c02`)
Merged: `arena/c30ebab0-aether` (`ef65054`, "Add excavation gameplay and menus")
`main` is untouched at `5ec616e`.

## Why there was no `dev` branch

There was nothing wrong with the merge. The previous attempt could not publish it:
its GitHub connector returned `403 Resource not accessible by integration` and its
sandbox had no git credentials, so the commits only ever existed in a local clone.

This session has write access (`admin` on the repository), so `dev` is created and
pushed for real. No bundle and no manual `git fetch` steps are needed.

## The merge

| | |
|---|---|
| Merge base | `71e6c82` "run.bat: detect standalone Build Tools" |
| Merged commit | `e9ff189` (true `--no-ff` merge, two parents) |
| Follow-up | `69aa0a9` adds `dev` to the CI push triggers |
| Conflicts | **None** |

The two sides diverged from `run.bat`. They barely overlap:

* The navigation side (`arena/b1a5c30f`) touched **planetary** terrain — `PlanetTerrain.*`,
  the two GLSL shaders, `PlanetLodSelector`, `PlanetPatchCache`, the streamer — plus the
  Windows/MSVC and CI work.
* The excavation side (`arena/c30ebab0`) touched **game** terrain — `Terrain.*`,
  `DigScoopDumpLoop`, `JoltDiggingTool`, `TerrainTransfer`, `Vehicle`, `PhysicsWorld` —
  plus the SDL3/ImGui menus.

The exact intersection of the two sides is **two files**: `CMakeLists.txt` and
`Tests/CMakeLists.txt`. Everything else was disjoint. Both sides' intent survived
the merge:

* all three options are present and default `OFF` (`AETHER_BUILD_PLANETARY_APP`,
  `AETHER_BUILD_INTERACTIVE`, `AETHER_SDL_HEADLESS`);
* all five test suites still exist and the merged `Tests/CMakeLists.txt` includes
  the files from both sides (26 test sources, versus 25 and 16 on the two tips);
* nothing from either side was dropped.

Size: 56 files, +169 503 lines — of which ~169 000 is vendored `ThirdParty/imgui`
and `ThirdParty/miniaudio`. First-party change is 38 files / ~3 600 lines.

## Verification (Linux, GCC 12.2, Ninja, CMake 4.5, RelWithDebInfo, 2 cores)

| Configuration | Result |
|---|---|
| CI configuration (tests on, editor/tools off) | builds clean; **5/5 ctest suites pass** |
| Test detail | **337 test cases, 75 954 assertions, 0 failures** |
| `AetherGame --selftest` | passes, 0 failures |
| `AetherGame --render` | writes a 3.7 MB PNG |
| `AETHER_WARNINGS_AS_ERRORS=ON` | builds with **zero warnings** |
| `-DAETHER_BUILD_INTERACTIVE=ON` | `AetherExcavationChallenge` builds and links; 5/5 suites pass |
| `-DAETHER_BUILD_PLANETARY_APP=ON` (Vulkan headers + loader + glslangValidator built locally) | `AetherPlanetaryGame` builds and links; shaders compile to SPIR-V; 5/5 suites pass |

Building the planetary app mattered: the merge rewrote `PhysicsWorld` (+471 lines) and
`Terrain`, which the Vulkan frontend links against. It still builds, so the merge did not
break the navigation side's app.

**Not verified here:** Windows/MSVC (no Windows machine), and running either app on real
hardware. Under the dummy SDL video driver `AetherExcavationChallenge` initialises and runs
its loop without crashing; `AetherPlanetaryGame` exits correctly with
`Vulkan support is ... not available in current SDL video driver (dummy)`. Nothing here
says anything about visuals, input feel, or Vulkan on a real GPU.

Neither opt-in app is in any CI job, so a green CI does **not** cover the excavation game
or the Vulkan app. Only `AetherGame` is covered.

## Audit: what exists, what is missing

### Main menu — exists
`Game/Source/ExcavationChallenge.cpp`, Dear ImGui over the SDL3 renderer backend.
Four screens: **Main Menu** (Begin Excavation / Options / Quit), **Pause**
(Resume / Options / Return to menu / Quit), **Options** with DISPLAY, AUDIO and CONTROLS
tabs, and the play screen. Options has FOV, mouse sensitivity, window size, fullscreen,
vsync, three volume sliders and key rebinding for all nine actions, persisted through the
config system. Menu sounds via miniaudio.

Missing: no save/load, no level or mission select, no gamepad bindings, no new-game flow
beyond the single challenge.

### Excavator and digging — exists, as one challenge
Jolt-backed scoop/carry/dump loop (`DigScoopDumpLoop`, `JoltDiggingTool`, `TerrainTransfer`),
a terrain heightfield that is genuinely deformed, with volume conserved between cut and pile.
Jolt vehicle and terrain-physics sync (`TerrainPhysicsSync`, `RoverTerrainInteractor`,
`Vehicle.h`), an on-foot player that can enter and exit the machine
(`PlayerVehicleInteraction`), and a HUD with cut/load and delivered volume.
Covered by tests added in the merge (~286 lines in `TerrainTests`, ~395 in
`PhysicsWorldTests`, plus `CharacterInteractionTests`).

Missing: one machine only; no bucket/tool variety; no materials; no fuel or power tie-in to
the existing electrical network; the excavation heightfield is **not** connected to the
planetary terrain.

### First-person view — exists
`C` toggles. Camera sits at actor eye height (inside the cab while driving; the excavator
mesh is hidden in first person while driving). Mouse look with pitch clamping.

Missing: no head bob and no cab interior. The camera aspect ratio is hard-coded.

### Third-person view — exists
Orbit-style chase camera (5 m on foot, 7 m in the vehicle) with a physics raycast from the
target to the camera so it does not clip through geometry. Person mesh shown on foot,
excavator when driving.

Missing: no zoom, no user-set collision distance, no smoothing.

### Renderer — CPU only, in the game
The game renders on the **CPU** with `Engine/Renderer/Source/SoftwareRenderer.cpp`
(505 lines): triangle rasteriser, lighting, fog, PNG output. In the interactive game it
renders into an 800x450 buffer which is uploaded to a streaming SDL texture and scaled to
the window. SDL's renderer (possibly GPU-backed) only blits that texture and draws ImGui.
**That is not GPU scene rendering.** It is single-threaded with no `JobSystem` use in the
render path and per-frame `std::vector` allocations.

I measured the interactive path, which had no recorded figure before:

| Resolution | Time per frame |
|---|---|
| 800x450, supersample 1 (what the game uses) | **41-50 ms** (~20-24 fps ceiling) |
| 1280x720, supersample 2 (what CI renders) | ~380 ms |

So the playable path is not the ~3 fps that `Docs/PERFORMANCE.md` implies — that figure is
for the 1280x720 2x offline render. But 40-50 ms of CPU rasterisation is still the hard
ceiling on play before any GPU work, and it is a fixed cost the window size does not change.

**Defect found while auditing:** the graphics settings are misleading. The render buffer is
hard-coded to 800x450 in three places (`kRenderWidth`/`kRenderHeight` at the texture
creation, `settings.width = 800` in `initialize_scene`) and the camera aspect to
`800.0f / 450.0f`. The "Window size" option (960x540 / 1120x760 / 1600x900) only resizes the
**window**: the 3D scene is always rendered at 800x450 and upscaled, so choosing 1600x900
costs exactly what 960x540 costs and only adds blur. Fixing that is a prerequisite for
judging how the game actually looks.

### GPU path — it exists, but not in the game
The task's premise that only a software renderer exists is not quite right. On the base
branch there is an optional Vulkan app:

* `Engine/Renderer/Source/Vulkan/VulkanBootstrap.cpp` (1 051 lines, SDL3 + volk + VMA +
  Dear ImGui Vulkan backend) and two GLSL shaders (`PlanetTerrain.vert/.frag`, 49 lines);
* `Game/Planetary` (`AetherPlanetaryGame`, 127 lines), behind `AETHER_BUILD_PLANETARY_APP`,
  default `OFF`.

It draws **only** the camera-relative cube-sphere terrain patches from the streamed LOD
system: no outpost, no excavator, no characters, no terrain deformation, no sky, no shadows.
It is derived from the ImGui Vulkan example and uses the legacy render-pass path. It is a
proof of the planetary pipeline, not a replacement for the software renderer, and it is not
integrated with any gameplay.

### Libraries against the standing rules
* **Jolt** — in use (physics, vehicle, digging). Keep.
* **GLM** — in use. Keep.
* **EnTT** — vendored and linked into the engine, but **nothing includes it**. The
  simulation is not ECS-based today. Either adopt it or drop the dependency.

## Gaps for a real-time game, in suggested order

1. **Put the game on the GPU.** Extend `VulkanBootstrap` beyond terrain: a mesh pipeline for
   outpost/excavator/person, deformable-terrain patch upload for dig edits, depth, and
   lighting/fog parity with the software renderer. Keep the software renderer as the
   CI/golden-image reference.
2. **Fix the hard-coded render resolution** so the display settings mean something, and only
   then measure and set a frame budget.
3. **Unify the two apps.** Excavation runs on a local heightfield, the planetary app on a
   cube-sphere with no gameplay. One executable, one terrain model.
4. **Add CI coverage for the playable game.** Neither opt-in app is in any CI job, so nothing
   currently guards the merged gameplay code. Linux needs the SDL3 deps; the shaders can be
   checked with `glslangValidator`; a Windows build of the interactive app would prove the
   ~3.6k new lines under MSVC `/W4`.
5. **Decide on EnTT**: adopt it for entities or drop it.

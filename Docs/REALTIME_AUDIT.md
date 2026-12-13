# AETHER: audit before the real-time push

Read-only audit. No source file was modified. Current tip: `2c95801` on `dev`.

## Summary: what exists vs. what you're asking for

| You asked for | Reality today | Verdict |
|---|---|---|
| Playable window as the main target | `AetherExcavationChallenge`, optional (`AETHER_BUILD_INTERACTIVE`, default `OFF`) | **Exists, not default** |
| Remove PNG-only scaffolding | `AetherGame` is 100% headless; CI depends on `--render`/`--selftest` | **Needs separation, not deletion** |
| `run.bat` BOM + `PLAY` handling | **Already fixed** in `ad5bea9` | **Done** |
| Mirrored A/D, inverted yaw | Real bugs, exact lines identified | **Confirmed** |
| Rover tipping over on turns | Root causes identified: no anti-roll bars, high CoM | **Confirmed** |
| Scoop/dump wired to terrain | Works, but via a *fixed world spot*, not the bucket | **Partial** |
| Vulkan for gameplay | Separate renderer with **zero shared types**, terrain-only | **Prototype only** |
| Planet, biomes, trees, spaceship | Noise planet + palm-ish plants unused; no biomes, no ship | **Mostly absent** |

## 1. Build surface (`CMakeLists.txt`)

Targets that actually exist:

| Target | File | Notes |
|---|---|---|
| `AetherEngine` | `Engine/CMakeLists.txt:31` | CPU renderer only |
| `AetherGameWorld` | `Game/CMakeLists.txt:6` | gameplay library |
| `AetherGame` | `Game/CMakeLists.txt:54` | **headless**, zero `SDL_` calls |
| `AetherExcavationChallenge` | `Game/CMakeLists.txt:59` | the real playable app, opt-in |
| `AetherVulkanBootstrap` | `Game/Planetary/CMakeLists.txt:104` | Vulkan, opt-in |
| `AetherPlanetaryGame` | `Game/Planetary/CMakeLists.txt:122` | Vulkan demo, opt-in |

Options (`CMakeLists.txt:20-26`): `AETHER_BUILD_TESTS` (ON), `AETHER_BUILD_INTERACTIVE` (**OFF**),
`AETHER_BUILD_PLANETARY_APP` (**OFF**), `AETHER_SDL_HEADLESS` (OFF), `AETHER_WARNINGS_AS_ERRORS` (OFF).

**Dead options:** `AETHER_BUILD_EDITOR` and `AETHER_BUILD_TOOLS` are declared but **no such targets
exist anywhere** — nothing consumes them.

## 2. `run.bat`

- **BOM: already removed.** First bytes are `40 65 63` (`@ec`), commit `ad5bea9`.
- **Arguments: already fixed.** Tokens are read from `%*`, so `PLAY`, `PLAY=1` and `--play` all work.
- Still true: the default path runs 5 `:render` calls (`run.bat:219-223`) and launches the game only
  with `PLAY`. `start "" /wait` at `run.bat:432`.

## 3. Renderers: two incompatible paths

**CPU (what gaming uses).** `Engine/Renderer/Source/SoftwareRenderer.cpp`, driven by
`SceneRenderer.cpp`. Types `SceneInstance`, `TerrainDraw`, `CameraParams`, `MeshHandle` live in
`Engine/Renderer/Include/Aether/Renderer/SceneRenderer.h`. The game renders an internal
1280x720 scene (`kRenderWidth/Height`, overridable through `video.render_width/height` in
`settings.json` or `--render-size W H`) and blits it to an SDL texture scaled over the window.

**Measured (this machine, terrain + 58 instances):**

| Resolution | Before | Now |
|---|---|---|
| 800x450 | 46.8 ms | **26 ms** |
| 1280x720 | 110.9 ms | **60 ms** |

Current numbers after the outpost/dozer/water work, same scene plus a dozer blade,
push arms and the water surface (**full application frame**, `--screenshot`):

| Resolution | Before this work | Now |
|---|---|---|
| 800x450 | 27.2 ms | **29.6 ms** |
| 1280x720 | 68.0 ms | **68.2 ms** |

That delta is the contact-shadow composite (half-resolution difference of two
separable box blurs of inverse depth, +1-2 ms; a full-resolution naive window cost
+20 ms and was rejected) plus the blade and water geometry. The water surface is a
single mesh rebuilt only when a water cell changes, and the flow pass runs at 4 Hz
on a snapshot of the field (`Terrain::update_water`, ~0.4 ms), so neither is a
per-frame full-world remesh.

The gain is from tabulating the shading model once per frame (Lambert sun, hemispheric ambient, fog
optical depth, exposure + ACES + sRGB) and interpolating lighting across each triangle instead of
recomputing it per pixel. Rasterization is still 100% of frame time and still purely pixel bound, so
resolution is the remaining dial; a Vulkan backend is the only way past it.

**Vulkan (prototype).** `Engine/Renderer/Source/Vulkan/VulkanBootstrap.cpp` (1051 lines). Its entry point
is `run_vulkan_window(...)` in `VulkanBootstrap.h`, and its entire vocabulary is terrain:

```cpp
struct VulkanTerrainScene { patches, visible_patch_ids, camera, planet_radius_m, relief_m };
int run_vulkan_window(title, VulkanTerrainScene, draw_game_ui);
```

It draws **only** `RenderTerrain()` (line 632). There is **no mesh pipeline, no depth buffer for
arbitrary geometry, no lighting/fog parity, no material support**. It shares **no types** with
`SceneRenderer` — the two renderers are unrelated implementations.

Consequence: "bring up Vulkan for gameplay" is not wiring, it is **writing a mesh renderer**. The
`SceneRenderer` abstraction already has handles and instances, so the clean seam exists: implement a
`SceneRenderer` backend on Vulkan. That is the single most important architectural decision here.

## 4. Physics (`Engine/Physics/`, Jolt)

`PhysicsWorld.cpp` (~1450 lines) — real integration: bodies, characters, raycasts, hinge constraints,
`VehicleConstraint`, `TerrainPhysicsSync`.

Vehicle config: `Engine/Physics/Include/Aether/Physics/Vehicle.h`.

```cpp
std::array<VehicleWheelConfig, 4> wheels{{ ... 4 entries ... }};
// suspension 1.8 Hz, damping 0.65, min 0.12 m, max 0.48 m, steer 0.55 rad front only
```

Chassis in the playable game: `ExcavationChallenge.cpp:142-143` — box `(1.0, 0.65, 1.6)` m,
**900 kg**, and `PhysicsWorld.cpp:619` uses `EOverrideMassProperties::CalculateInertia`, i.e.
**computed from the box, not authored**. Center of mass therefore sits at the geometric centre.

**Root cause of tipping:** Jolt exposes anti-roll bars — `VehicleConstraint.h:167`
`GetAntiRollBars()`, `VehicleAntiRollBar.h` — and **our code never adds one**
(`grep` for `AntiRollBar` in `Engine/` and `Game/` returns nothing). Combined with a high computed CoM
on a narrow 2.0 m track and 4.8 Hz-class lateral transfer, a hard turn lifts a wheel and rolls.

## 5. Input (`Game/Source/ExcavationChallenge.cpp`)

**Mouse yaw.** Line 663: `camera_yaw += event.motion.xrel * settings.mouse_sensitivity;`
Forward is `(sin(yaw), 0, cos(yaw))` (line 210). That makes +yaw rotate toward **+X**, so moving the
mouse right turns the view left. The pitch line above it (664) is correct.

**A/D mirrored.** Lines 710-711:

```cpp
const Vec3 forward(std::sin(camera_yaw), 0.0f, std::cos(camera_yaw));
const Vec3 right  (std::cos(camera_yaw), 0.0f, -std::sin(camera_yaw));
```

Verified numerically: with `up = (0,1,0)`, the true right is `forward x up = (-cos y, 0, sin y)`.
The code's vector is **exactly its negation** at every yaw (e.g. yaw 0: code `(1,0,0)` vs true
`(-1,0,0)`). So `D` moves left. Pitch and W/S are unaffected.

**Vehicle path** (line 709): `desired_velocity = Vec3(input_x, 0, -input_forward)` — signs also worth
reviewing together with `VehicleControls::steering` (positive = right, per `Vehicle.h`).

## 6. Excavator scoop/dump: two parallel implementations

| Implementation | Fixed to physics? | Used by |
|---|---|---|
| `DigScoopDumpLoop` (+`TerrainTransfer`) | **No** — plain radius/depth edits at a passed point | **the playable game** |
| `JoltDiggingTool` (hinged bucket body, `JoltDiggingTool.cpp:11-45`) | **Yes** — dynamic bucket on a hinge on a kinematic boom, motor-driven, with released soil clumps | `AetherGame` (`Main.cpp:422`) + tests only |

So the good physics-driven digging is **built and tested but not in the game**. The game instead:

```cpp
void dig()  { bucket.scoop(Vec3(position.x, 0.0f, position.z), 1.5f, 0.08f); }   // line 281
void dump() { bucket.dump(kDumpZone, 3.0f, 90.0f); }                            // line 293
```

It edits terrain **under the chassis centre**, gated to a fixed strip
(`kTrench.x ± 5 m`, line 284) and dumps only inside a hard-coded 5 m circle (`kDumpZone`, line 34).
That is why digging "works" but feels wrong: it ignores bucket position, orientation, and travel.

## 7. World, planet, biomes, trees, ship

- **Local terrain** (`Game/World/.../Terrain.h`): heightfield, `chunk_resolution = 16`,
  `cell_size = 1.0`, `128 x 128 m`. This is the entire playable world.
- **Planet system** (`Engine/World/Include/Aether/World/`): `PlanetTerrain`, `PlanetStreamer`,
  `PlanetLodSelector`, `PlanetPatchCache`, `ChunkKey`, `ChunkRequestQueue` — **all header-only**, noise
  based (`PlanetTerrain.h:50` fractal3), with a job-system streamer.
- **Who uses it:** `Game/Planetary/Source/Main.cpp` **only**. **No gameplay code touches it.**
- **Biomes:** none. No biome concept exists anywhere.
- **Trees:** `generate_vegetation` (`Environment.cpp:371`) makes a stem + 8 fronds — a palm/plant, not a
  tree. Called **only by tests**; nothing places vegetation in any world.
- **Spaceship / flight:** absent. No ship, no flight model, no orbit, no atmosphere transition.
  "atmosphere" hits are `AtmosphereSettings` (fog), unrelated.

## 8. What CI actually protects

Linux, Windows and runtime jobs in `.github/workflows/ci.yml` run: build, `ctest`,
`AetherGame --selftest`, `AetherGame --render outpost.png`, plus (added recently) a **compile-only**
build of `AetherExcavationChallenge`. `Tests/Renderer/RendererTests.cpp` pins the PNG codec and
framebuffer. **No automated test drives the playable game's input, camera or vehicle.**

---

# Milestone plan

Ordered so every step keeps `main`/`dev` green and each one is independently reviewable.
M0 and M1 fix your immediate blockers; M2-M3 make it a real game; M4-M5 are the big bets.

## M0 — Make the game the default, without breaking CI (small, low risk)

1. Add `AETHER_BUILD_GAME` (default **ON**) which builds `AetherExcavationChallenge`; keep
   `AETHER_BUILD_INTERACTIVE` as its alias so existing commands work.
2. **Split `AetherGame` into two targets:** keep `AetherGame` headless for CI (`--selftest`,
   `--simulate`, `--render` untouched), and stop treating PNG output as "the game" in docs/`run.bat`.
3. `run.bat`: default to **build + launch the game**; move the five renders behind `RENDER=1`.
4. Un-deprecate: remove the dead `AETHER_BUILD_EDITOR` / `AETHER_BUILD_TOOLS` options (or wire them).
5. Extend CI: run the game with SDL's dummy driver for N frames and assert a clean exit — a real
   smoke test, not just a compile.

**Exit:** `run.bat` opens a window; CI still renders PNGs and passes.

## M1 — Input and vehicle feel (fixes your three complaints)

1. **Yaw:** `camera_yaw -= xrel * sensitivity` (line 663). One character.
2. **A/D:** derive right as `cross(forward, up)` instead of the hand-written mirrored vector
   (line 711); do the same for the vehicle basis and re-check `steering` sign end to end.
3. **Anti-roll:** add Jolt `AntiRollBar` pairs (front/rear) to `VehicleDefinition` +
   `PhysicsWorld` vehicle creation; author a lower, forward-biased CoM via an explicit mass-properties
   override instead of `CalculateInertia`.
4. **Tune:** raise lateral friction, soften rear damping, reduce steer at speed — validated by a
   **new automated test** that drives a hard turn for 5 s and asserts the chassis up-vector stays
   within ~25 degrees of vertical and no wheel leaves the ground.
5. Unit tests for the camera/movement basis (pure math, no GPU).

**Exit:** no mirrored controls, no rollover in a scripted slalom, tests prove both.

## M2 — Real digging (end-to-end, physics-driven)

1. Promote `JoltDiggingTool` into the playable game: hinged bucket body parented to the excavator
   chassis instead of a world-anchored boom, motor driven by `Space`, and `Q` reversing the bucket.
2. Replace the `kTrench` strip and `kDumpZone` circle with **bucket-tip-driven** `scoop`/`dump`
   (already implemented: `cutting_edge_position()`), so terrain changes where the bucket actually is.
3. Mass/volume feedback: bucket payload affects chassis mass so a full bucket visibly loads the
   machine; released soil becomes the clump bodies `JoltDiggingTool` already creates.
4. Tests: volume conservation (exists), plus a driving-while-digging integration test.

**Exit:** drive to any spot, scoop, drive, dump; terrain and HUD agree.

## M3 — Vulkan as a real renderer (the structural bet)

Decide the seam first: **implement `SceneRenderer`'s interface as a Vulkan backend**, so the game
keeps calling the same API and the CPU renderer stays as CI/golden reference.

1. Extract a `RenderBackend` interface from `SceneRenderer.h` (mesh upload, instance draw, camera,
   atmosphere, readback).
2. Implement `VulkanSceneBackend`: mesh pipeline (position/normal/colour), dynamic per-frame instance
   buffer, depth buffer, single directional + ambient light, fog matching `AtmosphereSettings`.
3. Terrain: reuse the existing `VulkanTerrainScene` machinery but feed it from `TerrainDraw` chunks,
   including re-upload of dirty chunks after a dig.
4. Runtime switch `--renderer=cpu|vulkan`; automatic fallback with a clear message.
5. Test: both backends produce a frame of the same scene within a perceptual tolerance (hash/SSIM),
   which is only possible *because* the CPU path stays.

**Exit:** the same game runs at 60 fps on Vulkan and still passes the golden-image test on CPU.

## M4 — From a slice to a planet

1. Pick **one** terrain truth. Recommended: keep the heightfield `Terrain` for the playable area and
   make the planet a **streaming provider of heightfield tiles** (biome parameters per tile), rather
   than two incompatible worlds.
2. Biomes: a `Biome` descriptor (palette, height bias, material mix, vegetation density) selected from
   noise; drives both terrain colour and scatter.
3. Vegetation: extend `generate_vegetation` into a small tree/rock library, instance it with a
   density map per biome, cull by distance. Reuse `SceneInstance` so no renderer work is needed.
4. Streaming: promote `PlanetStreamer` from header-only into a real module with tests, on the existing
   `JobSystem`.

**Exit:** walk across a biome boundary on continuous terrain, no pop of the ground underfoot.

## M5 — Vehicle and flight transitions

1. Generalise `PlayerControlMode { OnFoot, Vehicle }` to also carry `Flight`, and give each mode its
   own controller + camera rig behind one `PlayerController` interface.
2. Spaceship: a Jolt body with a simple 6-DOF thrust model; enter/exit uses the existing
   `PlayerVehicleInteraction` pattern.
3. Seamless transition: swap control mode without a loading screen; the camera rig blends and the
   streaming system re-targets its LOD origin to the ship.
4. Test: mode-switch state machine unit tests; a scripted takeoff/landing integration test.

**Exit:** walk to the ship, fly, land elsewhere, walk out — one continuous world.

## Risk notes

- **M3 is the expensive one** and it is the only item that can invalidate the rest; do it before M4/M5.
- `AetherExcavationChallenge` lives in one 772-line file; M1/M2 will be much easier after splitting it
  into `game_app` (loop/window/menus), `player_controller`, and `excavator`. Recommend doing that split
  as step 0 of M1.
- Nothing currently tests the playable game's behaviour, so every milestone above adds its own test.
- Windows verification is CI-only; the game is still not run on real hardware by anyone.

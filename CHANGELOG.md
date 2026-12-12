# Changelog

All notable changes to AETHER: OUTPOST are documented here.
Format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/);
the project follows [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added
- **`run.bat` (Windows one-step build and run)**: finds CMake and a C++ compiler,
  configures and builds `build\win`, runs the test suite, simulates ten minutes of
  world time, renders five reference frames into `output\` and opens them. Missing
  prerequisites produce an install command rather than a cryptic CMake error, and
  re-running after a pull is incremental. Paired with `.gitattributes` rules that
  keep `*.bat` at CRLF, since LF-only batch files break `goto` and labels.
- **Software renderer** (`AetherEngine`): complete offline renderer with no GPU,
  window or external image library. Perspective camera with look-at and
  projection matrices; edge-function triangle rasteriser with barycentric
  interpolation, perspective-correct depth, top-left fill rule and back-face
  culling; depth buffer with `LEQUAL`; per-instance frustum culling and
  per-triangle near/far clipping. Flat-shaded directional sun plus hemispheric
  sky/ambient, exponential tone mapping and ordered output. Renders the whole
  outpost at 1280x720 with 2x supersampling in roughly a third of a second on two
  cores.
- **PNG codec** (`PngCodec`): self-contained 8-bit RGBA writer and reader with
  CRC32 and Adler32, stored-DEFLATE compression and a colour-type-6 decoder that
  rejects dynamic Huffman, non-zero filters, interlacing and non-8-bit depth with
  explicit messages instead of silent corruption.
- **Scene layer** (`SceneRenderer`): mesh registry with shared instancing, terrain
  draw list with world bounds, camera presets, and a frame result carrying render
  statistics. Weather-aware atmosphere helpers convert dust density and daylight
  into fog density and sun intensity, so storms are driven by simulation state
  rather than hard-coded look.
- **Outpost layout generator** (`build_outpost`): builds a full base procedurally —
  hab row, service module, generators, battery bank, solar array, catwalk,
  terminal, blast door, landing pad, rover with four wheels, and scattered rocks,
  crates and debris. Every placement carries a stable id, a collision proxy
  independent of the render mesh, and an optional electrical node.
- **Outpost electrical wiring**: a real network with generator, solar array,
  battery bank, bus, hab lights, blast door, cargo elevator and a player-operable
  isolator switch. Opening the isolator darkens the hab in the rendered frame.
- **`validate_outpost`**: structural validation (empty layout, missing nodes,
  duplicate ids, non-finite transforms, absent or zero-size collision, runaway
  placement distance) so bad layout data fails loudly in tests and at boot.
- **`OutpostView`**: game-to-renderer glue that registers one shared mesh per prop
  variant and rebuilds instances each frame. Light bars are tinted from their
  electrical node's power state, which is what makes power loss visible.
- **Renderer test suite** `AetherTests_Renderer`: 37 cases covering framebuffers,
  the PNG round trip and corruption handling, device lifecycle, culling and depth
  order, back-face winding, lighting response, fog and extinction, sky gradient,
  sRGB conversions, debug lines, scene rendering, determinism and perf timing.
- **Outpost test suite**: 19 cases covering prop naming, layout composition,
  determinism, validation failures, electrical wiring, solar response to weather,
  mesh generation and budgets, mesh sharing, power-state tinting and a real frame
  render.
- **`AetherGame --render PATH.png`**: screenshot mode that runs the real fixed-step
  simulation and renders one frame with a real camera. Options: `--width`,
  `--height`, `--supersample`, `--dust`, `--daylight`, `--ground-view`,
  `--debug-draw`. Prints fog density, visibility, triangle and pixel counts, render
  time and the electrical summary for the same world it drew.
- **Supersample resolve** (`Framebuffer::downsample`, `SoftwareRenderer::resolve`):
  render targets above output resolution are box-filtered down before saving, so a
  "1280x720 at 2x supersample" frame really is a 1280x720 PNG. Previously the
  supersampled buffer was written directly, producing a 2560x1440 file at 4x the
  size. `RenderDevice::resolved_framebuffer()` exposes the display-size image so
  callers never need to know whether supersampling is on.
- Documentation: `Docs/RENDERING.md` with rendered reference frames in
  `Docs/Images/`.
- **Electrical network** (`AetherGameWorld`): graph-based power simulation with
  buses, generators (load-scaled fuel burn), solar panels (weather-driven output),
  batteries (charge/discharge with round-trip losses), switches and physical cable
  plug/unplug. Brownouts are all-or-nothing; batteries keep draining during a
  brownout so an overload cannot soft-lock the pack.
- **Weather and time** (`WorldSimulation`): deterministic state machine seeded
  from configuration, transitioning between clear, haze, dust storm and severe
  storm. Affects gameplay, not just visuals: solar efficiency, wind speed and
  direction, dust density, visibility, temperature. Configurable day length.
- **Terrain** (`Terrain`): chunked heightfield with seamless borders, procedural
  generation, dig/deposit/compact brushes that conserve material, per-cell
  materials with distinct friction/compaction/rolling properties, persistent
  vehicle tracks, weather-driven wind erosion, dirty-only chunk mesh rebuilds and
  separate per-chunk collision meshes.
- **Gameplay test suite** `AetherTests_Game`: 85 cases covering the three systems
  above, including save/load round trips and corruption handling.
- **Runtime configuration** `Assets/Config/Aether.World.json`: gravity, fixed
  timestep, player constants, weather scheduling, terrain grid, outpost power
  ratings, render settings.
- **`AetherGame` headless simulation**: boots the engine, loads configuration,
  generates terrain, builds the outpost power network and runs a real fixed-step
  simulation with a report. `--selftest` for CI, `--simulate SECONDS` for longer
  runs.
- Documentation: `Docs/ARCHITECTURE.md`, `Docs/TECHNICAL_DECISIONS.md` (10 ADRs),
  `Docs/OPEN_SOURCE_RESEARCH.md`, `Docs/TESTING.md`, `Docs/PERFORMANCE.md`,
  `Docs/ASSET_PIPELINE.md`, `Docs/ASSET_OPTIMIZATION.md`, `Docs/BUILD_WINDOWS.md`,
  `ASSETS.md`, `CONTRIBUTING.md`, `ROADMAP.md`.

### Fixed
- **MSVC runtime library mismatch (`LNK2038`/`LNK2005`/`LNK1169` on Windows)**:
  Jolt defaults `USE_STATIC_MSVC_RUNTIME_LIBRARY` to `ON` for MSVC, so it was
  compiled with `/MT` while every AETHER target used `/MD`. The vendored
  integration never overrode the option, and the linker refused to combine the
  two. The runtime is now chosen once project-wide (`CMP0091` + a normal
  `CMAKE_MSVC_RUNTIME_LIBRARY` variable in the top-level scope, so it survives
  the `project()` calls inside vendored dependencies), Jolt's option is forced
  `OFF` before `add_subdirectory`, and `aether_verify_msvc_runtime` fails
  configure with the offending target names if any target disagrees. A dedicated
  CI job verifies the whole chain on real MSVC (all three jobs green as of
  `764f5fb`).
- **`AetherTests_Core` crashed on MSVC (`0xc0000409`)**: `/GR-` and `/EHs-c-` were
  applied to the entire `AetherEngine` target to match Jolt, although
  `Physics/Source/PhysicsWorld.cpp` is the only translation unit that includes
  Jolt. `Config.cpp` parses JSON with `nlohmann::json` inside `try`/`catch`; with
  unwinding disabled the `parse_error` thrown for malformed input left the frame
  without running destructors, so the process was killed by fail-fast with no
  Catch2 summary, while the other four suites passed. The flags are now applied
  with `set_source_files_properties` to that one source file. `C4530`/`C4577`
  remain silenced with `/wd4530 /wd4577`, scoped the same way.
- **Colour pipeline**: palettes, fog and sky colours were authored in sRGB but
  consumed as linear, so every dark value rendered too bright (0.42 became 0.68
  after output encoding). Lighting inputs are now decoded to linear exactly once
  when the shade context is built, and the sky gradient blends in linear space
  before encoding. This was the real cause of the milky dust storms; earlier
  attempts lowered albedo and ambient and only masked the symptom.
- **Dust storms had no short-range absorption**: fog alone cannot darken the near
  field because density falls to zero with distance. Added
  `FogSettings::extinction`, a uniform suspended-dust absorption term, applied per
  fragment and plumbed from weather.
- **Fog was sampled at a single distance instead of integrated along the ray**, so
  height falloff produced the wrong result. Replaced with an analytic integral
  measured from the camera.
- **Terrain chunks were generated without scaling by `cell_size`**, leaving visible
  gaps between chunks. Fixed and covered by a regression test.
- **The outpost terminal was wired straight to the main bus**, so it borrowed a
  junction's rating and would report itself powered even with every source
  unplugged. It is now a real consumer node with its own feed, caught by a test
  that asserts every powered placement references a device node.
- `MeshBuilder::add_cylinder`, `add_sphere`, `add_torus` and `add_capsule` ended
  with `(void)material;` and never recorded per-triangle materials, so every
  curved primitive silently joined the preceding submesh (a battery housing could
  inherit a wall's material). All primitives now resolve and record materials like
  `add_box` does, covered by four new tests.
- The `ci` preset (warnings as errors) did not build: an unused test helper, an
  unused variable and a member-initialisation-order warning. The project now
  builds clean under `-Werror`, which is the standard CONTRIBUTING claims.
- `AetherGame --selftest` failed when run from the repository root because the
  configuration path was relative to the executable. It now searches the binary
  directory, the repository layout and the working directory.
- Solar output was not subtracted from demand before batteries were asked to
  discharge, so a sunlit bus drained its batteries while reporting a surplus it
  refused to bank.
- Batteries never discharged during a brownout, leaving an overloaded pack
  permanently full and the outpost permanently dark.
- Surplus charging counted the battery's own discharge capacity as generation,
  letting a battery charge itself.
- Terrain deposition used an inverted material check and created terrain from
  nothing; the loose pool is now consumed correctly.
- `TimeOfDay::advance` divided when it should have multiplied, making the clock
  and the weather scheduler run at the wrong rate.
- Wind speed used its own current value as the base for its target, compounding
  every frame (reached km/s within an hour of simulated time).
- Power-state listener fired on every solve instead of on transitions.
- `ElectricalStats::total_supply_watts` included sources that were not wired to any
  load, and counted every node in the world rather than live buses.
- Save loaders could throw on a type-mismatched JSON field; they now reject the
  document with a message.

## [0.1.0] — foundation

### Added
- CMake build with pinned vendored dependencies: Jolt Physics 5.7, EnTT 4.0, GLM
  1.0.3, Catch2 3.16, meshoptimizer 1.3, fastgltf 1.0.2, simdjson 5.3, simdutf 9.3,
  nlohmann/json 3.12.
- **Core**: platform/assert, asynchronous leveled logging with sinks and a ring
  buffer, monotonic clock and fixed-step accumulator with interpolation alpha,
  JSON configuration with typed accessors, math (transform, AABB, ray, frustum,
  camera).
- **Assets**: `MeshBuilder` with 36-byte vertices, submesh material runs,
  validation and mass properties; ~40 deterministic procedural generators;
  collision descriptions kept separate from render geometry.
- **Physics**: Jolt behind a PIMPL API — configurable gravity, static/kinematic/
  dynamic bodies, layer filtering, sensors, raycasts, overlap queries, contact
  callbacks with stable ids, kinematic doors and elevators, sleeping,
  interpolation, performance counters.
- Test suites `AetherTests_Core`, `AetherTests_Assets`, `AetherTests_Physics`.
- Jolt integration fixes: thread-pool job system (barriers), static-init trace and
  assert hooks, correct object-layer filtering for sensors.

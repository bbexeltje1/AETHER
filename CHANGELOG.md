# Changelog

All notable changes to AETHER: OUTPOST are documented here.
Format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/);
the project follows [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added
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

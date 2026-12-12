# AETHER Physics Lab — headless test plan

## Status and baseline

**Implementation in progress:** the first vehicle facade and headless tests are present (see `Engine/Physics/Include/Aether/Physics/Vehicle.h` and `Tests/Physics/PhysicsWorldTests.cpp`). A temporary CMake 4.5.1 / Ninja 1.13.2 install under `/tmp` enabled the GCC 12.2 CI-preset build. Runtime testing found that driver controls did not wake a sleeping chassis: wheel torques changed while a parked body remained immobile. `Vehicle::set_controls` now activates the chassis whenever a nonzero driver input is issued. The `[vehicle]` tests now cover suspension settling/contact, throttle, braking, steering, deterministic input replay, an 8-degree incline, transition from flat ground onto a ramp, and an asymmetric obstacle on uneven ground. The focused vehicle selection passes (45 assertions, 8 cases). Full CTest passes all 5 suites; the physics executable reports 46 cases / 331 assertions and the game executable reports 106 cases / 5,408 assertions. Full CTest wall time was 0.39 s on this 2-vCPU sandbox. A data-driven surface-grip hook is now exposed on `Vehicle`, and `Game/World/Include/Aether/Game/Vehicle/TerrainVehicleGrip.h` adapts the existing terrain material friction to the per-wheel contact callback without adding Game dependencies to Engine. Tests verify world-position-selected grip changes the simulated vehicle response and that each terrain material maps to its authored friction property. A headless `RoverTerrainInteractor` consumes wheel contact, normal impulse and longitudinal-slip telemetry, creating persistent terrain track edits at a configurable spacing; edits rely on Terrain's existing dirty-chunk mechanism and do not rebuild meshes or wire a game loop. Tests cover track material/volume, chunk dirtying, load/slip monotonicity, unloaded and non-finite load samples, invalid contact positions, terrain-edge safety, contact-loss reset, invalid delta time, chunk-seam edits, save/load persistence and an end-to-end Jolt rover drive. `AetherGame --rover-tracks` also runs a deterministic offline drive and renders before/after scene captures under `Docs/Images/Validation/`; this is a demo path, not live game-loop wiring. Its 2.5 cm nominal rut is intentionally more visible than the interactor's 4 mm default. These captures validate presentation plumbing, not real-road tuning or a comparison against commercial games. The game runtime does not yet instantiate vehicles or wire these adapters into a gameplay loop. Real-road calibration, quantitative suspension telemetry envelopes, wet/mud state, bucket material transfer and comparison with the other branch's suspension remain open. `Tests/` contains 286 Catch2 `TEST_CASE` declarations (static source count); `Docs/TESTING.md` reports 286 cases/68,792 assertions but these totals and execution time are **not verified in this session**. Re-run a clean configure, full build and CTest on GCC/Linux and MSVC/Windows before using a runtime baseline. Record compiler, flags, CPU, commit, test case/assertion counts and elapsed time.

## Test harness design

- Add a `PhysicsLab` headless test executable or extend the existing physics/game test targets; use existing CMake + Catch2. No window, renderer, assets outside the repository, network, wall-clock inputs or gameplay frame loop.
- Create a scenario fixture owning a small Jolt `PhysicsWorld`, deterministic terrain/material map, environment config, seeded scenario PRNG and fixed timestep (`1/60 s` initially; smaller substeps only if solver tests justify it). Inputs are explicit per tick.
- Capture stable observables each tick: chassis position/velocity/yaw rate, wheel contact/load/slip, suspension travel, engine RPM/gear/torque, terrain height/material and loose-material ledger, water depth/flux, body contacts, solver step duration and allocation counters where instrumentable.
- Every scenario has a named config, initial state, fixed input trace, end condition, units, tolerances and diagnostic output. Use bounded tolerances tied to numerical integration; do not assert only that an API call succeeded. Store compact regression summaries/golden traces with version/build metadata; compare numeric ranges and invariants rather than fragile bitwise results across compilers.
- Keep integration tests short and deterministic; put long-run stress and timing in a separately invoked benchmark target, not flaky wall-clock assertions in ordinary CI. Track performance trends against a fixed machine/build.
- Instrument hot-path allocations with a test-only scoped allocator/counting hook or Jolt allocator stats; measure peak resident memory externally in benchmark tooling. Never add global allocation overrides to shipping builds.

## Repeatable scenarios and measurable criteria

### Vehicle MVP (first implementation milestone)

1. **Static settle/suspension:** Four-wheel chassis dropped on a flat pad; measure final ride height, per-wheel suspension position and load symmetry; bound settling time and residual velocity.
2. **Acceleration/drivetrain:** scripted throttle ramp and fixed gear schedule; record speed, RPM, wheel angular speed and distance. Assert monotonic response, gear ratio relationships and repeat-run trace equivalence under same build.
3. **Braking:** target speed then service brake; measure stopping distance/time, deceleration and wheel slip; compare configured brake torque and mass scaling. Test handbrake separately.
4. **Cornering/weight transfer:** constant-radius/steering sweep at set speeds; measure yaw response, lateral acceleration, inner/outer wheel loads and rollover margin. Assert physically consistent direction and increased lateral slip past grip limit.
5. **Tire slip/drift/recovery:** step steering/throttle on a prepared skid pad; record slip ratio/angle, yaw rate, lateral velocity and recovery under countersteer. Establish parameterized acceptance envelope; avoid claiming real-car accuracy until calibrated against openly sourced data.
6. **Material grip:** identical speed/control trace on compacted, loose/sand and wet surfaces; measure traction, stopping and lateral grip ordering from explicit data parameters. No arbitrary hidden multipliers.
7. **Terrain:** deterministic bump/slope/roughness pass; measure chassis acceleration, suspension travel, contact continuity and energy/impulse bounds. Mud/water is a later milestone.

### Heavy machinery (after terrain/tool coupling)

- Excavator bucket penetration/sweep: measure tool force vs depth/material, excavated volume, bucket content, retained/spilled amount and full material ledger. Cut/refill test must conserve material within stated discretization tolerance.
- Loader: scripted approach, bucket curl, lift and dump; measure wheel traction/slip, articulated joint angles, material mass per bucket and chassis pitch/roll.
- Bulldozer: blade push through a known pile; measure pile redistribution, terrain displacement, blade force and conserved volume; repeat with empty/full blade.
- Hydraulic actuator: pressure/force/velocity limits, stroke endpoints, power/energy accounting and deterministic response. Include blocked-cylinder case and check no unbounded force/energy.
- Stability: place machine on known grade, vary boom/bucket load and articulation; measure projected COM/support margin and tipping onset against static equilibrium estimate. Include slope and transient braking.
- Tracked vehicle: drive/turn on soft material; measure track-ground contact footprint, rut depth, shear/displaced volume and propulsion response; compare against wheel baseline.

### Water/environment

- Lake at rest on flat and uneven bed: no spurious flow, depth nonnegative, volume budget conserved.
- Dam break / basin fill: wetting-drying front, flow direction and volume compared to analytic or trusted finite-volume reference.
- Rain/runoff: specified rainfall pulse; measured rainfall input = storage change + boundary runoff + infiltration (within solver tolerance).
- Dig basin: add water after excavation; check water occupies the lower depression and conserves volume; test drainage to a lower boundary.
- Saturation/mud: repeated rain changes saturation and declared soil strength/grip; drying returns toward dry state on a defined timescale. Verify same vehicle trace differs observably and repeatably.
- Vehicle in water: buoyancy from submerged volume, drag direction/velocity dependence and displaced-water budget. Keep splash rendering out of the physical acceptance test.

### Cross-cutting regression and benchmarks

- Repeat a fixed scenario twice with same build/seed/input; compare observables within configured deterministic tolerance. Run snapshots/replay if supported; assert save/restore reproduces subsequent state within tolerance before claiming physics save/load.
- Terrain mass/volume ledger, water budget, nonnegative material and depth, finite-state checks, bounded constraint error, no penetration beyond documented tolerances.
- Benchmark 1/4/16/64 vehicles and increasing terrain cells for median/p95 step time, peak memory and allocations; report hardware/compiler/config and warm-up. Set CI performance budgets only after stable repeated measurements; report regression ratios, don't fail standard CI on noisy elapsed time.
- Add long-run 10-minute fixed-step material/water/vehicle test as opt-in nightly stress, with drift bounds and conservation totals.

## Milestones (research-to-prototype sequence)

0. **Baseline & toolchain:** install/use supported CMake + Ninja + GCC and MSVC; build CI preset; run full CTest; capture exact counts/results. Confirm engine architecture and Jolt v5.7 vehicle API.
1. **Instrumented Jolt vehicle pad (recommended first prototype):** one chassis, four wheels, flat collision plane, repeatable throttle/brake/steer trace, test outputs above. Start with Jolt VehicleConstraint and stock configuration. Acceptance is measurable behavior and stable headless repeatability; no new library.
2. **AETHER powertrain/tire evaluation:** add only missing engine/clutch/gear/differential or tire behavior in small data-driven module after test shows stock model deficiency. Compare acceleration, braking, lateral grip and drift envelopes; preserve Jolt contacts/suspension where successful.
3. **Terrain-contact coupling:** map wheel normal load/slip to local rut, compaction and loose-material transfer. Conserved local parcel ledger, patch collision updates, repeatable straight/circle tests.
4. **Tool material loop:** implement one bucket-sweep scenario using same terrain ledger; transfer terrain -> bucket -> pile/container. Demonstrate excavation and refill without creation/loss before adding complex machine articulation.
5. **Articulated machine/hydraulics:** Jolt constraints and bounded actuators; bucket/loader tests, stability, then blade/track behaviors.
6. **Hydrology:** conservative shallow-water runoff + saturation and grip coupling; validate lake-at-rest, dam-break, rain and basin fill before water-vehicle interactions.
7. **Planet/space extension:** environment fields, gravity/atmosphere and separate inertial spacecraft integrator after ground systems are validated.

## Prototype decision

Start with a **headless, instrumented Jolt four-wheel vehicle test pad**, not excavator or water implementation. Vehicle behavior is the highest priority, Jolt already supplies rigid bodies/contact and vehicle constraint groundwork, and a small controlled experiment cheaply determines if Jolt's vehicle model is enough or a tire/drivetrain adapter is justified. It yields reusable measurement/replay infrastructure and establishes simulation cost before terrain, material and water coupling add complexity. Do not begin broad production work until the CMake/test baseline has actually run.

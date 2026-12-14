# Testing

## Running

```bash
cmake --preset ci                 # RelWithDebInfo, Ninja
cmake --build build/ci -j
ctest --test-dir build/ci --output-on-failure
```

Focused runs:

```bash
./build/ci/bin/tests/AetherTests_Game                       # whole suite
./build/ci/bin/tests/AetherTests_Game "[terrain]"           # one tag
./build/ci/bin/tests/AetherTests_Game "Vehicle tracks*"     # by name
./build/ci/bin/tests/AetherTests_Physics --reporter compact
```

The game executable has its own smoke check, suitable for machines without a GPU:

```bash
./build/ci/bin/AetherGame --selftest      # exits non-zero on failure
./build/ci/bin/AetherGame --simulate 600  # headless run + report
./build/ci/bin/AetherGame --render /tmp/frame.png --dust 0.9   # renders a real frame
```

The renderer needs no display and no GPU, so screenshots are produced on CI
runners as well as locally. See `RENDERING.md`.

## Suites

| Suite | Cases | Covers |
|---|---|---|
| `AetherTests_Core` | 190 | logging, clocks/fixed-step, JSON config, math (transform, AABB, ray, frustum, camera), 64-bit celestial math, local frames, celestial body tree, planetary LOD/culling/hysteresis, biome sampling, biome-backed patch materials, flat sea-level ocean shells, geomorph targets and LOD morph weights, camera surface clearance, planetary surface contact/landing, exponential atmosphere/drag/terminal velocity, fixed-step lander descent determinism, gravity/orbital speeds, powered ascent, ballistic energy conservation, geomorph parent normals, Hohmann transfer budgets, orbit-existence checks, step-size convergence, triangle front-face winding, aimed LOD refinement (near chain reaching the ground underfoot), planet collision fields, walking on a planet surface (local up, jump scaling, frame-rate-independent movement), first/third-person surface camera, Jolt-backed walker rig (grounded walking, recentring, teleport), patch cache and streamer |
| `AetherTests_Assets` | 67 | `MeshBuilder` invariants, ~40 procedural generators, triangle budgets, collision descriptions, mesh validation, determinism |
| `AetherTests_Physics` | 62 | gravity with configurable g, resting contact heights, sleep, layers, sensors, raycasts, overlaps, contacts, kinematic doors/elevators, interpolation, perf stats |
| `AetherTests_Game` | 165 | electrical network rules, weather and time of day, terrain generation/deformation/materials/persistence, outpost layout and validation, outpost wiring, prop mesh generation, mesh sharing, power-state tinting, a real frame render |
| `AetherTests_Renderer` | 63 | framebuffer and depth buffer, planetary projection depth convention, Vulkan vertex layout, per-body surface sampler contract, PNG round trip and corrupt input, device lifecycle, frustum and back-face culling, depth order, lighting response, fog and extinction, sky gradient, sRGB conversions, debug lines/AABBs, scene rendering, determinism, perf timing, supersample resolve and output size, reversed-Z depth range (horizon far plane, precision at 1 km), view orientation from an explicit up vector (right-handed, level horizon on a sphere, degenerate look-along-up), yaw/pitch <-> direction round trip |

Totals: **548 cases, 297 838 assertions**, well under a second on 2 cores. Every suite passes on this branch, including `AetherTests_Game`. The crawler steering case that failed from base commit `e3b0a34` is fixed: the controller was feeding a reduced throttle for a pivot turn and mapping positive steering onto Jolt's left track, so D turned the machine left. See ADR-0032.

## What "a real test" means here

Every assertion is made against implemented behaviour:

* a body is dropped and its resting height is checked, not a mock's return value
* a battery's stored joules are stepped for 10 simulated seconds and compared to
  `P × t × efficiency`
* terrain is dug and the *total* height plus the loose pool are checked for
  conservation (nothing vanishes, nothing appears)
* a save is round-tripped and compared field by field, then a corrupt variant is
  rejected with a specific message

There are no `REQUIRE(true)` placeholders and no tests that only exercise a stub.

## Conventions

* Tags: `[core]`, `[assets]`, `[physics]`, `[game]`, `[render]`, plus `[save]`,
  `[config]`, `[terrain]`, `[electrical]`, `[weather]`, `[outpost]`. Every case has
  at least one domain tag so focused runs are possible.
* Renderer tests assert behaviour (counts, ordering, relative brightness), never
  exact pixel values, so a legitimate shading tweak does not break the suite. See
  `RENDERING.md` for the pitfalls that cost the most time here.
* Floating point uses `Catch::Approx` with an explicit `margin`; exact `==` is
  reserved for values that must be bit-identical (counts, ids, clamps).
* Tests must be deterministic and must not depend on wall-clock time, file
  contents outside the repo, or ordering between cases.
* A test may be changed when a *rule* changes on purpose — but the reason belongs
  in the commit message, and the test must still assert an observable outcome.

## Bugs the suite has caught

Recorded because they show what the tests are for:

| Bug | Caught by | Fix |
|---|---|---|
| `JobSystemSingleThreaded` cannot run barriers → SIGSEGV on first step | first physics run | use `JobSystemThreadPool` |
| Contact callbacks reported Jolt's packed ids | contact tests | translate through a stable-id map |
| Sensors did not overlap static geometry (floor triggers) | sensor test | sensors collide with every non-sensor layer |
| Box faces emitted 36 vertices instead of 24 | mesh invariant test | shared-quad emission |
| Submesh ranges stopped covering the index buffer after `append()` | submesh coverage test | per-triangle material tracking |
| Cable tube pointed perpendicular to its segment | generator geometry test | column-major `mat3` basis |
| Battery charged itself from its own discharge capacity | surplus-charge test | surplus counts only generation |
| Solar never served the load, so batteries drained on a sunny bus | charge/discharge test | solar subtracted before discharge |
| Brownout froze batteries at full charge (soft-lock) | drain-to-empty test | batteries discharge during brownout |
| Deposits ignored the loose pool and created terrain | "no material from nothing" | material check used the wrong sign |
| Weather timer never fired; day-length scaling inverted | storm regression test | correct hours-per-second and timer overshoot |
| Wind compounded each frame, reaching km/s in an hour | long-run hypothesis test | calm wind is a parameter, not current speed |
| `stats().total_supply_watts` counted unwired sources | power self-test | only live buses with demand count |
| `add_cylinder`/`add_sphere`/`add_torus`/`add_capsule` never recorded a material; their triangles joined the preceding submesh | curved-primitive material tests | every primitive resolves and records its material |
| A test file failed the warnings-as-errors build (`unused-function`, `-Wreorder`) | `ci` preset build | dead helper removed, member init order corrected |
| Two camera controllers ran at once, adding their velocities | walk-mode wiring review | `app_owns_camera` disables the engine's fly controller while walking |
| `app_owns_camera` was only published once at startup, never per frame | reading the call sites, before shipping | flag moved into the per-frame sync |
| Boarding the ship dropped you a fly-step away from where it was parked | walking through the frame order | the fly controller skips the frame the app hands a pose back |
| Camera aimed ~66° wrong on a spinning planet | yaw/pitch round-trip test | body-local direction is rotated to world before angles are taken |
| The view matrix rolled the horizon 90° on a planet surface | `[camera]` view-basis tests | up comes from the surface normal, not world +Y |
| The view matrix rolled the horizon 90° on a planet surface | `[camera]` view-basis tests | up comes from the surface normal, not world +Y |
| Terrain z-fought and looked torn near the ground | depth-precision measurement | the far plane spanned the solar system; reversed-Z plus a horizon far plane |
| Reversed-Z mapped near to 2.0 instead of 1.0 | round trip through the matrix | glm is column-major; the -1 belonged in row 3, column 2 |
| The ground underfoot was a 42 km tile while standing on it | LOD cost measurement | a flat budget spreads evenly; refinement is now aimed at the player |
| A double-precision round trip failed on MSVC at 4.3e-5 but passed on GCC | one-ULP perturbation sweep | `sin(kPi*0.5)` is not bit-identical across libms; the threshold asserted compiler agreement, not correctness |
| A heightfield frame cast to a quaternion returned a 90° rotation | walker rig orientation check | the surface frame is left-handed; the collider lives in an unrotated bubble world |
| The character fell through the ground but still "walked" 4.4 m/s | walker rig step test | collider was 130 m low (min altitude subtracted twice); the test now asserts `grounded()` and constant altitude |
| The whole scene rendered far brighter than authored; dark ochre 0.42 came out at 0.68 | colour-pipeline check after rendering the outpost | sRGB decoded once at the shade boundary |
| Dust storms looked milky however dark the fog got | storm frame comparison | uniform `extinction` term added; fog alone cannot darken the near field |
| Fog used a single density sample and had the wrong distance behaviour | analytic-integral rewrite, camera-relative | integrate along the ray |
| Terrain chunks showed gaps after a cell-size change | chunk-gap regression test | vertices scaled by `cell_size` |
| The outpost terminal reported itself powered with every source unplugged | "every powered placement is a device node" test | terminal became a real consumer with its own feed |
| Four renderer tests failed at first | reading the failure instead of the assumption | test bugs: wrong helper mesh, uncovered pixel, wrong light direction, ambiguous depth order |

## Performance guardrails in tests

* Physics suite is capped at 300 s by CTest; it currently runs in 0.14 s.
* `Terrain` tests assert that only dirty chunks rebuild and that triangle counts
  match the resolution, so a mesh-regeneration regression fails fast rather than
  silently costing frame time.

## CI

`.github/workflows/ci.yml` builds and runs the suite on Windows x64 (MSVC) and
Linux (GCC), plus `AetherGame --selftest`. See `BUILD_WINDOWS.md` for the local
equivalent.

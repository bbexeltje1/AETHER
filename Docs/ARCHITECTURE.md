# AETHER Engine — Architecture

## Goals that shape the design

1. **Gameplay code never lives in the engine.** `AetherEngine` knows nothing about
   outposts, power or rovers. `AetherGameWorld` knows nothing about shaders.
2. **Simulation depth over visual breadth.** Systems are modelled so interactions
   emerge (weather → solar → power → doors), not scripted scene by scene.
3. **Everything is testable headlessly.** No system requires a GPU or a window to
   run or verify. That is why the 222 tests run in 0.3 s.
4. **No hidden globals.** Configuration is data (`Assets/Config/*.json`) passed in
   explicitly. Gravity is a value, not a `#define`.

## Targets

```
AetherEngine        static lib  Core + Assets + Physics + Renderer
AetherGameWorld     static lib  gameplay simulation: electrical, weather, terrain
AetherGame          exe         entry point, world bootstrap, main loop
AetherEditor        exe         (not started) authoring
AetherAssetTool     exe         (not started) asset pipeline CLI
AetherTests_*       exe         Catch2 suites, one per domain
```

Dependency direction is strictly one way:

```
AetherGame ──► AetherGameWorld ──► AetherEngine ──► ThirdParty
```

RTTI is disabled (`-fno-rtti`) in the engine; no `dynamic_cast`, no type-erased
`std::any` in hot paths. Exceptions are used only for `std::function` plumbing and
`nlohmann::json` parsing, which is always caught at the boundary.

## Engine modules

| Module | Responsibility | Key types |
|---|---|---|
| `Core` | Platform, assertion, logging, time, math, configuration | `Logger`, `Clock`, `FixedTimestep`, `Config`, `Transform`, `Aabb`, `Ray`, `Frustum`, `Camera` |
| `Assets` | Mesh construction, materials, validation, procedural generation | `MeshBuilder`, `MeshData`, `Vertex`, `SubMesh`, `CollisionShapeDescription` |
| `Physics` | Rigid bodies, collision, queries, kinematic actors | `PhysicsWorld`, `BodyId`, `BodyDefinition`, `CollisionLayer` |
| `Renderer` | Software rasterisation, PNG output, scene layer, fog/atmosphere, debug draw | `SoftwareRenderer`, `SceneRenderer`, `Framebuffer`, `FogSettings`, `PngCodec`, `CameraParams` |

### Core: time model

Rendering and simulation are decoupled:

```
while (running) {
    const f64 frame = clock.tick();
    accumulator += min(frame, 0.25);          // never simulate more than 250 ms
    while (accumulator >= fixed_dt) { world.step(fixed_dt); accumulator -= fixed_dt; }
    render(accumulator / fixed_dt);           // interpolation alpha
}
```

`FixedTimestep` owns that logic and is unit-tested, including the hitch clamp and
the alpha range.

### Assets: geometry pipeline

`MeshBuilder` is the single place vertices are created. It guarantees:

* 36-byte `Vertex` (position 12, normal 12, packed colour 4, uv 8)
* counter-clockwise front faces
* every generator produces a whole number of triangles
* submesh index ranges cover the index buffer exactly, in contiguous
  same-material runs
* degenerate triangles are dropped and submeshes remapped
* bounds and area-weighted centre of mass are computed on `build()`

**Render and collision geometry are always separate objects.** A generator emits
a `MeshData` for drawing and a `CollisionShapeDescription` (box/sphere/capsule/
cylinder/convex/compound) for physics. Nothing derives collision from render
triangles except terrain, where the heightfield *is* the collision surface.

## Game module

### Outpost layout

`build_outpost(OutpostLayoutSettings)` produces the whole base procedurally and
deterministically: hab row, service module, generators, battery bank, solar array,
catwalk, terminal, blast door, landing pad, a rover with four wheels, and scattered
rocks, crates and debris. Each `OutpostPlacement` carries a stable id, a
`Transform`, a collision proxy and an optional electrical node.

Two things are deliberately kept apart:

* **Render mesh vs collision proxy.** A prop's collision description is authored with
  the placement, not derived from geometry, so a rock can render as a lumpy mesh and
  collide as a box.
* **Layout vs wiring.** The layout only *references* electrical node ids; the network
  is built independently and validated separately.

`validate_outpost` rejects empty layouts, references to missing nodes, duplicate
ids, non-finite transforms, missing or zero-size collision, and runaway placement
distances. It is what makes bad generated data fail at boot instead of as a
pixel-wide sliver somewhere off the map.

`OutpostView` maps the layout into renderer data — one shared mesh per
`(PropKind, variation)`, then a per-frame instance list. It lives in the game
module because the engine should not know what a hab module is.

### Electrical network

A graph, not a spreadsheet. Nodes are devices, edges are cables. `solve()` builds
connected components (honouring open switches and unplugged cables), decides which
buses are live, and publishes `powered` per node. `update(dt)` then transfers
energy: generators burn fuel proportional to load, solar produces
`rated × weather efficiency`, batteries absorb surplus or cover deficits.

Rule decisions that matter for gameplay:

* **Brownout is all-or-nothing.** If demand exceeds supply nobody on that bus runs.
  A player can reason about it: "the smelter is on, so nothing works".
* **Batteries still drain during a brownout.** Otherwise an oversized load would
  soft-lock the pack at full charge forever.
* **Buses never share power.** Isolation is a tool, so rewiring means something.

The module is deterministic: same initial state and same `dt` sequence give
bit-identical results, which `ElectricalTests.cpp` asserts.

### Weather and environment

`WorldSimulation` is a deterministic state machine seeded from configuration. It
publishes values other systems consume rather than drawing effects:

| Output | Consumer |
|---|---|
| `solar_efficiency()` | electrical network (panel output) |
| `wind_vector()` | terrain erosion, prop forces, particles |
| `dust_density()` | fog density, visibility, audio muffling |
| `ambient_temperature_c()` | machinery efficiency, player suit |
| `visibility_meters()` | renderer far-fog, AI/streaming |

Day length, storm durations and wind are configuration, not constants.

### Terrain

Chunked heightfield. Each chunk stores heights, per-cell materials and a loose
material pool, plus a dirty flag. Deformation conserves material: digging adds to
the pool, depositing consumes it, and a test asserts the total.

* Render meshes are chunk-local and rebuilt only when dirty.
* Collision meshes are separate and carry world-space vertices.
* Saves quantize heights to millimetres and run-length encode materials.
* Storage is behind accessors, so a volumetric implementation can replace it
  without touching gameplay. That is a design constraint, not a stub.

## Data flow of one frame (current headless build)

```
AetherGame::main
 ├─ WorldConfig::load("Config/Aether.World.json")
 ├─ Terrain::generate_procedural() → flatten landing pad
 ├─ build_outpost_network() → ElectricalNetwork
 └─ fixed-step loop (60 Hz)
     ├─ WorldSimulation::update(dt)       → weather, wind, solar efficiency
     ├─ ElectricalNetwork::set_solar_efficiency(...)
     ├─ ElectricalNetwork::update(dt)     → power, fuel, battery charge
     └─ Terrain::apply_wind_erosion(...)  → only during storms
```

Phase 1 inserts rendering and input on both sides of the fixed-step loop; the loop
itself does not change.

## Persistence strategy

Each simulation system serializes itself to a versioned JSON document with an
explicit `version` field and returns an error string instead of throwing:

```cpp
std::string serialize() const;
bool deserialize(const std::string& text, std::string* error);
```

Rules enforced by tests:

* unknown version → rejected with a message
* wrong container type → rejected, never an exception
* dangling references (a cable to a missing node) → rejected
* a failed load leaves the live state untouched
* grid mismatch in terrain → rejected rather than silently reinterpreted

The world-level aggregator (atomic write, temp + rename, migration chain) is the
next persistence step; it is not implemented yet and ROADMAP says so.

## Threading

* Physics steps on the main thread; Jolt parallelises internally through
  `JobSystemThreadPool`.
* Logging is asynchronous: producers push into a lock-free-ish ring buffer, a
  drain hook formats. Tests use a synchronous sink for determinism.
* Nothing else is threaded yet. No speculative job system until a profile demands
  it (see `PERFORMANCE.md`).

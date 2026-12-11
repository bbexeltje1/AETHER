# Technical decisions (ADR log)

Short records: the decision, why, and what it costs. Newest last.

---

## ADR-0001 — Custom engine, not an existing one

**Decision.** Build `AetherEngine` in C++20 rather than using Unity, Unreal or
Godot.

**Why.** The project's value is in simulation depth and a fully owned,
understandable codebase. An existing engine's scene/prefab model would fight the
persistent physical world this game needs.

**Cost.** A renderer, input, audio and tooling have to be built. Phase 1 is the
expensive part and is scheduled as its own milestone.

---

## ADR-0002 — Vendored dependencies at pinned versions

**Decision.** All third-party code lives in `ThirdParty/` in-tree.

**Why.** Offline reproducible builds; no configure-time downloads; the exact
source of every binary is reviewable; licences ship with the code.

**Cost.** Repository is 40 MB. Upgrades are manual (documented in
`ThirdParty/README.md`).

---

## ADR-0003 — Jolt Physics behind a PIMPL API

**Decision.** No Jolt header may appear outside `Engine/Physics/Source`.

**Why.** Jolt's types are verbose and version-sensitive (`PhysBody`, `BodyID`
bit-packing). Isolating them keeps gameplay portable and lets the physics backend
change. It also fixed a real class of bug: contact callbacks originally reported
Jolt's packed ids, which are not stable keys. The listener now translates through
the world's stable-id table.

**Cost.** One translation layer to maintain.

**Consequences for Jolt configuration.** `JPH_PROFILE_ENABLED`,
`JPH_DEBUG_RENDERER` and `JPH_ENABLE_ASSERTS` must match between the library and
the consuming code, or Jolt aborts on version check. AETHER forces them off in
`ThirdParty/CMakeLists.txt`. If asserts are ever enabled, `JPH::AssertFailed`
must be installed during static initialisation, which `PhysicsWorld.cpp` already
does.

---

## ADR-0004 — Chunked heightfield terrain now, volumetric later

**Decision.** Terrain is a grid of heightfield chunks with per-cell materials.

**Why.** Vehicles, tracks, digging and wind erosion all work with a heightfield;
it is cheap to mesh, cheap to save and cheap to collide against. Voxels would
multiply scope before any of that is proven.

**Constraint honoured.** Heights live behind accessors on `TerrainChunk` and
nothing outside `Terrain` assumes a flat array layout, so a volumetric backend can
substitute storage later.

---

## ADR-0005 — 36-byte vertex, shared flat quads

**Decision.** `Vertex` is position + normal + packed RGBA + UV, and planar faces
share four vertices instead of six.

**Why.** A box was 36 vertices before this; sharing quads makes it 24 and cuts
vertex bandwidth for the dominant asset class (architecture). Packing colour into
4 bytes keeps the vertex 36 B instead of 48 B.

**Cost.** UV seams on a shared quad require splitting, so generators that need
per-face UV islands duplicate vertices deliberately.

---

## ADR-0006 — Fixed 60 Hz simulation with interpolated rendering

**Decision.** Physics and gameplay always step at a fixed timestep; rendering
interpolates using the accumulator's alpha.

**Why.** Determinism for saves and tests, and stable behaviour for vehicles and
rigid bodies regardless of frame rate. The physics tests depend on exact step
counts.

**Cost.** Up to one frame of input latency; the hitch clamp (250 ms) prevents a
death spiral after a stall.

---

## ADR-0007 — Test framework from day one, one suite per domain

**Decision.** Catch2 v3 with CTest, one executable per domain, no placeholder
cases.

**Why.** Systems interact; a broken electrical surplus rule was only visible
through a test that stepped the network for 10 seconds. Assertions are made
against observable outputs (`is_powered`, `charge_joules`, `storm_intensity`) so
tests survive refactoring.

**Cost.** Every feature lands with tests, which is slower per feature and much
faster per bug.

---

## ADR-0008 — Electrical model is a rule model, not a circuit solver

**Decision.** Buses are connected components; a bus is live if supply covers
demand; brownout is all-or-nothing; batteries buffer.

**Why.** Players must be able to reason about it. A full nodal analysis solver
would be accurate and unlearnable.

**Cost.** Less physical realism (no voltage sag, no cable resistance). Cable
`max_watts` exists for a future overload rule but is not enforced yet.

---

## ADR-0009 — Deterministic seeded randomness in simulation

**Decision.** Weather and procedural geometry use splitmix64 seeded from
configuration; no `std::random_device` in simulation code.

**Why.** Reproducible bug reports, meaningful tests ("same seed, same history"),
and save/load that resumes identically. Tests assert both that the same seed
repeats and that different seeds diverge.

---

## ADR-0010 — Saves are versioned JSON that returns errors, never throws

**Decision.** Every system's `deserialize` returns `bool` plus an error string and
validates types, versions and cross-references.

**Why.** A corrupt save must produce a message, not a crash or a half-loaded
world. A test asserts that a failed load leaves live state untouched.

**Cost.** Save files are larger than binary. Acceptable at this scale; the asset
pipeline (not saves) is where binary formats matter.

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

---

## ADR-0011 — Software rasteriser before the GPU path

**Decision.** Phase 1 begins with a from-scratch software renderer
(`SoftwareRenderer`, `SceneRenderer`, `PngCodec`) rather than SDL3 + bgfx. The GPU
backend comes later, reusing the same `MeshData`, instance list and atmosphere
parameters.

**Why.** The SDL3/bgfx path has a large failure surface — window creation, GPU
buffer management, shader compilation, platform differences — and produces nothing
visible until all of it works at once. The software renderer produced real, correct
frames on the second day, and every one of those frames exposed real bugs: the
missing `cell_size` scaling on terrain chunks, the sRGB/linear confusion that made
every colour wrong, single-sample fog, and the lack of a near-field absorption term
for dust. None of those would have been visible in a headless simulation, and all of
them would have been blamed on "the GPU path" if discovered after the backend went
in.

It also means screenshots are reproducible on any machine with a compiler: no
display server, no GPU, no driver, no golden-image tolerance fiddling. The PNG
writer is our own, so a frame is just bytes.

**Cost.** Throughput. 1280×720 with 2× supersampling takes ~365 ms on two cores,
which is fine for screenshots and tests and not a substitute for a GPU at 60 Hz.
The rasteriser is also single-threaded.

**Rejected alternatives.** bgfx-first (much larger surface before any output);
ray-tracing style probes (look better per effort but are not a renderer, they do not
prove the mesh pipeline); no renderer until after gameplay (leaves geometry,
lighting and colour management unverified for the whole phase).

---

## ADR-0012 — Colour authoring is sRGB, conversion happens once at the shading boundary

**Decision.** Every authored colour — palettes, fog, sky gradients, light colours —
is sRGB. The renderer decodes to linear exactly once when the per-frame shade
context is built, does all maths in linear light, and encodes once on output. The
sky gradient is blended in linear space and encoded afterwards.

**Why.** The first light implementation consumed authored sRGB values as if they were
linear and encoded the result, which is a double-brightening: a "dark ochre" of 0.42
came out at 0.68. The symptom read as "washed out palette" and "milky dust storms",
so the natural fixes — lower albedo, lower ambient, darker fog colour — all masked
it. Each made the intended colours worse while the image stayed wrong.

The fix is invisible when it works and is therefore easy to keep breaking. The rule
that keeps it correct is structural: author data is converted at the boundary where
it enters shading and nowhere else. `RendererTests.cpp` pins the maths
(`srgb_to_linear(0.5) == 0.2140` and round-trip stability), and the visual check is a
rendered frame compared by eye to the authored palette.

**Cost.** A `pow` per channel per light per frame, not per pixel — negligible. The
real cost is discipline: any new colour source must be decoded at the boundary, and
a value that "looks a bit too bright" should be investigated as a conversion bug
before it is compensated for by hand.

## ADR-0013 — Planetary sandbox direction and Vulkan renderer path

**Status: Accepted for the new product direction; implementation pending.**

**Decision.** The product target is a grounded-sci-fi sandbox spanning a first-release star system, with assisted space travel, landing, mining/digging, and construction. Preserve useful tested AETHER systems. Introduce a separate SDL3/Vulkan app path, using volk, VMA, and Dear ImGui where the runtime is available, without removing or breaking the headless software-rendered target during the migration. Use spherical heightfield terrain for the broad planet and bounded editable local volumes for caves and excavation. Start single-player, but keep stable IDs and save boundaries suitable for possible future server authority.

**Why.** The existing code is a tested outpost simulation; the requested space-to-planet game needs GPU rendering, large-coordinate handling, terrain streaming, and gameplay beyond that local scene. Vulkan gives direct compute/indirect-rendering control at the cost of more platform and driver complexity. A hybrid terrain model bounds the cost of edits compared with planet-wide voxels while retaining meaningful mining.

**Costs / constraints.** The full product is much larger than the current project. Windows/Linux GPU testing is mandatory for the renderer gate; a headless CI build cannot certify swapchain presentation, visual quality, or driver stability. Do not report those checks as passed unless run on suitable hardware. The new direction replaces the previous ADR-0011 planned backend choice (SDL3 + bgfx) for the planetary product; the existing software renderer remains a valid deterministic test/render path.

**References.** [Docs/PLANETARY_SANDBOX.md](PLANETARY_SANDBOX.md) records the product definition, architecture boundaries, gates, verification criteria, and migration notes.

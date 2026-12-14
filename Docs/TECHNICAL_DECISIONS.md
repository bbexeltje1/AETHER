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

**Status: Accepted. Spatial/celestial/LOD foundation and the first Vulkan terrain slice are implemented; gameplay gates remain open.**

**Decision.** The product target is a grounded-sci-fi sandbox spanning a first-release star system, with assisted space travel, landing, mining/digging, and construction. Preserve useful tested AETHER systems. Introduce a separate SDL3/Vulkan app path, using volk, VMA, and Dear ImGui where the runtime is available, without removing or breaking the headless software-rendered target during the migration. Use spherical heightfield terrain for the broad planet and bounded editable local volumes for caves and excavation. Start single-player, but keep stable IDs and save boundaries suitable for possible future server authority.

**Why.** The existing code is a tested outpost simulation; the requested space-to-planet game needs GPU rendering, large-coordinate handling, terrain streaming, and gameplay beyond that local scene. Vulkan gives direct compute/indirect-rendering control at the cost of more platform and driver complexity. A hybrid terrain model bounds the cost of edits compared with planet-wide voxels while retaining meaningful mining.

**Costs / constraints.** The full product is much larger than the current project. Windows/Linux GPU testing is mandatory for the renderer gate; a headless CI build cannot certify swapchain presentation, visual quality, or driver stability. Do not report those checks as passed unless run on suitable hardware. The new direction replaces the previous ADR-0011 planned backend choice (SDL3 + bgfx) for the planetary product; the existing software renderer remains a valid deterministic test/render path.

**References.** [Docs/PLANETARY_SANDBOX.md](PLANETARY_SANDBOX.md) records the product definition, architecture boundaries, gates, verification criteria, and migration notes.

---

## ADR-0014 — Celestial state is analytic and 64-bit; bodies own local patch frames

**Decision.** Star/planet/moon state comes from an analytic circular-orbit tree
(`CelestialSystem`) evaluated as a pure function of simulation time. Positions and
orientations are `DVec3`/`DQuat`; terrain patches store body-local double vertices
and a body id. Render-time world origins are reconstructed as
`body_position + body_rotation * patch_origin_body` in double, then narrowed only
after subtracting the camera origin.

**Why.** A pure function eliminates integration drift, makes save/load a clock plus
definitions, and lets a moon trip reuse one continuous coordinate path instead of a
scene load. Body-local patches mean rotation and orbit cost one quaternion push
constant plus a uniform update; they never trigger vertex re-uploads. The rule
"subtract in double, narrow last" keeps float precision where it matters.

**Cost.** Circular orbits are not a general n-body simulation. Axial precession,
perturbations, and non-spherical gravity are future work. The camera in the sandbox
is still world-anchored, so long time scales move the ground under a landed camera;
tying the camera to a `LocalFrame` is the next integration step.

**Tests.** `CelestialMathTests`, `LocalFrameTests`, and `CelestialSystemTests` pin
round-trips, 1 AU precision, tidal locking, sun direction, and body-relative
positions.

---

## ADR-0015 — LOD culling is opt-in and conservative; refinement is hysteretic

**Decision.** `PlanetLodSelector` keeps its original all-six-faces behaviour by
default. Frustum and horizon culling are explicit flags. A patch is rejected only
when it is clearly outside the frustum or clearly below the orbital horizon, with a
configurable angular margin. `PlanetLodState` makes previously selected leaves more
expensive to refine (`refine_threshold_scale`).

**Why.** Culling in a quadtree selector can create holes if it is wrong, and the
patch cache treats missing requests as "not resident". Conservative tests plus a
margin preserve coverage. Hysteresis prevents level flicker from sub-pixel error
changes and makes selection deterministic frame to frame.

**Cost.** More state per body and slightly coarser LOD at grazing angles. That is
preferable to visible holes or shimmering.

---

## ADR-0016 — Sky and sun are a direction-locked pass, not fog

**Decision.** A full-screen `Sky` pass reconstructs the view ray from the inverse
view-projection matrix and shades a deterministic star field plus a sun disk whose
angular radius is `star_radius / orbit_radius`. The same solved sun direction lights
terrain. Patch draw order is far-to-near until the render pass gains a depth
attachment.

**Why.** The sky must not slide when the camera translates, and the sun must be an
actual resolved body direction rather than a hard-coded vector. Reconstructing from
the shared projection keeps the sky aligned with terrain under Vulkan's Y-flipped
framebuffer convention. Painter sorting is a correct, testable stopgap for a convex
planet and avoids changing the ImGui-owned render pass in the same step as the
celestial refactor.

**Cost.** Stars are procedural, not catalog data; there is no atmospheric scattering,
twilight, or planetary shadow on the sky yet. A real depth attachment and
atmospheric pass are scheduled next.

---

## ADR-0017 — Biome material data is sampled per vertex, not per draw call

**Decision.** `PlanetPatchBuilder` accepts an optional immutable
`PlanetTerrainBiomeSystem` and writes height, albedo, roughness, and a water flag
into each `PlanetPatchVertex`. The patch streamer installs one shared const
sampler for all workers. The Vulkan vertex layout carries those values and the
fragment shader uses them directly. The biome sampler can disable oceans
(`has_oceans = false`) for airless bodies.

**Why.** Biome boundaries are continuous on a sphere. A texture atlas or one
material per patch would add seams, rebinding, and asset dependencies. Per-vertex
data is deterministic from the same surface direction used for height, so
adjacent cube-sphere patches agree exactly at shared edges. It keeps terrain
generation independent of Vulkan and makes a later GPU/compute path consume the
same recipe.

**Cost.** Each vertex grows by six floats (albedo RGBA, roughness, water). At the
sandbox resolution this is negligible compared with position/normal data, and it
avoids material state changes. A production renderer should eventually pack the
colour into RGBA8 and move climate sampling to compute if profiling demands it.

**Tests.** Biome-backed patch determinism, exact shared-edge equality, invalid
biome rejection, worker-thread streaming, airless-body classification, and the
existing geometry tests.

---

## ADR-0018 — Near-body cameras are anchored to the body transform

**Decision.** `CelestialCamera.h` provides a renderer-neutral
`CelestialCameraPose` and `follow_celestial_body(previous, current, pose)`. It
rotates the body-relative camera offset and view direction by the body delta and
keeps world translation explicit. The planetary app anchors the camera when the
nearest body altitude is below ten radii. When the nearest body changes it waits
one frame before anchoring to the new body, preventing a teleport at the
planet/moon hand-off. `VulkanTerrainScene::override_camera` lets a callback return
the corrected pose to the engine.

**Why.** At realistic spin rates a fixed world camera immediately leaves the
ground behind, even though terrain and physics are body-relative. Anchoring keeps
landed and low-altitude views stable without introducing a second camera
representation in the renderer. The one-frame hand-off is cheaper and safer than
blending across a planet/moon switch.

**Cost.** `CelestialCameraPose` is yaw/pitch, so roll is discarded; a six-DOF
flight camera should store a full quaternion. Above ten radii the camera is
free-flying, so orbital navigation is unaffected. Anchoring is an app policy, not
hard-coded into the renderer.

**Tests.** `CelestialCameraTests` cover identity, translation, body spin,
round-trip, forward-vector rotation and invalid-input preservation.

---

## ADR-0019 — Terrain normals come from the height field, not patch triangles

**Decision.** `PlanetPatchBuilder` central-differences the same deterministic
surface function used for positions, in a per-vertex east/north tangent basis, and
normalizes the resulting normal. Triangle-area normals remain only as a fallback
if a sample is invalid.

**Why.** Mesh normals only see one patch. A vertex on a shared edge therefore gets
different lighting from its neighbour patch, and cube-face seams show the same
discontinuity. Because both patches evaluate the same directions and epsilon, the
analytic normal is bit-identical across a seam without a neighbour cache or a
second pass.

**Cost.** Four extra height samples per vertex (5.8 ms for a 64x64 patch with
skirts; higher LODs are much cheaper). Normals across different LOD levels still
differ because epsilon follows cell size; a geomorph or shared normal cache would
be needed to hide that transition.

**Tests.** `PlanetPatchTests` asserts exactly equal normals along a shared edge. 

---

## ADR-0020 — Water surfaces are flattened in the patch builder

**Decision.** When the biome sampler reports an ocean vertex, `PlanetPatchBuilder`
places the vertex at `radius_m + sea_level_m` instead of the sampled seabed radius
and overwrites its normal with the radial direction. The sampled seabed height is
still stored in `height_m`, and `water` stays 1 so the fragment shader keeps its
water highlight. Land and ice vertices are untouched.

**Why.** Height is sampled from the same field that decides the biome, so ocean
floor relief otherwise renders as blue terrain with a lit seabed — visually wrong
and expensive to fix per frame. Flattening in the builder keeps the rule in
testable core geometry, needs no extra height samples (the sea-level radius is
`radius_m + sea_level_m`), and keeps the vertex format unchanged. A radial normal
is exactly correct for a flat sea-level sphere.

**Cost.** One branch per vertex. Because the flat shell is also what the patch
skirts are clipped against, the shell hides the seabed rather than z-fighting it;
once the renderer gains a depth attachment, a separate transparent water pass can
replace the flattened geometry with a real ocean surface.

**Tests.** `PlanetPatchTests` asserts, over all six cube faces with oceans enabled,
that every water vertex has exactly the sea-level radius, a unit radial normal
aligned with its direction, and a sub-sea-level sampled height, while land vertices
stay above the shell.

---

## ADR-0021 — Terrain depth-tests against a D32 attachment the engine owns

**Decision.** After the ImGui helper creates the swap chain and its color-only
render pass, the engine creates a `VK_FORMAT_D32_SFLOAT` image and *replaces*
`ImGui_ImplVulkanH_Window::RenderPass` with a pass that carries both attachments,
then recreates the framebuffers. Clear values are provided for both attachments.
The terrain pipeline gains a `VkPipelineDepthStencilStateCreateInfo` with
`depthTestEnable`/`depthWriteEnable` true and `VK_COMPARE_OP_LESS_OR_EQUAL`; the
sky keeps depth test and write disabled and must stay drawn before terrain.
Pipelines (ImGui main, sky, terrain) are recreated whenever the pass is rebuilt,
which includes swap-chain resize. Patches stay sorted, now near-to-far, purely so
early depth rejection saves fragment shading.

**Why.** Painter order can only be correct for convex geometry. Once terrain
patches, skirting, and any object share the frame, overlapping patches at LOD
boundaries need per-fragment ordering, and `PlanetaryProjection.h` gives the 0..1
Vulkan depth convention that `LESS_OR_EQUAL` needs. Owning the pass in engine code
also keeps the ImGui helper a helper: the alternative (making the app build its
own swap chain and pass) duplicates code that the backend already maintains.

**Cost.** One extra full-resolution depth image (~4 bytes per pixel at D32). Every
pipeline now depends on a pass that only exists after the first swap-chain build,
so the resize path had to be rewritten to recreate depth image, pass,
framebuffers, and all three pipelines in order. Reverse-Z would improve far-plane
precision further but requires flipping every comparison and the clear value, so
it is deferred until the renderer has more than one depth-using pipeline.

**Tests.** The projection helper is asserted directly in `AetherTests_Renderer`:
near maps to 0, far to 1, depth is monotonic in distance, a valley beats the ridge
behind it under `LESS_OR_EQUAL`, the aspect/Y-flip convention holds, and a
gimbal-locked view still produces an orthonormal basis. The Vulkan calls
themselves are compile/link-gated only — this environment has no ICD.

---

## ADR-0022 — LOD transitions are hidden by per-vertex geomorphing to the parent

**Decision.** `PlanetPatchBuilder` writes a `morph_offset_m` per vertex: the
displacement from the vertex to the surface that the patch's *parent* (one LOD
level coarser) draws over the same footprint. The parent samples the same
deterministic height function on the child's even grid lines, so even vertices
carry a zero offset and only odd lines are displaced, computed by bilinear
interpolation of the parent lattice. `PlanetPatch::morphable` marks patches whose
resolution can express that lattice (even, >= 2); others get zero offsets and
keep relying on skirts. `patch_morph_weight(key, terrain, view)` in
`PlanetLodSelector.h` derives the per-patch weight from the same projected-error
metric that decides refinement, so a patch reaches fullness exactly when it would
be split again. The Vulkan path carries the offset as vertex attribute 7 and the
weight in the push-constant block; the app refreshes weights every frame with a
vertices-free `VulkanTerrainPatch` entry, which the engine treats as a
weight-only update rather than an upload.

**Why.** Skirts hide the crack cheaply but do not remove it: the silhouette still
jumps when a patch is replaced, and normals change because the analytic normal's
epsilon follows cell size. Geomorphing makes the replacement a continuous
deformation instead of a pop. Computing the target on the CPU keeps the shader a
single multiply-add and keeps the property testable without a GPU, which matters
because this repository's CI has no Vulkan ICD.

**Cost.** One `vec3` per vertex (12 bytes: stride 64 -> 76) and one push-constant
`vec4` (the block is now exactly the 128-byte guaranteed minimum, so the next
uniform must move to a descriptor set). `PlanetPatchBuilder::build` for a 64x64
patch with skirts goes from 5.8 ms to ~7.0 ms. The offsets are computed once per
patch, not per frame; the per-frame cost is one error evaluation per visible
patch. Normal morphing is intentionally not attempted: normals are recomputed per
LOD from the height field, so lighting still changes slightly between levels.

**Tests.** Core asserts that even vertices have exactly zero offset and odd ones
do not, that a fully morphed fine patch lands bit-exactly on the coarse patch's
bilinear surface for all 289 vertices, that odd resolutions report
`morphable == false` with zero offsets, and that the weight is bounded, monotonic
in distance, continuous (never a step), and rejects non-finite input. Renderer
asserts the new vertex attribute's offset (64) and the 76-byte stride against the
pipeline's hard-coded descriptor.

---

## ADR-0023 — The camera floor samples the terrain, and is applied after the callback

**Decision.** `CelestialCamera.h` gains two renderer-neutral helpers:
`camera_surface_clearance(body_relative, radius, clearance, sample, out)` and
`push_camera_above_surface(...)`. The second one iterates a bounded radial
correction until the sampled clearance is satisfied. `VulkanTerrainScene` gains
`clamp_to_surface`, `camera_minimum_clearance_m`, and a `sample_surface_height`
callback supplied by the app (only the app owns the terrain/biome recipe). The
engine applies the policy in a new `ApplySurfaceClearance()` called *after*
`SyncTerrainUploads`, not inside the input update, and limits each frame's
correction to 8 m.

**Why.** Two real defects. First, the floor was `radius + relief + 2 m` — the
body's worst-case peak — so a valley could never be entered and the camera hovered
hundreds of metres above visible ground; against a 9 km relief budget that is a
9 km altitude floor under every viewpoint. Second, the clamp ran in
`UpdatePlanetCamera`, which executes *before* the game callback, while the callback
is what applies the body-anchoring delta. Clamping before the anchor means judging
a pose that is about to be discarded, which with a realistic spin rate drifts or
jumps the camera near the surface. Moving the clamp after the callback makes the
authoritative pose the one that is corrected.

**Cost.** One extra height sample per frame (negligible compared with a streamed
patch build). The bounded step means a camera dropped into a cliff converges over a
handful of frames instead of teleporting. The sampler crosses the engine/app
boundary as a `std::function`, which is acceptable for a per-frame callback but
should become a plain function pointer plus a `void*` context if it ever appears on
a hot per-patch path.

**Tests.** Core covers: a valley/ridge pair where the sampled floor permits the
valley and reports negative clearance over the ridge; no-op when already clear;
exact `radius + clearance` push-out when buried; convergence on a steep wall that a
single delta would undershoot; and rejection of failing samplers, degenerate
radius/clearance, zero-length position, and NaN input without touching the output.

---

## ADR-0024 — The surface sampler is addressed by body id

**Decision.** `VulkanTerrainScene::sample_surface_height` takes the body id as its
first argument, and the engine passes the id of the body it selected as nearest.
The planetary app dispatches to the planet or moon biome recipe.

**Why.** The first version of ADR-0023 captured only the planet's recipe. That is
correct for the planet and wrong for its moon: on the moon the engine would have
sampled the planet's oceans, sea level, and relief, producing a clearance floor
that has nothing to do with the ground under the camera — the exact class of bug
the change set out to fix. A callback that cannot express "which body" invites the
mistake again, so the mismatch is now impossible to express.

**Cost.** One extra argument and a branch in the app lambda. The engine keeps a
single `std::function` per frame.

**Tests.** `AetherTests_Renderer` asserts the callable accepts a body id, returns
different heights for different bodies from the same direction, and refuses an
unknown id instead of inheriting a recipe.

---

## ADR-0025 — Surface contact is resolved in World, against the analytic height field

**Decision.** `Engine/World/Include/Aether/World/PlanetSurfaceContact.h` provides
`sample_planet_surface` (height, altitude, analytic normal, slope) and
`resolve_planet_ground_contact` (rest/slide response), both templated on a terrain
sampler and expressed entirely in body-local doubles. They are pure functions with
no Jolt, no Vulkan, and no allocation.

**Why.** Everything that will ever touch a planet surface — a lander, a character, a
probe, a future GPU collision pass — needs the same three answers, and the answer
must agree with the *rendered* surface. Deriving the normal by central-differencing
the same height function that `PlanetPatchBuilder` uses gives continuity across
patch, cube-face and LOD boundaries, which a mesh-triangle normal cannot provide.
Putting it in World rather than Physics keeps it usable by the renderer, the
sandbox app, and headless tests without dragging Jolt or a GPU into the loop.

**Contact response.** Above `snap_distance_m`: untouched. At or below the surface:
placed exactly on it, with only the inward normal component of velocity removed, so
walking downhill keeps speed and a fall stops without bouncing. Above
`max_slope_radians` the point is still lifted out of the ground but reported as
sliding, and its tangential velocity is preserved, which is what lets gravity
accelerate it downhill.

**Cost.** Four extra height samples per query (the analytic normal). That is the
same order as one vertex in `PlanetPatchBuilder`, i.e. microseconds per entity per
frame, and it is self-contained enough to move into a job if it ever shows up in a
profile.

**Tests.** Core asserts the analytic normal matches a known ramp gradient, altitude
and flat-ground normal, that a fall is stopped while 4 m/s of forward speed
survives, that a point well above ground is untouched, that a 60-degree slope
slides but is never left under the surface, that every degenerate input (zero
length, zero radius, zero epsilon, NaN, failing sampler, negative snap distance,
out-of-range slope) is refused without touching the output, and a 1200-step
gravity integration on real terrain that must come to rest and never sink more than
a snap distance.

---

## ADR-0026 — Atmosphere is a thin exponential model with quadratic drag

**Decision.** `Engine/World/Include/Aether/World/PlanetAtmosphere.h` provides
`PlanetAtmosphereSettings` (surface density, scale height, reference altitude, top
altitude), `atmosphere_density` (clamped exponential, zero above the top and for a
vacuum body), `aerodynamic_drag_force` (0.5 rho Cd A |v| v opposing motion),
`terminal_velocity`, and `ballistic_coefficient`. Settings are validated; an
invalid atmosphere is inert rather than undefined. The sandbox gives Terra
1.225 kg/m^3 with an 8.5 km scale height and leaves Luna a vacuum, and the lander
uses the model in its integration.

**Why.** `CelestialBodyDefinition` already carried `atmosphere_height_m` but nothing
consumed it, so every body behaved as vacuum and a falling craft accelerated
without limit. Quadratic drag is the piece that gives a real terminal velocity, and
an exponential profile is the cheapest model that is continuous, monotonic, and
correctly zero in space. Keeping it in World keeps it usable by flight, physics and
eventually a GPU model without pulling in Jolt or Vulkan, and it stays comparable
with the surface-contact helpers: both are pure functions over body-local data.

**Deliberate limits.** The model is isothermal (one scale height) and ignores
temperature, composition, wind, and the altitude dependence of gravity. It is a
gameplay model, not a reentry solver: it will not predict heating or a realistic
descent profile, and `top_altitude_m` is a hard cutoff rather than a smooth taper.

**Tests.** Core asserts exponential decay at one and two scale heights, monotonicity
over the whole profile with no negative values, the hard cutoff, clamping below the
datum, the vacuum path (zero density, zero drag, zero terminal velocity), drag
direction and the exact 0.5 rho Cd A v^2 magnitude, linearity in density and the
quadratic law in speed, analytic terminal velocity and ballistic coefficient,
convergence to terminal velocity under constant density, slower descent in air than
in vacuum, and rejection of zero/negative/NaN settings.

---

## ADR-0027 — Descent is a fixed-step model, not a per-frame integration

**Decision.** `Engine/World/Include/Aether/World/PlanetLander.h` composes the three
planetary subsystems into `step_planet_lander` (exactly `dt` seconds, semi-implicit
Euler, inverse-square gravity, atmosphere drag, ground contact) and
`advance_planet_lander` (whole `fixed_dt` steps only, remainder left un-simulated).
The app keeps a `PlanetLanderState` and a time accumulator, spends whole 1/120 s
steps, caps the backlog at 0.5 s, and reports the model's own dynamic pressure and
contacts in the HUD.

**Why.** The previous version integrated with the raw frame delta. That makes the
trajectory frame-rate dependent: the same descent from 220 m lands at different
speeds at 30, 60 and 240 FPS, and a hitch multiplies the step. Everything else in
the engine already uses a fixed-step accumulator (`FixedStepAccumulator`,
`Docs/ARCHITECTURE.md`), so the lander was the odd one out. A whole-step-only
advance is deliberate: taking a variable tail step would reintroduce exactly the
dependence this removes.

**Cost.** Zero allocation, a handful of height samples per step, and at 1/120 s a
typical frame spends one or two steps. A 0.5 s backlog cap means an extreme hitch
drops simulated time rather than stalling the frame; that trade-off is visible in
`state.steps` if it ever matters.

**Tests.** Core asserts bit-identical state between one 600-step stream and 120
batches of five steps, rest on the surface with zero residual speed, identical
contact reporting, air slower than vacuum with matching density/dynamic-pressure
fields, sliding preserved on a 60-degree ramp without sinking, exact step counts
with no partial step, refusal of zero/NaN dt and of a zero body radius and a
failing sampler, and inverse-square gravity (a quarter acceleration at one radius
up, surface value at the ground).

---

## ADR-0028 — Gravity and orbital speeds are helpers, not an integrator

**Decision.** `Engine/World/Include/Aether/World/PlanetGravity.h` provides
`gravity_parameter` (mu = g0 R^2), `gravity_acceleration` (inverse-square),
`circular_orbit_speed`, `escape_speed`, `surface_orbit_speed`,
`specific_orbital_energy`, `radial_climb_delta_v`, and
`circular_orbit_radius_for_speed`. `PlanetLanderSettings` gains
`thrust_acceleration_m_s2` and `propellant_burn_s`, and `PlanetLanderState` gains
`propellant_remaining_s`, `thrust_direction`, and `thrusting`.

**Why.** `CelestialSystem` is deliberately analytic — positions are a pure function
of time — so nothing should integrate a trajectory to decide whether a route is
possible. What flight needs is the *field* and the handful of speeds derived from
it, so a HUD or a mission check can answer "is this delta-v enough?" without
simulating. Thrust was added to the lander because a purely ballistic launch from
sea level climbs only a few kilometres: drag through the first scale height and
gravity together cost far more than the idealised radial climb delta-v.

**What the model actually says.** With realistic Terra parameters (1.225 kg/m^3,
8.5 km scale height, Cd*A = 9.9 m^2 at 5 t) a single vertical stage at 2.5 g for
120 s leaves the thick atmosphere, peaks near 33 km, and falls back. Reaching orbit
needs staging or a far higher thrust-to-drag ratio. That is recorded here so the
number is not mistaken for a bug, and the ascent test asserts the realistic peak
rather than being bent toward an invented target.

**Cost.** Zero: all functions are a few multiplies and one square root, no state.
Thrust adds two multiplies per step to the lander.

**Tests.** Core checks mu against Earth's published GM and g0*R^2 (agreeing within
the 45-degree-latitude datum difference), inverse-square falloff, circular/escape
speeds against textbook values (7.91 / 11.19 km/s) and escape = sqrt(2) * circular,
the geostationary speed, energy signs for bound/parabolic/hyperbolic, radial
climb delta-v against sqrt(2 g h) and its approach to escape speed, the 200 km LEO
budget (climb ~1.98 km/s, orbital ~7.78 km/s), thrust burnout after exactly 60
powered steps at 120 Hz, a powered ascent that exceeds 25 km and settles, and an
unpowered copy of the same launch that does not.

---

## ADR-0029 — The lander integrator is verified by energy conservation

**Decision.** The lander suite asserts that, with drag and thrust disabled,
specific orbital energy `v^2/2 - mu/r` stays constant to better than 1e-5 relative
over a 400 km fall and changes by less than 1e-7 of the initial value per step. A
second case asserts a powered stage gains height while its unpowered copy can only
fall.

**Why.** Trajectory-shaped tests pass for an integrator that slowly pumps energy in
or leaks it out; the failure only shows up as drift after minutes of play, which no
short test would catch. Semi-implicit Euler is chosen precisely because it is
symplectic and therefore energy-stable, so that claim should be measured rather than
assumed. Measured drift is 9.3e-7 relative over 2 000 steps with a 3e-3 J/kg
per-step bound, which is what the assertions encode.

**Cost.** None at runtime; the test costs about 20 000 steps.

**Tests.** `[energy]` in `PlanetLanderTests`: bound initial state, total relative
drift under 1e-5, per-step change under 1e-7 of the initial energy; plus the
powered/unpowered ascent pair.

---

## ADR-0030 — Geomorphing blends normals, not only positions

**Decision.** `PlanetPatchVertex` gains `parent_normal`, the surface normal sampled
at the parent LOD's coarser scale (`parent_normal_epsilon = 2 * cell_angle`, twice
the detail normal's own epsilon). It is exposed as Vulkan vertex attribute 8, which
takes the vertex stride from 76 to 88 bytes and the attribute count from 8 to 9.
`PlanetTerrain.vert` shades with `normalize(mix(local_normal, parent_normal,
morph_weight))` after rotation.

**Why.** ADR-0022 morphs vertex *positions* toward the parent surface and left
normals alone. The geometry therefore slides smoothly between LODs while the
lighting snaps between two different sampling scales — visible as a pop at exactly
the moment the geomorph exists to hide. Blending the normal along the same weight
curve removes it, and it costs one extra analytic height-field normal per vertex on
the CPU (no extra GPU work beyond one `mix`).

**Cost.** 12 bytes per vertex (88-byte stride) and one more CPU normal evaluation
per vertex at patch build time. Patches are built off the frame path and cached, so
the frame cost is unchanged.

**Tests.** `Tests/Unit/Core/PlanetPatchTests.cpp` (tag `[morph]`) checks both normals
are unit length and outward-facing for a 16x16 patch, and that the parent normal
differs from the detail normal on more than half the vertices so the blend is not a
no-op. `Tests/Renderer/PlanetaryProjectionTests.cpp` pins the offset (76) and the
88-byte stride against the pipeline descriptor, which is what caught this change.

---

## ADR-0031 — Mission costs are analytic Hohmann budgets, not simulations

**Decision.** `PlanetGravity.h` gains `HohmannTransfer` and
`hohmann_transfer(from, to, mu)`: semi-major axis, coast time, periapsis/apoapsis
speeds, both burns, and their sum. The sandbox HUD shows the circular and escape
speed for the lander's current altitude, plus the total delta-v and coast time from
there to a 200 km orbit.

**Why.** ADR-0028 gave the field and the point speeds, but a route needs the cost of
*changing* orbit. Integrating a candidate trajectory to answer "can I get there?"
would break the analytic-celestial rule and cost real frames per query. A Hohmann
budget is two square roots and one cube root, is the textbook lower bound for a
coplanar circular-to-circular transfer, and is what mission text should quote.

**Scope.** Ascending coplanar circular orbits only. `r1 == r2` and descending
transfers are rejected (`valid == false`) rather than silently returning a
negative burn, because a caller that needs a descent can reverse the sign itself
and one that does not should not be handed a plausible-looking wrong number.

**Tests.** `[hohmann]`: LEO (200 km) to geostationary lands between 3.8 and 4.0 km/s
with the first burn larger than the second, the apoapsis speed below the target
circular speed (which is what forces a second prograde burn), the semi-major axis
equal to the mean radius, and a coast time near 19 000 s. A second case pins the
rejections, plus the monotonicity that a 100 km raise costs less than a GSO raise.

---

## ADR-0032 — Tracked steering follows Jolt's own sample, and D turns right

**Decision.** `TrackedVehicle::set_controls` maps driver input to Jolt ratios exactly
as Jolt's tracked-vehicle sample does (`Samples/Tests/Vehicle/TankTest.cpp`,
Jolt 5.7): both ratios default to 1.0 and are multipliers, steering at speed scales
the inside track to 0.6, and a pivot turn uses full forward input with one track at
-1.0. Positive steering is the driver's right, so it reverses the track on the
driver's right side, which in this chassis is Jolt's *right* track (the one at -X).

**Why.** Three separate defects were hiding in eleven lines.

The pivot branch set `forward = 0.35`, which starved the engine exactly when a pivot
needs torque; Jolt's sample uses 1.0. Positive steering was applied to Jolt's *left*
track, so pressing D turned the machine left — visible in any live session, and the
reason the steering test had to be read carefully before it could be trusted.

The test itself was also wrong. It dotted the final heading against a side vector
after 2.5 s, but a held pivot spins continuously (measured: 14 degrees in the first
0.5 s, 100 degrees by 2.5 s), so the dot product changed sign purely because the
chassis had rotated past 90 degrees. The old threshold of 0.03 encoded a heading
that only holds at one particular time. It now measures the direction of the first
half second of rotation and asserts that the two directions are mirror images and
that both pivot in place.

**Correcting the record.** This failure was previously reported as pre-existing and
unexplained, inherited from `e3b0a34` and "tracked separately". It was neither
unrelated nor unfixable: it was a real input-mapping bug with a real user-visible
consequence. It is fixed at the source, and the test was rewritten to assert
behaviour rather than a number that happened to hold once.

**Verification.** A diagnostic linked against the real engine (not the test) prints
the chassis forward axis before and after 30 steps of pure steering: positive
steering now yaws toward the driver's right (dot with the driver-right vector
+0.254, previously -0.245). `AetherTests_Game` passes all 165 cases / 6 933
assertions, every suite is green, and `--selftest` passes.

---

## ADR-0033 — Orbit helpers refuse impossible orbits instead of returning numbers

**Decision.** `circular_orbit_radius_for_speed` stays pure algebra (`mu / v^2`) and
its comment now says so. A new `circular_orbit_altitude_for_speed(speed, surface,
mu, out_altitude)` returns false and leaves the output untouched unless the derived
radius is strictly above the surface. The sandbox HUD uses the new form and states
plainly when the lander's current speed admits no circular orbit.

**Why.** The original comment claimed the radius helper "returns 0 when the speed is
below the surface circular speed". It cannot: it has no surface argument, and for a
speed at or above escape it returns a radius *inside* the body. A caller trusting
that comment would have displayed an impossible orbit as fact. Splitting the pure
algebra from the surface-aware question keeps both honest — and the HUD now shows
`surface_orbit_speed` in the rejection message, so two previously test-only helpers
now run in the live app.

**Tests.** `[orbit]`: escape speed yields a sub-surface radius from the raw form and
a refusal from the altitude form, with the output left at its sentinel value; the
exact surface speed is rejected (zero altitude is grazing terrain); a 400 km orbit
round-trips within 1e-9 relative.

---

## ADR-0034 — Shader arithmetic that cannot be executed here is pinned on the CPU

**Decision.** `PlanetPatchTests.cpp` contains a CPU replica of the geomorph normal
blend in `PlanetTerrain.vert` and asserts, over every non-water vertex of a real
16x16 patch at morph weights 0, 0.25, 0.5, 0.75 and 1.0, that the result is finite,
unit length to 1e-9, stays in the same hemisphere as the vertex direction, and that
weight 0 and weight 1 reproduce the detail and parent normals exactly.

**Why.** This environment has no Vulkan ICD, so the shader has never run. The blend
is `normalize(mix(a, b, w))`, and `normalize` of a near-zero vector produces NaN,
which on a real GPU appears as a black or garbage pixel with no error message and no
stack trace. Rather than assert the shader "looks fine", the arithmetic it performs
is reimplemented in a test and checked on the same data. Measured over 1 445
vertex/weight combinations: worst length error 2.2e-16, worst dot with the surface
direction 0.9998, no NaN.

**Shader change.** The vertex shader also gained an explicit degenerate guard
(test the blend's squared length, fall back to the detail normal, use
`inversesqrt` rather than a second `normalize`). That guard cannot be triggered by
real patch data — the two normals are both outward-facing — which is precisely why
it needs a unit test rather than a visual check.

**Honest limit.** This proves the arithmetic, not the pipeline. It is still true
that nothing here has rendered a frame; the claim is narrower and stated as such.

---

## ADR-0035 — Trajectory results must be step-size independent

**Decision.** A `[convergence]` case flies the powered ascent at 240, 120, 60 and
30 Hz and requires every peak altitude to be within 0.5 km (1.5%) of the 120 Hz
result, each above 25 km.

**Why.** The ascent test asserts a peak near 33 km. If that figure were an artefact
of the 120 Hz step, it would be a tuned constant wearing the costume of a physical
result — and the first version of this test did fail at 6.4 km precisely because the
number had not been checked against anything. Measured peaks: 33.11 km at 240 Hz,
33.11 at 120, 33.13 at 60, 33.14 at 30. The spread across a *sixteen-fold* step-size
change is 0.03 km, so 0.5 km leaves the assertion tight enough to catch a genuine
integration error while immune to reordering.

**Cost.** Four ascents, under 60 000 steps each, about 40 ms in total.

---

## ADR-0036 — The planetary app has a preset, and its startup failures explain themselves

**Decision.** `CMakePresets.json` gains a `planetary` configure and build preset
(`-DAETHER_BUILD_PLANETARY_APP=ON`, Release, Ninja). `Docs/RUNNING_PLANETARY.md`
documents building, running, the controls, the tests and the failure modes. The
three startup failure paths in `VulkanBootstrap.cpp` now print an actionable message
and exit cleanly instead of aborting with a number.

**Why.** The frontend was effectively unreachable. `AETHER_BUILD_PLANETARY_APP`
defaults to OFF and `run.bat` never sets it, so the documented one-click path builds
the *excavator game* and nothing in the planetary branch is visible at all — no
error, just a different program. Reproducing the working configuration required
four undocumented CMake flags, a Ninja make-program path, and Vulkan include and
library overrides.

The failure paths were worse than unhelpful. `volkInitialize()` returns -3
(`VK_ERROR_INITIALIZATION_FAILED`, verified by running it here with no Vulkan
runtime) and `check_vk_result` calls `abort()` on any negative result, so a missing
driver produced a bare crash and the number -3. The SDL failures printed one line to
stdout.

**Verified by running.** All three messages were triggered on this machine:
missing display (`No available video device`), a dummy video driver
(`Vulkan support is either not configured...`), and a missing runtime
(`volkInitialize` returning -3). Each now prints the cause, the platform-specific
fix and a verification command (`vulkaninfo --summary`), and exits 1.

**Also fixed here.** `DQuat orientation;` in two `CelestialSystemTests` cases was
default-constructed without initialisation and then used as a rotation. It is an
output parameter, so it is correct in practice, but a failed call would have rotated
by whatever was on the stack, and `-Werror` stops CI. Both are now initialised to
identity, which is what `body_orientation` writes on success anyway.

---

## ADR-0037 — frontFace is COUNTER_CLOCKWISE, because the projection already flips Y

**Decision.** The terrain pipeline sets `raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE`
with `VK_CULL_MODE_BACK_BIT`. `PlanetaryProjectionTests` gains a `[winding]` case that
projects a real patch through the real view-projection and counts front-facing
triangles under the pipeline's convention.

**Why.** This was a live rendering bug found on real hardware, and it was invisible
to every test in the suite. `make_planetary_projection` sets `projection[1][1] = -f`
to compensate for Vulkan's Y-down framebuffer. That flip already reverses winding
relative to world space. The pipeline then declared `VK_FRONT_FACE_CLOCKWISE`,
inverting the classification a second time, so **every** terrain triangle was
classified back-facing and culled. Only the skirt walls hanging off each patch
border survived, and the planet rendered as a glowing wireframe globe with a black
interior.

Nothing else caught it because each piece is individually correct: the patch
builder emits consistently outward, counter-clockwise triangles (512/512 verified),
the triangles are non-degenerate (mean area 4.5e6 m²), the push constants are
exactly 128 bytes as `static_assert`ed, the depth render pass clears and writes
correctly, and the shaders are opaque. Culling simply discarded all of it.

**The test is a reproduction, not a smoke test.** It computes Vulkan's signed area in
framebuffer space and requires *all* triangles of a head-on patch to be front facing
— one survivor out of 128 is the bug. Verified both ways: with the constant set to
`true` (the old behaviour) the case fails, with `false` (the fix) it passes.

**Cost.** None at runtime.

**Lesson recorded.** The depth convention had unit tests because it is subtly wrong
easily; the *winding* convention is the same class of bug and had none. Anything
derived from the Y flip now has a test.

---

## ADR-0038 — Physics runs in a local field that follows the player

**Decision.** `Engine/World/Include/Aether/World/PlanetCollisionField.h` samples
`PlanetTerrain` into a square heightfield around a point on the surface, and
`make_planet_heightfield_mesh` converts it into exactly what
`PhysicsWorld::create_heightfield` consumes: normalised heights, a cell size, a
local origin and a vertical scale.

**Why.** Jolt is float-based, and Terra's radius is 6 371 000 m. A float holds about
7 significant digits, so a body placed at planet-local coordinates has a precision
near 0.5 m: a walking character would jitter, sink, or fall through ground that
renders perfectly. A planet-scale collision mesh is impossible for the same reason —
the surface is 5.1e14 m^2. So collision is a few hundred metres of heightfield
around the player, rebuilt as they move, sampled from the *same* terrain function
that generates the drawn mesh. Rendering and collision cannot drift apart because
there is one source of truth.

**Two real bugs found while writing the tests, both of which looked fine:**

1. `origin_body_m` held a unit direction, but the grid was built as if it were a
   position, so every sample sat a few metres from the planet's centre.
2. Tangential offsets were applied as a Cartesian displacement from the body centre
   and then projected back onto the sphere. That projection *erases* tangential
   displacement — the sphere pulls a point back to where it started — so a 4 000 m
   field collapsed onto a single point. Grid points are now built by moving along
   the tangent axes and renormalising to the datum.

**Tested.** Orthonormal right-handed frame, deterministic per direction; row-major
`[z * count + x]` ordering matching Jolt; odd sample count so a sample sits under the
player; datum references exactly on the sphere; ground points at
`radius + altitude`; arc spacing equal to the cell size at 2 m, 50 m and 125 m cells;
invalid input rejected whole rather than partially filled.

**Honest note on curvature.** Over a 64 m walking field the planet is *effectively
flat* — the sphere sags 0.16 mm over that span — so curvature claims there are
vacuous. The meaningful invariant is arc spacing, which is asserted at scales where
it matters (2 km arcs).

**Not yet done.** Nothing calls this from the app: no Jolt body, no character, no
camera. This slice is the geometry and its proof.

## ADR-0039 — Walking is a local physics bubble plus a surface-relative camera

**Decision.** A walking player on a planet is three units working together:

- `PlanetWalker` (`Engine/World/Include/Aether/World/PlanetWalker.h`) — the maths,
  pure functions, no physics types: local up and gravity, movement projected onto
  the surface, a right-handed walk basis, jump speed from the body's own gravity,
  frame-rate-independent velocity approach.
- `PlanetWalkerRig` (`Engine/World/Include/Aether/World/PlanetWalkerRig.h`) — binds
  one terrain, one `PhysicsWorld` and one Jolt character together, and owns the
  float64 <-> float32 conversion at the boundary.
- `PlanetWalkerCamera` (`Engine/World/Include/Aether/World/PlanetWalkerCamera.h`) —
  first and third person in the *local* frame, with occlusion supplied as a callback
  so it stays free of physics types.

**Why a physics bubble.** Jolt is float32. At Terra's radius, 6 371 km from the
origin, one float32 step is about 0.5 m — coarser than the character. So the
authoritative position is float64 body-local, and the Jolt character runs inside a
64 m heightfield whose own origin is the player's datum point. There, float32
precision is well under a millimetre. The field is rebuilt when the player walks out
to a fraction of its half-width.

The bubble is a **separate `PhysicsWorld` whose axes are the surface frame at the
field centre** (X east, Y up, Z north), not the planet's axes. This matters more than
it sounds: a Jolt heightfield spans its local X/Z with heights along local Y, and the
surface frame is left-handed (`east x north = up`), so there is **no rotation** that
places a heightfield on it. Casting the frame to a quaternion anyway does not fail
loudly — it returns an unrelated rotation, and the ground ends up standing on edge.
Making the bubble's axes equal to the surface frame sidesteps the conversion.

**Why the camera is not the flat-terrain camera.** On a planet, up is radial and
changes as you walk. A camera that lifts itself along world +Y looks at the sky on
one side of the body and into the ground on the other, and its orbit swings through
the terrain. Every offset here is in the local frame: lift along `up`, orbit in the
plane spanned by the look direction and `up`.

**Not ported verbatim, and why.** An earlier branch had a `CharacterCamera` for flat
terrain. It could not be dropped in: it computes `pivot = actor_position +
Vec3(0, eye_height, 0)`, i.e. world-Y up, and it calls `sweep_sphere`, which that
branch had added to `PhysicsWorld` (159 lines of physics changes). Porting the
world-Y convention would have imported the exact bug this slice exists to avoid, so
the camera was written against the local frame and occlusion became an injected
callback.

**Tested (`[walker]`, `[camera]`, `[rig]`).** Up and gravity follow 1/r^2; movement
is projected onto the surface so looking down does not walk into the ground; the
same jump input clears the same height on Terra and Luna; velocity approach is
identical at 30 Hz and 240 Hz; the walker frame agrees with
`PlanetCollisionField::frame.up`; the camera lifts along local up for several
different surface orientations and never assumes a world axis; mode switches snap
rather than sweeping across the world; occlusion collapses to a minimum distance and
never into the character's head, and a NaN-producing occlusion test cannot poison the
pose. The rig test runs a real Jolt world: the character is **grounded**, walks
4.4 m in a second, stays at a constant altitude, and the field recentres as it walks
out of it.

**Bugs found by these tests, all of which looked plausible:**
1. The frame-to-quaternion cast on a left-handed basis returned a 90-degree rotation
   instead of the identity.
2. The field's minimum altitude was subtracted twice (once by
   `make_planet_heightfield_mesh`, once by the caller), burying the collider 130 m
   below the character. Nothing crashed: the character simply fell through, and it
   still "travelled" 4.4 m in a second because the test world's gravity pointed
   along the walk. The test now asserts `grounded()` and a constant altitude, which
   is what makes the difference between walking and falling observable.

**Still to do.** The app does not call any of this yet: `Game/Planetary/Source/Main.cpp`
has no walker, no bubble and no ship mode. Separate from this ADR, its simulation
clock was found to be non-monotonic and is now accumulated per frame rather than
computed as `elapsed * time_scale`, which had let the time-scale slider rewrite
history and rewind to zero.

## ADR-0040 — Walk mode owns the camera, and the renderer accepts a surface up

**Decision.** `Game/Planetary/Source/WalkMode.h` is a mode, not a camera effect. It
takes over the camera completely while the player is on the surface, and the engine's
free-fly controller is switched off for that frame.

**Three things had to change in the renderer, and none of them were optional.**

1. **The view matrix hard-coded world up.** `make_pitch_yaw_view_rotation` derived
   `right = cross(forward, (0,1,0))`, which is correct for a flying camera and wrong
   on a surface, where up is radial. On the +X equator it rolls the horizon 90
   degrees; on the far side of the planet it pitches the view into the ground. There
   is now `make_view_rotation_from_basis(forward, up)`, the camera state carries
   `up_world`, and walk mode sets it from the surface normal.
2. **Two controllers would have added.** The engine's `UpdatePlanetCamera` moves the
   camera whenever `W` is held. With a walker also applying movement, both act on the
   same camera and the velocities sum: the player would slide at roughly double speed
   and could not be stopped by collision. `app_owns_camera` disables the fly
   controller, and walk mode also turns off the engine's analytic surface clamp, since
   capsule collision with the real heightfield is strictly better than an analytic
   push-out.
3. **Walking needs a finer LOD budget than flying.** A level-18 tile viewed from 1.7 m
   is metres across, so the ground at your feet has no detail. Walk mode raises the
   cap to level 22 with 220 patches, streams only the body underfoot, and restores the
   flight budget on boarding.

**Why the walker gets a `PlanetTerrain` built from the biome settings.** The rig
samples a `PlanetTerrain`, while the app draws from a `PlanetTerrainBiomeSystem`. They
share the height function, so the collider and the drawn mesh agree; walk mode
reconstructs the terrain settings from `biome->settings()` rather than keeping a
second hand-written copy that could drift.

**Tested.** `[camera]` in the Renderer suite asserts that the basis is right-handed
(determinant +1, because a mirrored basis silently reverses every triangle's winding),
that a surface normal maps to screen up with a level horizon on the +X equator, that
looking straight along up produces a usable frame rather than NaNs, and that a
non-perpendicular up is orthogonalised instead of shearing the view.

**Not verified.** The Vulkan application cannot be built or run in this environment:
there is no Vulkan SDK and no root to install one, and `volk`/`imgui_impl_vulkan` are
fetched only by the `AETHER_BUILD_PLANETARY_APP` target. `Main.cpp`, `WalkMode.h` and
`VulkanBootstrap.h` are compile-checked with `-fsyntax-only`, and the view-matrix
mathematics is unit-tested, but **no frame of this has been rendered on a GPU**. The
first run on real hardware is still the verification.

### Follow-up to ADR-0040 — three bugs found by re-reading the wiring

Reviewing the walk-mode wiring against the frame loop, rather than trusting that it
compiled, found three defects. All three would have shipped as "walking is broken on
my machine" with no error message anywhere:

1. **`app_owns_camera` was published only at startup.** It was set in
   `CreateTerrainResources`, which runs once; the per-frame path is
   `SyncTerrainUploads`. So the fly camera never actually switched off and the walking
   player would have been shoved by two controllers at once.
2. **Boarding the ship teleported you a fly-step away.** `UpdatePlanetCamera` runs
   *before* the app callback. On the frame the app handed the parked pose back, the
   fly controller first moved the stale pose, so the ship reappeared wherever a
   frame's worth of leftover WASD took it. The app-supplied pose is now latched and
   the fly controller skips exactly that frame.
3. **The camera aimed ~66 degrees wrong on a spinning planet.** `yaw_radians` and
   `pitch_radians` are interpreted in *world* axes, while the walker's look direction
   is body-local. Passing the body-local angles through unchanged is only correct when
   the body's orientation is identity; Terra spins. The direction is now rotated into
   world space and the angles recovered from it, with
   `yaw_from_direction`/`pitch_from_direction` living next to the convention they
   invert so the pair is tested together.

The third is the instructive one: it compiles, it produces a plausible image, and it
is only wrong by an amount that depends on the planet's spin. The test asserts a
round trip over the full angular range *and* that a rotated body genuinely changes the
recovered angles, so it cannot pass vacuously.

### Platform note — a double round-trip test that only passed on one libm

`CelestialMathTests` asserted that `world.inverse().transform_point(world.transform_point(p))`
returns to within `1e-9` m at 1 au. It passed on GCC and failed on MSVC with an error
of 4.3e-5 m.

**The transform was correct.** This was established by measurement rather than
assumption: a one-ULP perturbation of the composed quaternion reproduces the MSVC
error exactly (4.315837e-05 for the `y` component), and the composed transform is
unambiguously a pure quarter turn about +Y. The difference comes from
`std::sin(kPi * 0.5)` not being required to round identically across C libraries, which
perturbs the quaternion by an ULP.

At 1 au one ULP is `2^-52 * 2^37 = 3.05e-5` m, so the old threshold was asserting
bit-identical results between two compilers — a requirement no floating-point standard
makes, and which no amount of care in this code can satisfy.

The threshold is now derived from the data (`16 * ldexp(1.0, ilogb(au) - 52)`) with the
reasoning in the comment. **The intent was strengthened, not weakened**: the test also
asserts that the transform is an *isometry* — distances between transformed points
match distances between the originals — which any real defect (wrong rotation
convention, transposed basis, sign error) distorts by metres, not ULP. A negative
control confirms a broken inverse fails it with a 14.4 m error.

## ADR-0041 — Reversed-Z depth, a horizon far plane, and LOD aimed at the player

Reported after the first run on hardware: "I don't actually see the 3D terrain, it's
very buggy and not good looking." Three independent defects, each measured rather than
guessed.

**1. The depth buffer was spent on the wrong end of the world.**
The projection spanned a near plane of 0.1 m to a far plane of 25 484 000 m, with a
`VK_FORMAT_D32_SFLOAT` buffer. Depth resolution goes as `d^2 / (near * 2^24)`, so at
1 km it was 0.6 m and at 4 km it was 9.5 m - terrain z-fought and tore, which is what
"buggy" looked like.

Two changes, both required:

* **Reversed-Z.** The near plane maps to 1.0 and the far plane to 0.0, with
  `VK_COMPARE_OP_GREATER_OR_EQUAL` and a clear to 0. Measured resolution at 1 km:
  **0.0001 m instead of 0.596 m.** This is not a micro-optimisation; it is the
  difference between a depth buffer that can sort a landscape and one that cannot.
* **The far plane serves the terrain, not the solar system.** For a ground camera it
  is now the horizon - `sqrt(2Rh)`, 4.7 km at eye height on Terra. Applied only below
  5 km altitude, because an orbital camera genuinely has to see the whole body
  (thousands of km) and a horizon far plane would clip it away entirely. The orbital
  case still needs reversed-Z for its own range, which is why both changes belong
  together.

The patch draw loop now culls against the same value the projection clips at, so a
patch is never skipped inside the frustum or clipped without being skipped - a mismatch
there is the difference between a solid horizon and a hole in it.

**2. Refinement never reached the ground.**
The selector spends patches by projected error. At ground level that error collapses to
one value for every patch, because `nearest_distance` bottoms out at its 1 m floor, so
the budget spread itself evenly across the whole cube face: measured at 420 patches
standing at eye height, 125 were level 10 or coarser (a level-10 patch is over 500 km
across) and the finest tile under the player was **42 km**. The terrain was drawn and
had no detail on it, which is exactly what "I don't see the 3D terrain" looks like.

Raising the budget does not help - the refinement has to be *aimed*. `select_towards_point`
descends only the branch of the quadtree containing the player, which costs about 120
patches and guarantees a level-22 tile (2.6 m across) at their feet; the remaining
budget covers the rest of the visible surface.

An attempt to fix this by making the error metric relief-aware was **reverted**: its
first form grew without bound and claimed a 1.6e10 m error on a planet with 6 km of
relief. The corrected, clamped form is kept because it is physically sensible, but it is
not what fixed the symptom, and saying otherwise would be a nicer story than the truth.

**3. Horizon culling removed ground the player can see.**
Culling tests a patch's *centre* against the horizon. On Terra at eye height the horizon
is 4.7 km away, so terrain 386 m behind the player was culled while its peaks - hundreds
of metres tall, 2 km away - were plainly in view. Walk mode now uses a margin equal to
the angle the relief budget subtends at the horizon, and a far clip of
`horizon + 2*relief` so nothing culled can still be visible.

**Not verified:** none of this has been seen on a GPU. It is unit-tested (reversed-Z
round trip, horizon far plane, aimed refinement convergence) and compile-checked, but
the first look on real hardware is still the verdict.

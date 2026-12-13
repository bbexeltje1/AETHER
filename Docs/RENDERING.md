# Rendering

AETHER: OUTPOST renders without a GPU, a window, or any external image library.
That is a deliberate choice, not a placeholder: the simulation produces frames you
can look at, diff and test on any Linux machine or CI runner. This document
describes what the renderer does, why it is built this way, and what it costs.

---

## 1. Why a software renderer

The original Phase 1 plan was SDL3 + bgfx. Building that first would have meant the
project had *no* visual output until windowing, GPU buffer management and shader
compilation all worked at once — a large surface with many failure modes and
nothing to look at in between. The software renderer inverts that: geometry,
cameras, lighting, fog and colour management are all exercised and testable now,
and a GPU backend later becomes an upload path for data that already exists and is
already validated.

Concretely it gives us:

- **Screenshots in CI.** A frame is a PNG written by `save_frame_png`. No display
  server, no GPU, no driver.
- **Deterministic output.** The same scene and camera produce byte-identical
  pixels, so future visual regressions can be caught by comparing images.
- **Real profiling.** Timing the rasteriser measures our own code, not driver
  scheduling.
- **Honest cost model.** Triangles and shaded pixels are counted, not estimated.

The tradeoff is throughput: this is 30–90 frames per second at 1280x720 on two
Xeon cores, which is fine for screenshots, probes and tests and not a substitute
for a GPU at 60 Hz.

---

## 2. What it looks like

All four frames below are rendered by this code on a CPU with no GPU, no display
and no external image library, from the same world the simulation runs.

| Frame | How to reproduce |
|---|---|
| ![Clear day](Images/outpost_clear.png) | `AetherGame --render out.png --simulate 60 --dust 0 --daylight 0.85` |
| ![Dust storm](Images/outpost_storm.png) | `AetherGame --render out.png --simulate 60 --dust 0.5 --daylight 0.62` |
| ![Eye level](Images/outpost_ground.png) | `... --ground-view --dust 0.15 --daylight 0.78` |
| ![Debug draw](Images/outpost_debug.png) | `... --debug-draw` (green = powered, orange = unpowered) |

The clear frame shows the whole base: hab row, service module, generators, battery
bank, solar array, catwalk, landing pad with yellow markers, rover, and a field of
rocks and debris. The storm frame is the same world under `dust = 0.5` — the
outpost is still there, but reduced to silhouettes behind 173 m of visibility, with
the powered light bars the brightest thing in frame because they are emissive.

## 3. Pipeline

```
SceneInstance[]  +  TerrainDraw[]  +  CameraParams  +  weather
        |                   |              |
        v                   v              v
  directional depth pass (marked casters) -> camera frustum cull
        -> per-triangle back-face cull -> near/far clip
        |
        v
  edge-function rasteriser -> barycentrics -> depth test -> shade -> tone map -> encode
        |
        v
  Framebuffer (2x supersampled) -> box filter downsample -> PNG
```

### Framebuffer and depth buffer

`Framebuffer` owns an RGBA8 pixel array and `DepthBuffer` a float32 depth per
pixel; both live in `Renderer.h`. `resize` zero-fills — untouched pixels read back
as `(0,0,0,0)`, which matters when writing tests (assert on a pixel you actually
drew).

Supersampling is a render-scale multiplier: `supersample = 2` allocates a 2x
framebuffer, shades into it, then `resolve()` box-filters it down to the requested
output size in `Framebuffer::downsample`. Rendering and saving are separate
concerns, so a 2x-supersampled 1280x720 frame is written as a 1280x720 PNG, not a
2560x1440 one — `resolved_framebuffer()` is what `save_frame_png` reads. It is the
cheapest anti-aliasing available here and the reason the screenshots read cleanly
despite having no MSAA.

### Camera and culling

`CameraParams` carries position, target, up, vertical FOV, near and far planes;
`camera_view_projection` produces the matrix. A `SceneInstance` whose world AABB is
outside the frustum is rejected before any triangle is touched, which is why the
outpost reports ~40% of its triangles culled with no geometric work at all.

### Rasterisation

Triangles are filled with edge functions and a top-left fill rule, so shared edges
are covered exactly once and no cracks appear between adjacent triangles. Depth is
interpolated perspective-correctly via the barycentric weights; shading is flat per
triangle from the face normal because the asset style is blocky and hard-edged. A
`LEQUAL` depth test with a small bias resolves coplanar props against the ground.

Zero-area triangles are discarded rather than shaded, which protects against
degenerate generators.

### Lighting, fog and tone mapping

The shading context is built once per frame from:

- a directional sun (direction, colour, intensity),
- hemispheric sky light (zenith colour, ground bounce colour),
- fog (colour, density, height falloff, `extinction`),
- the camera position and the terrain reference height.

Per fragment the renderer computes `ambient + sun * N·L`, applies fog and dust, then
tone maps and encodes. Fog is an **analytic integral along the camera ray** with
exponential height falloff, not a single density sample — a single sample gets the
distance behaviour wrong and looks like a flat haze overlay.

---

## 4. Colour management

All authored colour is sRGB: the terrain palette, the prop palettes, fog colour,
sky gradients, light colours. The renderer works in linear light, so the conversion
happens exactly once, at the shading boundary:

```cpp
f32 srgb_to_linear(f32 c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
```

and back again on output with `linear_to_srgb`.

This is not a detail. Without it a "dark ochre" authored at 0.42 renders at 0.68
after encoding, because the mid-tone got brightened by the missing gamma. Every
attempt to fix the washed-out look by lowering albedo or ambient made the intended
colours wrong instead of fixing the maths. The sky gradient blends in linear space
and is encoded afterwards, so a horizon-to-zenith ramp is perceptually smooth.

**Rule:** decode at the boundary where author data enters the renderer; never
convert in the middle of a shading calculation, and never convert twice.

---

## 5. Dust and the `extinction` term

Fog density falls off with height and distance, which is correct for haze but wrong
for a dust storm: a suspended storm absorbs light uniformly through the air, so the
*half metre in front of your face* gets darker too. Fog alone cannot express that.

`FogSettings::extinction` (0..1, clamped at 0.92) is a uniform short-range
absorption applied to the lit colour:

```cpp
lit *= (1.0f - extinction);
```

Weather drives it as `extinction = clamp(1 - exp(-dust * 1.35), 0, 0.92)`. At
`dust = 0.9` that is 0.70, which is what turns a clean afternoon into the brown
wall in the storm screenshot while the fog colour simultaneously shifts to
`(0.42, 0.33, 0.25)` and the sun dims by `1 - 0.72 * dust`.

This is the distinction that made the storm look right: fog handles distance,
extinction handles suspension.

---

## 6. Scene layer

`SceneRenderer` is the layer above the rasteriser, and it is deliberately small:

- **Mesh registry.** `add_mesh(MeshData)` returns a `MeshHandle`. Meshes are shared:
  forty crates are forty `SceneInstance`s referencing one mesh.
- **Instances.** `SceneInstance { mesh, transform, tint }`. `tint` multiplies the
  base colour, and values above 1.0 push a surface into tone-mapped bloom — which
  is how a powered light bar reads as emissive and an unpowered one reads as dead.
- **Terrain draws.** `TerrainDraw { mesh, transform, world_bounds }` so terrain
  chunks cull exactly like props.
- **Weather helpers.** `fog_density_for_weather`, `sun_intensity_for_daylight` and
  sky colour selection convert simulation state into atmosphere. Gameplay weather
  and visual weather are the same number.
- **Debug draw.** `debug_box`, `debug_grid` and `submit_debug_line` draw into the
  depth buffer, so colliders and the pad grid occlude correctly. `--debug-draw`
  paints powered placements green and unpowered orange.

`SceneInstance::tint` is also the contract between simulation and image: the light
bars in `OutpostView` take their tint from `ElectricalNetwork::is_powered`, so
cutting a cable changes the picture, not just a number.

---

## 7. The outpost view

`OutpostView` lives in the game module, not the engine, because the engine has no
business knowing what a hab module is:

```cpp
view.build_meshes(outpost, renderer);   // once: generates and registers meshes
view.build_instances(outpost, instances);  // every frame: cheap pass over placements
```

Meshes are keyed by `(PropKind, variation)`. Crates, rocks and debris get several
variants so a scattered field does not look stamped; everything else is a single
deterministic mesh. Seeds are derived from `(outpost seed, kind, variation)`, so an
outpost always looks the same — a requirement for stable screenshots and stable
tests.

A typical outpost is 53 placements and **27 shared meshes**.

---

## 8. Measured cost

`AetherGame --render frame.png` at 1280x720 with 2x supersampling, 8x8 terrain
chunks at 3 m, 53 placements, on two Xeon cores (Release):

| Metric | Clear | Storm |
|---|---|---|
| Triangles submitted | 41 924 | 41 924 |
| Triangles culled | 21 956 | 20 688 |
| Triangles rasterised | 11 613 | 7 719 |
| Pixels shaded | 3 277 967 | — |
| Frame time | ~365 ms | ~410 ms |

The scene probe at higher geometry density (14 624 triangles after culling, 6 665
rasterised) measures ~330–370 ms. Rendering is memory-bound on the depth buffer at
2560x1440 internal resolution; the depth test rejects most fragments before
shading, which is why shaded pixels are an order of magnitude below the internal
pixel count.

Cost scales linearly with internal resolution and roughly with the sum of triangle
area. The dominant single cost is the per-fragment shading loop, so culling and
early depth rejection matter more than triangle count.

---

## 9. Determinism and testing

The renderer is covered by `Tests/Renderer/RendererTests.cpp` — 37 cases that
assert behaviour rather than pixels:

- framebuffer sizing, clamping and zero-fill on resize,
- PNG round trip, signature validation, rejection of corrupt input,
- device lifecycle and error paths,
- culling changes the reported counts without changing the image,
- depth ordering with overlapping boxes,
- back-face winding: a reversed triangle disappears,
- lighting: a surface facing the sun is brighter than one facing away,
- fog increases with distance; extinction darkens the near field,
- sky gradient runs from horizon to zenith,
- `srgb_to_linear(0.5) == 0.2140`, round-trip stability,
- debug lines and AABBs are submitted and cleared,
- identical scenes produce identical frame statistics.

`Tests/Game/OutpostTests.cpp` adds 19 cases that render a real frame and assert it
contains more than one luminance level — that is, that geometry was actually
shaded rather than the buffer being cleared and forgotten.

**Known pitfalls when writing renderer tests**, learned the hard way:

1. `Framebuffer::resize` zero-fills; an untouched pixel is `(0,0,0,0)`, not white.
2. A mesh must genuinely cover the sampled pixel, or you are measuring the clear
   colour.
3. A directional light pointing straight down does not light a camera-facing `+Z`
   face — pick a direction with a `Z` component.
4. For depth-order tests, make the near object small and push it towards the
   camera; equal-sized coplanar-ish boxes give ambiguous coverage.

---

## 10. What is not here yet

- **Window and input.** No SDL3 yet; the game runs headless and renders offline.
- **GPU backend.** No bgfx, no shaders. The plan is to reuse `MeshData`, the
  `SceneInstance` list and the atmosphere parameters as the upload and uniform
  interface, so the scene layer is already shaped for it.
- **Textures.** Everything is vertex-coloured and flat-shaded. The asset style
  carries it, but material variety is the obvious next visual step.
- **Directional shadows.** The software renderer has an opt-in, fixed-resolution
  directional depth map for `SceneInstance::casts_shadow` items. Camera visibility
  is independent, so first-person can hide the head from the color pass while it
  remains a shadow caster. The map is a compact headless reference path, not a
  cascaded/filterable production solution; a Vulkan backend should consume the same
  visible/caster flags and own its GPU shadow-map resources. Screen-space contact
  occlusion remains a separate depth-buffer effect.
- **Developer overlay.** An ImGui panel for power, weather and frame statistics is
  planned with the window work; until then `--render` prints the same numbers.
- **Alpha blending.** Opaque geometry only; glass and dust motes would need a
  sorted transparent pass.

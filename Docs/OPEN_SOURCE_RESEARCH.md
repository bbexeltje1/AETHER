# Open-source research and dependency register

Every dependency was checked for licence, maintenance status and fit before
adoption. Versions are pinned and vendored; nothing is fetched at configure time.

> Verification note: this register was checked against the upstream repositories'
> release metadata. Where a licence is dual, both licences are recorded and both
> files are kept in the vendored tree.

## Adopted (vendored under `ThirdParty/`)

| Project | Version | Licence | Role | Why this one |
|---|---|---|---|---|
| [Jolt Physics](https://github.com/jrouwe/JoltPhysics) | 5.7.0 | MIT | Rigid bodies, collision, vehicles | Actively developed, deterministic solver, real vehicle constraints, no global state. Chosen over Bullet (stagnant) and PhysX (BSD but heavy, GPU-oriented). |
| [EnTT](https://github.com/skypjack/entt) | 4.0.0 | MIT | ECS | Header-only, no virtual dispatch, cache-friendly iteration, mature. |
| [FastNoiseLite](https://github.com/Auburn/FastNoiseLite) | 1.1.1 (commit `785f37a`) | MIT | Planetary terrain and climate noise | Vendored C++ header; seeded 3D OpenSimplex/Perlin/FBm and domain warp, no runtime dependency or configure-time download. |
| [GLM](https://github.com/g-truc/glm) | 1.0.3 | MIT (or Happy Bunny 1.0) | Math | Standard for C++ GL-style math; works with column-major matrices and quaternions. |
| [Catch2](https://github.com/catchorg/Catch2) | 3.16.1 | BSL-1.0 | Testing | Replaces the deprecated v2 line; CTest integration, expressive matchers, `Approx`. |
| [meshoptimizer](https://github.com/zeux/meshoptimizer) | 1.3 | MIT | Mesh optimisation, LOD | Vertex-cache reordering, simplification and meshlet tooling from the same author as gltfpack. |
| [fastgltf](https://github.com/spnda/fastgltf) | 1.0.2 | MIT | glTF 2.0 / GLB | Fast, allocation-light, simdjson backend; simpler API than cgltf for tools. |
| [simdjson](https://github.com/simdjson/simdjson) | 5.3.0 | Apache-2.0 | JSON backend for fastgltf | Required by fastgltf; amalgamated single-header form keeps the tree small. |
| [simdutf](https://github.com/simdutf/simdutf) | 9.3.3 | MIT / Apache-2.0 | UTF-8 support for fastgltf | Required by fastgltf; dual-licensed, both licence files retained. |
| [nlohmann/json](https://github.com/nlohmann/json) | 3.12.0 | MIT | Config, saves, metadata | Readable error messages, easy debugging, `dump()`/`parse()` round trip. Used for saves and config, **not** hot paths. |
| [softgpu](https://github.com/adarsh-sgh/softgpu) | commit `9763bf4978719a7a91f1685d61a8279c3a54d25e` | MIT | Software triangle clipping | Vendor the exact upstream `clip.hpp` and its required `math.hpp`; use the upstream `clip_triangle` implementation directly in AETHER's camera and directional-shadow passes, with adapter packing only at the boundary. |

## Planned (phase 1, not yet vendored)

| Project | Purpose | Licence | Note |
|---|---|---|---|
| [SDL3](https://github.com/libsdl-org/SDL) | Window, input, gamepad | Zlib | Current release line 3.4.x. Chosen over GLFW for gamepad/haptic support. |
| [bgfx](https://github.com/bkaradzic/bgfx) | Cross-platform rendering | BSD-2-Clause | Same author as meshoptimizer; explicit API, D3D11/Metal/Vulkan/GL backends. |
| [Dear ImGui](https://github.com/ocornut/imgui) | Developer overlay | MIT | Debug UI only, never shipped in the player-facing HUD. |
| [Tracy](https://github.com/wolfpld/tracy) | Profiler | BSD-3-Clause | Frame and zone profiling; integrates without global state. |

## Rejected, and why

| Project | Licence | Reason |
|---|---|---|
| Bullet Physics | Zlib | Maintenance has slowed; Jolt has better determinism and a maintained vehicle model. |
| Ogre3D | MIT | Heavy scene-graph model that fights a custom ECS; more to strip out than to use. |
| Three.js | MIT | Browser/JS. The brief explicitly requires native C++ geometry; not applicable. |
| Unity / Unreal / Godot | proprietary / various | Explicitly out of scope. |
| Entt's `meta` reflection for saves | MIT | Adds binary coupling; versioned JSON is easier to migrate. |
| GPL/AGPL/SSPL libraries | — | Not used. Nothing in the current tree is copyleft-strong; every licence is permissive (MIT, BSD, Zlib, BSL-1.0, Apache-2.0). |

## Attribution requirements

* **FastNoiseLite** — retain `ThirdParty/fast-noise-lite/LICENSE` and the upstream copyright/permission notice in the vendored header.
* **GLM** — if the Happy Bunny licence variant applies, credit "OpenGL Mathematics
  (GLM) by G-Truc Creation" in the credits screen. Both licence texts are vendored.
* **Catch2** — BSL-1.0 requires the copyright notice in binary distributions; the
  test binaries are not distributed, but the licence file stays in-tree.
* **simdjson** — Apache-2.0 requires preserving `LICENSE` and `NOTICE`; the
  vendored directory keeps the licence file.
* **simdutf** — dual MIT/Apache-2.0; both texts retained, MIT taken as the
  effective licence.
* **softgpu** — retain the MIT notice in `ThirdParty/softgpu/LICENSE`; the
  unmodified upstream `clip.hpp` and its required `math.hpp` are vendored at
  commit `9763bf4978719a7a91f1685d61a8279c3a54d25e`.

## Upgrade policy

1. Update the scratch clone to the new tag.
2. Replace `ThirdParty/<name>`, re-apply pruning (see `ThirdParty/README.md`), keep
   the LICENSE file.
3. Update this table and `ThirdParty/README.md`.
4. Rebuild and run `ctest` — a dependency bump that breaks a test does not merge.

## Research notes that shaped the design

* **Jolt job system.** `JobSystemSingleThreaded` cannot run barriers, and
  `PhysicsSystem::Update` always uses one; it aborts on the first step. AETHER uses
  `JobSystemThreadPool(maxJobs, maxBarriers, numThreads)` with explicit queue and
  barrier counts sized for one physics world.
* **Jolt macro consistency.** The library and its consumers must agree on
  `JPH_PROFILE_ENABLED`, `JPH_DEBUG_RENDERER` and `JPH_ENABLE_ASSERTS` or Jolt
  aborts with "Version mismatch". AETHER forces them off for both.
* **fastgltf's dependency downloader** pulls simdjson and simdutf with
  `file(DOWNLOAD)` at configure time. Disabled (`FASTGLTF_DOWNLOAD_SIMDJSON=OFF`,
  `FASTGLTF_DOWNLOAD_SIMDUTF=OFF`) and replaced with aliased targets pointing at
  the vendored headers, so builds stay offline.
* **Release asset downloads** from `github.com/.../releases/download/...` return a
  redirect that some environments cannot follow; `git clone --depth 1 --branch
  <tag>` was used instead for vendoring.

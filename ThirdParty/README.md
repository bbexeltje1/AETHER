# Third-party dependencies (vendored)

Every dependency is **vendored in-tree at a pinned version**. Nothing is
downloaded during CMake configure, so builds work offline and are reproducible.

| Directory | Project | Version | Licence | Purpose |
|---|---|---|---|---|
| `jolt/` | [Jolt Physics](https://github.com/jrouwe/JoltPhysics) | v5.7.0 | MIT | Rigid body physics, collision, vehicle constraints |
| `entt/` | [EnTT](https://github.com/skypjack/entt) | v4.0.0 | MIT | Entity component system |
| `fast-noise-lite/` | [FastNoiseLite](https://github.com/Auburn/FastNoiseLite) | 1.1.1 (commit `785f37a`) | MIT | Seeded 3D noise and domain warp for planetary terrain/biomes |
| `glm/` | [GLM](https://github.com/g-truc/glm) | 1.0.3 | MIT / Happy Bunny | Vector and matrix math |
| `catch2/` | [Catch2](https://github.com/catchorg/Catch2) | v3.16.1 | BSL-1.0 | Unit testing framework |
| `meshoptimizer/` | [meshoptimizer](https://github.com/zeux/meshoptimizer) | v1.3 | MIT | Vertex cache optimisation, mesh simplification, LOD |
| `fastgltf/` | [fastgltf](https://github.com/spnda/fastgltf) | v1.0.2 | MIT | Native glTF 2.0 / GLB loading |
| `simdjson/` | [simdjson](https://github.com/simdjson/simdjson) | v5.3.0 | Apache-2.0 | JSON parsing backend for fastgltf (amalgamated) |
| `simdutf/` | [simdutf](https://github.com/simdutf/simdutf) | v9.3.3 | MIT / Apache-2.0 | UTF-8/base64 support for fastgltf (amalgamated) |
| `json/` | [nlohmann/json](https://github.com/nlohmann/json) | v3.12.0 | MIT | Configuration, save files, asset metadata |
| `softgpu/` | [softgpu](https://github.com/adarsh-sgh/softgpu) | commit `9763bf4` | MIT | Exact upstream homogeneous triangle clipper and its minimal math types |

## What was removed

Upstream documentation, self-test suites, sample projects and sample assets were
removed to keep the repository small. **Only those extra directories were deleted;
all library source and every upstream LICENSE file is preserved.**

For Jolt: `Assets/`, `Docs/`, `Samples/`, `UnitTests/`, `TestFramework/` were
removed; `Jolt/` (the library) and `Build/` (its CMake) are intact.
For Catch2: `docs/`, `tests/`, `extras/`, `tools/` were removed; `CMake/` (required
by its own build scripts) is kept.

## Updating a dependency

1. Fetch the new tag into a scratch clone.
2. Remove `ThirdParty/<name>` and copy the new tree in, then re-apply the pruning
   above and keep the LICENSE file.
3. Update the version in this table and in `Docs/OPEN_SOURCE_RESEARCH.md`.
4. Rebuild and run `ctest`. Physics and asset guarantees are covered by tests;
   a dependency bump that breaks them must not be merged.

## Licence policy

Only MIT, BSD, Apache-2.0 and BSL-1.0 dependencies are accepted. GPL, AGPL and
SSPL are rejected unless explicitly approved (none are used). Attribution is
tracked in `Docs/OPEN_SOURCE_RESEARCH.md` and each directory keeps its upstream
LICENSE file.

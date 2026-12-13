# Planetary rendering research notes

These notes capture architectural ideas we can independently implement in AETHER. They are not a license to copy game assets or proprietary decompiler output. Review the exact upstream license before adopting any source code; otherwise reimplement the behavior from the public architectural descriptions and tests.

## References reviewed

- [OpenRCT2](https://github.com/OpenRCT2/OpenRCT2) is a C++ reimplementation of RollerCoaster Tycoon 2 built by reconstructing original behavior one routine at a time. Its repository reports GPL-3.0. Useful general lessons: isolate behavior behind small replaceable routines, keep compatibility tests, and only modernize a subsystem after its behavior is understood. Its isometric renderer is not a planetary terrain reference.
- [CaffeineMC/Sodium](https://github.com/CaffeineMC/sodium) is a high-performance Minecraft renderer replacement (5.9k stars at review). Its render backend API separates preparing visible chunk lists, rendering, rotating per-frame resources, and deleting GPU resources. The chunk pipeline described in its project documentation separates immutable section snapshots, asynchronous mesh construction, main-thread result processing, and GPU upload. Its region/arena batching and multi-draw organization are relevant to AETHER's many terrain patches.
- [Minecraft decompiler tool guidance](https://github.com/clabe45/shulkr) explicitly warns that generated game source cannot be published. We should not check decompiled Minecraft source into AETHER or copy it into a differently licensed codebase. The relevant transferable idea is only the observable architecture/pipeline behavior, reimplemented cleanly.
- Planetary terrain references researched earlier: [Orbis-Stage](https://github.com/DanyilYedelkin/Orbis-Stage) describes cube-sphere screen-space-error selection, keeping a parent rendered until children are available, conservative bounds, camera-relative coordinates, and skirts. Its current star count was below the requested threshold, so it is a technique reference only, not a qualifying 100+ star source.

## Patterns to adapt

1. Keep world generation independent of Vulkan. Workers receive value-owned snapshots (planet settings, chunk key, generation epoch), produce CPU patch data, and never read mutable live-world objects.
2. Tag each result with its epoch/revision. On the render thread, discard stale results before GPU upload; obsolete camera requests should not accumulate in the queue.
3. Budget uploads per frame. Allocate patch data from reusable GPU buffer arenas, batch visible draws by material/pipeline, and retire replaced ranges only after their GPU fence/timeline point completes.
4. Preserve coverage while refining: draw a resident parent until all required children are resident; then atomically replace the parent in the visible set. Keep adjacent LOD transitions within one level and use stitching/skirt or geomorphing where needed.
5. Keep patch-local positions and compute patch-origin minus camera-position in double precision before converting the small relative offset to float. Cull before producing draw commands; use indirect/multi-draw where supported, with a compatible fallback.
6. Keep the LOD selector deterministic and unit-testable. `PlanetLodSelector` now has screen-space-error selection, a hard patch budget, optional conservative frustum/horizon culling, and deterministic hysteresis. It is still a CPU selector, not a GPU-driven one, and has no seam balancer.
7. Resolve celestial transforms analytically in double and upload body-local patches. A patch's world origin is `body_position + body_rotation * patch_origin_body`; subtract the camera in double, narrow once, and pass the body quaternion as a push constant. This is the pattern AETHER now uses, adapted from the camera-relative/LWC terrain discussions in the referenced projects.

## AETHER status and next implementation gates

- Existing CPU world stack: deterministic terrain sampling, quadtree keys, bounded prioritized queue, patch builder, and worker-based streamer.
- Added selector and bounded `PlanetPatchCache`: it replaces stale request sets, schedules ancestor coverage, atomically retains a parent until all required children are resident, exposes bounded upload batches, and evicts least-recently-used unneeded patches while pinning the active body's six roots.
- The optional SDL3/Vulkan app now compiles GLSL to SPIR-V, creates an opaque terrain graphics pipeline, uploads camera-relative vertex/index patches through VMA, and draws the current visible patch IDs. A 512-patch GPU cache bound is in place; CPU-streamed patch uploads are limited to four per frame.
- `AetherPlanetaryGame` now builds a star/planet/moon `CelestialSystem`, solves body transforms every frame, streams separate planet and moon patch caches, applies the body quaternion in `PlanetTerrain.vert`, and draws a direction-locked star/sun sky. The full target compiles and links against pinned SDL3/volk/imgui/VMA and compiles all four GLSL shaders to SPIR-V.
- Terrain heights and quadtree selection still run on CPU; the GPU currently performs patch rasterization and fragment shading, not compute terrain generation or GPU-driven LOD selection. LOD seams are avoided by atomic sibling refinement and skirts, but use no geomorph yet. The render pass has no depth attachment, so terrain is painter-sorted far-to-near.
- Runtime presentation still needs verification with a real Vulkan SDK/loader and graphics driver; the compile/link gate can run in CI with stub Vulkan headers, but it is not a visual gate.

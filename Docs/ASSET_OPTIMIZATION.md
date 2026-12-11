# Asset optimisation

## Budgets

| Class | Triangles | Vertices | Notes |
|---|---|---|---|
| Decor (small debris, panels, cans) | 20–200 | ≤ 4× tris | flat shaded, shared faces |
| Props (crates, batteries, consoles) | 100–800 | ≤ 2× tris | one or two materials |
| Complex equipment (generators, solar arrays) | 500–3 000 | ≤ 2× tris | submeshes for detail |
| Rover | 2 000–10 000 | ≤ 2× tris | wheels and chassis separate |
| Modular architecture (walls, floors, doors) | 100–1 500 | ≤ 2× tris | tiles on a 1 m grid |

The same asset instanced 40 times costs vertices once. That is the reason
instancing is a first-class rule rather than an optimisation pass.

## Rules enforced in code today

1. **Shared faces.** A box is 24 vertices, not 36. Planar quads share their four
   corners with a single flat normal.
2. **One vertex format.** 36 bytes: position (12), normal (12), packed RGBA (4),
   UV (8). Colour in 4 bytes instead of 16 saves a third of a vertex.
3. **Submeshes replace draw-call explosion.** Geometry is grouped into contiguous
   material runs, so a multi-material asset is still one buffer.
4. **Degenerates are dropped**, then submesh ranges are remapped so they remain
   exactly covering.
5. **Collision is cheaper than render geometry by construction.** A 3 000-triangle
   generator is a handful of boxes and a convex hull for physics.
6. **Deterministic generation** means static geometry can be cached and verified by
   hash instead of rebuilt.

## Planned (phase 2, with meshoptimizer)

| Technique | When | Expected effect |
|---|---|---|
| Vertex-cache reordering (`meshopt_optimizeVertexCache`) | import | fewer cache misses on the same triangles |
| Overdraw reduction (`meshopt_optimizeOverdraw`) | import | large win for alpha-heavy dust |
| Vertex fetch optimisation (`meshopt_optimizeVertexFetch`) | import | fewer cache lines per triangle |
| Simplification LOD chain (60/30/12 % triangles) | import | distance-based draw cost |
| Instancing by material and mesh | renderer | 40 crates → 1 draw |
| Frustum + distance culling on chunks | renderer | terrain outside view costs nothing |

None of these are claimed as done. The procedural generators are already inside
their budgets, so LOD is a rendering optimisation, not an asset emergency.

## Why not just use more triangles

Because simulation depth is the priority. A generator that costs 3 000 triangles
and seven draw calls competes with physics and terrain deformation for the frame
budget, and the outpost has dozens of them visible at once. The budget table is a
design constraint: it forces detail to come from geometry *structure* (silhouette,
bevels, silhouetted pipes) rather than brute-force tessellation.

## Measuring

* `MeshData::triangle_count()` and `bounds` are available at build time.
* `Tests/Assets` asserts budget compliance per class, so an oversized asset fails
  CI instead of appearing in a profile later.
* `Terrain::last_rebuild_triangles()` reports rebuild cost, so a deformation
  regression is visible without a profiler.
* Frame timings and Tracy zones arrive with the renderer (phase 1); this document
  will then carry measured draw-call and GPU numbers rather than projections.

# Asset pipeline

Two sources of geometry, one validation gate.

```
            ┌──────────────────────────┐
            │  Blender (.blend/.glb)   │  authored, low-poly
            └───────────┬──────────────┘
                        │  export glTF 2.0 / GLB
                        ▼
┌───────────────────────────────────────────┐
│  AetherAssetTool  (phase 2, not built)     │
│  validate · optimise · LOD · collision     │
│  proxies · stats · package · licence check │
└───────────────┬───────────────────────────┘
                │
┌───────────────▼───────────────────────────┐
│  Native C++ procedural geometry            │
│  Engine/Assets/ProceduralGeometry/*        │
│  MeshBuilder + seeded, deterministic       │
└───────────────┬───────────────────────────┘
                ▼
        MeshData + CollisionShapeDescription
                │
                ▼
        Engine/Assets consumers (renderer, physics)
```

## What exists today

* **`MeshBuilder`** — the only way vertices are created. Guarantees 36-byte
  vertices, CCW faces, whole triangles, exact submesh coverage, dropped
  degenerates, bounds and centre of mass on `build()`.
* **Procedural generators** in `Engine/Assets/Source/ProceduralGeometry/`:
  architecture (walls, floors, doors, catwalks, beams, pads), machinery
  (generators, batteries, cables, consoles, doors, elevators, lights, solar
  arrays), environment (rocks, dust drifts, vents, antennae), plus gameplay props.
  Each is seeded and deterministic.
* **Collision descriptions** produced alongside render geometry — always separate
  objects (see `CollisionShapeDescription`).
* **Validation** via `validate_and_finalize()` and the asset test suite.

## What does not exist yet

`AetherAssetTool`, glTF import, meshoptimizer LOD generation and the packed binary
asset format are **not implemented**. `ROADMAP.md` phase 2 lists them. Until then
the game uses procedural geometry only, which is why it can build offline with no
external art.

## Blender authoring rules (for when import lands)

The rules are fixed now so assets made later fit:

1. Metres, Z-up in Blender (export converts to Y-up glTF).
2. One object per logical asset, origin at the base centre where possible.
3. Flat shading; no smooth groups on hard-surface modules.
4. Vertices on a 1 cm grid minimum; no sub-centimetre detail (it will not survive
   the budget).
5. Bake colour into vertex colours when the palette is flat; textures are for
   surfaces that need detail.
6. **Collision is authored separately** and named `UCX_<object>`; never rely on
   render geometry for collision.
7. Keep modular pieces on a shared pivot so they tile on a 1 m grid.
8. Name materials `<family>_<surface>` (e.g. `metal_painted`, `concrete_dusty`).

## Determinism

Every generator takes a seed and produces identical output for identical input
across platforms. Tests assert this by generating twice and comparing totals, and
by generating with a different seed and asserting divergence. Cached static
geometry can therefore be rebuilt at boot and compared against a stored hash.

## Validation gate

Before any asset reaches the game it must pass:

* no NaN/Inf in positions, normals or UVs
* indices in range, triangle count whole
* submeshes cover the index buffer exactly
* non-degenerate triangles only
* within the class triangle budget
* a collision proxy exists and is not derived from render triangles
* a licence/provenance entry exists in `ASSETS.md`

The first four are implemented and tested today; the last three are enforced by
the asset tool when it lands.

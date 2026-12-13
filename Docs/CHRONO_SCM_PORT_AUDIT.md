# Chrono SCM source trace and Jolt port audit

**Status:** R1 source audit — design complete, implementation not started  
**AETHER base:** `f5fba44472ff04d781c2d750009ffc3cf6d52e3c` (M2)  
**Chrono source pin:** `projectchrono/chrono` commit `533f967ce21fb6add1f319c5125793c3596b3eb4`  
**Purpose:** map the actual upstream SCM pipeline to AETHER interfaces before writing a port.

This is a source-level audit, not a claim that the SCM code has been integrated. Chrono's implementation is tightly coupled to Chrono collision, contactable, load-container, and multibody types. AETHER must preserve the algorithm and state transitions while replacing those boundaries with Jolt/AETHER-owned interfaces.

## 1. Actual upstream update pipeline

Primary source: [SCMTerrain.cpp at pinned revision](https://github.com/projectchrono/chrono/blob/533f967ce21fb6add1f319c5125793c3596b3eb4/src/chrono_vehicle/terrain/SCMTerrain.cpp) and [SCMTerrain.h at pinned revision](https://github.com/projectchrono/chrono/blob/533f967ce21fb6add1f319c5125793c3596b3eb4/src/chrono_vehicle/terrain/SCMTerrain.h).

The actual per-step order is:

1. Reset transient node quantities from the preceding step, retaining plastic sinkage and shear history.
2. Update moving active domains and their projected grid-index ranges.
3. Ray-cast candidate grid nodes against machine collision geometry.
4. Insert newly contacted nodes into sparse persistent node storage.
5. Group adjacent hit nodes into contact patches using a four-neighbour flood fill.
6. Compute each patch's convex-hull area and perimeter; use perimeter/(2*area) as the Bekker contact-width correction.
7. For each hit node, evaluate normal response, plastic correction, damping, shear history and soil reaction.
8. Aggregate forces and torques per rigid body.
9. If bulldozing is enabled, transfer displaced material to the contact-patch boundary, expand an erosion domain, and perform local redistribution/slope smoothing.
10. Update only modified visualization nodes and report the changed vertex set.

This ordering matters. The M2 AETHER implementation does not have this pipeline: it estimates pressure from wheel load and contact patch, updates a per-wheel/per-cell state, then writes a heightfield rut. It does not create SCM ray hits, cluster contact patches, calculate per-node normal/shear reactions, or run the SCM bulldozing domain.

## 2. Source-to-AETHER mapping

| Chrono source responsibility | Chrono implementation | AETHER destination |
|---|---|---|
| Soil node state | `SCMLoader::NodeRecord` | New `SoilNodeState` / tiled sparse node store under Game/World/Terrain |
| Sparse deformed node storage | `SCMLoader::NodeMap` | AETHER tiled sparse grid; no one-entry-per-node flat hash map in the hot path |
| Active domains | `ActiveDomainInfo`, `UpdateActiveDomain`, `UpdateDefaultActiveDomain` | AETHER active-domain records built from Jolt body transforms and local OOBBs |
| Node ray casts | `ComputeInternalForces` ray-cast section | `PhysicsWorld::raycast_all` or a batched Jolt query adapter; exclude the soil terrain body and the querying tool/body |
| Hit collection | Per-thread hit maps followed by merge | Reusable thread-local hit buffers, deterministic merge by grid index |
| Contact patch grouping | Four-neighbour flood fill over hit nodes | Port as a pure grid algorithm with tests; no Chrono dependency |
| Patch area/perimeter | Convex hull and area/perimeter ratio | Reuse an existing AETHER convex-hull utility if present; otherwise isolate the minimal 2D hull utility and test it |
| Normal force | Elastic trial, Bekker plastic yield, damping | Pure soil solver returns force vectors; adapter applies to Jolt |
| Shear force | Mohr-Coulomb cap + Janosi-Hanamoto history | Pure soil solver returns tangential force and updates shear state |
| Rigid-body force aggregation | Force/torque map per contactable | Aggregate per `BodyId`; call `PhysicsWorld::apply_force` and `apply_torque` once per body per soil step |
| Bulldozing | Boundary material raise + local erosion/redistribution passes | Initially SCM-style rut side flow; later must be compared against observed Dirt Town berm transport |
| Visualization dirty state | `m_modified_nodes`, modified vertex list | AETHER dirty sample bounds/chunks and incremental render upload |
| Statistics | Per-stage timers and counts | Soil stats in AETHER's performance overlay/benchmark output |

## 3. Mathematical state that must survive a port

Chrono's per-node state includes:

- Initial and current surface level.
- Last collision hit level.
- Initial terrain normal.
- Total, plastic, and elastic sinkage.
- Current normal pressure and yield pressure.
- Accumulated Janosi shear displacement.
- Shear stress.
- Per-step plastic flow.
- Bulldozing erosion membership and residual material.

Do not reduce this to only `sinkage` or `compaction`. Plastic sinkage and shear history are stateful; discarding them each tick changes the model.

Chrono's current source stores node values in single precision by default while calculations use double precision. It has a build option for double-precision storage. This is a useful memory policy for AETHER: use double for calculations where numerical stability requires it, but validate float storage for persistent terrain-scale state.

## 4. Exact contact-force flow

For a contacted node, Chrono:

1. Converts the hit point into the SCM reference frame.
2. Computes penetration relative to the initial node level and initial normal.
3. Calculates an elastic trial pressure:
   `sigma_trial = elastic_K * (penetration - plastic_sinkage)`.
4. Rejects tensile contact (unilateral contact).
5. Gets contact-point velocity from the contacting body.
6. Splits velocity into normal and tangential components.
7. Accumulates tangential displacement for Janosi-Hanamoto shear.
8. If trial pressure exceeds the stored yield pressure, applies the Bekker pressure/sinkage law and updates plastic sinkage.
9. Adds compressive velocity-proportional damping.
10. Calculates Mohr-Coulomb shear strength, then the Janosi-Hanamoto shear mobilisation.
11. Computes normal and tangential forces using the SCM node area.
12. Aggregates force and torque for the rigid body.

The exact upstream implementation is in the contact-force section around lines 1690–1870 of the pinned `SCMTerrain.cpp`.

**Port requirement:** preserve the ordering and state transitions. Do not copy only the Bekker equation and call that an SCM port.

## 5. Jolt integration boundary

AETHER already exposes the key low-level operations:

- `PhysicsWorld::raycast` and `raycast_all`.
- `PhysicsWorld::query_sphere` and `overlap_sphere`.
- `PhysicsWorld::get_transform`, `get_linear_velocity`, and `get_state`.
- `PhysicsWorld::apply_force`, `apply_torque`, and `apply_impulse_at`.
- `TrackedVehicle::wheel_states()`, including contact point, normal, longitudinal direction, normal load, radius, width, angular velocity and longitudinal slip.
- `TerrainPhysicsSync::synchronize_after_edits()`, which updates only dirty heightfield sample patches.

This means the first Jolt adapter does not need to expose Chrono's private body/contactable classes.

### 5.1 Force ownership and no-double-counting rule

This is the most important integration decision.

The current Jolt wheel constraint already resolves contact against the static terrain heightfield. If SCM also applies a full normal force to the chassis while Jolt's wheel suspension/contact solver supplies another normal reaction, the machine will receive duplicated support.

Before implementing R3, choose and document one of these contracts:

**Contract A — Jolt owns support; SCM modifies traction and terrain state.**
- Jolt continues to resolve wheel suspension/normal support.
- SCM computes sinkage, shear displacement, plastic deformation, and a calibrated friction/traction limit.
- Apply no duplicate normal force from SCM.
- This is the least invasive path and aligns with the M2 grip callback, but it is not identical to Chrono's full SCM force coupling.

**Contract B — SCM owns wheel-soil force.**
- Disable or bypass the Jolt wheel/terrain support path for the affected wheel contact.
- SCM returns the complete normal and tangential force.
- Apply the resultant to the Jolt chassis at the correct contact point (or as force + torque).
- This is closer to Chrono's force formulation but requires a reliable Jolt wheel constraint/contact configuration and stronger validation.

Do not mix these contracts per wheel or per step. The first R3 prototype should test Contract A first, then compare against Contract B only if traction/sinkage fidelity requires it.

For bucket and blade tools, use their actual collision geometry and local surface velocity. Apply the soil reaction to the tool's Jolt body at the contact point using a force/torque pair or `apply_impulse_at` only when the simulation is intentionally impulse-based. Do not apply a force once per render frame; it must be integrated on the fixed simulation cadence.

### 5.2 Query limitations and batching

AETHER's public Jolt wrapper currently exposes individual raycast and sphere queries, not a batched SCM contact query. Chrono's SCM needs one ray per active grid node, so a naïve C++ loop calling the public raycast API for every node can become expensive.

R3 must benchmark:
- Individual `raycast_all` calls with active-domain culling.
- A dedicated batched Jolt query path if the Jolt API supports it without repeated broadphase setup.
- A body-specific contact query for wheel and tool geometry where it can replace general scene raycasts.

Do not add a generic query API until the first profile shows which path is needed. All queries must ignore the SCM terrain body itself and filter out unrelated bodies.

## 6. Active-domain design

Chrono's active domain is a body-relative oriented bounding box. Each step, it transforms the eight OOBB corners into the SCM frame, projects them onto the terrain plane, and enumerates only the covered grid nodes. A quick ray/OOBB test rejects nodes outside the actual oriented domain.

AETHER should use explicit domains for:
- Each track assembly (two separate narrow domains).
- Each wheel/contact patch when using wheeled vehicles.
- Bucket cutting edge and bucket volume.
- Dozer blade and its berm interaction zone.
- Any moving attachment that can disturb the soil.

Use separate domains rather than one large chassis-wide box where possible. Retire or shrink domains for parked machines; inactive machines should not keep forcing soil updates over large regions.

## 7. Performance findings from Chrono's own benchmark suite

Source: [Chrono SCM benchmark report](https://github.com/projectchrono/chrono/blob/533f967ce21fb6add1f319c5125793c3596b3eb4/src/tests/benchmark_tests/vehicle/SCM_benchmarks.md).

These figures are Chrono's published measurements, not AETHER measurements. They were recorded on an RTX 4080 with GCC and four OpenMP threads in the relevant comparison. RTF is wall time divided by simulated time; values below 1 are slower than real time.

| Scenario | Grid spacing | CPU RTF | GPU RTF |
|---|---:|---:|---:|
| One wheel, 20 mm grid | 0.02 m | 10.93 | 0.80 |
| One wheel, 10 mm grid | 0.01 m | 43.57 | 2.90 |
| Four-wheel HMMWV, 50 x 50 m patch | 0.05 m | 0.36 | 0.24 |
| HMMWV, large 300 x 300 m patch with many stored nodes | 0.02 m | ~1.2 | ~0.43–0.53 |

These numbers are a warning: high-resolution SCM is expensive even on a much stronger GPU than the GTX 1660 SUPER. AETHER must not start with a 10–20 mm world-wide grid.

Chrono's own report also documents two high-value optimizations:

### 7.1 Tiled sparse node storage

Chrono defaults to a sparse 16 x 16 tile store for deformed SCM nodes. This replaces a flat hash entry per node. The tile is allocated once, with a presence bitset for individual nodes. Sequential active-domain traversal then reads contiguous records after one tile lookup.

The Chrono source comments report that the flat-map access pattern degraded from roughly 36.5 ns to 80–94 ns per probe as the node map grew from 50k to 900k entries, while tiled access remained around 3.2–6.7 ns per probe. These are upstream benchmark measurements for that code and hardware, not a guarantee for AETHER.

### 7.2 Single-precision storage

Chrono defaults to float storage for node state and base heights, while calculations are performed in double precision. Its benchmark report shows materially lower memory use for large terrains. AETHER should evaluate the same policy with deterministic tolerance tests.

### 7.3 Active domains and cache locality

The sparse map only grows as ground is touched. Even if no soil is currently being disturbed there, old nodes can continue to cost cache misses when broad active domains query them. Therefore:
- Keep domains tight.
- Do not let parked machines retain active regions.
- Prefer tiled sparse storage.
- Measure node count and cache/memory behaviour over long travel distances, not only in a short fresh test.

## 8. Proposed AETHER performance profile

For the GTX 1660 SUPER 6 GB / 32 GB RAM target, and without a confirmed CPU model:

- CPU-only SCM must be correct and available.
- Begin with a coarse contact grid, provisionally 0.10–0.20 m spacing for the first vehicle tests; refine only after a measured cost/accuracy sweep.
- Keep high-resolution tool deformation local to the bucket/blade interaction zone.
- Update the soil state at a fixed lower cadence than Jolt only if the force/traction response remains stable; test 30 Hz soil updates against 60 Hz and 120 Hz.
- Run bulldozing redistribution less frequently than the contact response, with bounded local iterations.
- Keep Jolt at its configured fixed timestep.
- Use tile-local contiguous storage and reusable scratch buffers.
- Use one deterministic merge phase for parallel ray hits; avoid locks in the per-node hot loop.
- Reserve worker capacity for Jolt and the game. Do not start a full hardware-concurrency worker pool on top of Jolt without a combined thread budget.
- Expose runtime counters: active nodes, persistent nodes, rays cast/hit, contact patches, bulldozing nodes, dirty terrain samples, allocated bytes, soil-step average/p95/max, and Jolt-step average/p95/max.

The 0.10–0.20 m grid is a provisional profiling starting point, not a validated physical resolution. The final resolution must be selected by the benchmark scenes and acceptable force/sinkage error.

## 9. Specific changes required before R2

1. **Separate soil solver from vehicle code.** The current `CrawlerExcavator::update_track_deformation` owns soil state, per-wheel sampling, friction scale, and rut editing. Move the reusable SCM state/update logic into a dedicated terrain subsystem.
2. **Remove unordered_map-per-contact hot state.** Adopt tile-based sparse storage with 16 x 16 node tiles (or prove a better AETHER-specific layout through profiling).
3. **Keep Jolt adapter thin.** It gathers contact samples and applies returned forces; it must not contain soil equations.
4. **Preserve persistent shear and plastic state.** No resetting node history when a vehicle leaves.
5. **Replace weak M2 tests.** Add reference cases that compare pressure, sinkage, shear, and plastic flow against Chrono's pinned CPU reference within documented tolerances.
6. **Test long-run cache growth.** Run the same route with increasing previously touched area and verify per-step cost does not scale linearly with all historical nodes.
7. **Do not implement the loose-material solver in R2.** That is a separate R4 decision after SCM correctness and performance are established.

## 10. Decision

**Proceed with an AETHER-owned, CPU-first port of the Chrono SCM core, using Chrono's tiled sparse node storage and active-domain approach.** Use Jolt as the only rigid-body engine. Keep the current M2 path as a temporary compatibility layer until numerical parity tests establish which pieces can be removed.

Do not integrate Chrono's entire vehicle module, FSI module, or GPU runtime as a prerequisite. Do not claim that SCM alone supplies Dirt Town's full 3D loose-material behaviour. The local volumetric material solver remains a separate milestone.

## Pinned upstream files

- [SCMTerrain.h](https://github.com/projectchrono/chrono/blob/533f967ce21fb6add1f319c5125793c3596b3eb4/src/chrono_vehicle/terrain/SCMTerrain.h)
- [SCMTerrain.cpp](https://github.com/projectchrono/chrono/blob/533f967ce21fb6add1f319c5125793c3596b3eb4/src/chrono_vehicle/terrain/SCMTerrain.cpp)
- [SCMTerrainGpu.cpp](https://github.com/projectchrono/chrono/blob/533f967ce21fb6add1f319c5125793c3596b3eb4/src/chrono_vehicle/terrain/SCMTerrainGpu.cpp)
- [SCMTerrainRaycastGpu.cpp](https://github.com/projectchrono/chrono/blob/533f967ce21fb6add1f319c5125793c3596b3eb4/src/chrono_vehicle/terrain/SCMTerrainRaycastGpu.cpp)
- [SCM benchmark report](https://github.com/projectchrono/chrono/blob/533f967ce21fb6add1f319c5125793c3596b3eb4/src/tests/benchmark_tests/vehicle/SCM_benchmarks.md)
- [SCM backend/storage tests](https://github.com/projectchrono/chrono/blob/533f967ce21fb6add1f319c5125793c3596b3eb4/src/tests/unit_tests/vehicle/utest_VEH_scm_backend.cpp)

# Dirt Town soil simulation: reverse-engineering research and AETHER plan

**Status:** R0 research baseline  
**Date:** 2026-12-13  
**AETHER baseline:** `arena/planetary-terrain-biomes` at `f5fba44472ff04d781c2d750009ffc3cf6d52e3c`  
**Scope:** observable Dirt Town mechanics, source-code candidates, AETHER integration constraints, and performance policy.

This document is a black-box reconstruction plan. Dirt Town's proprietary implementation is not available, and no claim is made about its internal solver. We infer required behaviour from official developer material, public gameplay, patch notes, and player reports, then choose independently documented physical methods and compatible open-source code for AETHER.

## 1. Evidence quality and what is actually known

### 1.1 Official developer evidence

The official [Dirt Town YouTube channel](https://www.youtube.com/@dirttowngame) describes the game as a continuous dirt simulation: material moves, slumps, packs, and remains where placed. Its public videos include:

- Excavator testing and excavator water-digging streams.
- Bulldozer sand tests and road-cutting clips.
- Wheel-loader loading and gravel handling.
- Diverting a river with an excavator.
- Tiltrotator and other tool/attachment demonstrations.
- The demo trailer and November 2026 developer update are listed on the [official channel](https://www.youtube.com/@dirttowngame/videos); do not infer unobserved internals from video titles alone.

The [Steam store page](https://store.steampowered.com/app/5275590/Dirt_Town/) describes the whole site as one simulation and says actions persist in the save. It identifies excavation, road construction, hauling, mining, and multiple heavy machines as core gameplay.

The Steam developer Q&A says the Early Access build's physics and engine are in a good state, with a medium-sized map and wheel loader, hauler, dozer, and excavator. This is a feature statement, not a technical disclosure of the solver.

Official patch notes and announcements also provide useful engineering evidence:
- Creek pipes placed end-to-end connect and carry water.
- The chain system was completely rewritten after early release feedback.
- Road guidance received a hitch fix on large sites.
- A Windows physics update intentionally left one more processor core free after reports of slow simulation ticks.
- Saves received safer write behaviour and better recovery from invalid material slots.

These show that persistent world state, water transport, complex mechanical constraints, and simulation scheduling are real engineering concerns in the reference game.

### 1.2 Public player reports (observations, not specifications)

Steam discussion threads include:
- Reports of low frame rate while pushing large quantities of dirt with a bulldozer.
- A Steam Deck user reporting poor performance; a developer replied that the physics workload needs a strong CPU, GPU, and memory bandwidth and is beyond that device's target performance.
- Reports of frame-rate and VRAM pressure after updates.

These reports are anecdotal and hardware-dependent. They do, however, reinforce that large active soil regions and memory traffic are likely major performance risks. They do not prove which algorithm Dirt Town uses.

### 1.3 Evidence we must not overstate

We do **not** know whether Dirt Town uses DEM, MPM, SPH, a voxel solver, a custom continuum method, or a hybrid. The visual appearance of flowing or piling soil is not sufficient to identify the algorithm.

A third-party Steam guide contains detailed material and performance claims, including a half-rate physics option. Until those details are independently confirmed by the developer or repeatable observation, they are not treated as authoritative requirements.

## 2. Observable mechanics to reproduce

The following are behavioural requirements, not claims about Dirt Town's source implementation.

| ID | Observable behaviour | Required AETHER capability | Validation |
|---|---|---|---|
| DT-01 | A bucket removes material and retains a load | Geometric cutting, volume accounting, payload storage | Dig, lift, carry, dump; total mass conserved |
| DT-02 | Dumped material forms a pile and remains | Persistent free-surface material state | Dump a measured payload; verify retained volume |
| DT-03 | Loose piles slump instead of retaining arbitrary vertical faces | Gravity-driven granular flow / repose constraint | Pile settles toward calibrated repose angle |
| DT-04 | A dozer pushes a berm that moves with the blade and spills around its sides | Swept blade interaction, material transport and lateral flow | Push a berm; compare front/side accumulation and mass |
| DT-05 | A wheel loader gathers loose material by driving its bucket lip into it | Tool-material contact and bucket capacity | Scoop a pile without scripted proximity pickup |
| DT-06 | Repeated vehicle passes compact and deform the ground | Pressure-sinkage, plastic deformation, compaction history | Repeated pass changes sinkage/traction consistently |
| DT-07 | Soil and sand behave differently | Per-material constitutive and flow parameters | Same tool action on two calibrated materials |
| DT-08 | Wet ground, mud, and water affect machine and terrain behaviour | Moisture state, water transport and traction coupling | Wet/dry traction and drainage tests |
| DT-09 | Water can be diverted through excavated channels and connected pipes | Water surface/flow and terrain coupling | Create channel; measure water volume and flow |
| DT-10 | Work remains in the world and save | Deterministic persistent material state | Save/reload equality and volume conservation |
| DT-11 | Excavator attachments interact through actual geometry | Swept/contact geometry, not only tool-center brushes | Rotate bucket/tiltrotator and verify cut direction |
| DT-12 | Large moving quantities can become expensive | Active-region scheduling, spatial locality, LOD and budgets | Fixed benchmark scenes and p95 timings |

### 2.1 Inferred physical behaviours

- **Mass conservation:** excavation should transfer material from ground to a bucket, blade berm, loose pile, or another explicit destination. It must not silently delete or create material.
- **Stress and yielding:** a blade or bucket should encounter resistance that depends on material, tool geometry, depth, and motion.
- **Granular flow:** loose material should move under gravity and tool contact, then settle. This differs from simply smoothing a heightfield.
- **Compaction memory:** a compacted region should not instantly return to its original loose state after the machine leaves.
- **Water coupling:** water needs its own conserved quantity; moisture is a soil state, not just a colour or friction multiplier.
- **Persistence:** saving only a surface height is insufficient if the active simulation can contain transported piles, exposed faces, or material in machine payloads.

## 3. AETHER baseline audit

The current branch already has useful foundations:

- `Terrain` stores chunked height samples, material values, water, moisture, and a loose-volume pool.
- Terrain edits already expose `dig`, `deposit_payload`, `extract_loose_volume`, `vehicle_track`, and region-limited `relax_region`.
- Terrain render meshes are rebuilt only for dirty chunks.
- Collision meshes are separate from render meshes and can be rebuilt per chunk.
- Water uses a reusable scratch array and an explicit flow/infiltration update.
- `JoltDiggingTool` and `DozerBlade` already provide machine-side excavation paths and tests.
- `CrawlerExcavator` contains the M2 approximation: per-wheel Bekker sinkage estimates, shear/compaction state, grip scaling, and track-rut edits.
- The engine has a reusable `JobSystem`, but the architecture document correctly says no general terrain work has been threaded yet.
- Existing headless tests assert material conservation for several terrain operations.

### 3.1 Fundamental representation gap

The current terrain is a **heightfield**. It cannot represent arbitrary overhangs, a bucket-shaped cavity with a roof, a detached 3D clump, or material moving through a 3D volume while retaining its shape. A chunk's loose-volume scalar is not a spatial material body.

Therefore, merely improving heightfield smoothing cannot reproduce the full observed behaviour of loose material being scooped, carried, dumped, pushed, and slumped.

The heightfield remains useful for the large static/distant ground surface and for the SCM contact foundation. A local volumetric or particle-based representation is required for actively disturbed loose material. The exact representation must be selected by a benchmark and source audit, not guessed.

### 3.2 M2 status

Commit `f5fba44` is a useful prototype but not a full SCM integration. Its inverse Bekker sinkage estimate and per-wheel state are custom approximations; its rut output is a heightfield edit. It does not implement Chrono's sparse SCM node/contact pipeline or general 3D soil transport.

Do not layer more custom formulas on top of M2 without first comparing them against the upstream SCM formulation and defining a replacement boundary. Preserve tests and useful interfaces where they remain valid.

## 4. Upstream C++ candidates audited

### 4.1 Project Chrono SCM — primary ground-contact reference

Repository: [projectchrono/chrono](https://github.com/projectchrono/chrono)  
License: BSD-3-Clause.  
Relevant files:
- `src/chrono_vehicle/terrain/SCMTerrain.h`
- `src/chrono_vehicle/terrain/SCMTerrain.cpp`
- `src/chrono_vehicle/terrain/SCMTerrainRaycastGpu.cpp`
- `src/chrono_vehicle/terrain/SCMTerrainGpu.cpp`
- `src/demos/vehicle/terrain/demo_VEH_SCMTerrain_TrackedVehicle.cpp`
- [SCM GPU backend design](https://api.projectchrono.org/development/vehicle_terrain_scm_gpu.html)
- [Terrain model documentation](https://api.projectchrono.org/development/vehicle_terrain.html)

Audited implementation characteristics:
- The SCM terrain is an implicit regular 2D Cartesian grid; vertical node deflection represents sinkage.
- Only deformed nodes are stored in a sparse hash map. The map is persistent and grows as new ground is touched.
- Moving active domains limit the nodes that need to be evaluated around vehicles and tools.
- Contact starts with ray casts from grid nodes against machine collision geometry.
- Contact patches are clustered before force computation.
- Normal response uses Bekker pressure/sinkage with elastic and damping terms; shear response uses Mohr-Coulomb strength and Janosi-Hanamoto displacement history.
- Optional bulldozing redistributes material laterally around deformed tracks.
- Visualization exposes incremental changed-node information rather than rebuilding the entire terrain.
- CPU execution is supported. OpenMP is used for parallel work. Optional GPU paths accelerate ray casting and the dense node-independent force loop; patch clustering and bulldozing remain CPU work.
- Chrono's own docs warn that active domains matter because the sparse node map grows monotonically; old inactive regions still cost memory/cache traffic if they remain in active domains.

**Fit:** best proven basis for machine-ground support, sinkage, shear, compaction/deformation, tracked-vehicle interaction, and bulldozing-style rut side flow.

**Limit:** SCM is not a complete free-granular-material solver. Its vertical grid cannot represent arbitrary 3D loose piles or overhangs. It must not be presented as the whole Dirt Town solution.

**Integration decision:** do not link the full Chrono multibody/vehicle stack into AETHER as a second rigid-body engine. Isolate the SCM soil state/update mathematics and its sparse-grid/active-domain design behind an AETHER-owned adapter. Use Jolt body/tool transforms, contact geometry, velocities, and reaction-force application. Any copied BSD source must retain the required copyright, license, and disclaimer notices. Keep a source manifest identifying exactly which upstream files or algorithms are used.

### 4.2 Project Chrono CRM/SPH — advanced continuum candidate

Repository: [projectchrono/chrono](https://github.com/projectchrono/chrono)  
License: BSD-3-Clause.  
Relevant code: `CRMTerrain`, `ChFsiFluidSystemSPH`, `SphFluidDynamics.cu`, `SphCollisionSystem.cu`.

CRM represents soil as an SPH continuum and couples it to rigid/FEA bodies through Chrono's FSI system. Active domains and reduced neighbour-search frequency are central performance controls. It is a much more involved architecture than SCM.

Current Chrono installation documentation requires CUDA 12.8+ for FSI-SPH in the documented development line. Single precision is documented as substantially faster than double precision. This is not a small library to drop into Jolt.

**Fit:** future research for continuum flow and soil deformation if AETHER needs richer 3D behaviour.

**Limit:** it expects Chrono's FSI integration and body registration, so a Jolt adapter is non-trivial. Do not make it the first implementation or mandatory build dependency.

### 4.3 Chrono DEM / DEM-Engine — particle granular candidate

- [Chrono DEM module](https://api.projectchrono.org/development/module_dem_installation.html) is a GPU-focused spherical-particle DEM solver with friction models and mesh boundaries. It requires CUDA to build and an NVIDIA GPU at runtime.
- [DEM-Engine](https://github.com/projectchrono/DEM-Engine) is a separate BSD-3-Clause C++ DEM package with clumped/mesh particle options and GPU-oriented co-simulation. Its documentation describes workloads such as soil penetration and granular systems, but its performance examples use much stronger GPUs than the target GTX 1660 SUPER.

**Fit:** useful for controlled experiments and for learning contact/boundary coupling. A very small active pile could be benchmarked.

**Limit:** a literal particle-per-grain model is not a safe default for an always-on world simulation on a 6 GB GTX 1660 SUPER. Do not adopt millions of particles or assume that a GPU benchmark on a high-end card transfers to this PC.

### 4.4 Matter MPM — technically relevant, license-incompatible

Repository: [larsblatny/matter](https://github.com/larsblatny/matter)  
License: GPL-3.0.

Matter is a real C++ MPM implementation with granular elasto-viscoplastic rheologies, 2D/3D support, USL/MUSL, PIC/FLIP/APIC transfer methods, Drucker-Prager and Modified Cam-Clay models, and OpenMP parallelism. Its README says it can simulate millions of material points on desktops/laptops. It also documents that its dense-grid data layout performs poorly on sparse domains and that multi-material support is not built in.

**Decision:** do not copy, vendor, or link this GPL-3.0 implementation into AETHER under the current permissive-only dependency policy. It is a valuable research reference for MPM concepts and validation cases. A different license would require an explicit project policy decision before any code reuse.

### 4.5 Excavation Simulator — unsuitable as a production dependency

Repository: [notsaad/excavation-sim](https://github.com/notsaad/excavation-sim)

This small C++/OpenGL project demonstrates a deformable heightfield, local mesh updates, dirty-vertex uploads, benchmark telemetry, and a basic stabilization pass. The terrain source uses four-neighbour height changes and fixed small height transfers. The repository metadata does not declare a license.

**Decision:** do not port its source or use it as a physics foundation. Its dirty-region telemetry and benchmark reporting are useful ideas, but AETHER already has chunk dirty tracking and should build its own benchmark suite.

### 4.6 PhasicFlow — not suitable under current license policy

[PhasicFlow](https://github.com/PhasicFlow/phasicFlow) is a C++ CPU/GPU DEM/CFD-DEM framework. GitHub metadata declares GPL-3.0.

**Decision:** no code reuse or dependency while AETHER maintains its permissive-only dependency policy.

## 5. Proposed AETHER architecture

Keep separate responsibilities. Do not make Jolt simulate soil, and do not make a heightfield pretend to be a complete granular volume.

### Layer A — persistent base terrain

Retain AETHER's chunked heightfield for broad terrain, authored layers, distant collision, water surface, and persistence. Continue rebuilding only dirty chunks. Keep rendering and collision data derived from authoritative CPU terrain state.

### Layer B — SCM ground response

Create an AETHER-owned SCM subsystem based on the verified Chrono formulation:
- sparse deformed grid nodes;
- explicit material parameter sets;
- active regions around moving vehicles, tracks, wheels, blades, and buckets;
- contact patch sampling from Jolt collision geometry;
- Bekker normal pressure/sinkage, elastic/damping response, Mohr-Coulomb shear cap, and Janosi-Hanamoto shear history;
- plastic deformation and bulldozing/rut-side flow;
- incremental dirty-node output.

Jolt remains the rigid-body solver. The adapter must avoid double-counting ground forces: define whether Jolt terrain collision supplies geometric support, whether SCM supplies the normal/tangential response, and exactly how forces are applied. Do not simply multiply friction and also add a second normal force.

### Layer C — local loose-material volume

Add a bounded 3D material representation only in active disturbed regions. This is the missing capability for bucket loads, dumped piles, and dozer berms.

The candidate must be selected after comparing:
1. Chrono CRM/SPH as a proven BSD continuum route, with its FSI integration cost.
2. Chrono DEM as a proven BSD particle route, with a strict local-particle budget and CUDA requirements.
3. Other permissively licensed C++ MPM/continuum implementations, after license and code-quality audit.

A coarse sparse voxel/volume representation can be used as a data/persistence boundary, but it is not itself a claim of realistic physics. Keep material mass, density, momentum/velocity, stress/compaction state, moisture, and material identity explicit. Avoid creating a full-world dense 3D grid.

### Layer D — machine/tool coupling

- Bucket: use the actual bucket cutting edge and side geometry, not only a spherical brush. Remove ground material into a finite payload, apply soil resistance to the Jolt body, retain material during carry, and release it on dump.
- Dozer: use a swept blade volume; push a berm with side spill and capacity/overflow behaviour. Do not make the berm a scalar attached to the blade.
- Wheel loader: scoop loose material through lip/pile interaction; do not pick up a payload solely because the bucket overlaps a radius.
- Tracks/wheels: feed Jolt normal load, contact area, slip velocity, and machine footprint into SCM. Update the terrain state only where the active domain overlaps.
- Attachments: use the existing Jolt collision geometry and actual transforms; all cutting and force results must respond to bucket angle, tiltrotator angle, blade height, and travel direction.

### Layer E — render, collision, and persistence

- Simulation state is authoritative; mesh data is derived.
- Dirty chunks/nodes only; batch terrain and collision updates.
- Keep near-field high detail and far-field reduced representation.
- Persist the base field plus sparse active material/SCM state and machine payloads.
- On save/load, verify mass, material identity, and deterministic state. Version the format and reject incompatible data safely.

## 6. Performance policy for the target PC

Target hardware reported for this project: Windows 10, GTX 1660 SUPER 6 GB VRAM, 32 GB RAM. CPU model/core count has not been confirmed in this research pass.

The current Dirt Town Steam listing specifies a 6-core AVX2 CPU at 3.5 GHz and an RTX 3060 / RX 6600-class GPU as Windows minimum, with an 8-core CPU and RTX 4070-class GPU recommended. The GTX 1660 SUPER 6 GB is below that published GPU minimum; the user's 32 GB RAM exceeds the listed 16 GB, and the CPU model is not yet confirmed. AETHER must therefore not assume it can reproduce Dirt Town's full workload at the same detail. The game developer has explicitly said the physics workload needs a strong CPU, GPU, and memory bandwidth; community reports also describe frame-rate drops while pushing large quantities of dirt. These reports are qualitative evidence, not a solver benchmark.

Performance requirements:
1. **CPU fallback is mandatory.** Core soil behaviour must not require CUDA or a compute shader.
2. **Bound active work.** Only process active regions around interacting machines/tools; do not scan the whole terrain every tick.
3. **Sparse storage.** Do not allocate a dense world-sized 3D grid or keep inactive domains alive indefinitely.
4. **Fixed simulation budgets.** Track active nodes, active volume cells/particles, contact samples, solver iterations, dirty chunks, bytes moved, and p50/p95/max update time.
5. **Decouple rates.** Jolt remains at its configured fixed step. Expensive loose-material relaxation can run at a lower fixed cadence with interpolation, provided contact stability and conservation tests pass.
6. **No per-contact heap churn.** Reuse scratch arrays, reserve capacity, use stable contiguous storage where practical, and avoid repeated hash allocations in the hot loop.
7. **Spatial locality.** Use chunk-local arrays and active-region lists; avoid random access across the entire world.
8. **Incremental uploads/collision.** Only dirty ranges/chunks are rebuilt; never rebuild all terrain meshes or collision after a small dig.
9. **Adaptive quality.** If the soil budget is exceeded, reduce far-field/settling work and update frequency before reducing contact correctness near the machine.
10. **Profile before threading.** The existing JobSystem is available, but Jolt also uses worker threads. Set an explicit combined thread budget and leave at least one core available for the game/OS. Avoid oversubscribing.
11. **Memory budget.** Measure CPU and GPU separately. Do not retain duplicate full-resolution simulation, render, and collision copies without a measured reason.
12. **No GPU-only dependency.** Optional GPU acceleration may be added after CPU correctness and parity tests.

The existing AETHER performance numbers for the small headless world do not predict the cost of a granular solver. New soil benchmarks must be measured independently.

## 7. Implementation milestones and acceptance gates

### R0 — research baseline (this document)
- Gather official and community observations.
- Audit AETHER's existing terrain, tool, water, and Jolt interfaces.
- Audit upstream SCM/CRM/DEM/MPM candidates and licenses.
- Define performance constraints and observable tests.

### R1 — SCM source-port design
- Pin the exact Chrono revision and file list.
- Trace the full SCM update path: active-domain generation, ray/contact sampling, contact patch grouping, normal/shear force calculations, plastic flow, bulldozing, and dirty-node reporting.
- Create a mapping table from Chrono types to AETHER/Jolt types.
- Decide force ownership and collision filtering before implementation.
- Add a BSD attribution manifest and source notices for any reused code.
- No CRM/DEM dependency yet.

### R2 — SCM core in isolation
- Implement or adapt only the soil core and sparse grid.
- No machine-specific code in the solver.
- Tests for Bekker pressure/sinkage, elastic recovery, plastic yield, shear history, material callbacks, active-domain culling, and deterministic replay.
- Compare selected numerical cases with Chrono reference outputs.

### R3 — Jolt contact adapter
- Feed real wheel/track/tool geometry and motion into SCM.
- Apply soil reaction to Jolt without duplicate collision forces.
- Add wheel/track tests and excavator/dozer force tests.
- Confirm stable behaviour at the existing Jolt fixed timestep.

### R4 — material volume prototype
- Benchmark the candidate BSD 3D solver(s) on a small bounded soil patch.
- Start with one material and one machine tool.
- Measure particle/cell count, memory, CPU/GPU time, mass error, and settling stability.
- Reject any solver that cannot meet the target PC budget in a representative active region.

### R5 — excavation and pushing
- Bucket cutting, payload fill/carry/dump.
- Dozer berm transport and side spill.
- Wheel-loader scoop interaction.
- Mass conservation and tool-force validation.

### R6 — water, materials, persistence, and optimization
- Layered materials, moisture, water channels/flow, compaction memory.
- Save/load of sparse material state.
- Profiling, active-region eviction/compaction, LOD, and adaptive update cadence.

## 8. Required benchmark scenes

Every solver candidate must run the same deterministic scenes:

1. **Static plate penetration:** compare pressure/sinkage against Chrono SCM.
2. **Single wheel pass:** measure sinkage, shear, traction, rut width/depth, and CPU time.
3. **Tracked pass:** two track domains, repeated passes, and side-rut formation.
4. **Dozer push:** fixed blade geometry and travel distance; measure berm volume, side spill, resistance, and total mass error.
5. **Bucket dig/carry/dump:** measure cut volume, retained payload, dumped pile volume, and loss.
6. **Pile slump:** measure repose slope, settling time, mass conservation, and stability.
7. **Wet channel:** conserve water and soil moisture while opening a channel and redirecting flow.
8. **Stress benchmark:** multiple machines and a large disturbed region; record p50/p95/max frame and soil-step time, active-node/particle count, allocations, and memory.

No performance claim is accepted without the exact build configuration, hardware, scene size, simulation duration, and measured results.

## 9. Immediate engineering decisions

- Keep Jolt as the only rigid-body physics authority.
- Treat Chrono SCM as the first ground-contact physics foundation.
- Do not claim SCM alone reproduces free 3D soil piles.
- Keep CRM/SPH and DEM as separately evaluated optional backends.
- Do not integrate GPL-3 Matter or PhasicFlow under the current AETHER license policy.
- Do not copy the unlicensed excavation-sim source.
- Do not extend the M2 approximation before R1 defines the SCM replacement boundary.
- The next code change should follow R1's complete source trace and a small adapter design, not a speculative bulk rewrite.

## References

### Dirt Town
- [Official Dirt Town YouTube channel](https://www.youtube.com/@dirttowngame)
- [Dirt Town Steam page, developer Q&A and official system requirements](https://store.steampowered.com/app/5275590/Dirt_Town/)
- [Developer response on CPU, GPU and memory-bandwidth demands](https://steamcommunity.com/app/5275590/discussions/0/571554545009976356/)
- [Player reports about bulldozer dirt-pushing performance](https://steamcommunity.com/app/5275590/discussions/0/571554831822659678/)
- [Steam community hub and official announcements](https://steamcommunity.com/app/5275590/)
- [Steam discussion: performance on Steam Deck and developer response](https://steamcommunity.com/app/5275590/discussions/0/571554545009976356/)
- [Steam discussion: bulldozer pushing large amounts of dirt and performance reports](https://steamcommunity.com/app/5275590/discussions/0/571554831822659678/)
- [Steam discussion: demo performance feedback](https://steamcommunity.com/app/5275590/discussions/0/568177480254375337/)

### Soil simulation source
- [Project Chrono repository](https://github.com/projectchrono/chrono)
- [Chrono SCM terrain documentation](https://api.projectchrono.org/development/vehicle_terrain.html)
- [Chrono SCM API](https://api.projectchrono.org/development/classchrono_1_1vehicle_1_1_s_c_m_terrain.html)
- [Chrono SCM GPU backend details](https://api.projectchrono.org/development/vehicle_terrain_scm_gpu.html)
- [Chrono CRM/SPH terrain documentation](https://api.chrono.projectchrono.org/vehicle_terrain_crm_api_.html)
- [Chrono CRM active-domain and neighbour-search performance guidance](https://api.projectchrono.org/development/vehicle_terrain_crm_performance.html)
- [Chrono DEM module](https://api.projectchrono.org/development/module_dem_installation.html)
- [Chrono DEM-Engine](https://github.com/projectchrono/DEM-Engine)
- [Matter MPM repository and GPL-3.0 license](https://github.com/larsblatny/matter)
- [PhasicFlow repository and GPL-3.0 license](https://github.com/PhasicFlow/phasicFlow)
- [Unlicensed excavation-sim prototype](https://github.com/notsaad/excavation-sim)

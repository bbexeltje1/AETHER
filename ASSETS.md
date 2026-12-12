# Assets and provenance

## Current state

**All geometry in AETHER: OUTPOST is generated procedurally in C++.** There are no
third-party meshes, textures or audio files in the repository, which is why there
is nothing to attribute beyond libraries (see `Docs/OPEN_SOURCE_RESEARCH.md`).

| Asset family | Source | Generator | Status |
|---|---|---|---|
| Architecture (walls, floors, doors, catwalks, beams, pads) | procedural | `ProceduralGeometry/Architecture.cpp` | implemented, tested |
| Machinery (generator, battery, cable, console, elevator, lights, solar) | procedural | `ProceduralGeometry/Machinery.cpp` | implemented, tested |
| Environment (rocks, drifts, vents, antennae) | procedural | `ProceduralGeometry/Environment.cpp` | implemented, tested |
| Terrain | procedural | `aether::game::Terrain` | implemented, tested |
| Rover | — | — | not started |
| Player model | — | — | not started (first-person capsule) |
| Textures | — | — | vertex colours only for now |
| Audio | — | — | not started |

## Licence of original assets

Original geometry, code and documentation are covered by the repository `LICENSE`.
No asset was copied from another project.

## Rules for future assets

1. **No proprietary assets.** Anything added must be original or permissively
   licensed (CC0, CC-BY, MIT), and recorded in the table below.
2. **Blender-authored** assets are exported to glTF/GLB and committed as **source**
   (`.blend`) plus the exported `.glb`. Generated binaries derived from them do not
   need tracking if the build regenerates them.
3. **Collision meshes are separate** and named `UCX_<object>` in Blender.
4. Every external asset gets a row with: name, author, source URL, licence, and
   where the licence text is stored (`Assets/ThirdPartyLicenses/<name>.txt`).
5. No LFS unless a binary exceeds ~5 MB *and* cannot be regenerated. Justify it in
   the commit message if used.

## Third-party asset register

| Asset | Author | Source | Licence | Licence text |
|---|---|---|---|---|
| *(none yet)* | | | | |

## Reference-only (no assets used, no code copied)

These informed the *feel* of the world, not the implementation:

* *Blade Runner 2049* — atmosphere, dust, scale of concrete forms
* *No Man's Sky* — exploration framing
* *Dirt Town* — the idea that a small physical world can simulate persistently

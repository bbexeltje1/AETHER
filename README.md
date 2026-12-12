# AETHER: OUTPOST

> **Project direction update:** The product is moving toward a grounded-sci-fi space-to-planetary sandbox with assisted spacecraft travel, landing, mining/digging, and construction. The current implementation remains the outpost-focused foundation described below; the Vulkan/SDL3 planetary direction is planned but not yet implemented. See [Docs/PLANETARY_SANDBOX.md](Docs/PLANETARY_SANDBOX.md) for the agreed target, trade-offs, migration notes, and verification gates.

A physics-driven science-fiction exploration sandbox built on **AETHER Engine**, a
custom C++20 engine. No Unity, no Unreal, no Godot.

The goal is not a giant universe. The goal is **one small abandoned research
outpost on an alien moon** where hundreds of interactions emerge from connected
simulation systems: power flows through cables you physically connect, doors need
electricity, dust storms starve solar panels, rovers leave tracks in terrain that
remembers them.

> Simulation depth over graphical complexity. One small environment with
> meaningful interactions beats a huge empty galaxy.

![The outpost rendered by the software renderer](Docs/Images/outpost_clear.png)

## Status

Early foundation. What actually works today (verified by automated tests):

| Area | State |
|---|---|
| Build system (CMake 3.24+, Ninja, MSVC/VS2022 + GCC) | Working |
| Logging, timing, fixed-step accumulator, JSON config | Working, tested |
| Procedural geometry: MeshBuilder + 40+ generators | Working, tested, budget-validated |
| Collision descriptions (separate from render meshes) | Working, tested |
| Jolt physics integration (gravity, bodies, raycasts, sensors, contacts, sleep) | Working, tested |
| Asset/material/mesh validation | Working, tested |
| Software renderer: rasteriser, depth, culling, lighting, fog, PNG output | Working, tested |
| Terrain, electrical network, weather/time | Working, tested |
| Outpost layout generation and validation | Working, tested |
| Window, input, GPU backend, ImGui overlay | **Not yet implemented** |
| Vehicles, player, saves | **Not yet implemented** |

See [ROADMAP.md](ROADMAP.md) for the detailed, honest status of every phase.

## Quick start (Windows)

```bat
git pull
run.bat
```

In PowerShell that last line needs the current-directory prefix — ``.\run.bat``.
PowerShell never runs commands from the current directory, so a bare `run.bat`
reports "not recognized" even when the file is present.

`run.bat` finds a compiler, configures and builds `build\win`, runs the tests,
simulates ten minutes of world time, renders five frames of the outpost into
`output\` and opens them. It is idempotent: run it again after a `git pull` and it
only rebuilds what changed. Delete `build\win` to force a clean build.

It needs CMake and a C++ compiler. If either is missing it prints the exact
`winget` command to install it and exits without a cryptic error. Everything else
is vendored, so no network access is required.

There is no game window yet — see the roadmap. "Running the game" today means the
fixed-step world simulation plus offline frames.

## Build

Requires CMake >= 3.24 and a C++20 compiler. All dependencies are vendored under
`ThirdParty/` at pinned versions, so **no network access is needed to build**.

```bash
# Linux / CI
cmake --preset reldbg        # or: debug, release, ci
cmake --build build/reldbg -j
./build/reldbg/bin/tests/AetherTests_Physics
ctest --test-dir build/reldbg --output-on-failure
```

```powershell
# Windows x64 (Visual Studio 2022)
cmake --preset vs2022
cmake --build build/vs2022 --config Release
ctest --test-dir build/vs2022 -C Release --output-on-failure
```

The game executable target (`AetherGame`) boots the engine, loads configuration,
runs a headless fixed-step simulation, and can render a real frame without a GPU
or a display:

```bash
./build/reldbg/bin/AetherGame --selftest                    # CI smoke test
./build/reldbg/bin/AetherGame --simulate 600                # headless run + report
./build/reldbg/bin/AetherGame --render outpost.png --simulate 60 --dust 0.9
```

The renderer is a from-scratch software rasteriser with its own PNG codec, so
screenshots work on any machine and in CI. See [Docs/RENDERING.md](Docs/RENDERING.md).
Window, input and a GPU backend are Phase 1 remainder (see `ROADMAP.md`).

Detailed platform notes: [Docs/BUILD_WINDOWS.md](Docs/BUILD_WINDOWS.md).

## Repository layout

```
Engine/     Reusable engine modules (Core, Assets, Physics, ...)
Game/       AETHER: OUTPOST gameplay code -- depends on Engine, never the reverse
Tests/      Catch2 suites: Core, Assets, Physics (CTest registered)
ThirdParty/ Vendored pinned dependencies + licence files
Docs/       Architecture, research, decisions, testing, performance, pipeline
Assets/     Source assets (Blender/GLB), generated assets, materials
Tools/      AetherAssetTool
```

## Documentation

- [ROADMAP.md](ROADMAP.md) — phase status and next tasks
- [Docs/ARCHITECTURE.md](Docs/ARCHITECTURE.md) — module boundaries and data flow
- [Docs/OPEN_SOURCE_RESEARCH.md](Docs/OPEN_SOURCE_RESEARCH.md) — every dependency, licence, decision
- [Docs/TECHNICAL_DECISIONS.md](Docs/TECHNICAL_DECISIONS.md) — ADR log
- [Docs/TESTING.md](Docs/TESTING.md) — how to run tests, what is covered
- [Docs/ASSET_PIPELINE.md](Docs/ASSET_PIPELINE.md) — Blender + procedural C++ workflow
- [Docs/ASSET_OPTIMIZATION.md](Docs/ASSET_OPTIMIZATION.md) — geometry budgets, LOD, collision
- [Docs/PERFORMANCE.md](Docs/PERFORMANCE.md) — measured numbers and bottlenecks
- [ASSETS.md](ASSETS.md) — asset provenance and attribution

## Licence

Engine and game source: see `LICENSE`. Third-party components retain their own
licences; every vendored directory keeps its upstream LICENSE file and is listed
in [Docs/OPEN_SOURCE_RESEARCH.md](Docs/OPEN_SOURCE_RESEARCH.md).

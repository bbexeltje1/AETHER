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
| Window, input, ImGui overlay, playable game | Working (`run.bat`) |
| GPU backend | **Not yet implemented** (software renderer; Vulkan scaffolding) |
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

`run.bat` finds a compiler, configures and builds `build\win`, runs the tests and
**launches the game window**. It is idempotent: run it again after a `git pull` and
it only rebuilds what changed. Delete `build\win` to force a clean build.

### If the game does not look like it changed

The most common cause is a checkout that is behind, not a broken build. A stale
tree compiles and tests perfectly and then launches an old game — and an old
`run.bat` may not even launch a game, only render PNGs. This is easy to mistake
for a rendering bug, so `run.bat` now checks at startup and prints a `[WARNING]
THIS CHECKOUT IS STALE - N commit(s) behind` banner when it happens.

`git pull` cannot fix a stale checkout if its remote-tracking refs are wrong: a
pull can only update from `origin/<branch>`, so if that ref is missing or stale
the pull truthfully reports "Already up to date" while commits are missing. Use:

```bat
force-pull.bat
```

which fetches the branch straight into `origin/<branch>` (a refspec, so it cannot
be fooled), hard-resets onto it, and prints the resulting commit. It takes an
optional branch name: `force-pull.bat dev`. It discards uncommitted changes.

Confirm you have the code you expect before reporting a bug:

```bat
git --no-pager log --oneline -1
```

### `run.bat` cannot launch the game on an old checkout

If you see `Build + play game: run.bat PLAY=1` in the output, that is a `run.bat`
from before M0 and it does not build the playable game by default. Run
`force-pull.bat`.

Two optional steps are off by default, because a normal run should go straight to
the window:

```bat
run.bat RENDER      :: also render five reference PNGs into output\
run.bat SIM         :: also simulate ten minutes of world time and report
```

It needs CMake and a C++ compiler. If either is missing it prints the exact
`winget` command to install it and exits without a cryptic error. The first
configure fetches SDL3 from GitHub at a pinned tag and caches it in
`build\win\_deps`; everything else is vendored, so that is the only step needing
network access.

The game is `build\win\bin\AetherExcavationChallenge.exe`. `AetherGame.exe` sits
beside it: the headless fixed-step simulation and offline PNG renderer that CI
uses.

## Build

Requires CMake >= 3.24 and a C++20 compiler. All dependencies are vendored under
`ThirdParty/` at pinned versions. The one exception is SDL3, which the game needs
and which is fetched from GitHub at a pinned tag on the first configure: pass
`-DAETHER_BUILD_GAME=OFF` for a build that never touches the network.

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
The GPU backend is the remaining part of Phase 1 (see `ROADMAP.md`); the window
and input exist and are what `AetherExcavationChallenge` runs on.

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

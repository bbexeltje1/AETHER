# Building on Windows x64

Windows x64 is the primary shipping target. The Linux build in CI is a
convenience, not a port.

## Prerequisites

* **Visual Studio 2022** (17.8 or newer) with the *Desktop development with C++*
  workload — MSVC v143 toolset and the Windows 10/11 SDK.
* **CMake 3.24 or newer** — the copy shipped with VS2022 works.
* **Ninja** (optional; the MSVC generator works without it).
* A GPU with D3D11 support for the renderer (phase 1). The current build is
  headless and needs none.

No dependency downloads are required: everything is vendored.

## Build (PowerShell)

```powershell
# Configure (multi-config generator; no --config here)
cmake --preset vs2022

# Release build, all targets
cmake --build build/vs2022 --config Release --parallel

# Run the tests
ctest --test-dir build/vs2022 -C Release --output-on-failure

# Smoke test the game without a window
.\build\vs2022\bin\Release\AetherGame.exe --selftest
```

If you prefer Ninja with a single configuration:

```powershell
cmake -S . -B build/win -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo `
      -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl
cmake --build build/win --parallel
ctest --test-dir build/win --output-on-failure
```

## Targets

| Target | Output | Purpose |
|---|---|---|
| `AetherEngine` | `AetherEngine.lib` | Core, Assets, Physics |
| `AetherGameWorld` | `AetherGameWorld.lib` | Electrical, weather, terrain |
| `AetherGame` | `AetherGame.exe` | The game |
| `AetherTests_Core` | `.exe` | Core tests |
| `AetherTests_Assets` | `.exe` | Asset tests |
| `AetherTests_Physics` | `.exe` | Physics tests |
| `AetherTests_Game` | `.exe` | Gameplay systems tests |

Executables land in `build/<preset>/bin/` and tests in `bin/tests/`, for every
configuration, so scripts do not need to know the config name.

## Options

| CMake option | Default | Meaning |
|---|---|---|
| `AETHER_BUILD_TESTS` | ON | Build the test executables and register them with CTest |
| `AETHER_BUILD_EDITOR` | ON | Editor target (not implemented yet) |
| `AETHER_BUILD_TOOLS` | ON | Asset tool target (not implemented yet) |
| `AETHER_WARNINGS_AS_ERRORS` | OFF | `/WX` for MSVC, `-Werror` for GCC |

Recommended for CI and for anyone touching the engine: `-DAETHER_WARNINGS_AS_ERRORS=ON`.

## Platform notes

* Compilers: MSVC (primary) and clang-cl. GCC/MinGW is not tested on Windows.
* `/permissive-` and `/Zc:__cplusplus` are on; the code does not rely on MSVC
  extensions.
* Warnings are `/W4`. `AetherEngine` is compiled with RTTI disabled in the engine
  translation units; do not enable `/GR-` project-wide, because Catch2 needs RTTI.
* Long paths: keep the repository near the drive root
  (`C:\dev\AETHER`) — the vendored trees are deep.
* Antivirus can slow the first build substantially; excluding `build/` helps.

## Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| `Jolt ... Version mismatch` at startup | Different `JPH_*` macros between Jolt and AETHER | Do not override `JPH_DEBUG_RENDERER` / `JPH_PROFILE_ENABLED` / `JPH_ENABLE_ASSERTS`; `ThirdParty/CMakeLists.txt` sets them for both |
| `unable to find executable` from ctest | Stale configure | Re-run the configure step; test binaries are forced into `bin/tests/` |
| `cannot open configuration file` | Running outside the build | `Aether.World.json` is copied next to the exe; run from `build/<preset>/bin` |
| Link error on `Jolt` symbols | Physics lib not rebuilt after a header change | `cmake --build ... --target clean` then rebuild |

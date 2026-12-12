# Building on Windows x64

Windows x64 is the primary shipping target. The Linux build in CI is a
convenience, not a port.

## Prerequisites

Either of the following, both with the *Desktop development with C++* workload
(MSVC v143 toolset and the Windows 10/11 SDK). They are equivalent for building
AETHER; the IDE is only needed if you want one.

* **Visual Studio 2022 Build Tools** — smallest option, no IDE. Installs to
  `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools` by default:

  ```powershell
  winget install -e --id Microsoft.VisualStudio.2022.BuildTools
  ```

  During setup, tick **Desktop development with C++**. The installer can also be
  driven unattended:

  ```powershell
  winget install -e --id Microsoft.VisualStudio.2022.BuildTools --override `
    "--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
  ```

* **Visual Studio 2022** (17.8 or newer), any edition, which includes the same
  toolset when you select the C++ workload.
* **CMake 3.24 or newer** — the copy shipped with VS2022 works.
* **Ninja** (optional; the MSVC generator works without it).
* A GPU with D3D11 support for the renderer (phase 1). The current build is
  headless and needs none.

No dependency downloads are required: everything is vendored.

## Quick start

From a normal (non-developer) Command Prompt or by double-clicking:

```bat
run.bat
```

It locates the toolset, configures and builds `build\win`, runs the tests,
simulates ten minutes of world time and renders frames into `output\`. It handles
Build Tools and full Visual Studio alike — see *Toolset detection* below.

From **PowerShell** the leading `.\` is required:

```powershell
.\run.bat
```

PowerShell never loads commands from the current directory, so a bare `run.bat`
fails with *"The term 'run.bat' is not recognized"* even though the file is right
there. This is the `about_Command_Precedence` rule, not a missing file, and the
error message itself suggests the fix. `cmd.exe` accepts the bare name.

Useful switches (`cmd.exe` form; in PowerShell use `$env:` and `;`):

```bat
set AETHER_DRY_RUN=1 & run.bat     REM report the detected toolset, build nothing
set AETHER_VSWHERE=C:\path\to\vswhere.exe & run.bat   REM force a specific vswhere
```

```powershell
$env:AETHER_DRY_RUN=1; .\run.bat
```

**First build on a branch that changed the build configuration** — delete the
cache first, so you are not testing a cached runtime-library value:

```bat
rmdir /s /q build\win & run.bat
```

```powershell
Remove-Item -Recurse -Force build\win -ErrorAction SilentlyContinue; .\run.bat
```

## Build (PowerShell)

```powershell
# Configure (multi-config generator; no --config here)
cmake --preset vs2022

# Release build, all targets
cmake --build build/vs2022 --config Release --parallel

# Run the tests
ctest --test-dir build/vs2022 -C Release --output-on-failure

# Smoke test the game without a window
.\build\vs2022\bin\AetherGame.exe --selftest
```

> **Not `bin\Release\`.** The executable goes straight into `bin\`, one
> directory below the build tree, even with a multi-config generator: the project
> pins `RUNTIME_OUTPUT_DIRECTORY` *and* every per-configuration variant
> (`_DEBUG`, `_RELEASE`, `_RELWITHDEBINFO`) to the same folder, which overrides
> Visual Studio's usual `bin\Release\` nesting. The same applies to the test
> binaries under `bin\tests\`. If you get "The system cannot find the path
> specified", it is almost always this.

If you prefer Ninja with a single configuration:

```powershell
cmake -S . -B build/win -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo `
      -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl
cmake --build build/win --parallel
ctest --test-dir build/win --output-on-failure
```

## MSVC runtime library

Every target in this project, including all vendored dependencies, is compiled
against the **dynamic** MSVC runtime:

| Configuration | Runtime | Flag |
|---|---|---|
| Debug | `MultiThreadedDebugDLL` | `/MDd` |
| Release / RelWithDebInfo | `MultiThreadedDLL` | `/MD` |

This is not a preference. All the vendored libraries are *static* libraries that
get linked into the same executables, so they must agree on the C runtime. Mixing
`/MT` and `/MD` does not merely warn — the linker refuses:

```
LNK2038: mismatch detected for 'RuntimeLibrary': value 'MT_StaticRelease'
         doesn't match value 'MD_DynamicRelease'
```

followed by a screen of `LNK2005` duplicate symbols and a final `LNK1169`. If it
ever did link, the process would contain two independent copies of the CRT, with
two heaps and two sets of static state, which corrupts memory in ways that are
extremely hard to diagnose.

### How it is enforced

Three layers, because this failure is invisible until link time:

1. **Root `CMakeLists.txt`** sets `CMP0091` to `NEW` and
   `CMAKE_MSVC_RUNTIME_LIBRARY` to `MultiThreaded$<$<CONFIG:Debug>:Debug>DLL`.
   It is set as a normal variable in the top-level scope, so every subdirectory
   inherits it and it survives the `project()` calls inside vendored
   dependencies — a cache entry would be reset by those.

2. **`ThirdParty/CMakeLists.txt`** sets
   `USE_STATIC_MSVC_RUNTIME_LIBRARY=OFF` **before** `add_subdirectory(jolt/Build)`.
   Jolt's own `CMakeLists.txt` defaults this to `ON` for MSVC, and when it is on
   Jolt sets `CMAKE_MSVC_RUNTIME_LIBRARY` to the static runtime in its own scope.
   That was the direct cause of the `LNK2038` errors: Jolt compiled `/MT` while
   everything else compiled `/MD`.

3. **`aether_verify_msvc_runtime`** runs at the end of configure, after every
   target exists, and fails configuration with the offending target names if any
   of them resolves to something other than the DLL runtime. A mismatch becomes a
   readable configure error instead of a wall of linker output.

To confirm on a configured tree:

```powershell
Select-String USE_STATIC_MSVC_RUNTIME_LIBRARY build\vs2022\CMakeCache.txt
# USE_STATIC_MSVC_RUNTIME_LIBRARY:INTERNAL=OFF
```

On a correct build the configure output ends with:

```
-- AETHER: MSVC runtime library = MultiThreadedDLL (/MD, /MDd in Debug)
-- AETHER: verified the MSVC runtime library is consistent
```

CI enforces the same thing in a dedicated `Windows MSVC runtime consistency` job
that configures with the Visual Studio generator, asserts the cache value, links
the game and all five test executables, and runs the whole suite.

### If you still see LNK2038

The message names the conflict, for example `'MT_StaticRelease'` against
`'MD_DynamicRelease'`. Find which library is `/MT` by searching its project file
for `/MT`, then check whether that dependency honours
`USE_STATIC_MSVC_RUNTIME_LIBRARY` (Jolt) or whether it calls `project()` without
inheriting `CMAKE_MSVC_RUNTIME_LIBRARY`. Do not "fix" it by adding `/NODEFAULTLIB`
or `/FORCE` — that defers the corruption instead of removing it.

### Exceptions and `/EHs-c-` (source-file scope, not target scope)

Jolt is built with `CPP_RTTI_ENABLED=OFF` and `CPP_EXCEPTIONS_ENABLED=OFF`, so any
translation unit that includes a Jolt header must match it or the ODR breaks:
`type_info` and exception-unwind tables would disagree across the boundary.

`Physics/Source/PhysicsWorld.cpp` is the only such translation unit, so the
settings are applied to **that file only**, via `set_source_files_properties`:

```
/GR-  /EHs-c-  /wd4530  /wd4577
```

This is independent of the runtime library and is unrelated to `LNK2038`.

**Do not apply these to the whole target.** They were target-wide at first, and
that caused the first MSVC build to crash: `Config.cpp` parses JSON with
`nlohmann::json` inside `try`/`catch`, and with unwinding disabled the
`parse_error` thrown for malformed input leaves the frame without running
destructors. The process is then killed by fail-fast with `0xc0000409` and no
Catch2 summary. On Linux the same code passed, because `-fno-rtti` alone does not
remove unwinding.

Because exceptions are off in that one unit, MSVC reports **C4530** ("C++ exception
handler used, but unwind semantics are not enabled") when a standard header
instantiates a throw path, and **C4577** ("`noexcept` used with no exception
handling mode specified"). Both are silenced for that file only, with the
reasoning recorded next to the flags.

## Toolset detection

`run.bat` does not guess from directory names. It asks **vswhere**, the tool the
Visual Studio Installer ships at:

```
%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
```

This matters because vswhere's `-products` option **defaults to Community,
Professional and Enterprise** — a Build Tools installation is silently omitted
unless it is requested explicitly. That is the single most common reason a
working compiler "is not found" by a build script, and it is why this repository
does not test `%ProgramFiles%\Microsoft Visual Studio\2022`, which is both the
wrong Program Files root for Build Tools and no evidence that a C++ compiler is
present.

The queries, in order, are equivalent to:

```bat
vswhere -latest -version "[17.0,18.0)" -products ^
        Microsoft.VisualStudio.Product.Community ^
        Microsoft.VisualStudio.Product.Professional ^
        Microsoft.VisualStudio.Product.Enterprise ^
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 ^
        -property installationPath

vswhere -latest -version "[17.0,18.0)" ^
        -products Microsoft.VisualStudio.Product.BuildTools ^
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 ^
        -property installationPath

vswhere -latest -version "[17.0,18.0)" -products * ^
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 ^
        -property installationPath
```

The IDE is tried first so the result is predictable when both are installed.
`-requires` ensures an installation without the C++ workload is never selected,
and after choosing an instance the script confirms `cl.exe` actually exists:

```bat
vswhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 ^
        -find VC\Tools\MSVC\*\bin\Hostx64\x64\cl.exe
```

verifying the compiler rather than trusting the installation directory, and the
reason an installation missing the workload produces a clear message pointing at
*Desktop development with C++* instead of failing inside CMake. The instance is
then pinned for CMake with `-DCMAKE_GENERATOR_INSTANCE=<path>` and
`-G "Visual Studio 17 2022" -A x64`, so a machine with several installations
configures against the detected one.

To check detection on a specific machine without building anything:

```powershell
powershell -ExecutionPolicy Bypass -File Tests\Windows\TestRunBatDetection.ps1
```

It runs the real detection code against simulated installations — Build Tools only,
IDE only, both, a custom install path, and a missing C++ workload — using a stub
for vswhere, so it works on any machine. When a real installation is present it
additionally reports the `cl.exe` it finds.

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
| `AETHER_BUILD_GAME` | ON | Build the playable game, `AetherExcavationChallenge`. Needs network access on the first configure, because SDL3 is fetched from GitHub. Set `OFF` for an offline build |
| `AETHER_BUILD_PLANETARY_APP` | OFF | The optional SDL3/Vulkan planetary frontend. Needs the Vulkan SDK |
| `AETHER_SDL_HEADLESS` | OFF | Build SDL with dummy video drivers only, for containers with no display |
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
| `could not find any instance of Visual Studio` | The C++ workload is missing, or the generator/version does not match the install | `run.bat` names the installation it found and what is missing; add *Desktop development with C++* |
| `run.bat` says no toolset found but Build Tools are installed | A `vswhere` query without `-products *` omits Build Tools | This repository queries Build Tools explicitly; run `AETHER_DRY_RUN=1 run.bat` to see what was detected |
| Build Tools installed somewhere unusual (`--installPath`) | Hard-coded paths miss it | Not a problem here: the installation is found through vswhere rather than by path |
| `Jolt ... Version mismatch` at startup | Different `JPH_*` macros between Jolt and AETHER | Do not override `JPH_DEBUG_RENDERER` / `JPH_PROFILE_ENABLED` / `JPH_ENABLE_ASSERTS`; `ThirdParty/CMakeLists.txt` sets them for both |
| `unable to find executable` from ctest | Stale configure | Re-run the configure step; test binaries are forced into `bin/tests/` |
| `cannot open configuration file` | Running outside the build | `Aether.World.json` is copied next to the exe; run from `build/<preset>/bin` |
| Link error on `Jolt` symbols | Physics lib not rebuilt after a header change | `cmake --build ... --target clean` then rebuild |
| `LNK2038: mismatch detected for 'RuntimeLibrary'` with `MT_StaticRelease` | A dependency compiled with the static runtime (`/MT`) while the rest use `/MD` | Check `USE_STATIC_MSVC_RUNTIME_LIBRARY:INTERNAL=OFF` in `CMakeCache.txt`; wipe `build/` if the cache predates the fix. See *MSVC runtime library* above |
| `LNK2005` duplicate CRT symbols, then `LNK1169` | Usually the same cause as `LNK2038` | Do not add `/FORCE` or `/NODEFAULTLIB`; fix the runtime selection |

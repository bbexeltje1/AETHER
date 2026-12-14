# Running the planetary sandbox

This branch adds a playable SDL3 + Vulkan planetary frontend alongside the existing
excavator game. The two are built separately, and the one-click `run.bat` script
builds **only the excavator game** — it never enables the planetary target. If you
want to see the terrain, atmosphere, lander and orbital readouts described in this
branch, you have to build `AetherPlanetaryGame` explicitly.

Everything below is a real, executed command. The one step that could not be
verified here is the window actually appearing: the verification environment has no
GPU, no Vulkan runtime and no display. See "What is and is not verified" at the end.

## What you need

| Requirement | Why |
| --- | --- |
| CMake 3.24 or newer | the presets use `version: 6` |
| Ninja | the presets specify it |
| A C++20 compiler | MSVC 2022, clang-cl or GCC 12+ |
| A Vulkan SDK (1.1+) | provides `glslangValidator`, headers and the loader |
| A Vulkan-capable GPU driver | the app opens a window and renders |
| A display | it is a windowed application, not headless |

`glslangValidator` must be on `PATH`. The build fails with an explicit message if it
is missing, because the GLSL shaders are compiled to SPIR-V at build time.

## Build and run

```bash
cmake --preset planetary
cmake --build --preset planetary
./build/planetary/bin/AetherPlanetaryGame
```

On Windows the binary is `build\planetary\bin\AetherPlanetaryGame.exe`, and the
second command is usually `cmake --build --preset planetary --config Release` if you
generated with a multi-config generator. The `planetary` preset uses Ninja and a
single Release configuration, so the short form is correct.

If you prefer the flags directly:

```bash
cmake -S . -B build/planetary -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DAETHER_BUILD_PLANETARY_APP=ON
cmake --build build/planetary
```

That is exactly what the preset does; the preset exists so the four settings cannot
drift apart.

## Controls

| Input | Effect |
| --- | --- |
| Hold right mouse + move | look |
| `W` / `A` / `S` / `D` | move |
| `Q` / `E` | descend / ascend |
| `Shift` | boost speed |
| `F` | land and walk on the body you are nearest, or board the ship again |
| `V` | swap first / third person while walking |
| `Esc` | board the ship |

These are the ship's controls. While walking, the same `W`/`A`/`S`/`D` move the
character instead, `Shift` sprints, and `Space` jumps. The engine's free-fly camera
is switched off in that mode (`app_owns_camera`), because otherwise both controllers
would move the camera at once and the two velocities would add.

Walking streams the terrain far more finely than flying does (level 22 rather than
18, up to 220 patches on the body underfoot), so the ground has detail at your feet
rather than the metres-across tiles a level-18 budget gives from 1.7 m up. Only the
body you are standing on is streamed while walking.

The HUD window (`AETHER | Planetary Systems`) shows frame timing, the biome under
the camera, the lander's descent state, atmospheric density and dynamic pressure,
and the orbital numbers added by ADR-0028/0031/0033: local circular speed, escape
speed at the datum, and the delta-v to a 200 km orbit.

## Running the tests

The test suites do not need a GPU, a Vulkan runtime or a display:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/bin/tests/AetherTests_Core       # planetary geometry, gravity, lander
./build/bin/tests/AetherTests_Physics
./build/bin/tests/AetherTests_Renderer
./build/bin/tests/AetherTests_Assets
./build/bin/tests/AetherTests_Game
```

This is the part that is fully verified in CI and on this branch: every suite passes.

## Troubleshooting

The app now explains each startup failure instead of aborting with a number.

| Message | Meaning |
| --- | --- |
| `[vulkan] Could not load the Vulkan runtime (VkResult = -3)` | No Vulkan runtime is installed. Install your GPU vendor's driver. |
| `[sdl] Could not initialise video: No available video device` | No display. Run it on a desktop session, or `ssh -X`. Do not use `SDL_VIDEODRIVER=dummy`. |
| `[sdl] Could not create a Vulkan window: ...` | The video driver reports no Vulkan support; check `vulkaninfo --summary`. |
| Configure fails: `requires glslangValidator` | The Vulkan SDK is not on `PATH`. |

Check your driver in one step:

```bash
vulkaninfo --summary
```

If that prints nothing useful, the problem is the driver, not this code.

## What is and is not verified

Verified on this branch, with real runs:

* all five test suites pass, including the crawler steering case that had failed
  since the base commit
* both applications configure, compile and link from a clean build directory
* the three startup failure messages above were triggered and observed
* the physics and geometry numbers used by the HUD were checked against
  independent calculations (Earth's published GM, textbook orbital speeds,
  step-size convergence of the ascent)

Not verified, because this environment cannot do it:

* that a frame renders correctly. There is no GPU, so the vertex/fragment shaders
  have been compiled by `glslangValidator` and their arithmetic pinned by unit
  tests, but nothing has ever been displayed.
* frame rate, which is an open item in `Docs/PLANETARY_SANDBOX.md`.

If the window opens and looks wrong, that is a genuine finding and worth reporting;
it is the one class of defect this branch could not catch on its own.

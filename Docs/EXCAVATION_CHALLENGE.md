# Interactive excavation challenge

The playable AETHER slice: an SDL3 window with a main menu, an excavator and
first/third person views, built on the existing terrain and `DigScoopDumpLoop`
APIs. It is the default target: a plain build produces it. SDL3 is fetched at a
pinned upstream release, once, on the first configure.

## Build and run

On Windows, one command builds everything, runs the tests and launches the game:

```bat
run.bat
```

`run.bat` also takes two optional flags, off by default so a normal run goes
straight to the window:

```bat
run.bat RENDER      :: also renders five reference PNGs into output\
run.bat SIM         :: also simulates 600 s of world time and prints a report
```

`RENDER=1` and `SIM=1` work as well as the bare words. cmd.exe splits arguments
on `=`, so the script reads each token from `%*` rather than testing `%~1`
against `RENDER=1`, which can never match. `PLAY` is still accepted and does
nothing extra: the game is no longer opt-in.

The game lands in `build\win\bin\AetherExcavationChallenge.exe`, and
`AetherGame.exe` sits beside it (the headless simulation and PNG renderer that CI
uses). The first configure needs network access to fetch SDL3; afterwards it is
cached in `build\win\_deps`. Delete `build\win` to force a clean rebuild.

By hand, on any platform:

```sh
cmake -S . -B build -DAETHER_BUILD_GAME=ON
cmake --build build --target AetherExcavationChallenge -j2
build/bin/AetherExcavationChallenge
```

Set `-DAETHER_BUILD_GAME=OFF` for a headless build that never fetches SDL. That is
what `AetherGame` and the test suites need, and it is fully vendored.

The executable always lands in `<build>/bin/`, including with a multi-config
generator such as Visual Studio (`--config Release`). SDL is linked statically, so
no `SDL3.dll` has to sit next to it.

Desktop Linux users need the development dependencies for SDL3's video backend
(X11 or Wayland; see the SDL3 Linux build requirements). On Windows and macOS,
SDL3 configures the platform-native video backend. In stripped CI containers,
`-DAETHER_SDL_HEADLESS=ON` builds SDL's offscreen/dummy video drivers, which is
enough for CI to start the game and prove it enters its loop on SDL's dummy video
driver; it does not provide a visible window.

## Challenge controls and goal

- **WASD / arrow keys:** walk on foot; drive while seated in the excavator.
  Movement is **relative to the camera**, not to the machine: **W** goes where you
  are looking, **A** and **D** steer the machine towards that aim, and pointing the
  camera behind the machine and pressing W reverses. This is deliberate: with a
  mouse-look camera the player aims with the mouse, and interpreting the keys
  against the chassis instead makes A and D feel like they are steering the view.
- **Mouse:** look around. Moving the mouse right turns the view right.
- **C:** toggle third-person follow / first person.
- **E:** enter when near the blue excavator; press again to exit at a clear side.
- **Space (hold):** curl the bucket in. It only cuts soil while the cutting edge is
  actually in the ground, which the HUD reports with "EDGE IN SOIL". Drive while
  holding it to take a bite; the bucket fill bar shows the payload.
- **Q:** roll the bucket out to dump. Works within 8 m of the green zone.
- **[ (hold):** lower the dozer blade. **[ ]** raise it. The blade is on push arms
  ahead of the bucket and travels 0.78 m at 0.55 m/s; the hydraulics are slow on
  purpose, because sinking it into the ground is the point. Lowering it into sand
  and driving cuts the surface, carries it as a berm on the mouldboard, and drops
  it as you drive or lift. A deep cut pushes back: the machine labours and slows
  instead of ploughing at full speed.
- **G:** toggle grade float. The blade then servo's to follow the ground it crosses
  instead of holding a height, which is how you level a yard - hold G, drive, and
  the blade shaves the high spots off without digging a staircase.
- **Escape:** pause, with the options menu.

Complete the objective by delivering at least 0.35 m³. The top progress bars show
excavated and delivered volume, and the third bar shows how full the bucket is.

### What you should see

You start on foot, west of the excavator with the camera already facing it. Ahead
are the excavator, its orange bucket and a green pad; on the ridge about 80 m away
is the outpost the soil is being cut for, and the ground around you is rolling
hills, not a plain.

If the world is flat and empty, the build is stale - the challenges' own
`--gameplay-check` asserts terrain relief, outpost population, and that the
excavator, bucket and player are each in the draw list exactly once. A frame can be
rendered without a GPU for comparison:

    ./AetherExcavationChallenge --screenshot view.png --screenshot-yaw 1.5708

### The bucket is a real hinged body

Soil leaves the ground only under the cutting edge of the bucket, which is a
dynamic Jolt body on a motorised hinge mounted on the chassis. Before M1 the game
called `DigScoopDumpLoop` directly at the chassis centre, so a keypress removed a
1.5 m scoop of soil from under the machine wherever it happened to be, whether or
not the bucket was anywhere near the ground. Two consequences are worth knowing
while tuning it:

- The bucket hangs *forward of the hull*, clear of it. Overlapping the two
  collision shapes wedges the hinge solid: the motor then cannot move the bucket
  at any torque, and it looks like a broken motor.
- The hinge motor is parked (zero target velocity) when it is not being driven.
  A motor left running reacts against the chassis and the machine veers on its
  own.

`AetherExcavationChallenge --gameplay-check` runs these properties headlessly
through the real Challenge and the real Jolt world, and CI runs it on every push.
On-foot movement uses Jolt `CharacterVirtual` behind AETHER's physics facade; the
same Jolt world also simulates the excavator chassis and mutable terrain collision.
The proximity interaction owns an explicit on-foot / vehicle input mode and uses a
terrain raycast to choose a clear side for exiting.

The SDL challenge now renders the terrain and low-poly character/excavator through
AETHER's existing software 3D scene renderer into a streaming SDL texture. **C**
toggles third-person follow and first-person views; mouse motion looks around. The
first-person view hides the player body (or excavator shell while seated), while the
third-person camera follows the active actor and shortens against raycast obstacles.
The renderer reports its per-frame scene render time in the HUD. This is a functional
prototype path; the CPU software renderer is deliberately retained for compatibility.
It is purely pixel bound, so the internal resolution is the dial that matters: the
scene renders at 1280x720 by default (**~60 ms/frame** on the development machine,
down from 111 ms before the shading model was tabulated per frame) and stays well
under that at 800x450 (**~26 ms**). Both are configurable - `video.render_width` /
`video.render_height` in `settings.json`, or `--render-size W H` for the headless
screenshot path - and the window size only changes how the finished frame is scaled.
Terrain and payload transfer still use AETHER's existing systems.

`AetherExcavationChallenge --screenshot PATH [--render-size 1280 720]
[--screenshot-in-vehicle] [--screenshot-dig SECONDS] [--screenshot-yaw RADIANS]`
writes the frame the windowed loop draws, which is how the scene is checked visually
in an environment without a display.

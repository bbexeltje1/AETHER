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

- **WASD / arrow keys:** walk on foot; steer/drive while seated in the excavator.
- **Mouse:** look around; **C:** toggle third-person follow / first person.
- **E:** enter when near the blue excavator; press again to exit at a clear side.
- **Space:** scoop a shallow bite while driving in the marked trench.
- **Q:** dump the payload while driving inside the green zone.
- **R:** restart; **Escape:** quit.

Complete the objective by delivering at least 0.35 m³. The top progress bars show
excavated and delivered volume; the window title reports exact values and status.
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
prototype path; the CPU software renderer is deliberately retained for compatibility
and should be profiled before raising resolution or draw distance. Terrain and
payload transfer still use AETHER's existing systems.

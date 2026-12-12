# Interactive excavation challenge

A small SDL3-powered playable slice built on the existing AETHER terrain and
`DigScoopDumpLoop` APIs. It preserves the default offline/headless build; SDL3 is
fetched at a pinned upstream release only when the optional target is requested.

## Build and run

On Windows, the one-step way is:

```bat
run.bat PLAY
```

`run.bat PLAY=1` works too. cmd.exe splits arguments on `=`, so the script reads
each token from `%*` rather than testing `%~1` against `PLAY=1`, which can never
match.

That configures and builds the game into `build\win-play` and launches it, leaving
the default `run.bat` flow (tests, simulation, frames) untouched. The first run
needs network access, because SDL3 is downloaded from GitHub at a pinned tag.

By hand, on any platform:

```sh
cmake -S . -B build/interactive -DAETHER_BUILD_INTERACTIVE=ON
cmake --build build/interactive --target AetherExcavationChallenge -j2
build/interactive/bin/AetherExcavationChallenge
```

The executable always lands in `<build>/bin/`, including with a multi-config
generator such as Visual Studio (`--config Release`). SDL is linked statically, so
no `SDL3.dll` has to sit next to it.

Desktop Linux users need the development dependencies for SDL3's video backend
(X11 or Wayland; see the SDL3 Linux build requirements). On Windows and macOS,
SDL3 configures the platform-native video backend. In stripped CI containers,
`-DAETHER_SDL_HEADLESS=ON` builds SDL's offscreen/dummy video drivers for compile
and startup checks; it does not provide a visible window. The regular headless
AETHER build does not fetch SDL and remains suitable for CI.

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

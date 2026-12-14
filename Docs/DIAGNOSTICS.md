# AETHER Runtime Diagnostics

The excavation game includes a built-in, low-overhead runtime diagnostics panel and console report. It uses SDL's high-resolution performance counter and fixed-capacity sample storage; it does not add a profiler dependency or allocate memory for the rolling frame history.

## Keyboard controls

- **F3** — Show or hide the diagnostics window.
- **F4** — Toggle compact console summaries (one line every two seconds).
- **F5** — Print a complete diagnostics report to the launching console.

Open the game with `run.bat` from PowerShell. The launcher keeps the game's standard output in that same PowerShell window so the report can be copied from there.

## In-game command script

Open the diagnostics window with F3, enter a command in the bottom field, and press Enter. Multiple commands can be chained with semicolons.

Commands:

- `help` — Print command help.
- `report` — Print the complete report immediately.
- `reset` — Clear frame history.
- `log on` / `log off` — Enable or disable compact periodic console output.
- `overlay on` / `overlay off` — Show or hide the diagnostics window.
- `tag <label>` — Label the next capture/report.
- `capture <seconds> [label]` — Clear history, collect for the requested duration (1–120 seconds), then print the complete report automatically.
- `capture stop` — Stop a running capture and print its report.

The rolling history holds the most recent 15 seconds at 60 FPS. Longer captures retain cumulative capture duration, but the per-frame CSV and percentile history contain the most recent 15 seconds.

Example: capture 15 seconds while standing still:

```text
diag reset; diag tag idle; diag capture 15 idle
```

Then compare with driving:

```text
diag reset; diag tag driving; diag capture 15 driving
```

And digging:

```text
diag reset; diag tag digging; diag capture 20 digging
```

You can also turn on compact output during a manual test:

```text
diag log on
```

Press F5 or run `diag report` to print the full snapshot at any time.

## Report contents

The report is bracketed by `AETHER DIAGNOSTICS BEGIN/END` and includes:

- Build/platform, logical CPU count, cache-line size, system RAM, SDL renderer, output/render resolutions and VSync state.
- Terrain chunk/dirty counts, vehicle state, water volume, excavated/deposited volumes, track segments and settled-soil state.
- Rolling average FPS and frame-time hitch counts.
- Min/average/p50/p95/p99/max for event pumping, game update, pre/post physics, Jolt, water, soil settling, terrain mesh refresh, scene preparation/composition, software rendering, rasterization, culling, renderer residual work (including contact-shadow processing), texture upload/blit, UI and present/VSync wait.
- Latest triangle, pixel, draw-call, culling, simulation-step and terrain-rebuild counters.
- The ten worst frames and the most recent 30 frames as CSV.

Use the full report rather than only the average FPS: worst-frame timings and the CSV tail are intended to reveal intermittent hitches.

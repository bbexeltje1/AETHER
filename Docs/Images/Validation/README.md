# Headless render validation captures

These PNGs are outputs from AETHER's built-in software renderer, not mockups. They show the current outpost in a few views and a deterministic rover-to-terrain scenario.

## Outpost views

| View | Capture |
|---|---|
| Establishing | ![Outpost establishing view](outpost_establishing.png) |
| Ground-level | ![Ground-level outpost view](outpost_ground_view.png) |
| Dust storm | ![Outpost in forced dust](outpost_dust_storm.png) |

## Rover track comparison

The same camera and terrain seed show the lane before and after a simulated Jolt rover drive. The demo uses 0.5 m terrain samples and an intentionally enlarged 2.5 cm nominal rut depth so deformation is inspectable in a still image; this is a visualization setting, not the interactor's default tuning.

| Before driving | After driving |
|---|---|
| ![Undeformed rover demo lane](rover_tracks_before.png) | ![Rover tracks after the drive](rover_tracks_after.png) |

Reproduce from the repository root after building `AetherGame`:

```sh
build/ci/bin/AetherGame --render Docs/Images/Validation/outpost_establishing.png --simulate 30 --width 1280 --height 720 --supersample 1
build/ci/bin/AetherGame --render Docs/Images/Validation/outpost_ground_view.png --simulate 30 --width 1280 --height 720 --supersample 1 --ground-view
build/ci/bin/AetherGame --render Docs/Images/Validation/outpost_dust_storm.png --simulate 30 --width 1280 --height 720 --supersample 1 --dust 0.9
build/ci/bin/AetherGame --render Docs/Images/Validation/rover_tracks_before.png --rover-tracks-before --simulate 30 --width 1280 --height 720 --supersample 1
build/ci/bin/AetherGame --render Docs/Images/Validation/rover_tracks_after.png --rover-tracks --simulate 30 --width 1280 --height 720 --supersample 1
```

The rover scenario runs offline only; it does not wire a live gameplay loop. Most unit tests exercise non-visual state and appropriately have no image output. Visual captures are therefore representative scenarios, not a screenshot per unit test.

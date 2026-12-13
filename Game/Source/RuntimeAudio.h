#pragma once

#include <memory>

namespace aether::game {

/// Small miniaudio-backed output for menu/game UI feedback. Safe to keep alive
/// across menu and gameplay state changes; audio callback is allocation-free.
class RuntimeAudio {
public:
    RuntimeAudio();
    ~RuntimeAudio();
    RuntimeAudio(const RuntimeAudio&) = delete;
    RuntimeAudio& operator=(const RuntimeAudio&) = delete;

    bool initialize();
    void shutdown();
    void set_gains(float master, float music, float effects);
    void play_ui_click();
    bool available() const;

    // -- continuous gameplay audio -------------------------------------------
    //
    // Three layered loops instead of one-shots: an engine whose tone and level
    // follow load, a track/surface rumble whose brightness follows the ground
    // under the machine, and a thin water wash near standing water. All of it is
    // synthesised in the callback - no assets, no decoding, no buffering - and all
    // of it is written through atomics, so the caller is never blocked and the
    // callback never allocates or locks.
    //
    // Nothing here touches a device unless initialize() succeeded, and the game
    // only calls it while the screen is Playing, so --gameplay-check and
    // --screenshot never open an audio device.

    /// Engine load, 0 (idle) .. 1 (full throttle and working). Sets both pitch and
    /// level: a dozer under load is not just louder, it is slower and harder.
    void set_engine_load(float load);
    /// Ground contact. `surface` is 0 for dry sand, 1 for mud/wet ground, 2 for
    /// standing water; `intensity` is 0..1 (speed and how hard it is working).
    void set_surface_contact(int surface, float intensity);
    /// Distance to the nearest standing water, in metres. Closer is louder.
    void set_water_proximity(float metres);
    /// Fades the whole gameplay bed in/out, so pausing does not leave an engine
    /// running in a menu.
    void set_gameplay_active(bool active);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace aether::game

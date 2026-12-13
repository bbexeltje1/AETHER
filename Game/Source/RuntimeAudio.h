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

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace aether::game

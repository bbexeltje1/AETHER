// miniaudio pulls in <windows.h> on Windows, and that header defines min and
// max as macros unless NOMINMAX is set. Those macros then rewrite std::min and
// std::max below into garbage, which MSVC reports as C2589 '(' illegal token on
// right side of '::'. They must be defined before miniaudio is included, and
// before any standard header that could see the macros.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#include "RuntimeAudio.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace aether::game {

struct RuntimeAudio::Impl {
    ma_device device{};
    std::atomic<float> master_gain{0.8f};
    std::atomic<float> effects_gain{0.75f};
    std::atomic<float> tone_frequency{680.0f};
    std::atomic<unsigned> tone_frames{0};
    float phase = 0.0f; // callback-thread owned

    // Continuous gameplay parameters. Written by the game thread, read by the
    // callback; plain atomics, no locks, no shared mutable structure.
    std::atomic<float> engine_load{0.0f};
    std::atomic<float> surface_intensity{0.0f};
    std::atomic<int> surface_kind{0};   // 0 sand, 1 mud, 2 water
    std::atomic<float> water_proximity{1000.0f};
    std::atomic<float> gameplay_gain{0.0f};  // smoothed towards active ? 1 : 0

    // Callback-thread state for the synth. Never read or written elsewhere.
    float engine_phase = 0.0f;
    float engine_harmonic_phase = 0.0f;
    float rumble_phase = 0.0f;
    float water_phase = 0.0f;
    float engine_level = 0.0f;
    float rumble_level = 0.0f;
    float water_level = 0.0f;
    unsigned noise_state = 0x1234567u;
    bool ready = false;

    /// xorshift: cheap, deterministic, allocation-free, and good enough for the
    /// noise the rumble is built from.
    float noise() {
        noise_state ^= noise_state << 13;
        noise_state ^= noise_state >> 17;
        noise_state ^= noise_state << 5;
        return static_cast<float>(noise_state & 0xFFFFu) / 32768.0f - 1.0f;
    }

    static void data_callback(ma_device* device, void* output, const void*, ma_uint32 frames) {
        auto* self = static_cast<Impl*>(device->pUserData);
        auto* samples = static_cast<float*>(output);
        if (self == nullptr || samples == nullptr) return;
        const unsigned channels = device->playback.channels;
        for (ma_uint32 frame = 0; frame < frames; ++frame) {
            const unsigned left = self->tone_frames.load(std::memory_order_relaxed);
            float sample = 0.0f;
            if (left > 0) {
                const float frequency = self->tone_frequency.load(std::memory_order_relaxed);
                const float gain = self->master_gain.load(std::memory_order_relaxed) *
                                   self->effects_gain.load(std::memory_order_relaxed);
                const float envelope = std::min(1.0f, static_cast<float>(left) / 720.0f);
                sample = std::sin(self->phase) * gain * envelope * 0.10f;
                self->phase += 6.28318530718f * frequency / 48000.0f;
                if (self->phase >= 6.28318530718f) self->phase -= 6.28318530718f;
                self->tone_frames.fetch_sub(1, std::memory_order_relaxed);
            }
            // -- continuous gameplay bed ------------------------------------
            // One-pole smoothing on every parameter, so a sudden load change is a
            // ramp and not a click. The coefficients are per-sample constants of
            // the design, not of the caller's update rate.
            const float target_gameplay = self->gameplay_gain.load(std::memory_order_relaxed);
            const float load = self->engine_load.load(std::memory_order_relaxed);
            const float intensity = self->surface_intensity.load(std::memory_order_relaxed);
            const int kind = self->surface_kind.load(std::memory_order_relaxed);
            const float water_metres = self->water_proximity.load(std::memory_order_relaxed);
            constexpr float kSmoothing = 0.0015f;

            const float engine_target = target_gameplay * (0.035f + 0.075f * load);
            self->engine_level += (engine_target - self->engine_level) * kSmoothing;
            const float rumble_target = target_gameplay * intensity * 0.05f;
            self->rumble_level += (rumble_target - self->rumble_level) * kSmoothing;
            // Water fades out over ~12 m and is silent beyond.
            const float water_falloff = std::clamp(1.0f - water_metres / 12.0f, 0.0f, 1.0f);
            const float water_target = target_gameplay * water_falloff * 0.03f;
            self->water_level += (water_target - self->water_level) * kSmoothing;

            if (self->engine_level > 1e-5f) {
                // Two partials: the firing frequency and its octave. Load pulls the
                // pitch *down* - a loaded diesel lugs - which is the opposite of the
                // intuitive "more throttle, higher note" and is most of what makes
                // it sound like a working machine rather than a moped.
                const float rpm_hz = 46.0f - 16.0f * load;
                self->engine_phase += 6.28318530718f * rpm_hz / 48000.0f;
                if (self->engine_phase >= 6.28318530718f) {
                    self->engine_phase -= 6.28318530718f;
                }
                self->engine_harmonic_phase += 6.28318530718f * rpm_hz * 2.0f / 48000.0f;
                if (self->engine_harmonic_phase >= 6.28318530718f) {
                    self->engine_harmonic_phase -= 6.28318530718f;
                }
                const float engine = std::sin(self->engine_phase) * 0.7f +
                                     std::sin(self->engine_harmonic_phase) * 0.3f;
                sample += engine * self->engine_level;
            }
            if (self->rumble_level > 1e-5f) {
                // Ground contact: filtered noise, brighter and grittier on wet
                // ground, duller on sand, with a splashy band over water.
                self->rumble_phase += 6.28318530718f * (90.0f + 60.0f * intensity) / 48000.0f;
                if (self->rumble_phase >= 6.28318530718f) self->rumble_phase -= 6.28318530718f;
                const float grain = self->noise();
                const float body = std::sin(self->rumble_phase) * 0.5f + grain * 0.5f;
                const float tone = kind == 1 ? 1.35f : (kind == 2 ? 1.7f : 1.0f);
                sample += body * self->rumble_level * tone;
            }
            if (self->water_level > 1e-5f) {
                // A slow wash, not a hiss: this is standing water the machine is
                // near or in, not a waterfall.
                self->water_phase += 6.28318530718f * 0.7f / 48000.0f;
                if (self->water_phase >= 6.28318530718f) self->water_phase -= 6.28318530718f;
                const float wash = std::sin(self->water_phase) * 0.6f + self->noise() * 0.4f;
                sample += wash * self->water_level;
            }
            // The bed is summed in; keep it inside the device range before the
            // one-shot tone would have been the only signal.
            sample = std::clamp(sample, -1.0f, 1.0f);

            for (unsigned channel = 0; channel < channels; ++channel)
                samples[static_cast<size_t>(frame) * channels + channel] = sample;
        }
    }
};

RuntimeAudio::RuntimeAudio() : impl_(std::make_unique<Impl>()) {}
RuntimeAudio::~RuntimeAudio() { shutdown(); }

bool RuntimeAudio::initialize() {
    if (impl_->ready) return true;
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32;
    config.playback.channels = 2;
    config.sampleRate = 48000;
    config.dataCallback = Impl::data_callback;
    config.pUserData = impl_.get();
    if (ma_device_init(nullptr, &config, &impl_->device) != MA_SUCCESS) return false;
    if (ma_device_start(&impl_->device) != MA_SUCCESS) {
        ma_device_uninit(&impl_->device);
        return false;
    }
    impl_->ready = true;
    return true;
}

void RuntimeAudio::shutdown() {
    if (!impl_ || !impl_->ready) return;
    ma_device_uninit(&impl_->device);
    impl_->ready = false;
}

void RuntimeAudio::set_gains(float master, float, float effects) {
    impl_->master_gain.store(std::clamp(master, 0.0f, 1.0f), std::memory_order_relaxed);
    impl_->effects_gain.store(std::clamp(effects, 0.0f, 1.0f), std::memory_order_relaxed);
}

void RuntimeAudio::play_ui_click() {
    if (!impl_->ready) return;
    impl_->tone_frequency.store(720.0f, std::memory_order_relaxed);
    impl_->tone_frames.store(2400, std::memory_order_relaxed); // short 50 ms interface cue
}

void RuntimeAudio::set_engine_load(float load) {
    if (!impl_) return;
    impl_->engine_load.store(std::clamp(load, 0.0f, 1.0f), std::memory_order_relaxed);
}

void RuntimeAudio::set_surface_contact(int surface, float intensity) {
    if (!impl_) return;
    impl_->surface_kind.store(surface < 0 ? 0 : (surface > 2 ? 2 : surface),
                              std::memory_order_relaxed);
    impl_->surface_intensity.store(std::clamp(intensity, 0.0f, 1.0f),
                                   std::memory_order_relaxed);
}

void RuntimeAudio::set_water_proximity(float metres) {
    if (!impl_) return;
    impl_->water_proximity.store(std::clamp(metres, 0.0f, 1000.0f), std::memory_order_relaxed);
}

void RuntimeAudio::set_gameplay_active(bool active) {
    if (!impl_) return;
    impl_->gameplay_gain.store(active ? 1.0f : 0.0f, std::memory_order_relaxed);
}

bool RuntimeAudio::available() const { return impl_ && impl_->ready; }

} // namespace aether::game

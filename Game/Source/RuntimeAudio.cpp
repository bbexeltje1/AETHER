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
    bool ready = false;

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

bool RuntimeAudio::available() const { return impl_ && impl_->ready; }

} // namespace aether::game

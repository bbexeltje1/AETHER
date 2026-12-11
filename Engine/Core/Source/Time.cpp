// AETHER Engine -- timing implementation.
#include <Aether/Core/Time.h>

#include <Aether/Core/Assert.h>

#include <algorithm>

namespace aether {

// ---------------------------------------------------------------------------
// Clock
// ---------------------------------------------------------------------------
Clock::Clock() : start_(std::chrono::steady_clock::now()), lap_(start_) {}

f64 Clock::elapsed_seconds() const {
    const auto now = std::chrono::steady_clock::now();
    return std::chrono::duration<f64>(now - start_).count();
}

f64 Clock::lap_seconds() {
    const auto now = std::chrono::steady_clock::now();
    const f64 dt = std::chrono::duration<f64>(now - lap_).count();
    lap_ = now;
    return dt;
}

void Clock::reset() {
    start_ = std::chrono::steady_clock::now();
    lap_ = start_;
}

// ---------------------------------------------------------------------------
// FrameTimer
// ---------------------------------------------------------------------------
f64 FrameTimer::now_seconds() {
    static const auto origin = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    return std::chrono::duration<f64>(now - origin).count();
}

void FrameTimer::tick() {
    const f64 current = now_seconds();
    f64 delta = current - last_;
    last_ = current;
    if (delta < 0.0) delta = 0.0;                  // defensive: never go backwards
    if (delta > max_delta_) delta = max_delta_;    // clamp hitches
    delta_ = delta;
    smoothed_delta_ = smoothing_ <= 0.0
                          ? delta
                          : smoothed_delta_ + (delta - smoothed_delta_) * smoothing_;
    elapsed_ += delta;
    ++frame_index_;
}

// ---------------------------------------------------------------------------
// FixedStepAccumulator
// ---------------------------------------------------------------------------
void FixedStepAccumulator::set_fixed_dt(f64 dt) {
    AETHER_ASSERT(dt > 0.0);
    fixed_dt_ = dt > 0.0 ? dt : (1.0 / 60.0);
}

void FixedStepAccumulator::add(f64 frame_delta) {
    if (frame_delta <= 0.0) {
        alpha_ = accumulator_ / fixed_dt_;
        return;
    }
    accumulator_ += std::min(frame_delta, max_accumulated_);
    steps_this_frame_ = 0;

    // Guard: if a single frame wants more than max_steps_ steps, drop the excess
    // time instead of death-spiralling (slow motion is preferable to a freeze).
    if (accumulator_ > fixed_dt_ * static_cast<f64>(max_steps_)) {
        accumulator_ = fixed_dt_ * static_cast<f64>(max_steps_);
        ++overruns_;
    }
    alpha_ = accumulator_ / fixed_dt_;
}

bool FixedStepAccumulator::consume_step() {
    if (accumulator_ >= fixed_dt_ && steps_this_frame_ < max_steps_) {
        accumulator_ -= fixed_dt_;
        ++steps_this_frame_;
        ++total_steps_;
        alpha_ = accumulator_ / fixed_dt_;
        steps_last_frame_ = steps_this_frame_;
        return true;
    }
    steps_last_frame_ = steps_this_frame_;
    return false;
}

void FixedStepAccumulator::reset() {
    accumulator_ = 0.0;
    steps_this_frame_ = 0;
    steps_last_frame_ = 0;
    alpha_ = 0.0;
}

}  // namespace aether

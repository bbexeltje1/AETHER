#pragma once
// AETHER Engine -- timing.
//
// Separation that matters for a simulation game:
//   * Clock      -- wall time from the platform, monotonic, seconds as f64.
//   * GameTimer  -- frame delta smoothing + simulation accumulator with a fixed
//                   physics step. Rendering interpolates between physics states.

#include <Aether/Core/Platform.h>

#include <chrono>

namespace aether {

/// Monotonic wall clock.
class Clock {
public:
    Clock();

    /// Seconds elapsed since construction (or last reset()).
    f64 elapsed_seconds() const;
    /// Seconds elapsed since the previous call to lap().
    f64 lap_seconds();

    void reset();

private:
    using time_point = std::chrono::steady_clock::time_point;
    time_point start_;
    time_point lap_;
};

/// Frame delta tracking with smoothing and clamping.
class FrameTimer {
public:
    explicit FrameTimer(f64 smoothing = 0.1) : smoothing_(smoothing), last_(now_seconds()) {}

    void tick();
    /// Raw, clamped frame delta in seconds.
    f64 delta_seconds() const { return delta_; }
    /// Exponentially smoothed frame delta, stable enough for camera work.
    f64 smoothed_delta_seconds() const { return smoothed_delta_; }
    f64 elapsed_seconds() const { return elapsed_; }
    u64 frame_index() const { return frame_index_; }

    void set_max_delta_seconds(f64 max_delta) { max_delta_ = max_delta; }
    f64 max_delta_seconds() const { return max_delta_; }

    static f64 now_seconds();

private:
    f64 smoothing_ = 0.1;
    f64 delta_ = 0.0;
    f64 smoothed_delta_ = 0.0;
    f64 elapsed_ = 0.0;
    f64 max_delta_ = 0.25;  // avoid huge steps after breakpoints / alt-tab
    f64 last_ = 0.0;
    u64 frame_index_ = 0;
};

/// Fixed-timestep accumulator. Usage per frame:
///   accumulator.add(frame_delta);
///   while (accumulator.consume_step()) { world.step(fixed_dt); }
///   const f64 alpha = accumulator.alpha();
class FixedStepAccumulator {
public:
    explicit FixedStepAccumulator(f64 fixed_dt = 1.0 / 60.0,
                                  u32 max_steps_per_frame = 5,
                                  f64 max_accumulated = 0.25)
        : fixed_dt_(fixed_dt),
          max_accumulated_(max_accumulated),
          max_steps_(max_steps_per_frame) {}

    f64 fixed_dt() const { return fixed_dt_; }
    void set_fixed_dt(f64 dt);
    void add(f64 frame_delta);

    /// True (and advances internal interpolation alpha) while a step is owed.
    bool consume_step();
    /// Interpolation factor in [0,1) between the previous and current step.
    f64 alpha() const { return alpha_; }
    u32 steps_last_frame() const { return steps_last_frame_; }
    /// Total simulation steps executed.
    u64 total_steps() const { return total_steps_; }
    /// Number of times the step budget was exhausted (frame hitch indicator).
    u64 overrun_count() const { return overruns_; }

    void reset();

private:
    f64 fixed_dt_;
    f64 accumulator_ = 0.0;
    f64 max_accumulated_;
    u32 max_steps_;
    u32 steps_this_frame_ = 0;
    u32 steps_last_frame_ = 0;
    f64 alpha_ = 0.0;
    u64 total_steps_ = 0;
    u64 overruns_ = 0;
};

}  // namespace aether

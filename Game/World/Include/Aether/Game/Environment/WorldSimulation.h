#pragma once
// AETHER Engine -- world environment simulation (game domain).
//
// Weather is not decoration. Everything here feeds a system that changes
// gameplay:
//
//   * solar_efficiency() -> ElectricalNetwork::set_solar_efficiency()
//   * wind_vector()      -> forces on light props, cable swing, dust particles
//   * dust_density()     -> fog colour/density in the renderer, panel soiling
//   * temperature()      -> machinery efficiency, later player suit drain
//
// The model is a compact, deterministic state machine driven by a seeded PRNG so
// weather history is reproducible from a seed and save/load safe.

#include <Aether/Core/Math.h>
#include <Aether/Core/Platform.h>

#include <string>
#include <vector>

namespace aether::game {

enum class WeatherState : u8 {
    Clear = 0,
    Haze,
    DustStorm,
    SevereStorm,
};

const char* to_string(WeatherState state);
bool parse_weather_state(const std::string& text, WeatherState& out);

/// Time of day on the moon. One in-game day is 20 minutes of real time by
/// default: long enough to matter, short enough to see in a session.
struct TimeOfDay {
    f32 hours = 8.0f;              ///< 0..24
    f32 day_length_minutes = 20.0f;
    bool frozen = false;

    f32 normalized() const { return hours / 24.0f; }
    /// 0 at night, 1 at noon, smooth cosine.
    f32 daylight_factor() const;
    bool is_night() const { return hours < 6.0f || hours > 20.0f; }
    void advance(f32 real_seconds);
    std::string clock_string() const;  ///< "08:30"
};

struct WeatherParameters {
    u64 seed = 0x5EED;
    /// Seconds between weather transitions (scaled by severity).
    f32 min_clear_seconds = 120.0f;
    f32 max_clear_seconds = 300.0f;
    f32 min_storm_seconds = 45.0f;
    f32 max_storm_seconds = 120.0f;
    /// Probability that a storm escalates rather than easing.
    f32 escalation_chance = 0.35f;
    /// Calm-weather wind speed (m/s). Weather raises wind towards
    /// calm_wind_speed + peak_wind_speed; it is never a delta applied to itself.
    f32 calm_wind_speed = 4.0f;
    /// Additional wind speed at full severe-storm intensity (m/s).
    f32 peak_wind_speed = 28.0f;
};

/// Drives weather, wind and atmospheric conditions.
class WorldSimulation {
public:
    explicit WorldSimulation(const WeatherParameters& parameters = {});

    void update(f32 delta_seconds);

    // -- time ---------------------------------------------------------------
    TimeOfDay& time() { return time_; }
    const TimeOfDay& time() const { return time_; }
    void set_time_hours(f32 hours);

    // -- weather ------------------------------------------------------------
    WeatherState weather() const { return weather_; }
    /// 0..1 transition progress towards the current target state.
    f32 transition() const { return transition_; }
    /// 0 (clear) .. 1 (severe storm). Smoothly interpolated, never jumps.
    f32 storm_intensity() const;
    f32 dust_density() const;           ///< 0..1: drives fog + particle count
    f32 visibility_meters() const;      ///< approximate horizontal visibility
    f32 solar_efficiency() const;       ///< 0.15..1: dust + daylight + panel angle
    f32 ambient_temperature_c() const;
    Vec3 wind_vector() const;           ///< world-space wind velocity, m/s
    f32 wind_speed() const;             ///< magnitude, m/s
    Vec3 wind_direction() const;

    /// Test/authoring hook: force a weather state immediately.
    void force_weather(WeatherState state);
    /// Test/authoring hook: clears the random schedule.
    void set_weather_timer(f32 seconds);

    // -- persistence --------------------------------------------------------
    std::string serialize() const;
    bool deserialize(const std::string& text, std::string* error = nullptr);

    struct Stats {
        u32 transitions = 0;
        f32 total_simulated_seconds = 0.0f;
        WeatherState current = WeatherState::Clear;
    };
    Stats stats() const { return stats_; }

private:
    void choose_next_weather();
    void begin_transition(WeatherState target);

    WeatherParameters parameters_;
    TimeOfDay time_;
    WeatherState weather_ = WeatherState::Clear;
    WeatherState previous_weather_ = WeatherState::Clear;
    f32 transition_ = 1.0f;          ///< 0..1 blend from previous to current
    f32 transition_duration_ = 8.0f;
    f32 time_until_change_ = 180.0f;
    f32 wind_angle_radians_ = 0.6f;
    f32 wind_base_speed_ = 4.0f;
    u64 rng_state_ = 0;
    Stats stats_;

    f32 random_f32();
    f32 random_range(f32 min_value, f32 max_value);
};

/// Configuration shared by gameplay systems, loaded from
/// Assets/Config/Aether.World.json. Kept explicit so there are no hidden globals.
struct WorldConfig {
    f32 gravity = kMoonGravity;
    f32 fixed_timestep = 1.0f / 60.0f;
    f32 interaction_reach_m = 3.2f;
    f32 carry_stiffness = 60.0f;
    f32 carry_max_force_n = 400.0f;
    f32 wind_prop_force_scale = 0.35f;
    WeatherParameters weather;
    TimeOfDay time;

    static WorldConfig load(const std::string& path, std::string* error = nullptr);
};

}  // namespace aether::game

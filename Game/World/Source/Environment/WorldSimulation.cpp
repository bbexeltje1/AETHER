// AETHER Engine -- world environment simulation.
#include <Aether/Game/Environment/WorldSimulation.h>

#include <Aether/Core/Config.h>
#include <Aether/Core/Log.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace aether::game {

namespace {

constexpr int kSaveVersion = 1;

f32 smoothstep01(f32 t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// Storm intensity target per weather state.
f32 intensity_of(WeatherState state) {
    switch (state) {
        case WeatherState::Clear:       return 0.0f;
        case WeatherState::Haze:        return 0.25f;
        case WeatherState::DustStorm:   return 0.65f;
        case WeatherState::SevereStorm: return 1.0f;
    }
    return 0.0f;
}

}  // namespace

const char* to_string(WeatherState state) {
    switch (state) {
        case WeatherState::Clear:       return "clear";
        case WeatherState::Haze:        return "haze";
        case WeatherState::DustStorm:   return "dust_storm";
        case WeatherState::SevereStorm: return "severe_storm";
    }
    return "unknown";
}

bool parse_weather_state(const std::string& text, WeatherState& out) {
    if (text == "clear") { out = WeatherState::Clear; return true; }
    if (text == "haze") { out = WeatherState::Haze; return true; }
    if (text == "dust_storm") { out = WeatherState::DustStorm; return true; }
    if (text == "severe_storm") { out = WeatherState::SevereStorm; return true; }
    return false;
}

// ---------------------------------------------------------------------------
// TimeOfDay
// ---------------------------------------------------------------------------
f32 TimeOfDay::daylight_factor() const {
    // Daylight spans 06:00 .. 20:00, so the sun is up for 14 hours. The curve is
    // a half sine over exactly those 14 hours, which puts its peak at the
    // midpoint, 13:00. Remapping the two halves around noon (6 hours before it,
    // 8 after) moves the peak to 12:00 while keeping the curve smooth and 0 at
    // the horizon.
    if (hours < 6.0f || hours > 20.0f) return 0.0f;
    const f32 morning_hours = 6.0f;   // 06:00 -> 12:00
    const f32 evening_hours = 8.0f;   // 12:00 -> 20:00
    f32 u = 0.0f;
    if (hours <= 12.0f) {
        u = 0.5f * ((hours - 6.0f) / morning_hours);
    } else {
        u = 0.5f + 0.5f * ((hours - 12.0f) / evening_hours);
    }
    return std::sin(static_cast<f32>(kPi) * u);
}

void TimeOfDay::advance(f32 real_seconds) {
    if (frozen || real_seconds <= 0.0f || day_length_minutes <= 0.0f) return;
    // A full in-game day (24 h) elapses over `day_length_minutes` of real time.
    // Therefore the number of in-game hour to advance is:
    //     real_seconds * 24 h / (day_length_minutes * 60 s)
    // The previous version divided when it should have multiplied, which made
    // the clock race (and made the weather scheduler look broken).
    const f32 hours_per_real_second = 24.0f / (day_length_minutes * 60.0f);
    hours += real_seconds * hours_per_real_second;
    while (hours >= 24.0f) hours -= 24.0f;
    while (hours < 0.0f) hours += 24.0f;
}

std::string TimeOfDay::clock_string() const {
    const i32 total_minutes = static_cast<i32>(hours * 60.0f) % (24 * 60);
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "%02d:%02d", total_minutes / 60, total_minutes % 60);
    return buffer;
}

// ---------------------------------------------------------------------------
// WorldSimulation
// ---------------------------------------------------------------------------
WorldSimulation::WorldSimulation(const WeatherParameters& parameters)
    : parameters_(parameters), rng_state_(parameters.seed == 0 ? 1 : parameters.seed) {
    time_.hours = 8.0f;
    time_until_change_ = random_range(parameters_.min_clear_seconds,
                                      parameters_.max_clear_seconds);
    wind_base_speed_ = parameters_.calm_wind_speed;
}

f32 WorldSimulation::random_f32() {
    // splitmix64, same generator family as the asset pipeline: deterministic.
    rng_state_ += 0x9E3779B97F4A7C15ull;
    u64 z = rng_state_;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z = z ^ (z >> 31);
    return static_cast<f32>(z >> 40) * (1.0f / 16777216.0f);
}

f32 WorldSimulation::random_range(f32 min_value, f32 max_value) {
    return min_value + (max_value - min_value) * random_f32();
}

void WorldSimulation::set_time_hours(f32 hours) {
    time_.hours = std::clamp(hours, 0.0f, 23.999f);
}

void WorldSimulation::choose_next_weather() {
    const f32 roll = random_f32();
    WeatherState next = WeatherState::Clear;
    if (weather_ == WeatherState::Clear) {
        next = roll < 0.65f ? WeatherState::Clear
                            : (roll < 0.9f ? WeatherState::Haze : WeatherState::DustStorm);
    } else if (weather_ == WeatherState::Haze) {
        next = roll < 0.35f ? WeatherState::Clear
                            : (roll < 0.8f ? WeatherState::Haze : WeatherState::DustStorm);
    } else if (weather_ == WeatherState::DustStorm) {
        next = roll < parameters_.escalation_chance
                   ? WeatherState::SevereStorm
                   : (roll < 0.75f ? WeatherState::Haze : WeatherState::DustStorm);
    } else {  // SevereStorm
        next = roll < 0.7f ? WeatherState::DustStorm : WeatherState::SevereStorm;
    }
    begin_transition(next);
}

void WorldSimulation::begin_transition(WeatherState target) {
    if (target == weather_) {
        time_until_change_ = random_range(parameters_.min_clear_seconds,
                                          parameters_.max_clear_seconds);
        return;
    }
    previous_weather_ = weather_;
    weather_ = target;
    transition_ = 0.0f;
    // Storms arrive quickly and linger; clear weather settles gently.
    const bool escalating = intensity_of(target) > intensity_of(previous_weather_);
    transition_duration_ = escalating ? 6.0f : 14.0f;
    time_until_change_ = intensity_of(target) > 0.3f
                             ? random_range(parameters_.min_storm_seconds,
                                            parameters_.max_storm_seconds)
                             : random_range(parameters_.min_clear_seconds,
                                            parameters_.max_clear_seconds);
    ++stats_.transitions;
    AETHER_INFO("weather") << "transition " << to_string(previous_weather_) << " -> "
                           << to_string(weather_) << " (intensity "
                           << intensity_of(weather_) << ")";
}

void WorldSimulation::force_weather(WeatherState state) {
    begin_transition(state);
    transition_ = 1.0f;
    transition_duration_ = 0.0f;
    stats_.current = state;
}

void WorldSimulation::set_weather_timer(f32 seconds) {
    time_until_change_ = std::max(0.0f, seconds);
}

void WorldSimulation::update(f32 delta_seconds) {
    if (delta_seconds <= 0.0f) return;
    stats_.total_simulated_seconds += delta_seconds;
    time_.advance(delta_seconds);

    // Weather scheduling.
    // Weather scheduling. Each frame decrements the timer; when it expires a new
    // period is chosen. The overshoot (at most one delta on a fixed step) is
    // subtracted from the new period so the schedule does not drift late by a
    // frame on every transition.
    time_until_change_ -= delta_seconds;
    if (time_until_change_ <= 0.0f) {
        const f32 overshoot = -time_until_change_;
        choose_next_weather();
        time_until_change_ = std::max(0.0f, time_until_change_ - overshoot);
    }
    if (transition_ < 1.0f && transition_duration_ > 0.0f) {
        transition_ = std::min(1.0f, transition_ + delta_seconds / transition_duration_);
    } else {
        transition_ = 1.0f;
    }
    stats_.current = weather_;

    // Wind: slowly wandering direction whose speed rises with storm intensity.
    wind_angle_radians_ += delta_seconds * 0.02f * (0.5f + storm_intensity());
    if (wind_angle_radians_ > 6.2831853f) wind_angle_radians_ -= 6.2831853f;
    // The target must be built from the CALM wind parameter. Using the current
    // speed as the base made wind compound every frame -- a one-hour run reached
    // 6 km/s before this was fixed.
    const f32 target_speed =
        parameters_.calm_wind_speed + parameters_.peak_wind_speed * storm_intensity();
    // First-order lag so wind does not teleport between states.
    const f32 response = 1.0f - std::exp(-delta_seconds * 0.35f);
    wind_base_speed_ += (target_speed - wind_base_speed_) * response;
}

f32 WorldSimulation::storm_intensity() const {
    const f32 from = intensity_of(previous_weather_);
    const f32 to = intensity_of(weather_);
    return from + (to - from) * smoothstep01(transition_);
}

f32 WorldSimulation::dust_density() const {
    // Dust also settles slightly at night when the ground cools.
    const f32 intensity = storm_intensity();
    const f32 night_haze = time_.is_night() ? 0.05f : 0.0f;
    return std::clamp(intensity * 0.95f + night_haze, 0.0f, 1.0f);
}

f32 WorldSimulation::visibility_meters() const {
    // Clear moon: very long sight lines. Severe storm: a few dozen metres.
    const f32 clear = 4000.0f;
    const f32 storm = 25.0f;
    return clear + (storm - clear) * std::pow(storm_intensity(), 0.8f);
}

f32 WorldSimulation::solar_efficiency() const {
    // Three multiplicative factors: daylight, dust on the panels, storm shading.
    const f32 daylight = time_.daylight_factor();
    const f32 soiling = 1.0f - 0.55f * dust_density();
    const f32 shading = 1.0f - 0.4f * storm_intensity();
    return std::clamp(daylight * soiling * shading, 0.0f, 1.0f);
}

f32 WorldSimulation::ambient_temperature_c() const {
    // -120 C night to -10 C day, storms cool further by blocking sunlight.
    const f32 day = -120.0f + 110.0f * time_.daylight_factor();
    return day - 15.0f * storm_intensity();
}

f32 WorldSimulation::wind_speed() const { return wind_base_speed_; }

Vec3 WorldSimulation::wind_direction() const {
    return Vec3(std::cos(wind_angle_radians_), 0.0f, std::sin(wind_angle_radians_));
}

Vec3 WorldSimulation::wind_vector() const { return wind_direction() * wind_base_speed_; }

// ---------------------------------------------------------------------------
// Persistence
// ---------------------------------------------------------------------------
std::string WorldSimulation::serialize() const {
    using nlohmann::json;
    json root;
    root["version"] = kSaveVersion;
    root["time_hours"] = time_.hours;
    root["time_frozen"] = time_.frozen;
    root["day_length_minutes"] = time_.day_length_minutes;
    root["weather"] = to_string(weather_);
    root["previous_weather"] = to_string(previous_weather_);
    root["transition"] = transition_;
    root["transition_duration"] = transition_duration_;
    root["time_until_change"] = time_until_change_;
    root["wind_angle"] = wind_angle_radians_;
    root["wind_speed"] = wind_base_speed_;
    root["rng_state"] = rng_state_;
    root["total_seconds"] = stats_.total_simulated_seconds;
    root["transitions"] = stats_.transitions;
    return root.dump();
}

bool WorldSimulation::deserialize(const std::string& text, std::string* error) {
    using nlohmann::json;
    const auto fail = [error](const std::string& reason) {
        if (error != nullptr) *error = reason;
        return false;
    };
    json root;
    try {
        root = json::parse(text);
    } catch (const std::exception& exception) {
        return fail(std::string("weather save is not valid JSON: ") + exception.what());
    }
    const int version = root.value("version", 0);
    if (version != kSaveVersion) {
        return fail("unsupported weather save version " + std::to_string(version));
    }
    WeatherState weather = WeatherState::Clear;
    WeatherState previous = WeatherState::Clear;
    if (!parse_weather_state(root.value("weather", "clear"), weather)) {
        return fail("unknown weather state in save");
    }
    if (!parse_weather_state(root.value("previous_weather", "clear"), previous)) {
        previous = weather;
    }
    time_.hours = std::clamp(root.value("time_hours", 8.0f), 0.0f, 23.999f);
    time_.frozen = root.value("time_frozen", false);
    time_.day_length_minutes = root.value("day_length_minutes", 20.0f);
    weather_ = weather;
    previous_weather_ = previous;
    transition_ = std::clamp(root.value("transition", 1.0f), 0.0f, 1.0f);
    transition_duration_ = root.value("transition_duration", 8.0f);
    time_until_change_ = root.value("time_until_change", 120.0f);
    wind_angle_radians_ = root.value("wind_angle", 0.6f);
    wind_base_speed_ = root.value("wind_speed", 4.0f);
    rng_state_ = root.value("rng_state", parameters_.seed);
    stats_.total_simulated_seconds = root.value("total_seconds", 0.0f);
    stats_.transitions = root.value("transitions", 0u);
    stats_.current = weather_;
    return true;
}

// ---------------------------------------------------------------------------
// WorldConfig
// ---------------------------------------------------------------------------
WorldConfig WorldConfig::load(const std::string& path, std::string* error) {
    WorldConfig config;
    ConfigLoadResult result;
    const Config document = Config::load_from_file(path, &result);
    if (!result.ok) {
        if (error != nullptr) *error = result.error;
        AETHER_WARN("config") << "using built-in world defaults: " << result.error;
        return config;
    }
    if (error != nullptr) error->clear();

    config.gravity = document.get_f32("world.gravity", config.gravity);
    config.fixed_timestep = document.get_f32("world.fixed_timestep", config.fixed_timestep);
    config.interaction_reach_m =
        document.get_f32("player.interaction_reach_m", config.interaction_reach_m);
    config.carry_stiffness =
        document.get_f32("player.carry_stiffness", config.carry_stiffness);
    config.carry_max_force_n =
        document.get_f32("player.carry_max_force_n", config.carry_max_force_n);
    config.wind_prop_force_scale =
        document.get_f32("environment.wind_prop_force_scale", config.wind_prop_force_scale);

    config.weather.seed = static_cast<u64>(
        document.get_i64("environment.weather.seed", static_cast<i64>(config.weather.seed)));
    config.weather.min_clear_seconds = document.get_f32(
        "environment.weather.min_clear_seconds", config.weather.min_clear_seconds);
    config.weather.max_clear_seconds = document.get_f32(
        "environment.weather.max_clear_seconds", config.weather.max_clear_seconds);
    config.weather.min_storm_seconds = document.get_f32(
        "environment.weather.min_storm_seconds", config.weather.min_storm_seconds);
    config.weather.max_storm_seconds = document.get_f32(
        "environment.weather.max_storm_seconds", config.weather.max_storm_seconds);
    config.weather.escalation_chance = document.get_f32(
        "environment.weather.escalation_chance", config.weather.escalation_chance);
    config.weather.calm_wind_speed = document.get_f32(
        "environment.weather.calm_wind_speed", config.weather.calm_wind_speed);
    config.weather.peak_wind_speed = document.get_f32(
        "environment.weather.peak_wind_speed", config.weather.peak_wind_speed);

    config.time.day_length_minutes = document.get_f32(
        "environment.time.day_length_minutes", config.time.day_length_minutes);
    config.time.hours = document.get_f32("environment.time.start_hours", config.time.hours);
    return config;
}

}  // namespace aether::game

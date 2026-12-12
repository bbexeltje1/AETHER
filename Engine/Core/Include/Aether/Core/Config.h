#pragma once
// AETHER Engine -- configuration system.
//
// A Config is a small ordered key/value tree loaded from JSON, with typed
// accessors that report errors instead of throwing. Gameplay tuning (gravity,
// interaction forces, weather, geometry budgets) lives in data files so it can
// be changed without recompilation -- but every accessor falls back to an
// explicit default, so a missing or corrupt file never breaks the build.

#include <Aether/Core/Math.h>
#include <Aether/Core/Platform.h>

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aether {

/// Result of loading a config file. Non-throwing by design.
struct ConfigLoadResult {
    bool ok = false;
    std::string error;       ///< Human readable failure reason (empty on success).
    u32 warnings = 0;        ///< Number of entries that could not be parsed.
};

class Config {
public:
    /// Loads a JSON document from disk. Dotted paths ("simulation.gravity")
    /// address nested objects.
    static Config load_from_file(const std::filesystem::path& path, ConfigLoadResult* result = nullptr);
    /// Parses a JSON document from memory (used by tests and tooling).
    static Config parse(std::string_view json_text, ConfigLoadResult* result = nullptr);

    bool has(std::string_view path) const;
    std::vector<std::string> keys(std::string_view path = {}) const;

    f32 get_f32(std::string_view path, f32 fallback) const;
    f64 get_f64(std::string_view path, f64 fallback) const;
    i32 get_i32(std::string_view path, i32 fallback) const;
    i64 get_i64(std::string_view path, i64 fallback) const;
    bool get_bool(std::string_view path, bool fallback) const;
    std::string get_string(std::string_view path, std::string_view fallback) const;

    Vec3 get_vec3_if_present(std::string_view path, const Vec3& fallback) const;

    /// Sets values (used by tests and by the editor when saving overrides).
    void set_f64(std::string_view path, f64 value);
    void set_string(std::string_view path, std::string_view value);
    void set_bool(std::string_view path, bool value);

    /// Serializes back to JSON text (editor overrides / diagnostics).
    std::string to_json(int indent = 2) const;

    /// Merges `other` into this config; `other` wins on conflicts.
    void merge(const Config& other);

    /// Number of leaf entries (diagnostics/tests).
    usize leaf_count() const { return leaves_.size(); }

private:
    // Flattened storage keeps lookups O(log n) and makes merging trivial.
    struct Leaf {
        std::string text;
        // Original JSON scalar kind so get_* can validate types.
        enum class Kind { Null, Bool, Number, String, Complex } kind = Kind::Null;
    };

    std::map<std::string, Leaf> leaves_;
    mutable u32 parse_warnings_ = 0;

    const Leaf* find(std::string_view path) const;
    void set_leaf(std::string_view path, Leaf leaf);
};

}  // namespace aether

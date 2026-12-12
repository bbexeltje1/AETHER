// AETHER Engine -- configuration implementation.
#include <Aether/Core/Config.h>

#include <Aether/Core/Log.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace aether {

namespace {

using json = nlohmann::json;

}  // namespace

// ---------------------------------------------------------------------------
// Lookup
// ---------------------------------------------------------------------------
const Config::Leaf* Config::find(std::string_view path) const {
    const auto it = leaves_.find(std::string(path));
    return it != leaves_.end() ? &it->second : nullptr;
}

bool Config::has(std::string_view path) const { return find(path) != nullptr; }

std::vector<std::string> Config::keys(std::string_view path) const {
    std::vector<std::string> out;
    const std::string prefix = path.empty() ? std::string{} : std::string(path) + '.';
    for (const auto& [key, leaf] : leaves_) {
        (void)leaf;
        if (key.size() > prefix.size() && key.compare(0, prefix.size(), prefix) == 0) {
            const std::string rest = key.substr(prefix.size());
            const auto dot = rest.find('.');
            const std::string child = dot == std::string::npos ? rest : rest.substr(0, dot);
            if (std::find(out.begin(), out.end(), child) == out.end()) {
                out.push_back(child);
            }
        }
    }
    return out;
}

f32 Config::get_f32(std::string_view path, f32 fallback) const {
    return static_cast<f32>(get_f64(path, static_cast<f64>(fallback)));
}

f64 Config::get_f64(std::string_view path, f64 fallback) const {
    const Leaf* leaf = find(path);
    if (leaf == nullptr) return fallback;
    if (leaf->kind != Leaf::Kind::Number) {
        ++parse_warnings_;
        AETHER_WARN("config") << "value at '" << path << "' is not a number; using default "
                              << fallback;
        return fallback;
    }
    try {
        return std::stod(leaf->text);
    } catch (const std::exception&) {
        ++parse_warnings_;
        return fallback;
    }
}

i32 Config::get_i32(std::string_view path, i32 fallback) const {
    return static_cast<i32>(get_i64(path, static_cast<i64>(fallback)));
}

i64 Config::get_i64(std::string_view path, i64 fallback) const {
    const Leaf* leaf = find(path);
    if (leaf == nullptr) return fallback;
    if (leaf->kind != Leaf::Kind::Number) {
        ++parse_warnings_;
        return fallback;
    }
    try {
        return static_cast<i64>(std::stoll(leaf->text));
    } catch (const std::exception&) {
        try {
            return static_cast<i64>(std::stod(leaf->text));
        } catch (const std::exception&) {
            ++parse_warnings_;
            return fallback;
        }
    }
}

bool Config::get_bool(std::string_view path, bool fallback) const {
    const Leaf* leaf = find(path);
    if (leaf == nullptr) return fallback;
    if (leaf->kind != Leaf::Kind::Bool) {
        ++parse_warnings_;
        return fallback;
    }
    return leaf->text == "true";
}

std::string Config::get_string(std::string_view path, std::string_view fallback) const {
    const Leaf* leaf = find(path);
    if (leaf == nullptr) return std::string(fallback);
    if (leaf->kind != Leaf::Kind::String && leaf->kind != Leaf::Kind::Number &&
        leaf->kind != Leaf::Kind::Bool) {
        ++parse_warnings_;
        return std::string(fallback);
    }
    return leaf->text;
}

Vec3 Config::get_vec3_if_present(std::string_view path, const Vec3& fallback) const {
    const std::string base(path);
    const bool has_x = has(base + ".x");
    const bool has_y = has(base + ".y");
    const bool has_z = has(base + ".z");
    if (!has_x && !has_y && !has_z) return fallback;
    return Vec3{get_f32(base + ".x", fallback.x), get_f32(base + ".y", fallback.y),
                get_f32(base + ".z", fallback.z)};
}

// ---------------------------------------------------------------------------
// Mutation
// ---------------------------------------------------------------------------
void Config::set_leaf(std::string_view path, Leaf leaf) {
    leaves_[std::string(path)] = std::move(leaf);
}

void Config::set_f64(std::string_view path, f64 value) {
    Leaf leaf;
    leaf.kind = Leaf::Kind::Number;
    // Shortest round-trippable representation, no trailing zeros.
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    leaf.text = buffer;
    set_leaf(path, std::move(leaf));
}

void Config::set_string(std::string_view path, std::string_view value) {
    Leaf leaf;
    leaf.kind = Leaf::Kind::String;
    leaf.text = std::string(value);
    set_leaf(path, std::move(leaf));
}

void Config::set_bool(std::string_view path, bool value) {
    Leaf leaf;
    leaf.kind = Leaf::Kind::Bool;
    leaf.text = value ? "true" : "false";
    set_leaf(path, std::move(leaf));
}

void Config::merge(const Config& other) {
    for (const auto& [key, leaf] : other.leaves_) {
        leaves_[key] = leaf;
    }
}

// ---------------------------------------------------------------------------
// Parsing
// ---------------------------------------------------------------------------
namespace {

/// Walks a parsed JSON tree and pushes every leaf into a flat map using a
/// callback so Config's private storage stays private.
template <typename OnLeaf>
void walk_json(const nlohmann::json& node, const std::string& prefix, OnLeaf&& on_leaf) {
    using Kind = int;
    constexpr Kind kNull = 0, kBool = 1, kNumber = 2, kString = 3, kComplex = 4;

    if (node.is_object()) {
        for (auto it = node.begin(); it != node.end(); ++it) {
            const std::string key = prefix.empty() ? it.key() : prefix + "." + it.key();
            walk_json(it.value(), key, on_leaf);
        }
        return;
    }
    if (node.is_array()) {
        // Arrays are kept as compact JSON strings; specific systems (e.g. the
        // outpost layout) parse them explicitly. Scalars inside arrays are also
        // addressable as "key.0", "key.1" so simple lists work via get_f32.
        for (usize i = 0; i < node.size(); ++i) {
            const std::string key =
                prefix.empty() ? std::to_string(i) : prefix + "." + std::to_string(i);
            const auto& element = node[i];
            if (element.is_object() || element.is_array()) {
                walk_json(element, key, on_leaf);
            } else {
                on_leaf(key, element, element.is_boolean()   ? kBool
                                     : element.is_number()   ? kNumber
                                     : element.is_string()   ? kString
                                                             : kNull);
            }
        }
        on_leaf(prefix + ".__array_count", nlohmann::json(node.size()), kNumber);
        return;
    }

    const Kind kind = node.is_null()      ? kNull
                      : node.is_boolean() ? kBool
                      : node.is_number()  ? kNumber
                      : node.is_string()  ? kString
                                          : kComplex;
    on_leaf(prefix, node, kind);
}

}  // namespace

Config Config::parse(std::string_view json_text, ConfigLoadResult* result) {
    Config config;
    ConfigLoadResult local;
    try {
        json document = json::parse(json_text);
        if (!document.is_object()) {
            local.error = "configuration root must be a JSON object";
            if (result != nullptr) *result = local;
            return config;
        }
        walk_json(document, std::string{},
                  [&config](const std::string& key, const nlohmann::json& value, int kind) {
                      Leaf leaf;
                      leaf.kind = static_cast<Leaf::Kind>(kind == 0   ? Leaf::Kind::Null
                                                          : kind == 1 ? Leaf::Kind::Bool
                                                          : kind == 2 ? Leaf::Kind::Number
                                                          : kind == 3 ? Leaf::Kind::String
                                                                      : Leaf::Kind::Complex);
                      if (value.is_string()) {
                          leaf.text = value.get<std::string>();
                      } else if (value.is_boolean()) {
                          leaf.text = value.get<bool>() ? "true" : "false";
                      } else if (value.is_number()) {
                          leaf.text = value.dump();
                      } else {
                          leaf.text = value.dump();
                      }
                      config.set_leaf(key, std::move(leaf));
                  });
        local.ok = true;
        local.warnings = 0;
    } catch (const json::parse_error& error) {
        local.error = std::string("JSON parse error: ") + error.what();
    } catch (const std::exception& error) {
        local.error = std::string("configuration error: ") + error.what();
    }
    if (result != nullptr) *result = local;
    return config;
}

Config Config::load_from_file(const std::filesystem::path& path, ConfigLoadResult* result) {
    ConfigLoadResult local;
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        local.error = "cannot open configuration file: " + path.string();
        if (result != nullptr) *result = local;
        return Config{};
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    Config config = parse(buffer.str(), result);
    if (result != nullptr && result->ok) {
        result->warnings = config.parse_warnings_;
    }
    return config;
}

std::string Config::to_json(int indent) const {
    json root = json::object();
    for (const auto& [path, leaf] : leaves_) {
        if (path.find(".__array_count") != std::string::npos) continue;
        json* cursor = &root;
        usize start = 0;
        while (true) {
            const usize dot = path.find('.', start);
            const std::string key = path.substr(start, dot == std::string::npos ? std::string::npos
                                                                               : dot - start);
            if (dot == std::string::npos) {
                switch (leaf.kind) {
                    case Leaf::Kind::Bool:   (*cursor)[key] = leaf.text == "true"; break;
                    case Leaf::Kind::Number: {
                        try {
                            (*cursor)[key] = std::stod(leaf.text);
                        } catch (const std::exception&) {
                            (*cursor)[key] = leaf.text;
                        }
                        break;
                    }
                    case Leaf::Kind::String: (*cursor)[key] = leaf.text; break;
                    default:                 (*cursor)[key] = leaf.text; break;
                }
                break;
            }
            cursor = &(*cursor)[key];
            start = dot + 1;
        }
    }
    return root.dump(indent);
}

}  // namespace aether

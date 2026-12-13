// =============================================================================
// AETHER SCM core, adapted from Project Chrono's SCMTerrain per-node contact
// update. Upstream: https://github.com/projectchrono/chrono
// Pinned revision: 533f967ce21fb6add1f319c5125793c3596b3eb4
// Copyright (c) 2016, Project Chrono Development Team.
// BSD 3-Clause terms: ThirdParty/Notices/CHRONO_SCM_NOTICE.txt
// =============================================================================
#include <Aether/Game/Terrain/ScmSoil.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace aether::game {
namespace {
bool finite_vec3(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
bool finite_node(const ScmNodeState& n) {
    return std::isfinite(n.initial_surface_m) && std::isfinite(n.current_surface_m) &&
        finite_vec3(n.initial_normal) && std::isfinite(n.hit_level_m) &&
        std::isfinite(n.sinkage_m) && std::isfinite(n.plastic_sinkage_m) &&
        std::isfinite(n.elastic_sinkage_m) && std::isfinite(n.shear_displacement_m) &&
        std::isfinite(n.yield_pressure_pa) && std::isfinite(n.normal_pressure_pa) &&
        std::isfinite(n.shear_stress_pa) && std::isfinite(n.plastic_flow_m_per_s);
}
} // namespace

f32 ScmNodeSolver::bekker_sinkage_for_pressure_m(
    const SoilMaterialProperties& material, f32 patch_oob, f32 pressure) {
    if (!is_valid_soil_material(material) || !std::isfinite(patch_oob) ||
        !std::isfinite(pressure) || patch_oob < 0.0f || pressure < 0.0f)
        return std::numeric_limits<f32>::quiet_NaN();
    if (pressure == 0.0f) return 0.0f;
    const f32 coefficient = patch_oob * material.bekker_kc_pa_m_power_1_minus_n +
                            material.bekker_kphi_pa_per_m_power_n;
    if (!std::isfinite(coefficient) || coefficient <= 0.0f)
        return std::numeric_limits<f32>::quiet_NaN();
    const f32 sinkage = std::pow(pressure / coefficient,
                                 1.0f / material.bekker_exponent_n);
    return std::isfinite(sinkage) ? sinkage :
        std::numeric_limits<f32>::quiet_NaN();
}

bool ScmNodeSolver::step(ScmNodeState& node, const SoilMaterialProperties& material,
                         const ScmContactInput& in, const Vec3& node_position_world,
                         ScmContactResult& result) {
    result = {};
    if (!is_valid_soil_material(material) || !finite_node(node) ||
        !finite_vec3(node_position_world) || !finite_vec3(in.hit_point_world) ||
        !finite_vec3(in.contact_velocity_world) || !finite_vec3(in.body_com_world) ||
        !std::isfinite(in.fixed_step_seconds) || in.fixed_step_seconds <= 0.0f ||
        !std::isfinite(in.patch_oob_m_inv) || in.patch_oob_m_inv < 0.0f ||
        !std::isfinite(in.node_area_m2) || in.node_area_m2 <= 0.0f ||
        !std::isfinite(in.damping_pa_s_per_m) || in.damping_pa_s_per_m < 0.0f ||
        !std::isfinite(in.moisture_fraction) || in.moisture_fraction < 0.0f ||
        in.moisture_fraction > 1.0f || node.shear_displacement_m < 0.0f ||
        node.yield_pressure_pa < 0.0f)
        return false;

    const f32 normal_len_sq = glm::dot(node.initial_normal, node.initial_normal);
    if (!std::isfinite(normal_len_sq) || normal_len_sq < 1.0e-8f) return false;
    const Vec3 normal = node.initial_normal / std::sqrt(normal_len_sq);
    if (normal.y <= 1.0e-4f) return false;

    // Chrono's p_hit_offset = cos(normal, vertical) * vertical penetration.
    // AETHER is Y-up, so the vertical projection uses normal.y.
    const f32 penetration = normal.y * (node.initial_surface_m - in.hit_point_world.y);
    if (!std::isfinite(penetration)) return false;

    ScmNodeState next = node;
    // These are per-step outputs in Chrono SCM; shear displacement, plastic
    // sinkage, and yield pressure are the persistent history variables.
    next.normal_pressure_pa = 0.0f;
    next.shear_stress_pa = 0.0f;
    next.plastic_flow_m_per_s = 0.0f;
    if (penetration < 0.0f) {
        node = next;
        return true;
    }

    // Elastic trial pressure and unilateral contact.
    f32 sigma = material.elastic_stiffness_pa_per_m *
                (penetration - next.plastic_sinkage_m);
    if (!std::isfinite(sigma)) return false;
    if (sigma < 0.0f) {
        node = next;
        return true;
    }

    const f32 normal_velocity = glm::dot(in.contact_velocity_world, normal);
    const Vec3 tangent_velocity = in.contact_velocity_world - normal_velocity * normal;
    const f32 tangent_speed = glm::length(tangent_velocity);
    if (!std::isfinite(normal_velocity) || !std::isfinite(tangent_speed)) return false;
    const Vec3 tangent_direction =
        tangent_speed > 1.0e-7f ? -tangent_velocity / tangent_speed : Vec3{0.0f};

    const f32 shear_displacement =
        next.shear_displacement_m + tangent_speed * in.fixed_step_seconds;
    if (!std::isfinite(shear_displacement)) return false;

    f32 yield_pressure = next.yield_pressure_pa;
    f32 plastic_sinkage = next.plastic_sinkage_m;
    f32 plastic_flow = 0.0f;
    if (sigma > yield_pressure) {
        // Chrono SCM: (patch perimeter/(2*area) * Kc + Kphi) * sinkage^n.
        const f32 bekker = (in.patch_oob_m_inv *
            material.bekker_kc_pa_m_power_1_minus_n +
            material.bekker_kphi_pa_per_m_power_n) *
            std::pow(penetration, material.bekker_exponent_n);
        if (!std::isfinite(bekker)) return false;
        sigma = bekker;
        yield_pressure = sigma;
        const f32 old_plastic = plastic_sinkage;
        plastic_sinkage = penetration -
            sigma / material.elastic_stiffness_pa_per_m;
        plastic_flow = (plastic_sinkage - old_plastic) / in.fixed_step_seconds;
    }

    const f32 elastic_sinkage = penetration - plastic_sinkage;
    // Preserve Chrono's order: compressive velocity damping follows plastic yield.
    sigma += -normal_velocity * in.damping_pa_s_per_m;

    const f32 friction_angle = std::clamp(
        material.internal_friction_angle_rad -
            material.moisture_friction_reduction_rad * in.moisture_fraction,
        0.0f, 1.5707863f);
    const f32 mu = std::tan(friction_angle);
    const f32 cohesion = material.cohesion_pa *
        (1.0f - material.moisture_cohesion_reduction * in.moisture_fraction);
    const f32 tau_max = cohesion + sigma * mu;
    const f32 tau = tau_max *
        (1.0f - std::exp(-shear_displacement / material.janosi_hanamoto_k_m));
    const f32 current_surface = node.initial_surface_m - penetration / normal.y;

    if (!std::isfinite(yield_pressure) || !std::isfinite(plastic_sinkage) ||
        !std::isfinite(plastic_flow) || !std::isfinite(elastic_sinkage) ||
        !std::isfinite(sigma) || !std::isfinite(tau_max) || !std::isfinite(tau) ||
        !std::isfinite(current_surface))
        return false;

    next.hit_level_m = in.hit_point_world.y;
    next.sinkage_m = penetration;
    next.shear_displacement_m = shear_displacement;
    next.yield_pressure_pa = yield_pressure;
    next.plastic_sinkage_m = plastic_sinkage;
    next.elastic_sinkage_m = elastic_sinkage;
    next.plastic_flow_m_per_s = plastic_flow;
    next.normal_pressure_pa = sigma;
    next.shear_stress_pa = tau;
    next.current_surface_m = current_surface;

    const Vec3 force = normal * (in.node_area_m2 * sigma) +
                       tangent_direction * (in.node_area_m2 * tau);
    const Vec3 torque = glm::cross(node_position_world - in.body_com_world, force);
    if (!finite_vec3(force) || !finite_vec3(torque)) return false;

    node = next;
    result.active = true;
    result.penetration_m = penetration;
    result.normal_pressure_pa = sigma;
    result.shear_stress_pa = tau;
    result.force_world = force;
    result.torque_about_com_world = torque;
    return true;
}


std::vector<ScmContactPatch> ScmNodeSolver::build_contact_patches(
    const std::vector<ScmGridCoord>& hit_nodes, f32 spacing) {
    std::vector<ScmContactPatch> patches;
    if (hit_nodes.empty() || !std::isfinite(spacing) || spacing <= 0.0f)
        return patches;

    std::vector<ScmGridCoord> coords = hit_nodes;
    const auto coord_less = [](const ScmGridCoord& a, const ScmGridCoord& b) {
        return a.z < b.z || (a.z == b.z && a.x < b.x);
    };
    std::sort(coords.begin(), coords.end(), coord_less);
    coords.erase(std::unique(coords.begin(), coords.end()), coords.end());

    const auto key = [](std::int32_t x, std::int32_t z) {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32) |
               static_cast<std::uint32_t>(z);
    };
    std::unordered_map<std::uint64_t, std::size_t> lookup;
    lookup.reserve(coords.size());
    for (std::size_t i = 0; i < coords.size(); ++i)
        lookup.emplace(key(coords[i].x, coords[i].z), i);

    std::vector<std::uint8_t> visited(coords.size(), 0);
    std::vector<std::size_t> queue;
    queue.reserve(coords.size());

    struct Point { double x; double z; };
    const auto cross = [](const Point& a, const Point& b, const Point& c) {
        return (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);
    };

    for (std::size_t seed = 0; seed < coords.size(); ++seed) {
        if (visited[seed]) continue;
        ScmContactPatch patch;
        queue.clear();
        queue.push_back(seed);
        visited[seed] = 1;

        for (std::size_t head = 0; head < queue.size(); ++head) {
            const ScmGridCoord current = coords[queue[head]];
            patch.nodes.push_back(current);
            constexpr std::int32_t offsets[4][2] = {
                {-1, 0}, {1, 0}, {0, -1}, {0, 1}};
            for (const auto& offset : offsets) {
                const std::int64_t nx = static_cast<std::int64_t>(current.x) + offset[0];
                const std::int64_t nz = static_cast<std::int64_t>(current.z) + offset[1];
                if (nx < std::numeric_limits<std::int32_t>::min() ||
                    nx > std::numeric_limits<std::int32_t>::max() ||
                    nz < std::numeric_limits<std::int32_t>::min() ||
                    nz > std::numeric_limits<std::int32_t>::max())
                    continue;
                const auto it = lookup.find(key(static_cast<std::int32_t>(nx),
                                                 static_cast<std::int32_t>(nz)));
                if (it == lookup.end() || visited[it->second]) continue;
                visited[it->second] = 1;
                queue.push_back(it->second);
            }
        }

        std::vector<Point> points;
        points.reserve(patch.nodes.size());
        for (const ScmGridCoord& node : patch.nodes)
            points.push_back({static_cast<double>(node.x) * spacing,
                              static_cast<double>(node.z) * spacing});
        std::sort(points.begin(), points.end(), [](const Point& a, const Point& b) {
            return a.x < b.x || (a.x == b.x && a.z < b.z);
        });

        std::vector<Point> hull(points.size() * 2);
        std::size_t hull_size = 0;
        for (const Point& point : points) {
            while (hull_size >= 2 &&
                   cross(hull[hull_size - 2], hull[hull_size - 1], point) <= 0.0)
                --hull_size;
            hull[hull_size++] = point;
        }
        const std::size_t upper_start = hull_size + 1;
        for (std::size_t i = points.size(); i > 1; --i) {
            const Point& point = points[i - 2];
            while (hull_size >= upper_start &&
                   cross(hull[hull_size - 2], hull[hull_size - 1], point) <= 0.0)
                --hull_size;
            hull[hull_size++] = point;
        }
        if (hull_size > 1) --hull_size;

        double twice_area = 0.0;
        double perimeter = 0.0;
        if (hull_size >= 2) {
            for (std::size_t i = 0; i < hull_size; ++i) {
                const Point& a = hull[i];
                const Point& b = hull[(i + 1) % hull_size];
                twice_area += a.x * b.z - b.x * a.z;
                const double dx = b.x - a.x;
                const double dz = b.z - a.z;
                perimeter += std::sqrt(dx * dx + dz * dz);
            }
        }
        const double area = std::abs(twice_area) * 0.5;
        patch.area_m2 = static_cast<f32>(area);
        patch.perimeter_m = static_cast<f32>(perimeter);
        if (area >= 1.0e-6)
            patch.oob_m_inv = static_cast<f32>(perimeter / (2.0 * area));
        patches.push_back(std::move(patch));
    }
    return patches;
}

ScmSoilGrid::ScmSoilGrid(f32 spacing) : grid_spacing_m_(spacing) {
    if (!std::isfinite(grid_spacing_m_) || grid_spacing_m_ <= 0.0f)
        grid_spacing_m_ = 0.0f;
}
std::int32_t ScmSoilGrid::floor_tile(std::int32_t c) {
    std::int32_t q = c / kTileSide;
    if (c % kTileSide < 0) --q;
    return q;
}
std::uint64_t ScmSoilGrid::tile_key(std::int32_t x, std::int32_t z) {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32) |
           static_cast<std::uint32_t>(z);
}
std::size_t ScmSoilGrid::local_index(std::int32_t x, std::int32_t z,
                                     std::int32_t tx, std::int32_t tz) {
    const auto lx = static_cast<std::uint32_t>(x - tx * kTileSide);
    const auto lz = static_cast<std::uint32_t>(z - tz * kTileSide);
    return static_cast<std::size_t>(lz * kTileSide + lx);
}
ScmNodeState* ScmSoilGrid::find(std::int32_t x, std::int32_t z) {
    const auto tx = floor_tile(x), tz = floor_tile(z);
    const auto it = tiles_.find(tile_key(tx, tz));
    if (it == tiles_.end()) return nullptr;
    const auto index = local_index(x, z, tx, tz);
    return it->second.occupied.test(index) ? &it->second.nodes[index] : nullptr;
}
const ScmNodeState* ScmSoilGrid::find(std::int32_t x, std::int32_t z) const {
    const auto tx = floor_tile(x), tz = floor_tile(z);
    const auto it = tiles_.find(tile_key(tx, tz));
    if (it == tiles_.end()) return nullptr;
    const auto index = local_index(x, z, tx, tz);
    return it->second.occupied.test(index) ? &it->second.nodes[index] : nullptr;
}
ScmNodeState* ScmSoilGrid::get_or_create(std::int32_t x, std::int32_t z,
                                         f32 initial_surface, SoilMaterialId material_id,
                                         const Vec3& initial_normal) {
    if (!is_valid() || !std::isfinite(initial_surface) || !finite_vec3(initial_normal))
        return nullptr;
    const f32 len_sq = glm::dot(initial_normal, initial_normal);
    if (!std::isfinite(len_sq) || len_sq < 1.0e-8f) return nullptr;
    const auto tx = floor_tile(x), tz = floor_tile(z);
    Tile& tile = tiles_[tile_key(tx, tz)];
    const auto index = local_index(x, z, tx, tz);
    if (!tile.occupied.test(index)) {
        ScmNodeState node;
        node.material_id = material_id;
        node.initial_surface_m = initial_surface;
        node.current_surface_m = initial_surface;
        node.initial_normal = initial_normal / std::sqrt(len_sq);
        tile.nodes[index] = node;
        tile.occupied.set(index);
        ++node_count_;
    } else {
        tile.nodes[index].material_id = material_id;
    }
    return &tile.nodes[index];
}
void ScmSoilGrid::clear() {
    tiles_.clear();
    node_count_ = 0;
}
} // namespace aether::game

#include <Aether/Game/Terrain/Terrain.h>

#include <algorithm>
#include <cmath>

// Shallow water and soil moisture on the terrain height field.
//
// The model is deliberately small. Water is a depth per vertex; the flow pass
// moves water from a vertex to its four neighbours in proportion to the excess
// of its free surface over theirs, which is the same thing as flowing downhill
// but also pools correctly in a basin with no outlet. Inflow is limited so a
// pass can never move more than a fraction of what a vertex holds, which is what
// keeps an explicit scheme stable, and the whole thing runs at a few hertz on 64
// chunks of 17x17 vertices - it is not, and does not need to be, a fluid solver.
//
// Everything is double buffered. A pass reads a snapshot and writes the live
// field, so the result cannot depend on chunk iteration order - the same bug the
// height field had to be fixed for, where two chunks sharing a border disagreed
// about that border.

namespace aether::game {
namespace {

/// Fraction of the excess a vertex may pass on in one pass. Below 0.25 the
/// explicit scheme cannot oscillate; 0.22 lets a trench fill in a few seconds.
constexpr f32 kFlowRate = 0.22f;
/// Water absorbed by the soil per pass, as a fraction of the standing depth.
constexpr f32 kInfiltrationRate = 0.06f;
/// Moisture a fully wet soil wants to reach.
constexpr f32 kSaturationMoisture = 1.0f;
/// Drying rate per pass for exposed soil.
constexpr f32 kDryingRate = 0.02f;

f32 chunk_origin_x(const TerrainChunk& chunk, f32 cell_size) {
    return static_cast<f32>(chunk.chunk_x() * chunk.resolution()) * cell_size;
}
f32 chunk_origin_z(const TerrainChunk& chunk, f32 cell_size) {
    return static_cast<f32>(chunk.chunk_z() * chunk.resolution()) * cell_size;
}

}  // namespace

f32 Terrain::add_water(const Vec3& center, f32 radius, f32 volume) {
    if (!(radius > 0.0f) || !(volume > 0.0f) || !std::isfinite(volume) ||
        !std::isfinite(center.x) || !std::isfinite(center.z)) {
        return 0.0f;
    }
    // Distribute over the disc by the same smooth falloff a terrain brush uses,
    // then express the result as a depth. Weighting per vertex rather than per
    // cell keeps the total exact: the last vertex takes the remainder.
    const f32 cell_area = settings_.cell_size * settings_.cell_size;
    struct Target {
        TerrainChunk* chunk;
        u32 x;
        u32 z;
        f32 weight;
    };
    std::vector<Target> targets;
    f32 total_weight = 0.0f;
    for (TerrainChunk& chunk : chunks_) {
        const f32 ox = chunk_origin_x(chunk, settings_.cell_size);
        const f32 oz = chunk_origin_z(chunk, settings_.cell_size);
        const u32 size = chunk.resolution() + 1;
        for (u32 z = 0; z < size; ++z) {
            for (u32 x = 0; x < size; ++x) {
                const f32 wx = ox + static_cast<f32>(x) * settings_.cell_size;
                const f32 wz = oz + static_cast<f32>(z) * settings_.cell_size;
                const f32 dx = wx - center.x;
                const f32 dz = wz - center.z;
                const f32 distance_squared = dx * dx + dz * dz;
                if (distance_squared > radius * radius) continue;
                const f32 weight = 1.0f - distance_squared / (radius * radius);
                if (weight <= 0.0f) continue;
                targets.push_back({&chunk, x, z, weight});
                total_weight += weight;
            }
        }
    }
    if (targets.empty() || total_weight <= 0.0f) return 0.0f;
    f32 remaining = volume;
    for (usize i = 0; i < targets.size(); ++i) {
        Target& target = targets[i];
        const f32 share = (i + 1 == targets.size())
                              ? remaining
                              : volume * target.weight / total_weight;
        const f32 depth = share / cell_area;
        target.chunk->set_water_at(target.x, target.z,
                                   target.chunk->water_at(target.x, target.z) + depth);
        remaining = std::max(0.0f, remaining - share);
    }
    water_dirty_ = true;
    return volume - remaining;
}

f32 Terrain::total_water_volume() const {
    const f32 cell_area = settings_.cell_size * settings_.cell_size;
    f32 total = 0.0f;
    for (const TerrainChunk& chunk : chunks_) {
        for (const f32 depth : chunk.water()) total += depth * cell_area;
    }
    return total;
}

f32 Terrain::water_depth_at(f32 world_x, f32 world_z) const {
    if (!contains(world_x, world_z)) return 0.0f;
    const TerrainChunk* chunk = chunk_at_world(world_x, world_z);
    if (chunk == nullptr) return 0.0f;
    const f32 cell = settings_.cell_size;
    const f32 ox = chunk_origin_x(*chunk, cell);
    const f32 oz = chunk_origin_z(*chunk, cell);
    const f32 fx = std::clamp((world_x - ox) / cell, 0.0f, static_cast<f32>(chunk->resolution()));
    const f32 fz = std::clamp((world_z - oz) / cell, 0.0f, static_cast<f32>(chunk->resolution()));
    const u32 x0 = static_cast<u32>(fx);
    const u32 z0 = static_cast<u32>(fz);
    const u32 x1 = std::min(x0 + 1, chunk->resolution());
    const u32 z1 = std::min(z0 + 1, chunk->resolution());
    const f32 tx = fx - static_cast<f32>(x0);
    const f32 tz = fz - static_cast<f32>(z0);
    const f32 a = chunk->water_at(x0, z0) * (1.0f - tx) + chunk->water_at(x1, z0) * tx;
    const f32 b = chunk->water_at(x0, z1) * (1.0f - tx) + chunk->water_at(x1, z1) * tx;
    return a * (1.0f - tz) + b * tz;
}

f32 Terrain::moisture_at(f32 world_x, f32 world_z) const {
    if (!contains(world_x, world_z)) return 0.0f;
    const TerrainChunk* chunk = chunk_at_world(world_x, world_z);
    if (chunk == nullptr) return 0.0f;
    const f32 cell = settings_.cell_size;
    const f32 fx = std::clamp((world_x - chunk_origin_x(*chunk, cell)) / cell, 0.0f,
                              static_cast<f32>(chunk->resolution()));
    const f32 fz = std::clamp((world_z - chunk_origin_z(*chunk, cell)) / cell, 0.0f,
                              static_cast<f32>(chunk->resolution()));
    const u32 x0 = static_cast<u32>(fx);
    const u32 z0 = static_cast<u32>(fz);
    const u32 x1 = std::min(x0 + 1, chunk->resolution());
    const u32 z1 = std::min(z0 + 1, chunk->resolution());
    const f32 tx = fx - static_cast<f32>(x0);
    const f32 tz = fz - static_cast<f32>(z0);
    const f32 a = chunk->moisture_at(x0, z0) * (1.0f - tx) + chunk->moisture_at(x1, z0) * tx;
    const f32 b = chunk->moisture_at(x0, z1) * (1.0f - tx) + chunk->moisture_at(x1, z1) * tx;
    return a * (1.0f - tz) + b * tz;
}

f32 Terrain::water_surface_at(f32 world_x, f32 world_z) const {
    const f32 depth = water_depth_at(world_x, world_z);
    if (depth <= kMinWaterDepth) return std::nanf("");
    return height_at_world(world_x, world_z) + depth;
}

bool Terrain::consume_water_dirty() {
    const bool dirty = water_dirty_;
    water_dirty_ = false;
    return dirty;
}

u32 Terrain::update_water(f32 delta_seconds, u32 steps) {
    if (!(delta_seconds > 0.0f) || !std::isfinite(delta_seconds) || steps == 0) return 0;
    // dt enters only as how far along the pass runs: the flow rate is a fraction
    // of the excess per unit of simulated time, so results do not depend on the
    // frame rate the caller happens to run at.
    const f32 flow = std::clamp(kFlowRate * delta_seconds, 0.0f, 0.45f);
    const f32 infiltration = std::clamp(kInfiltrationRate * delta_seconds, 0.0f, 0.4f);
    const f32 drying = std::clamp(kDryingRate * delta_seconds, 0.0f, 0.2f);
    u32 changed_chunks = 0;

    for (u32 step = 0; step < steps; ++step) {
        // Snapshot the field, so the pass reads stable water levels the way the
        // height relaxation reads a snapshot of the heights.
        usize total = 0;
        for (const TerrainChunk& chunk : chunks_) total += chunk.water().size();
        water_scratch_.assign(total, 0.0f);
        usize offset = 0;
        for (const TerrainChunk& chunk : chunks_) {
            std::copy(chunk.water().begin(), chunk.water().end(), water_scratch_.begin() + offset);
            offset += chunk.water().size();
        }

        usize chunk_offset = 0;
        for (TerrainChunk& chunk : chunks_) {
            const u32 size = chunk.resolution() + 1;
            bool changed = false;
            for (u32 z = 0; z < size; ++z) {
                for (u32 x = 0; x < size; ++x) {
                    const usize index = chunk_offset + static_cast<usize>(z) * size + x;
                    const f32 depth = water_scratch_[index];
                    const f32 ground = chunk.height_at(x, z);
                    if (depth > kMinWaterDepth) {
                        const f32 surface = ground + depth;
                        // Flow down the surface gradient. Only *outflow* is summed
                        // here; every vertex does the same, so water is moved
                        // twice (once out of a, once into b) and the total is
                        // conserved exactly because the two amounts are equal.
                        f32 outflow = 0.0f;
                        const i32 dx[4] = {-1, 1, 0, 0};
                        const i32 dz[4] = {0, 0, -1, 1};
                        for (u32 n = 0; n < 4; ++n) {
                            const i32 nx = static_cast<i32>(x) + dx[n];
                            const i32 nz = static_cast<i32>(z) + dz[n];
                            if (nx < 0 || nz < 0 || nx >= static_cast<i32>(size) ||
                                nz >= static_cast<i32>(size)) {
                                // World border: water leaves the map.
                                outflow += depth * flow * 0.25f;
                                continue;
                            }
                            const usize nindex =
                                chunk_offset + static_cast<usize>(nz) * size + static_cast<usize>(nx);
                            const f32 n_depth = water_scratch_[nindex];
                            const f32 n_surface = chunk.height_at(nx, nz) + n_depth;
                            const f32 excess = surface - n_surface;
                            if (excess <= 0.0f) continue;
                            const f32 amount = excess * flow * 0.25f;
                            outflow += amount;
                        }
                        // Never pass on more than half of what is standing, so a
                        // shallow film cannot be driven negative by its own
                        // outflow and the scheme stays monotone.
                        // A trench only fills while the water table is above its
                        // floor, and a puddle in the open drains to a film and
                        // stops. Without a floor every film spreads thinner and
                        // thinner across the whole basin and no water ever stands.
                        const f32 standings = depth > kMinWaterDepth ? outflow : 0.0f;
                        const f32 limited = std::min(standings, depth * 0.5f);
                        const f32 scale = outflow > 0.0f ? limited / outflow : 0.0f;
                        const f32 remaining_depth = depth - limited;
                        chunk.set_water_at(x, z, remaining_depth);
                        if (std::abs(remaining_depth - depth) > 1e-6f) changed = true;

                        // Push the same amounts into the neighbours.
                        if (scale > 0.0f) {
                            for (u32 n = 0; n < 4; ++n) {
                                const i32 nx = static_cast<i32>(x) + dx[n];
                                const i32 nz = static_cast<i32>(z) + dz[n];
                                if (nx < 0 || nz < 0 || nx >= static_cast<i32>(size) ||
                                    nz >= static_cast<i32>(size)) {
                                    continue;
                                }
                                const usize nindex = chunk_offset +
                                                     static_cast<usize>(nz) * size +
                                                     static_cast<usize>(nx);
                                const f32 n_depth = water_scratch_[nindex];
                                const f32 n_surface = chunk.height_at(nx, nz) + n_depth;
                                const f32 excess = surface - n_surface;
                                if (excess <= 0.0f) continue;
                                const f32 amount = excess * flow * 0.25f * scale;
                                chunk.set_water_at(nx, nz,
                                                   chunk.water_at(nx, nz) + amount);
                            }
                        }
                        // Infiltration: what does not run off soaks in.
                        const f32 soaked = std::min(chunk.water_at(x, z), depth * infiltration);
                        if (soaked > 0.0f) {
                            chunk.set_water_at(x, z, chunk.water_at(x, z) - soaked);
                            chunk.set_moisture_at(
                                x, z, chunk.moisture_at(x, z) + soaked / (kSaturationDepth * 6.0f));
                            changed = true;
                        }
                    } else {
                        // Dry: the soil dries out from the surface down.
                        if (chunk.moisture_at(x, z) > 0.0f) {
                            chunk.set_moisture_at(x, z,
                                                  chunk.moisture_at(x, z) * (1.0f - drying));
                            changed = true;
                        }
                        if (chunk.water_at(x, z) != 0.0f) {
                            chunk.set_water_at(x, z, 0.0f);
                            changed = true;
                        }
                    }
                }
            }
            chunk_offset += chunk.water().size();
            if (changed) {
                ++changed_chunks;
                // The vertex tint depends on moisture, so a wet chunk has to be
                // re-meshed or the darkening never reaches the screen.
                chunk.mark_dirty();
            }
        }
    }
    if (changed_chunks > 0) water_dirty_ = true;
    return changed_chunks;
}

MeshData Terrain::build_water_mesh() const {
    // One quad per wet cell, at the water line. Flat shaded and vertex coloured,
    // so it goes through the same path as the ground: no second material, no
    // second shader, no depth-only pass.
    MeshData mesh;
    const f32 cell = settings_.cell_size;
    const Vec3 up(0.0f, 1.0f, 0.0f);
    for (const TerrainChunk& chunk : chunks_) {
        const u32 size = chunk.resolution() + 1;
        for (u32 z = 0; z + 1 < size; ++z) {
            for (u32 x = 0; x + 1 < size; ++x) {
                const f32 d00 = chunk.water_at(x, z);
                const f32 d10 = chunk.water_at(x + 1, z);
                const f32 d01 = chunk.water_at(x, z + 1);
                const f32 d11 = chunk.water_at(x + 1, z + 1);
                if (d00 <= kMinWaterDepth && d10 <= kMinWaterDepth &&
                    d01 <= kMinWaterDepth && d11 <= kMinWaterDepth) {
                    continue;
                }
                const f32 ox = chunk_origin_x(chunk, cell) + static_cast<f32>(x) * cell;
                const f32 oz = chunk_origin_z(chunk, cell) + static_cast<f32>(z) * cell;
                const f32 h00 = chunk.height_at(x, z) + d00;
                const f32 h10 = chunk.height_at(x + 1, z) + d10;
                const f32 h01 = chunk.height_at(x, z + 1) + d01;
                const f32 h11 = chunk.height_at(x + 1, z + 1) + d11;
                const Vec3 p00(ox, h00, oz);
                const Vec3 p10(ox + cell, h10, oz);
                const Vec3 p01(ox, h01, oz + cell);
                const Vec3 p11(ox + cell, h11, oz + cell);
                const f32 depth = std::max(std::max(d00, d10), std::max(d01, d11));
                // Deeper water is darker and greener: the ground underneath stops
                // contributing, which is what makes a trench read as full.
                const f32 t = std::clamp(depth / kSaturationDepth, 0.0f, 1.0f);
                const Vec4 color = Vec4(0.30f - 0.16f * t, 0.38f - 0.20f * t, 0.40f - 0.18f * t,
                                        1.0f);
                const u32 packed = Vertex::pack_color(color);
                const auto add_triangle = [&](const Vec3& a, const Vec3& b, const Vec3& c) {
                    const u32 base = static_cast<u32>(mesh.vertices.size());
                    mesh.vertices.push_back(Vertex{a, up, Vec2(0.0f), packed});
                    mesh.vertices.push_back(Vertex{b, up, Vec2(0.0f), packed});
                    mesh.vertices.push_back(Vertex{c, up, Vec2(0.0f), packed});
                    mesh.indices.push_back(base);
                    mesh.indices.push_back(base + 1);
                    mesh.indices.push_back(base + 2);
                };
                add_triangle(p00, p01, p11);
                add_triangle(p00, p11, p10);
            }
        }
    }
    // Finalize: without this the mesh kept MeshData's default (unset) bounds, so
    // the renderer's culling test saw an invalid AABB, took it for "unknown
    // extents", and drew the water unconditionally - and anything that ever started
    // trusting that field would have culled the water every frame. Finalizing also
    // computes the centre of mass and drops degenerate triangles.
    mesh.validate_and_finalize();
    return mesh;
}

}  // namespace aether::game

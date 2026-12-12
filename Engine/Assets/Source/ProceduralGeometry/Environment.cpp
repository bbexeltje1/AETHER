// AETHER Engine -- procedural environment and prop generators.
#include <Aether/Assets/ProceduralGeometry/Environment.h>

#include <Aether/Core/Assert.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace aether::proc {

namespace {

void add_box_span(MeshBuilder& builder, const Vec3& min_corner, const Vec3& max_corner,
                  const Vec4& color, MaterialIndex material = kDefaultMaterial) {
    const Vec3 centre = (min_corner + max_corner) * 0.5f;
    const Vec3 half = (max_corner - min_corner) * 0.5f;
    builder.add_box_faces(half, Transform{centre},
                          {color, color, color, color, color, color}, material);
}

Vec4 shade(const Vec4& base, f32 factor) {
    return Vec4{base.x * factor, base.y * factor, base.z * factor, base.w};
}

/// Value noise with smooth interpolation. Deterministic in (seed, position).
f32 value_noise(f32 x, f32 y, u64 seed) {
    const auto hash = [](i32 ix, i32 iy, u64 s) {
        u64 h = static_cast<u64>(ix) * 0x27D4EB2F165667C5ull ^
                static_cast<u64>(iy) * 0x9E3779B97F4A7C15ull ^ s;
        h ^= h >> 29;
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 32;
        return static_cast<f32>(h & 0xFFFFFFull) / 16777215.0f;
    };
    const i32 x0 = static_cast<i32>(std::floor(x));
    const i32 y0 = static_cast<i32>(std::floor(y));
    const f32 fx = x - static_cast<f32>(x0);
    const f32 fy = y - static_cast<f32>(y0);
    const f32 sx = fx * fx * (3.0f - 2.0f * fx);
    const f32 sy = fy * fy * (3.0f - 2.0f * fy);
    const f32 n00 = hash(x0, y0, seed);
    const f32 n10 = hash(x0 + 1, y0, seed);
    const f32 n01 = hash(x0, y0 + 1, seed);
    const f32 n11 = hash(x0 + 1, y0 + 1, seed);
    const f32 nx0 = n00 + (n10 - n00) * sx;
    const f32 nx1 = n01 + (n11 - n01) * sx;
    return nx0 + (nx1 - nx0) * sy;
}

f32 fbm(f32 x, f32 y, u32 octaves, u64 seed, f32 frequency) {
    f32 sum = 0.0f;
    f32 amplitude = 1.0f;
    f32 normalizer = 0.0f;
    for (u32 o = 0; o < octaves; ++o) {
        sum += value_noise(x * frequency, y * frequency, seed + o * 0x9E37ull) * amplitude;
        normalizer += amplitude;
        amplitude *= 0.5f;
        frequency *= 2.0f;
    }
    return normalizer > 0.0f ? sum / normalizer : 0.0f;
}

/// Icosahedron vertices, used to build faceted rocks (12 triangles at level 0).
constexpr f32 kIcosahedronT = 1.6180339887f;

std::vector<Vec3> build_icosahedron_points() {
    std::vector<Vec3> p;
    p.push_back(Vec3(-1, kIcosahedronT, 0));
    p.push_back(Vec3(1, kIcosahedronT, 0));
    p.push_back(Vec3(-1, -kIcosahedronT, 0));
    p.push_back(Vec3(1, -kIcosahedronT, 0));
    p.push_back(Vec3(0, -1, kIcosahedronT));
    p.push_back(Vec3(0, 1, kIcosahedronT));
    p.push_back(Vec3(0, -1, -kIcosahedronT));
    p.push_back(Vec3(0, 1, -kIcosahedronT));
    p.push_back(Vec3(kIcosahedronT, 0, -1));
    p.push_back(Vec3(kIcosahedronT, 0, 1));
    p.push_back(Vec3(-kIcosahedronT, 0, -1));
    p.push_back(Vec3(-kIcosahedronT, 0, 1));
    for (Vec3& v : p) v = glm::normalize(v);
    return p;
}

constexpr u32 kIcosahedronIndices[20][3] = {
    {0, 11, 5}, {0, 5, 1},  {0, 1, 7},  {0, 7, 10}, {0, 10, 11}, {1, 5, 9},  {5, 11, 4},
    {11, 10, 2}, {10, 7, 6}, {7, 1, 8},  {3, 9, 4},  {3, 4, 2},  {3, 2, 6},  {3, 6, 8},
    {3, 8, 9},  {4, 9, 5},  {2, 4, 11}, {6, 2, 10}, {8, 6, 7},  {9, 8, 1}};

}  // namespace

CollisionShapeDescription box_collision_from_bounds(const MeshBounds& bounds) {
    if (!bounds.is_valid()) return CollisionShapeDescription{};
    const Vec3 half = bounds.bounds.extents();
    return CollisionShapeDescription::make_box(half, bounds.bounds.center());
}

// ---------------------------------------------------------------------------
// Rock
// ---------------------------------------------------------------------------
GeneratedAsset generate_rock(const RockParams& params) {
    GeneratedAsset asset;
    asset.name = "rock";
    asset.triangle_budget = 800;
    asset.mass_kg = params.radius > 1.0f ? 1200.0f : 90.0f;

    // Procedural rocks are static decor by default; the caller decides mass.
    Rng rng(params.seed);
    std::vector<Vec3> points = build_icosahedron_points();
    for (Vec3& p : points) {
        const f32 noise = rng.range(1.0f - params.irregularity, 1.0f + params.irregularity);
        p *= params.radius * noise;
        p.y *= params.flattening;
    }

    MeshBuilder b;
    for (const auto& tri : kIcosahedronIndices) {
        const Vec3& a = points[tri[0]];
        const Vec3& c = points[tri[1]];
        const Vec3& d = points[tri[2]];
        // Faceted normals: each face gets its own flat colour tint, giving the
        // low-poly crystalline look without any texture.
        const Vec3 centre = (a + c + d) / 3.0f;
        const f32 light = 0.82f + 0.35f * (centre.y / std::max(params.radius, 1e-3f));
        const Vec4 color = (centre.y > 0.0f) ? shade(params.color, light) : params.accent_color;
        b.add_triangle(a, c, d, kDefaultMaterial, color);
    }

    asset.mesh = b.build();
    // Rocks use a convex hull: they tumble and settle believably, and the hull
    // is far cheaper than the render mesh in the broadphase.
    if (params.subdivision == 0) {
        asset.collision = CollisionShapeDescription::make_hull(points);
    } else {
        asset.collision = CollisionShapeDescription::make_hull(points);
    }
    return asset;
}

// ---------------------------------------------------------------------------
// Terrain patch
// ---------------------------------------------------------------------------
GeneratedAsset generate_terrain_patch(const TerrainPatchParams& params) {
    GeneratedAsset asset;
    asset.name = "terrain_patch";
    asset.triangle_budget = 0;  // Terrain has its own budget policy (see Terrain docs).
    asset.mass_kg = 0.0f;

    const u32 resolution = std::clamp<u32>(params.resolution, 1, 128);
    const u32 verts_per_side = resolution + 1;
    const f32 step = params.size / static_cast<f32>(resolution);
    const f32 half = params.size * 0.5f;

    // Height field with two noise bands plus a gentle bowl, so the outpost sits
    // in a basin that reads as "this is a place".
    std::vector<f32> heights(static_cast<usize>(verts_per_side) * verts_per_side);
    for (u32 z = 0; z < verts_per_side; ++z) {
        for (u32 x = 0; x < verts_per_side; ++x) {
            const f32 wx = static_cast<f32>(x) * step - half;
            const f32 wz = static_cast<f32>(z) * step - half;
            const f32 h = fbm(wx, wz, params.octaves, params.seed, params.noise_frequency) *
                          params.height_scale;
            const f32 radial = glm::length(Vec2(wx, wz)) / half;
            const f32 bowl = -radial * radial * params.height_scale * 0.35f;
            heights[static_cast<usize>(z) * verts_per_side + x] = h + bowl;
        }
    }

    // Cell triangles with explicit normals.
    const auto vertex_index = [verts_per_side](u32 x, u32 z) {
        return static_cast<u32>(static_cast<usize>(z) * verts_per_side + x);
    };
    std::vector<Vertex> vertices;
    vertices.resize(static_cast<usize>(verts_per_side) * verts_per_side);
    for (u32 z = 0; z < verts_per_side; ++z) {
        for (u32 x = 0; x < verts_per_side; ++x) {
            const usize idx = static_cast<usize>(z) * verts_per_side + x;
            const f32 wx = static_cast<f32>(x) * step - half;
            const f32 wz = static_cast<f32>(z) * step - half;
            const f32 hl = heights[static_cast<usize>(z) * verts_per_side + (x > 0 ? x - 1 : x)];
            const f32 hr = heights[static_cast<usize>(z) * verts_per_side +
                                   (x + 1 < verts_per_side ? x + 1 : x)];
            const f32 hd = heights[static_cast<usize>(z > 0 ? z - 1 : z) * verts_per_side + x];
            const f32 hu = heights[static_cast<usize>(z + 1 < verts_per_side ? z + 1 : z) *
                                   verts_per_side + x];
            Vertex v;
            v.position = Vec3(wx, heights[idx], wz);
            v.normal = glm::normalize(Vec3(hl - hr, 2.0f * step, hd - hu));
            v.uv = Vec2(static_cast<f32>(x) / static_cast<f32>(resolution),
                        static_cast<f32>(z) / static_cast<f32>(resolution));
            const f32 slope = 1.0f - v.normal.y;
            Vec4 color = palette::kSand;
            if (slope > 0.22f) {
                color = palette::kRock;
            } else if (slope > 0.12f) {
                color = Vec4{0.52f, 0.46f, 0.38f, 1.0f};
            }
            const f32 variation = 0.92f + 0.16f * value_noise(static_cast<f32>(x) * 0.37f,
                                                              static_cast<f32>(z) * 0.37f,
                                                              params.seed);
            v.color = Vertex::pack_color(shade(color, variation));
            vertices[idx] = v;
        }
    }

    MeshData mesh;
    mesh.vertices = std::move(vertices);
    mesh.indices.reserve(static_cast<usize>(resolution) * resolution * 6);
    for (u32 z = 0; z < resolution; ++z) {
        for (u32 x = 0; x < resolution; ++x) {
            const u32 i00 = vertex_index(x, z);
            const u32 i10 = vertex_index(x + 1, z);
            const u32 i01 = vertex_index(x, z + 1);
            const u32 i11 = vertex_index(x + 1, z + 1);
            // Counter-clockwise when viewed from above (+Y).
            mesh.indices.insert(mesh.indices.end(), {i00, i01, i11, i00, i11, i10});
        }
    }
    mesh.submeshes.push_back(SubMesh{0, static_cast<u32>(mesh.indices.size()), kDefaultMaterial});
    mesh.validate_and_finalize();
    asset.mesh = std::move(mesh);
    // Terrain supplies its own collision through the Terrain module; a triangle
    // mesh description is only used by the static environment path.
    asset.collision = CollisionShapeDescription{};
    asset.collision.type = CollisionShapeType::TriangleMesh;
    return asset;
}

// ---------------------------------------------------------------------------
// Debris field
// ---------------------------------------------------------------------------
GeneratedAsset generate_debris_field(const DebrisParams& params) {
    GeneratedAsset asset;
    asset.name = "debris_field";
    asset.triangle_budget = 800;
    asset.mass_kg = 0.0f;

    Rng rng(params.seed);
    MeshBuilder b;
    for (u32 i = 0; i < params.piece_count; ++i) {
        const f32 angle = rng.range(0.0f, static_cast<f32>(kPi) * 2.0f);
        const f32 distance = params.field_radius * std::sqrt(rng.next_f32());
        const Vec3 position{std::cos(angle) * distance,
                            rng.range(-0.02f, 0.06f),
                            std::sin(angle) * distance};
        const Vec3 size{rng.range(0.04f, params.max_piece_size),
                        rng.range(0.02f, params.max_piece_size * 0.45f),
                        rng.range(0.04f, params.max_piece_size)};
        Transform t;
        t.position = position;
        t.rotation = glm::angleAxis(rng.range(0.0f, 6.28f), Vec3(0.0f, 1.0f, 0.0f));
        const Vec4 color = (i % 3 == 0) ? shade(palette::kRock, 1.1f)
                                        : shade(palette::kDarkMetal, 1.4f);
        b.add_box_faces(size, t, {color, color, color, color, color, color});
    }

    asset.mesh = b.build();
    // Debris is static decoration by default; individual pieces become dynamic
    // rigid bodies only when the player interacts with them.
    asset.collision = box_collision_from_bounds(asset.mesh.bounds);
    return asset;
}

// ---------------------------------------------------------------------------
// Crater
// ---------------------------------------------------------------------------
GeneratedAsset generate_crater(const CraterParams& params) {
    GeneratedAsset asset;
    asset.name = "crater";
    asset.triangle_budget = 800;
    asset.mass_kg = 0.0f;

    MeshBuilder b;
    const u32 segments = std::max<u32>(params.segments, 6);
    const u32 rings = std::max<u32>(params.rings, 2);
    const f32 two_pi = static_cast<f32>(kPi) * 2.0f;

    for (u32 r = 0; r < rings; ++r) {
        const f32 t0 = static_cast<f32>(r) / static_cast<f32>(rings);
        const f32 t1 = static_cast<f32>(r + 1) / static_cast<f32>(rings);
        const auto radius_at = [&](f32 t) { return params.radius * t; };
        const auto height_at = [&](f32 t) {
            // Bowl profile: deepest in the middle, rim raised at the edge.
            const f32 bowl = -params.depth * (1.0f - t * t);
            return bowl + params.rim_height * std::pow(t, 6.0f);
        };
        for (u32 s = 0; s < segments; ++s) {
            const f32 a0 = two_pi * static_cast<f32>(s) / static_cast<f32>(segments);
            const f32 a1 = two_pi * static_cast<f32>(s + 1) / static_cast<f32>(segments);
            const Vec3 p00{radius_at(t0) * std::cos(a0), height_at(t0),
                           radius_at(t0) * std::sin(a0)};
            const Vec3 p01{radius_at(t0) * std::cos(a1), height_at(t0),
                           radius_at(t0) * std::sin(a1)};
            const Vec3 p10{radius_at(t1) * std::cos(a0), height_at(t1),
                           radius_at(t1) * std::sin(a0)};
            const Vec3 p11{radius_at(t1) * std::cos(a1), height_at(t1),
                           radius_at(t1) * std::sin(a1)};
            const Vec4 color = r == 0 ? palette::kRockDark
                                      : shade(palette::kRock, 0.85f + 0.3f * t1);
            b.add_triangle(p00, p10, p11, kDefaultMaterial, color);
            b.add_triangle(p00, p11, p01, kDefaultMaterial, color);
        }
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription{};  // carved into terrain instead
    return asset;
}

// ---------------------------------------------------------------------------
// Geological formation
// ---------------------------------------------------------------------------
GeneratedAsset generate_geological_formation(const GeologicalFormationParams& params) {
    GeneratedAsset asset;
    asset.name = "geological_formation";
    asset.triangle_budget = 1500;
    asset.mass_kg = 0.0f;

    Rng rng(params.seed);
    MeshBuilder b;
    const u32 sides = std::max<u32>(params.sides, 3);
    const u32 tiers = std::max<u32>(params.tiers, 2);
    const f32 two_pi = static_cast<f32>(kPi) * 2.0f;

    std::vector<std::vector<Vec3>> ring_points;
    for (u32 tier = 0; tier <= tiers; ++tier) {
        const f32 t = static_cast<f32>(tier) / static_cast<f32>(tiers);
        const f32 y = params.height * t;
        const f32 radius = params.base_radius * std::pow(params.taper, static_cast<f32>(tier));
        const f32 twist = params.twist * t;
        std::vector<Vec3> ring;
        for (u32 s = 0; s < sides; ++s) {
            const f32 angle = two_pi * static_cast<f32>(s) / static_cast<f32>(sides) + twist;
            const f32 jitter = 1.0f + rng.range(-params.jitter, params.jitter);
            ring.emplace_back(std::cos(angle) * radius * jitter, y,
                              std::sin(angle) * radius * jitter);
        }
        ring_points.push_back(std::move(ring));
    }

    // Side faces, darker toward the base (ground shadow feel).
    for (u32 tier = 0; tier < tiers; ++tier) {
        const f32 t = static_cast<f32>(tier) / static_cast<f32>(tiers);
        const Vec4 color = shade(palette::kRockDark, 1.0f + 0.6f * t);
        for (u32 s = 0; s < sides; ++s) {
            const Vec3& a = ring_points[tier][s];
            const Vec3& b2 = ring_points[tier][(s + 1) % sides];
            const Vec3& c = ring_points[tier + 1][(s + 1) % sides];
            const Vec3& d = ring_points[tier + 1][s];
            b.add_triangle(a, b2, c, kDefaultMaterial, color);
            b.add_triangle(a, c, d, kDefaultMaterial, shade(color, 1.08f));
        }
    }
    // Cap: a jagged summit.
    const Vec3 apex(0.0f, params.height * 1.08f, 0.0f);
    for (u32 s = 0; s < sides; ++s) {
        b.add_triangle(ring_points[tiers][s], ring_points[tiers][(s + 1) % sides], apex,
                       kDefaultMaterial, shade(palette::kRock, 1.15f));
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_cylinder(params.base_radius * 0.85f,
                                                               params.height * 0.5f,
                                                               Vec3(0.0f, params.height * 0.5f, 0.0f));
    return asset;
}

// ---------------------------------------------------------------------------
// Vegetation
// ---------------------------------------------------------------------------
GeneratedAsset generate_vegetation(const VegetationParams& params) {
    GeneratedAsset asset;
    asset.name = "vegetation";
    asset.triangle_budget = 400;
    asset.mass_kg = 4.0f;

    Rng rng(params.seed);
    MeshBuilder b;
    Transform stem;
    stem.position = Vec3(0.0f, params.height * 0.5f, 0.0f);
    b.add_cylinder(params.stem_radius, params.stem_radius * 0.6f, params.height * 0.5f, 5, stem,
                   kDefaultMaterial, params.stem_color, false);

    for (u32 i = 0; i < params.fronds; ++i) {
        const f32 base_angle = 6.2831853f * static_cast<f32>(i) / static_cast<f32>(params.fronds);
        const f32 droop = rng.range(0.35f, 0.75f);
        const Vec3 origin(0.0f, params.height * 0.92f, 0.0f);
        const Vec3 tip = origin + Vec3(std::cos(base_angle) * params.frond_length,
                                       -droop * params.frond_length * 0.4f,
                                       std::sin(base_angle) * params.frond_length);
        const Vec3 side = glm::normalize(glm::cross(tip - origin, Vec3(0.0f, 1.0f, 0.0f))) *
                          (params.frond_length * 0.22f);
        const Vec3 mid = (origin + tip) * 0.5f + Vec3(0.0f, params.frond_length * 0.18f, 0.0f);
        const Vec4 color = shade(params.frond_color, 0.85f + rng.next_f32() * 0.3f);
        b.add_triangle(origin, mid - side, tip, kDefaultMaterial, color);
        b.add_triangle(origin, tip, mid + side, kDefaultMaterial, shade(color, 0.9f));
    }

    asset.mesh = b.build();
    // Soft plants: a capsule keeps them from blocking movement awkwardly.
    asset.collision = CollisionShapeDescription::make_capsule(
        params.frond_length * 0.35f, params.height * 0.4f, Vec3(0.0f, params.height * 0.4f, 0.0f));
    return asset;
}

// ---------------------------------------------------------------------------
// Modular environmental structure
// ---------------------------------------------------------------------------
GeneratedAsset generate_modular_structure(const ModularStructureParams& params) {
    GeneratedAsset asset;
    asset.name = "modular_structure";
    asset.triangle_budget = 1500;
    asset.mass_kg = 0.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hd = params.depth * 0.5f;
    const f32 h = params.height;

    add_box_span(b, Vec3(-hw, 0.0f, -hd), Vec3(hw, h, hd), params.body_color);
    if (params.with_roof) {
        add_box_span(b, Vec3(-hw - 0.08f, h, -hd - 0.08f), Vec3(hw + 0.08f, h + 0.12f, hd + 0.08f),
                     shade(params.body_color, 0.8f));
    }
    if (params.with_windows) {
        const u32 count = std::max<u32>(1, params.window_count);
        for (u32 i = 0; i < count; ++i) {
            const f32 z = -hd + params.depth * (static_cast<f32>(i) + 0.5f) /
                                    static_cast<f32>(count);
            add_box_span(b, Vec3(hw, h * 0.5f, z - params.depth / static_cast<f32>(count) * 0.3f),
                         Vec3(hw + 0.03f, h * 0.78f,
                              z + params.depth / static_cast<f32>(count) * 0.3f),
                         palette::kGlass);
        }
    }
    // Base skirt.
    add_box_span(b, Vec3(-hw - 0.05f, 0.0f, -hd - 0.05f), Vec3(hw + 0.05f, 0.25f, hd + 0.05f),
                 shade(params.body_color, 0.7f));

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(Vec3(hw, h * 0.5f, hd),
                                                          Vec3(0.0f, h * 0.5f, 0.0f));
    return asset;
}

// ---------------------------------------------------------------------------
// Gameplay props
// ---------------------------------------------------------------------------
GeneratedAsset generate_container(const ContainerParams& params) {
    GeneratedAsset asset;
    asset.name = "container";
    asset.triangle_budget = 800;
    asset.mass_kg = 55.0f;

    MeshBuilder b;
    const Vec3 half = params.size * 0.5f;
    add_box_span(b, -half, half, params.color);
    if (params.ribbed) {
        for (int side = -1; side <= 1; side += 2) {
            const f32 z = static_cast<f32>(side) * half.z;
            for (u32 i = 0; i < 3; ++i) {
                const f32 y = -half.y + params.size.y * (static_cast<f32>(i) + 0.5f) / 3.0f;
                b.add_box_faces(Vec3(half.x * 0.9f, 0.018f, 0.012f),
                                Transform{Vec3(0.0f, y, z + 0.012f * static_cast<f32>(side))},
                                {params.trim_color, params.trim_color, params.trim_color,
                                 params.trim_color, params.trim_color, params.trim_color});
            }
        }
    }
    if (params.with_lid) {
        add_box_span(b, Vec3(-half.x - 0.02f, half.y, -half.z - 0.02f),
                     Vec3(half.x + 0.02f, half.y + 0.05f, half.z + 0.02f), params.trim_color);
        // Corner latches.
        for (int sx = -1; sx <= 1; sx += 2) {
            b.add_box_faces(Vec3(0.035f, 0.04f, 0.02f),
                            Transform{Vec3(static_cast<f32>(sx) * half.x * 0.7f,
                                           half.y + 0.03f, half.z + 0.03f)},
                            {palette::kAccentAmber, palette::kAccentAmber,
                             palette::kAccentAmber, palette::kAccentAmber,
                             palette::kAccentAmber, palette::kAccentAmber});
        }
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(half, Vec3(0.0f, half.y, 0.0f));
    return asset;
}

GeneratedAsset generate_crate(const CrateParams& params) {
    GeneratedAsset asset;
    asset.name = "crate";
    asset.triangle_budget = 400;
    asset.mass_kg = 32.0f;

    MeshBuilder b;
    const Vec3 half = params.size * 0.5f;
    add_box_span(b, Vec3(-half.x, 0.0f, -half.z), Vec3(half.x, params.size.y, half.z),
                 params.color);
    if (params.reinforced) {
        for (u32 i = 0; i < params.band_count; ++i) {
            const f32 y = params.size.y * (static_cast<f32>(i) + 0.5f) /
                          static_cast<f32>(params.band_count);
            add_box_span(b, Vec3(-half.x - 0.012f, y - 0.02f, -half.z - 0.012f),
                         Vec3(half.x + 0.012f, y + 0.02f, half.z + 0.012f),
                         palette::kDarkMetal);
        }
        // Corner posts.
        for (int sx = -1; sx <= 1; sx += 2) {
            for (int sz = -1; sz <= 1; sz += 2) {
                add_box_span(b, Vec3(static_cast<f32>(sx) * (half.x - 0.02f) - 0.02f, 0.0f,
                                     static_cast<f32>(sz) * (half.z - 0.02f) - 0.02f),
                             Vec3(static_cast<f32>(sx) * (half.x - 0.02f) + 0.02f, params.size.y,
                                  static_cast<f32>(sz) * (half.z - 0.02f) + 0.02f),
                             palette::kDarkMetal);
            }
        }
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(
        Vec3(half.x, half.y, half.z), Vec3(0.0f, half.y, 0.0f));
    return asset;
}

GeneratedAsset generate_equipment_case(const EquipmentCaseParams& params) {
    GeneratedAsset asset;
    asset.name = "equipment_case";
    asset.triangle_budget = 400;
    asset.mass_kg = 12.0f;

    MeshBuilder b;
    const Vec3 half = params.size * 0.5f;
    add_box_span(b, Vec3(-half.x, 0.0f, -half.z), Vec3(half.x, params.size.y, half.z),
                 params.color);
    // Lid seam.
    add_box_span(b, Vec3(-half.x - 0.008f, params.size.y * 0.62f, -half.z - 0.008f),
                 Vec3(half.x + 0.008f, params.size.y * 0.66f, half.z + 0.008f),
                 palette::kDarkMetal);
    if (params.with_latches) {
        for (int sx = -1; sx <= 1; sx += 2) {
            b.add_box_faces(Vec3(0.03f, 0.03f, 0.015f),
                            Transform{Vec3(static_cast<f32>(sx) * half.x * 0.7f,
                                           params.size.y * 0.64f, half.z)},
                            {palette::kAccentAmber, palette::kAccentAmber,
                             palette::kAccentAmber, palette::kAccentAmber,
                             palette::kAccentAmber, palette::kAccentAmber});
        }
    }
    if (params.with_handle) {
        add_box_span(b, Vec3(-half.x * 0.35f, params.size.y, -0.015f),
                     Vec3(-half.x * 0.3f, params.size.y + 0.06f, 0.015f), palette::kDarkMetal);
        add_box_span(b, Vec3(half.x * 0.3f, params.size.y, -0.015f),
                     Vec3(half.x * 0.35f, params.size.y + 0.06f, 0.015f), palette::kDarkMetal);
        add_box_span(b, Vec3(-half.x * 0.35f, params.size.y + 0.045f, -0.015f),
                     Vec3(half.x * 0.35f, params.size.y + 0.06f, 0.015f), palette::kDarkMetal);
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(
        Vec3(half.x, params.size.y * 0.5f, half.z), Vec3(0.0f, params.size.y * 0.5f, 0.0f));
    return asset;
}

GeneratedAsset generate_tool(const ToolParams& params) {
    GeneratedAsset asset;
    asset.name = "tool";
    asset.triangle_budget = 200;
    asset.mass_kg = 1.8f;

    MeshBuilder b;
    switch (params.kind) {
        case ToolParams::Kind::Wrench: {
            Transform shaft;
            shaft.position = Vec3(0.0f, params.length * 0.5f, 0.0f);
            b.add_cylinder(params.thickness * 0.5f, params.thickness * 0.5f, params.length * 0.5f,
                           6, shaft, kDefaultMaterial, palette::kHullGrey);
            // Open jaw.
            for (int side = -1; side <= 1; side += 2) {
                b.add_box_faces(Vec3(params.thickness * 0.35f, params.length * 0.12f, 0.012f),
                                Transform{Vec3(static_cast<f32>(side) * 0.03f,
                                               params.length + params.length * 0.06f, 0.0f)},
                                {palette::kDarkMetal, palette::kDarkMetal, palette::kDarkMetal,
                                 palette::kDarkMetal, palette::kDarkMetal, palette::kDarkMetal});
            }
            break;
        }
        case ToolParams::Kind::Welder: {
            b.add_box_faces(Vec3(params.thickness, params.length * 0.18f, params.thickness),
                            Transform{Vec3(0.0f, 0.0f, 0.0f)},
                            {palette::kDarkMetal, palette::kDarkMetal, palette::kDarkMetal,
                             palette::kDarkMetal, palette::kDarkMetal, palette::kDarkMetal});
            Transform barrel;
            barrel.position = Vec3(0.0f, params.length * 0.5f, 0.0f);
            b.add_cylinder(params.thickness * 0.6f, params.thickness * 0.4f, params.length * 0.35f,
                           8, barrel, kDefaultMaterial, palette::kHullGrey);
            b.add_box_faces(Vec3(params.thickness * 0.35f, 0.01f, params.thickness * 0.35f),
                            Transform{Vec3(0.0f, params.length * 0.9f, 0.0f)},
                            {palette::kAccentAmber, palette::kAccentAmber,
                             palette::kAccentAmber, palette::kAccentAmber,
                             palette::kAccentAmber, palette::kAccentAmber});
            break;
        }
        case ToolParams::Kind::SampleTank: {
            Transform tank;
            tank.position = Vec3(0.0f, params.length * 0.5f, 0.0f);
            b.add_cylinder(params.thickness, params.thickness, params.length * 0.5f, 12, tank,
                           kDefaultMaterial, palette::kAccentCyan);
            break;
        }
        case ToolParams::Kind::Probe: {
            Transform shaft;
            shaft.position = Vec3(0.0f, params.length * 0.5f, 0.0f);
            b.add_cylinder(params.thickness * 0.35f, params.thickness * 0.2f, params.length * 0.5f,
                           6, shaft, kDefaultMaterial, palette::kHullGrey);
            Transform head;
            head.position = Vec3(0.0f, params.length + 0.02f, 0.0f);
            b.add_sphere(params.thickness * 0.5f, 8, 6, head, kDefaultMaterial,
                         palette::kAccentCyan);
            break;
        }
    }

    asset.mesh = b.build();
    asset.collision = box_collision_from_bounds(asset.mesh.bounds);
    return asset;
}

GeneratedAsset generate_furniture(const FurnitureParams& params) {
    GeneratedAsset asset;
    asset.name = "furniture";
    asset.triangle_budget = 800;
    asset.mass_kg = 45.0f;

    MeshBuilder b;
    const Vec3 size = params.size;
    switch (params.kind) {
        case FurnitureParams::Kind::Bench: {
            const f32 seat_y = size.y * 0.5f;
            add_box_span(b, Vec3(-size.x * 0.5f, seat_y, -size.z * 0.5f),
                         Vec3(size.x * 0.5f, seat_y + 0.06f, size.z * 0.5f), params.color);
            for (int sx = -1; sx <= 1; sx += 2) {
                add_box_span(b, Vec3(static_cast<f32>(sx) * (size.x * 0.5f - 0.06f), 0.0f,
                                     -size.z * 0.4f),
                             Vec3(static_cast<f32>(sx) * (size.x * 0.5f - 0.02f), seat_y,
                                  size.z * 0.4f),
                             palette::kDarkMetal);
            }
            break;
        }
        case FurnitureParams::Kind::Table: {
            add_box_span(b, Vec3(-size.x * 0.5f, size.y - 0.06f, -size.z * 0.5f),
                         Vec3(size.x * 0.5f, size.y, size.z * 0.5f), params.color);
            for (int sx = -1; sx <= 1; sx += 2) {
                for (int sz = -1; sz <= 1; sz += 2) {
                    add_box_span(b, Vec3(static_cast<f32>(sx) * (size.x * 0.5f - 0.05f), 0.0f,
                                         static_cast<f32>(sz) * (size.z * 0.5f - 0.05f)),
                                 Vec3(static_cast<f32>(sx) * (size.x * 0.5f - 0.01f), size.y - 0.06f,
                                      static_cast<f32>(sz) * (size.z * 0.5f - 0.01f)),
                                 palette::kDarkMetal);
                }
            }
            break;
        }
        case FurnitureParams::Kind::Locker:
        case FurnitureParams::Kind::Rack: {
            add_box_span(b, Vec3(-size.x * 0.5f, 0.0f, -size.z * 0.5f),
                         Vec3(size.x * 0.5f, size.y, size.z * 0.5f), params.color);
            const u32 doors = params.kind == FurnitureParams::Kind::Locker ? 2 : 3;
            for (u32 i = 0; i < doors; ++i) {
                const f32 x0 = -size.x * 0.5f + size.x * static_cast<f32>(i) /
                                                static_cast<f32>(doors);
                const f32 x1 = x0 + size.x / static_cast<f32>(doors) - 0.01f;
                add_box_span(b, Vec3(x0 + 0.01f, 0.04f, size.z * 0.5f),
                             Vec3(x1, size.y - 0.04f, size.z * 0.5f + 0.02f),
                             shade(params.color, 1.08f));
                add_box_span(b, Vec3(x1 - 0.05f, size.y * 0.5f, size.z * 0.5f + 0.02f),
                             Vec3(x1 - 0.02f, size.y * 0.5f + 0.12f, size.z * 0.5f + 0.04f),
                             palette::kAccentAmber);
            }
            break;
        }
        case FurnitureParams::Kind::Chair: {
            add_box_span(b, Vec3(-size.x * 0.3f, size.y * 0.5f, -size.z * 0.4f),
                         Vec3(size.x * 0.3f, size.y * 0.55f, size.z * 0.4f), params.color);
            add_box_span(b, Vec3(-size.x * 0.3f, size.y * 0.55f, -size.z * 0.4f),
                         Vec3(size.x * 0.3f, size.y, -size.z * 0.34f),
                         shade(params.color, 0.9f));
            Transform post;
            post.position = Vec3(0.0f, size.y * 0.25f, 0.0f);
            b.add_cylinder(0.04f, 0.05f, size.y * 0.25f, 8, post, kDefaultMaterial,
                           palette::kDarkMetal);
            break;
        }
    }

    asset.mesh = b.build();
    asset.collision = box_collision_from_bounds(asset.mesh.bounds);
    return asset;
}

GeneratedAsset generate_portable_device(const PortableDeviceParams& params) {
    GeneratedAsset asset;
    asset.name = "portable_device";
    asset.triangle_budget = 200;
    asset.mass_kg = 0.9f;

    MeshBuilder b;
    const Vec3 half = params.size * 0.5f;
    add_box_span(b, -half, half, params.color);
    // Signal lamp / screen.
    b.add_box_faces(Vec3(half.x * 0.6f, 0.006f, half.z * 0.6f),
                    Transform{Vec3(0.0f, half.y, 0.0f)},
                    {params.signal_color, params.signal_color, params.signal_color,
                     params.signal_color, params.signal_color, params.signal_color});
    if (params.kind == PortableDeviceParams::Kind::Radio ||
        params.kind == PortableDeviceParams::Kind::Beacon) {
        Transform antenna;
        antenna.position = Vec3(half.x * 0.7f, half.y + 0.09f, 0.0f);
        b.add_cylinder(0.005f, 0.004f, 0.09f, 4, antenna, kDefaultMaterial,
                       palette::kHullGrey);
    }
    if (params.kind == PortableDeviceParams::Kind::Scanner) {
        // Directional lens: reads as a tool, not a phone.
        Transform lens;
        lens.position = Vec3(0.0f, 0.0f, half.z);
        lens.rotation = glm::angleAxis(static_cast<f32>(kPi) * 0.5f, Vec3(1.0f, 0.0f, 0.0f));
        b.add_cylinder(half.z * 0.5f, half.z * 0.35f, 0.02f, 8, lens, kDefaultMaterial,
                       params.signal_color);
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(half);
    return asset;
}

GeneratedAsset generate_collectible(const CollectibleParams& params) {
    GeneratedAsset asset;
    asset.name = "collectible";
    asset.triangle_budget = 400;
    asset.mass_kg = 2.0f;

    Rng rng(params.seed);
    MeshBuilder b;
    switch (params.kind) {
        case CollectibleParams::Kind::DataCore: {
            // Glowing cube in a frame.
            b.add_box_faces(Vec3(params.size, params.size, params.size), Transform{},
                            {palette::kAccentCyan, palette::kAccentCyan,
                             palette::kAccentCyan, palette::kAccentCyan,
                             palette::kAccentCyan, palette::kAccentCyan});
            const f32 frame = params.size * 1.25f;
            for (int axis = 0; axis < 3; ++axis) {
                for (int side = -1; side <= 1; side += 2) {
                    Vec3 offset(0.0f);
                    offset[axis] = static_cast<f32>(side) * frame;
                    b.add_box_faces(Vec3(axis == 0 ? 0.012f : frame,
                                         axis == 1 ? 0.012f : frame,
                                         axis == 2 ? 0.012f : frame),
                                    Transform{offset}, {palette::kDarkMetal,
                                                        palette::kDarkMetal,
                                                        palette::kDarkMetal,
                                                        palette::kDarkMetal,
                                                        palette::kDarkMetal,
                                                        palette::kDarkMetal});
                }
            }
            break;
        }
        case CollectibleParams::Kind::MineralShard: {
            std::vector<Vec3> points = build_icosahedron_points();
            for (Vec3& p : points) {
                p *= params.size * rng.range(0.8f, 1.8f);
            }
            for (const auto& tri : kIcosahedronIndices) {
                const f32 light = 0.8f + rng.next_f32() * 0.6f;
                b.add_triangle(points[tri[0]], points[tri[1]], points[tri[2]], kDefaultMaterial,
                               shade(palette::kAccentCyan, light));
            }
            break;
        }
        case CollectibleParams::Kind::PowerFuse: {
            Transform body;
            body.position = Vec3(0.0f, params.size, 0.0f);
            b.add_cylinder(params.size * 0.4f, params.size * 0.4f, params.size, 10, body,
                           kDefaultMaterial, palette::kHullGrey);
            for (int side = -1; side <= 1; side += 2) {
                Transform cap;
                cap.position = Vec3(0.0f, params.size + static_cast<f32>(side) * params.size,
                                    0.0f);
                b.add_cylinder(params.size * 0.45f, params.size * 0.45f, params.size * 0.18f, 10,
                               cap, kDefaultMaterial, palette::kAccentAmber);
            }
            break;
        }
        case CollectibleParams::Kind::Artefact: {
            const u32 sides = 6;
            const f32 two_pi = 6.2831853f;
            const Vec3 top(0.0f, params.size * 2.0f, 0.0f);
            const Vec3 bottom(0.0f, 0.0f, 0.0f);
            for (u32 i = 0; i < sides; ++i) {
                const f32 a0 = two_pi * static_cast<f32>(i) / static_cast<f32>(sides);
                const f32 a1 = two_pi * static_cast<f32>(i + 1) / static_cast<f32>(sides);
                const Vec3 r0(std::cos(a0) * params.size, params.size, std::sin(a0) * params.size);
                const Vec3 r1(std::cos(a1) * params.size, params.size, std::sin(a1) * params.size);
                b.add_triangle(r0, r1, top, kDefaultMaterial, palette::kAccentAmber);
                b.add_triangle(r1, r0, bottom, kDefaultMaterial,
                               shade(palette::kAccentAmber, 0.7f));
            }
            break;
        }
    }

    asset.mesh = b.build();
    asset.collision = box_collision_from_bounds(asset.mesh.bounds);
    return asset;
}

}  // namespace aether::proc

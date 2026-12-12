#pragma once
// AETHER Engine -- runtime mesh data and procedural geometry builder.
//
// Simulation-first design notes
// -----------------------------
// * Render geometry and collision geometry are deliberately separate types.
//   A MeshData is what you draw; a CollisionShapeDescription is what physics
//   consumes. Nothing here ever feeds a detailed render mesh to Jolt.
// * Every generator is deterministic: identical parameters + seed produce
//   byte-identical vertex/index buffers. Tests assert this.
// * Meshes are produced in *asset space*, then cached. Static procedural assets
//   are generated once at load or export time, never per frame.
// * Vertex layout is a single interleaved struct so the renderer can hand it to
//   a GPU vertex buffer without repacking, and so meshoptimizer can operate on
//   indices directly.

#include <Aether/Core/Math.h>
#include <Aether/Core/Platform.h>

#include <array>
#include <cstddef>
#include <limits>
#include <string>
#include <vector>

#include <glm/gtc/packing.hpp>

namespace aether {

/// Material identifier: index into the asset's material table.
using MaterialIndex = u16;
inline constexpr MaterialIndex kDefaultMaterial = 0;

/// Low-poly art direction: vertex colour carries most of the shading detail,
/// with a small UV for the handful of surfaces that need a texture.
struct Vertex {
    Vec3 position{0.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    Vec2 uv{0.0f};
    /// Vertex colour, linear space. Stored as packed RGBA8 to keep the vertex
    /// small (32 bytes total), matching the renderer's interleaved layout.
    u32 color = 0xFFFFFFFFu;

    static u32 pack_color(const Vec4& linear_rgba);
    static Vec4 unpack_color(u32 packed);
};

static_assert(sizeof(Vertex) == 36, "Vertex layout must stay renderer-compatible");

struct MeshBounds {
    Aabb bounds;
    Vec3 center_of_mass{0.0f};  ///< Approximate, used for physics body origin sanity.

    bool is_valid() const { return bounds.is_valid(); }
};

/// A single renderable primitive range inside a mesh, with one material.
struct SubMesh {
    u32 index_offset = 0;
    u32 index_count = 0;
    MaterialIndex material = kDefaultMaterial;
};

/// CPU-side mesh ready for upload to the renderer or for export.
class MeshData {
public:
    std::vector<Vertex> vertices;
    std::vector<u32> indices;
    std::vector<SubMesh> submeshes;
    MeshBounds bounds;

    usize vertex_count() const { return vertices.size(); }
    usize triangle_count() const { return indices.size() / 3; }
    bool is_empty() const { return vertices.empty() || indices.empty(); }

    /// Recomputes bounds, validates indices and fixes degenerate data.
    /// Returns false if the mesh is unusable (empty or NaN geometry).
    bool validate_and_finalize();

    /// Recomputes outward normals by area-weighted face normal accumulation.
    void recompute_normals();

    /// True when every position, normal and UV is finite.
    bool has_finite_data() const;

    /// Estimated GPU memory footprint in bytes.
    usize gpu_bytes() const {
        return vertices.size() * sizeof(Vertex) + indices.size() * sizeof(u32);
    }

    void clear();

    /// Compact JSON summary used by asset validation reports and tests.
    std::string stats_json() const;
};

// ---------------------------------------------------------------------------
// Collision geometry description
// ---------------------------------------------------------------------------
// These are *descriptions*, never Jolt types: the asset layer stays free of
// physics headers. Engine/Physics converts them into Jolt shapes.

enum class CollisionShapeType : u8 {
    None = 0,
    Box,
    Sphere,
    Capsule,
    Cylinder,
    ConvexHull,
    Compound,
    TriangleMesh,  ///< Static environment only.
};

struct CollisionShapeDescription {
    CollisionShapeType type = CollisionShapeType::None;
    Vec3 offset{0.0f};
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    Vec3 half_extents{0.5f};
    f32 radius = 0.5f;
    f32 half_height = 0.5f;
    /// Convex hull points (asset space) for CollisionShapeType::ConvexHull.
    std::vector<Vec3> hull_points;
    /// Children for compounds.
    std::vector<CollisionShapeDescription> children;

    static CollisionShapeDescription make_box(const Vec3& half_extents,
                                              const Vec3& offset = {0.0f, 0.0f, 0.0f});
    static CollisionShapeDescription make_sphere(f32 radius,
                                                 const Vec3& offset = {0.0f, 0.0f, 0.0f});
    static CollisionShapeDescription make_capsule(f32 radius, f32 half_height,
                                                  const Vec3& offset = {0.0f, 0.0f, 0.0f});
    static CollisionShapeDescription make_cylinder(f32 radius, f32 half_height,
                                                   const Vec3& offset = {0.0f, 0.0f, 0.0f});
    static CollisionShapeDescription make_hull(std::vector<Vec3> points);
    static CollisionShapeDescription make_compound(std::vector<CollisionShapeDescription> parts);

    bool is_defined() const { return type != CollisionShapeType::None; }
    /// Validation: finite data, positive sizes, at least one filled child.
    bool validate(std::string* why_not = nullptr) const;
    const char* type_name() const;
};

// ---------------------------------------------------------------------------
// LOD description
// ---------------------------------------------------------------------------
struct LodLevel {
    f32 screen_height_threshold = 1.0f;  ///< Switch below this projected height.
    MeshData mesh;                       ///< Simplified mesh (may be empty for LOD0).
};

// ---------------------------------------------------------------------------
// MeshBuilder
// ---------------------------------------------------------------------------
/// Incremental triangle mesh builder. All generators in
/// Engine/Assets/ProceduralGeometry use this API, which keeps winding order,
/// normals, bounds and submesh bookkeeping consistent in one place.
///
/// Winding convention: counter-clockwise front faces when viewed from outside.
class MeshBuilder {
public:
    MeshBuilder& reserve_vertices(usize count);
    MeshBuilder& reserve_indices(usize count);

    /// Adds a triangle with per-vertex positions; normals are computed from the
    /// winding order (or supplied explicitly via add_triangle_ex).
    void add_triangle(const Vec3& a, const Vec3& b, const Vec3& c,
                      MaterialIndex material = kDefaultMaterial,
                      const Vec4& color = Vec4(1.0f));
    void add_triangle_ex(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& na,
                         const Vec3& nb, const Vec3& nc, const Vec2& uva, const Vec2& uvb,
                         const Vec2& uvc, MaterialIndex material = kDefaultMaterial,
                         const Vec4& color = Vec4(1.0f));

    /// Quad with consistent winding (a,b,c,d counter-clockwise).
    void add_quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d,
                  MaterialIndex material = kDefaultMaterial,
                  const Vec4& color = Vec4(1.0f));
    void add_quad_ex(const std::array<Vec3, 4>& positions, const std::array<Vec2, 4>& uvs,
                     MaterialIndex material = kDefaultMaterial,
                     const Vec4& color = Vec4(1.0f));

    /// Axis-aligned box. `color` applies to all six faces; use add_box_faces for
    /// per-face colours (the stylised art direction uses this a lot).
    void add_box(const Vec3& half_extents, const Transform& transform = Transform::identity(),
                 MaterialIndex material = kDefaultMaterial, const Vec4& color = Vec4(1.0f));

    /// Box with per-face colours in order +X, -X, +Y, -Y, +Z, -Z.
    void add_box_faces(const Vec3& half_extents, const Transform& transform,
                       const std::array<Vec4, 6>& face_colors,
                       MaterialIndex material = kDefaultMaterial);

    /// Cylinder along +Y, with optional caps.
    void add_cylinder(f32 radius_bottom, f32 radius_top, f32 half_height, u32 segments,
                      const Transform& transform = Transform::identity(),
                      MaterialIndex material = kDefaultMaterial,
                      const Vec4& color = Vec4(1.0f), bool caps = true);

    /// UV sphere; `rings` includes both poles.
    void add_sphere(f32 radius, u32 segments, u32 rings,
                    const Transform& transform = Transform::identity(),
                    MaterialIndex material = kDefaultMaterial, const Vec4& color = Vec4(1.0f));

    /// Cone (radius 0 at top).
    void add_cone(f32 radius, f32 half_height, u32 segments,
                  const Transform& transform = Transform::identity(),
                  MaterialIndex material = kDefaultMaterial, const Vec4& color = Vec4(1.0f));

    /// Capsule aligned with +Y.
    void add_capsule(f32 radius, f32 half_height, u32 segments, u32 cap_rings,
                     const Transform& transform = Transform::identity(),
                     MaterialIndex material = kDefaultMaterial,
                     const Vec4& color = Vec4(1.0f));

    /// Torus in the XZ plane.
    void add_torus(f32 major_radius, f32 minor_radius, u32 major_segments, u32 minor_segments,
                   const Transform& transform = Transform::identity(),
                   MaterialIndex material = kDefaultMaterial, const Vec4& color = Vec4(1.0f));

    /// Arbitrary convex polygon fan (used by procedural rock and structure
    /// generators); positions must be planar and counter-clockwise.
    void add_polygon_fan(const std::vector<Vec3>& positions, MaterialIndex material = kDefaultMaterial,
                         const Vec4& color = Vec4(1.0f));

    /// Starts a new submesh range; finish_submesh() closes it. Nested use is
    /// rejected by assertion to keep material ranges unambiguous.
    void begin_submesh(MaterialIndex material);
    void end_submesh();

    /// Appends another mesh/builder, offset by a transform. This is the core
    /// composition primitive: modular sections are assembled from generated
    /// parts instead of bespoke art.
    void append(const MeshData& mesh, const Transform& transform = Transform::identity());
    void append(const MeshBuilder& other, const Transform& transform = Transform::identity());

    /// Deterministic PRNG owned by the builder, seeded per generator. Generators
    /// use this instead of global rand() so results are reproducible.
    void set_random_seed(u64 seed);
    u64 random_seed() const { return random_state_; }
    f32 random_f32(f32 min_value = 0.0f, f32 max_value = 1.0f);
    u32 random_u32(u32 min_value, u32 max_value);

    /// Produces the finalized mesh. Validation runs here; an invalid mesh is
    /// returned empty rather than handed to the renderer.
    MeshData build() const;

    usize vertex_count() const { return vertices_.size(); }
    usize triangle_count() const { return indices_.size() / 3; }

private:
    std::vector<Vertex> vertices_;
    std::vector<u32> indices_;
    std::vector<SubMesh> submeshes_;
    /// Material of every emitted triangle. Submesh ranges are derived from
    /// contiguous runs, which keeps coverage exact even when meshes are
    /// appended from other builders.
    std::vector<MaterialIndex> triangle_materials_;
    MaterialIndex active_material_ = kDefaultMaterial;

    struct OpenSubmesh {
        MaterialIndex material = kDefaultMaterial;
        u32 index_offset = 0;
    };
    std::vector<OpenSubmesh> open_submeshes_;

    u64 random_state_ = 0x9E3779B97F4A7C15ull;

    u32 push_vertex(const Vertex& vertex);
    /// Pushes four shared vertices (one flat quad) and six indices.
    void emit_quad_shared(const std::array<Vertex, 4>& vertices, MaterialIndex material);
    void emit_triangle(const std::array<Vec3, 3>& positions,
                       const std::array<Vec3, 3>& normals, const std::array<Vec2, 3>& uvs,
                       MaterialIndex material, const Vec4& color);
    u32 current_index_offset() const { return static_cast<u32>(indices_.size()); }
    MaterialIndex current_material() const {
        return open_submeshes_.empty() ? kDefaultMaterial : open_submeshes_.back().material;
    }
};

/// Deterministic 64-bit PRNG (splitmix64) -- small, fast, well-distributed.
/// Used everywhere the engine needs reproducible randomness.
class Rng {
public:
    explicit Rng(u64 seed = 0x2545F4914F6CDD1Dull) : state_(seed == 0 ? 0x2545F4914F6CDD1Dull : seed) {}

    u64 next_u64();
    u32 next_u32() { return static_cast<u32>(next_u64() >> 32); }
    f32 next_f32();  ///< [0,1)
    f32 range(f32 min_value, f32 max_value) { return min_value + (max_value - min_value) * next_f32(); }
    i32 range_i32(i32 min_value, i32 max_value);  ///< inclusive bounds
    u32 range_u32(u32 min_value, u32 max_value);  ///< inclusive bounds

    void reseed(u64 seed) { state_ = seed == 0 ? 0x2545F4914F6CDD1Dull : seed; }
    u64 state() const { return state_; }

private:
    u64 state_;
};

}  // namespace aether

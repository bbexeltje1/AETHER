// AETHER Engine -- MeshBuilder implementation.
#include <Aether/Assets/MeshBuilder.h>

#include <Aether/Core/Assert.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <unordered_map>

namespace aether {

// ---------------------------------------------------------------------------
// Vertex helpers
// ---------------------------------------------------------------------------
u32 Vertex::pack_color(const Vec4& linear_rgba) {
    const auto q = [](f32 v) {
        const f32 c = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
        return static_cast<u32>(c * 255.0f + 0.5f);
    };
    return q(linear_rgba.x) | (q(linear_rgba.y) << 8) | (q(linear_rgba.z) << 16) |
           (q(linear_rgba.w) << 24);
}

Vec4 Vertex::unpack_color(u32 packed) {
    return Vec4(static_cast<f32>(packed & 0xFFu) / 255.0f,
                static_cast<f32>((packed >> 8) & 0xFFu) / 255.0f,
                static_cast<f32>((packed >> 16) & 0xFFu) / 255.0f,
                static_cast<f32>((packed >> 24) & 0xFFu) / 255.0f);
}

// ---------------------------------------------------------------------------
// MeshData
// ---------------------------------------------------------------------------
void MeshData::clear() {
    vertices.clear();
    indices.clear();
    submeshes.clear();
    bounds = MeshBounds{};
}

bool MeshData::has_finite_data() const {
    for (const Vertex& v : vertices) {
        if (!is_finite(v.position) || !is_finite(v.normal) || !std::isfinite(v.uv.x) ||
            !std::isfinite(v.uv.y)) {
            return false;
        }
    }
    return true;
}

bool MeshData::validate_and_finalize() {
    if (vertices.empty() || indices.empty()) {
        return false;
    }
    if (indices.size() % 3 != 0) {
        return false;  // every mesh must be whole triangles
    }
    // Index range check: a hard error, not something to silently repair.
    const u32 vertex_limit = static_cast<u32>(vertices.size());
    for (u32 index : indices) {
        if (index >= vertex_limit) {
            return false;
        }
    }
    if (!has_finite_data()) {
        return false;
    }

    // Drop degenerate triangles (repeated indices or zero-area faces). This is
    // routine for procedural geometry, so it is not an error -- but submesh
    // ranges must be remapped so they still cover exactly the kept triangles.
    std::vector<u32> filtered;
    std::vector<SubMesh> rebuilt;
    filtered.reserve(indices.size());
    for (usize i = 0; i + 2 < indices.size(); i += 3) {
        const u32 a = indices[i];
        const u32 b = indices[i + 1];
        const u32 c = indices[i + 2];
        if (a == b || b == c || a == c) continue;
        const Vec3 ab = vertices[b].position - vertices[a].position;
        const Vec3 ac = vertices[c].position - vertices[a].position;
        if (glm::length2(glm::cross(ab, ac)) < 1e-14f) continue;

        MaterialIndex material = kDefaultMaterial;
        for (const SubMesh& submesh : submeshes) {
            if (i >= submesh.index_offset && i < submesh.index_offset + submesh.index_count) {
                material = submesh.material;
                break;
            }
        }
        const u32 offset = static_cast<u32>(filtered.size());
        if (rebuilt.empty() || rebuilt.back().material != material) {
            rebuilt.push_back(SubMesh{offset, 3, material});
        } else {
            rebuilt.back().index_count += 3;
        }
        filtered.push_back(a);
        filtered.push_back(b);
        filtered.push_back(c);
    }
    indices.swap(filtered);
    if (indices.empty()) {
        return false;
    }
    submeshes.swap(rebuilt);

    // Bounds and centre of mass (area-weighted triangle centroids).
    bounds.bounds = Aabb{};
    for (const Vertex& v : vertices) {
        bounds.bounds.grow(v.position);
    }
    Vec3 weighted{0.0f};
    f64 total_area = 0.0;
    for (usize i = 0; i + 2 < indices.size(); i += 3) {
        const Vec3& a = vertices[indices[i]].position;
        const Vec3& b = vertices[indices[i + 1]].position;
        const Vec3& c = vertices[indices[i + 2]].position;
        const f64 area = static_cast<f64>(glm::length(glm::cross(b - a, c - a))) * 0.5;
        weighted += (a + b + c) / 3.0f * static_cast<f32>(area);
        total_area += area;
    }
    bounds.center_of_mass =
        total_area > 1e-9 ? weighted / static_cast<f32>(total_area) : bounds.bounds.center();
    return true;
}

void MeshData::recompute_normals() {
    for (Vertex& v : vertices) {
        v.normal = Vec3(0.0f);
    }
    for (usize i = 0; i + 2 < indices.size(); i += 3) {
        Vertex& a = vertices[indices[i]];
        Vertex& b = vertices[indices[i + 1]];
        Vertex& c = vertices[indices[i + 2]];
        const Vec3 n = glm::cross(b.position - a.position, c.position - a.position);
        a.normal += n;
        b.normal += n;
        c.normal += n;
    }
    for (Vertex& v : vertices) {
        const f32 len = glm::length(v.normal);
        v.normal = len > 1e-12f ? v.normal / len : Vec3(0.0f, 1.0f, 0.0f);
    }
}

std::string MeshData::stats_json() const {
    std::ostringstream out;
    out.precision(5);
    const Vec3 size = bounds.bounds.is_valid() ? bounds.bounds.size() : Vec3(0.0f);
    out << "{\"vertices\":" << vertices.size() << ",\"triangles\":" << triangle_count()
        << ",\"submeshes\":" << submeshes.size() << ",\"gpu_bytes\":" << gpu_bytes()
        << ",\"size\":[" << size.x << "," << size.y << "," << size.z << "]"
        << ",\"finite\":" << (has_finite_data() ? "true" : "false") << "}";
    return out.str();
}

// ---------------------------------------------------------------------------
// CollisionShapeDescription
// ---------------------------------------------------------------------------
CollisionShapeDescription CollisionShapeDescription::make_box(const Vec3& half_extents,
                                                             const Vec3& offset) {
    CollisionShapeDescription s;
    s.type = CollisionShapeType::Box;
    s.half_extents = half_extents;
    s.offset = offset;
    return s;
}

CollisionShapeDescription CollisionShapeDescription::make_sphere(f32 radius, const Vec3& offset) {
    CollisionShapeDescription s;
    s.type = CollisionShapeType::Sphere;
    s.radius = radius;
    s.offset = offset;
    return s;
}

CollisionShapeDescription CollisionShapeDescription::make_capsule(f32 radius, f32 half_height,
                                                                 const Vec3& offset) {
    CollisionShapeDescription s;
    s.type = CollisionShapeType::Capsule;
    s.radius = radius;
    s.half_height = half_height;
    s.offset = offset;
    return s;
}

CollisionShapeDescription CollisionShapeDescription::make_cylinder(f32 radius, f32 half_height,
                                                                  const Vec3& offset) {
    CollisionShapeDescription s;
    s.type = CollisionShapeType::Cylinder;
    s.radius = radius;
    s.half_height = half_height;
    s.offset = offset;
    return s;
}

CollisionShapeDescription CollisionShapeDescription::make_hull(std::vector<Vec3> points) {
    CollisionShapeDescription s;
    s.type = CollisionShapeType::ConvexHull;
    s.hull_points = std::move(points);
    return s;
}

CollisionShapeDescription CollisionShapeDescription::make_compound(
    std::vector<CollisionShapeDescription> parts) {
    CollisionShapeDescription s;
    s.type = CollisionShapeType::Compound;
    s.children = std::move(parts);
    return s;
}

const char* CollisionShapeDescription::type_name() const {
    switch (type) {
        case CollisionShapeType::None:         return "none";
        case CollisionShapeType::Box:          return "box";
        case CollisionShapeType::Sphere:       return "sphere";
        case CollisionShapeType::Capsule:      return "capsule";
        case CollisionShapeType::Cylinder:     return "cylinder";
        case CollisionShapeType::ConvexHull:   return "convex_hull";
        case CollisionShapeType::Compound:     return "compound";
        case CollisionShapeType::TriangleMesh: return "triangle_mesh";
    }
    return "unknown";
}

bool CollisionShapeDescription::validate(std::string* why_not) const {
    const auto fail = [why_not](const char* reason) {
        if (why_not != nullptr) *why_not = reason;
        return false;
    };
    if (!is_finite(offset) || !is_finite(rotation)) {
        return fail("collision shape transform is not finite");
    }
    switch (type) {
        case CollisionShapeType::None:
            return fail("collision shape type is None");
        case CollisionShapeType::Box:
            if (glm::any(glm::lessThanEqual(half_extents, Vec3(0.0f))) ||
                !is_finite(half_extents)) {
                return fail("box half extents must be positive and finite");
            }
            return true;
        case CollisionShapeType::Sphere:
            if (!(radius > 0.0f) || !std::isfinite(radius)) {
                return fail("sphere radius must be positive and finite");
            }
            return true;
        case CollisionShapeType::Capsule:
        case CollisionShapeType::Cylinder:
            if (!(radius > 0.0f) || !std::isfinite(radius) || !(half_height > 0.0f) ||
                !std::isfinite(half_height)) {
                return fail("radius and half height must be positive and finite");
            }
            return true;
        case CollisionShapeType::ConvexHull: {
            if (hull_points.size() < 4) {
                return fail("convex hull requires at least 4 points");
            }
            for (const Vec3& p : hull_points) {
                if (!is_finite(p)) return fail("convex hull contains non-finite points");
            }
            return true;
        }
        case CollisionShapeType::Compound: {
            if (children.empty()) {
                return fail("compound shape has no children");
            }
            for (const CollisionShapeDescription& child : children) {
                if (child.type == CollisionShapeType::Compound || !child.validate(why_not)) {
                    return false;
                }
            }
            return true;
        }
        case CollisionShapeType::TriangleMesh:
            return true;
    }
    return fail("unknown collision shape type");
}

// ---------------------------------------------------------------------------
// MeshBuilder
// ---------------------------------------------------------------------------
MeshBuilder& MeshBuilder::reserve_vertices(usize count) {
    vertices_.reserve(count);
    return *this;
}

MeshBuilder& MeshBuilder::reserve_indices(usize count) {
    indices_.reserve(count);
    return *this;
}

u32 MeshBuilder::push_vertex(const Vertex& vertex) {
    const u32 index = static_cast<u32>(vertices_.size());
    vertices_.push_back(vertex);
    return index;
}

void MeshBuilder::emit_triangle(const std::array<Vec3, 3>& positions,
                                const std::array<Vec3, 3>& normals,
                                const std::array<Vec2, 3>& uvs, MaterialIndex material,
                                const Vec4& color) {
    const u32 packed = Vertex::pack_color(color);
    const u32 i0 = push_vertex(Vertex{positions[0], normals[0], uvs[0], packed});
    const u32 i1 = push_vertex(Vertex{positions[1], normals[1], uvs[1], packed});
    const u32 i2 = push_vertex(Vertex{positions[2], normals[2], uvs[2], packed});
    indices_.push_back(i0);
    indices_.push_back(i1);
    indices_.push_back(i2);
    triangle_materials_.push_back(material);
}

void MeshBuilder::emit_quad_shared(const std::array<Vertex, 4>& quad, MaterialIndex material) {
    // One flat normal for the face, four shared vertices -> two triangles.
    const Vec3 normal = glm::normalize(
        glm::cross(quad[1].position - quad[0].position, quad[2].position - quad[0].position));
    const u32 base = static_cast<u32>(vertices_.size());
    for (const Vertex& corner : quad) {
        Vertex vertex = corner;
        vertex.normal = normal;
        vertices_.push_back(vertex);
    }
    indices_.insert(indices_.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    triangle_materials_.push_back(material);
    triangle_materials_.push_back(material);
}

void MeshBuilder::add_triangle(const Vec3& a, const Vec3& b, const Vec3& c,
                               MaterialIndex material, const Vec4& color) {
    material = material == kDefaultMaterial && active_material_ != kDefaultMaterial
                   ? active_material_
                   : material;
    const Vec3 normal = glm::cross(b - a, c - a);
    const f32 len = glm::length(normal);
    const Vec3 n = len > 1e-12f ? normal / len : Vec3(0.0f, 1.0f, 0.0f);
    emit_triangle({a, b, c}, {n, n, n}, {Vec2{0.0f}, Vec2{1.0f, 0.0f}, Vec2{0.0f, 1.0f}},
                  material, color);
}

void MeshBuilder::add_triangle_ex(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& na,
                                  const Vec3& nb, const Vec3& nc, const Vec2& uva,
                                  const Vec2& uvb, const Vec2& uvc, MaterialIndex material,
                                  const Vec4& color) {
    emit_triangle({a, b, c}, {na, nb, nc}, {uva, uvb, uvc}, material, color);
}

void MeshBuilder::add_quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d,
                           MaterialIndex material, const Vec4& color) {
    add_triangle(a, b, c, material, color);
    add_triangle(a, c, d, material, color);
}

void MeshBuilder::add_quad_ex(const std::array<Vec3, 4>& positions,
                              const std::array<Vec2, 4>& uvs, MaterialIndex material,
                              const Vec4& color) {
    const Vec3 n = glm::normalize(
        glm::cross(positions[1] - positions[0], positions[2] - positions[0]));
    emit_triangle({positions[0], positions[1], positions[2]}, {n, n, n},
                  {uvs[0], uvs[1], uvs[2]}, material, color);
    emit_triangle({positions[0], positions[2], positions[3]}, {n, n, n},
                  {uvs[0], uvs[2], uvs[3]}, material, color);
}

void MeshBuilder::add_box_faces(const Vec3& half_extents, const Transform& transform,
                                const std::array<Vec4, 6>& face_colors,
                                MaterialIndex material) {
    if (material == kDefaultMaterial && active_material_ != kDefaultMaterial) {
        material = active_material_;
    }
    const f32 x = half_extents.x;
    const f32 y = half_extents.y;
    const f32 z = half_extents.z;
    const auto V = [&transform](f32 px, f32 py, f32 pz, const Vec4& colour) {
        return Vertex{transform.transform_point(Vec3(px, py, pz)), Vec3(0.0f),
                      Vec2(px * 0.5f + 0.5f, pz * 0.5f + 0.5f), Vertex::pack_color(colour)};
    };
    // Counter-clockwise when viewed from outside the box.
    emit_quad_shared({V(x, -y, z, face_colors[0]), V(x, -y, -z, face_colors[0]),
                      V(x, y, -z, face_colors[0]), V(x, y, z, face_colors[0])},
                     material);  // +X
    emit_quad_shared({V(-x, -y, -z, face_colors[1]), V(-x, -y, z, face_colors[1]),
                      V(-x, y, z, face_colors[1]), V(-x, y, -z, face_colors[1])},
                     material);  // -X
    emit_quad_shared({V(-x, y, z, face_colors[2]), V(x, y, z, face_colors[2]),
                      V(x, y, -z, face_colors[2]), V(-x, y, -z, face_colors[2])},
                     material);  // +Y
    emit_quad_shared({V(-x, -y, -z, face_colors[3]), V(x, -y, -z, face_colors[3]),
                      V(x, -y, z, face_colors[3]), V(-x, -y, z, face_colors[3])},
                     material);  // -Y
    emit_quad_shared({V(-x, -y, z, face_colors[4]), V(x, -y, z, face_colors[4]),
                      V(x, y, z, face_colors[4]), V(-x, y, z, face_colors[4])},
                     material);  // +Z
    emit_quad_shared({V(x, -y, -z, face_colors[5]), V(-x, -y, -z, face_colors[5]),
                      V(-x, y, -z, face_colors[5]), V(x, y, -z, face_colors[5])},
                     material);  // -Z
}

void MeshBuilder::add_box(const Vec3& half_extents, const Transform& transform,
                          MaterialIndex material, const Vec4& color) {
    add_box_faces(half_extents, transform,
                  {color, color, color, color, color, color}, material);
}

void MeshBuilder::add_cylinder(f32 radius_bottom, f32 radius_top, f32 half_height,
                               u32 segments, const Transform& transform, MaterialIndex material,
                               const Vec4& color, bool caps) {
    // Resolve the material once, exactly like add_box does. This used to be
    // dropped entirely, so every cylinder quietly joined the preceding
    // submesh: a battery housing could inherit a wall's material.
    if (material == kDefaultMaterial && active_material_ != kDefaultMaterial) {
        material = active_material_;
    }
    const auto push_triangle_material = [this, material]() {
        triangle_materials_.push_back(material);
    };
    segments = std::max<u32>(segments, 3);
    const f32 two_pi = static_cast<f32>(kPi) * 2.0f;
    const f32 slope =
        (radius_bottom - radius_top) / std::max(half_height * 2.0f, 1e-6f);

    // Side wall, smooth-shaded around the circumference.
    for (u32 i = 0; i < segments; ++i) {
        const f32 a0 = two_pi * static_cast<f32>(i) / static_cast<f32>(segments);
        const f32 a1 = two_pi * static_cast<f32>(i + 1) / static_cast<f32>(segments);
        const Vec3 n0 = glm::normalize(Vec3(std::cos(a0), slope, std::sin(a0)));
        const Vec3 n1 = glm::normalize(Vec3(std::cos(a1), slope, std::sin(a1)));
        const Vec3 b0(radius_bottom * std::cos(a0), -half_height, radius_bottom * std::sin(a0));
        const Vec3 b1(radius_bottom * std::cos(a1), -half_height, radius_bottom * std::sin(a1));
        const Vec3 t0(radius_top * std::cos(a0), half_height, radius_top * std::sin(a0));
        const Vec3 t1(radius_top * std::cos(a1), half_height, radius_top * std::sin(a1));
        const f32 u0 = static_cast<f32>(i) / static_cast<f32>(segments);
        const f32 u1 = static_cast<f32>(i + 1) / static_cast<f32>(segments);
        const u32 i0 = push_vertex(Vertex{transform.transform_point(b0),
                                          transform.transform_direction(n0), Vec2(u0, 1.0f),
                                          Vertex::pack_color(color)});
        const u32 i1 = push_vertex(Vertex{transform.transform_point(b1),
                                          transform.transform_direction(n1), Vec2(u1, 1.0f),
                                          Vertex::pack_color(color)});
        const u32 i2 = push_vertex(Vertex{transform.transform_point(t1),
                                          transform.transform_direction(n1), Vec2(u1, 0.0f),
                                          Vertex::pack_color(color)});
        const u32 i3 = push_vertex(Vertex{transform.transform_point(t0),
                                          transform.transform_direction(n0), Vec2(u0, 0.0f),
                                          Vertex::pack_color(color)});
        // Counter-clockwise seen from outside.
        //
        // The order used to be {i0, i1, i2} / {i0, i2, i3}, which is clockwise from
        // outside: every side triangle of every cylinder was wound inward. The
        // renderer rejects back faces in screen space, so a cylinder - a rover
        // wheel, a battery housing, a generator drum, a solar panel post - drew its
        // far interior instead of its near wall and disappeared entirely from some
        // angles. The vertex normals were always outward, which is why the shading
        // of the surviving pixels looked correct and the bug read as poppmg rather
        // than as broken geometry.
        indices_.insert(indices_.end(), {i0, i2, i1, i0, i3, i2});
        push_triangle_material();
        push_triangle_material();
    }

    if (!caps) return;

    // Caps: solid vertex per ring plus a centre vertex keeps normals flat.
    const Vec3 up = transform.transform_direction(Vec3(0.0f, 1.0f, 0.0f));
    const Vec3 down = -up;
    const Vec3 top_center = transform.transform_point(Vec3(0.0f, half_height, 0.0f));
    const Vec3 bottom_center = transform.transform_point(Vec3(0.0f, -half_height, 0.0f));
    if (radius_top > 1e-5f) {
        const u32 center = push_vertex(
            Vertex{top_center, up, Vec2(0.5f), Vertex::pack_color(color)});
        std::vector<u32> ring;
        for (u32 i = 0; i < segments; ++i) {
            const f32 a = two_pi * static_cast<f32>(i) / static_cast<f32>(segments);
            ring.push_back(push_vertex(Vertex{
                transform.transform_point(
                    Vec3(radius_top * std::cos(a), half_height, radius_top * std::sin(a))),
                up, Vec2(0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)),
                Vertex::pack_color(color)}));
        }
        for (u32 i = 0; i < segments; ++i) {
            // CCW seen from +Y, matching the outward `up` normal on this ring.
            indices_.insert(indices_.end(),
                            {center, ring[(i + 1) % segments], ring[i]});
            push_triangle_material();
        }
    }
    if (radius_bottom > 1e-5f) {
        const u32 center = push_vertex(
            Vertex{bottom_center, down, Vec2(0.5f), Vertex::pack_color(color)});
        std::vector<u32> ring;
        for (u32 i = 0; i < segments; ++i) {
            const f32 a = two_pi * static_cast<f32>(i) / static_cast<f32>(segments);
            ring.push_back(push_vertex(Vertex{
                transform.transform_point(
                    Vec3(radius_bottom * std::cos(a), -half_height, radius_bottom * std::sin(a))),
                down, Vec2(0.5f + 0.5f * std::cos(a), 0.5f - 0.5f * std::sin(a)),
                Vertex::pack_color(color)}));
        }
        for (u32 i = 0; i < segments; ++i) {
            // CCW seen from -Y, matching the outward `down` normal.
            indices_.insert(indices_.end(),
                            {center, ring[i], ring[(i + 1) % segments]});
            push_triangle_material();
        }
    }
}

void MeshBuilder::add_sphere(f32 radius, u32 segments, u32 rings, const Transform& transform,
                             MaterialIndex material, const Vec4& color) {
    // Same material resolution as every other primitive. The `(void)material;`
    // that used to sit at the end of this function was hiding the fact that
    // spheres never recorded their material at all.
    if (material == kDefaultMaterial && active_material_ != kDefaultMaterial) {
        material = active_material_;
    }
    segments = std::max<u32>(segments, 3);
    rings = std::max<u32>(rings, 2);
    const f32 pi = static_cast<f32>(kPi);
    for (u32 r = 0; r < rings; ++r) {
        const f32 phi0 = pi * static_cast<f32>(r) / static_cast<f32>(rings);
        const f32 phi1 = pi * static_cast<f32>(r + 1) / static_cast<f32>(rings);
        for (u32 s = 0; s < segments; ++s) {
            const f32 theta0 = 2.0f * pi * static_cast<f32>(s) / static_cast<f32>(segments);
            const f32 theta1 = 2.0f * pi * static_cast<f32>(s + 1) / static_cast<f32>(segments);
            const auto point = [&](f32 phi, f32 theta) {
                const Vec3 n(std::sin(phi) * std::cos(theta), std::cos(phi),
                             std::sin(phi) * std::sin(theta));
                return Vertex{transform.transform_point(n * radius),
                              transform.transform_direction(n),
                              Vec2(theta / (2.0f * pi), phi / pi), Vertex::pack_color(color)};
            };
            const u32 i0 = push_vertex(point(phi0, theta0));
            const u32 i1 = push_vertex(point(phi0, theta1));
            const u32 i2 = push_vertex(point(phi1, theta1));
            const u32 i3 = push_vertex(point(phi1, theta0));
            indices_.insert(indices_.end(), {i0, i1, i2, i0, i2, i3});
            triangle_materials_.push_back(material);
            triangle_materials_.push_back(material);
        }
    }
}

void MeshBuilder::add_cone(f32 radius, f32 half_height, u32 segments, const Transform& transform,
                           MaterialIndex material, const Vec4& color) {
    add_cylinder(radius, 0.0f, half_height, segments, transform, material, color, true);
}

void MeshBuilder::add_capsule(f32 radius, f32 half_height, u32 segments, u32 cap_rings,
                              const Transform& transform, MaterialIndex material,
                              const Vec4& color) {
    segments = std::max<u32>(segments, 3);
    cap_rings = std::max<u32>(cap_rings, 1);
    // Approximate with a cylinder plus two hemispheres made of ring stacks.
    add_cylinder(radius, radius, half_height, segments, transform, material, color, false);
    const u32 hemi_rings = cap_rings;
    const f32 pi = static_cast<f32>(kPi);
    for (u32 hemisphere = 0; hemisphere < 2; ++hemisphere) {
        const f32 sign = hemisphere == 0 ? 1.0f : -1.0f;
        for (u32 r = 0; r < hemi_rings; ++r) {
            const f32 phi0 = 0.5f * pi * static_cast<f32>(r) / static_cast<f32>(hemi_rings);
            const f32 phi1 = 0.5f * pi * static_cast<f32>(r + 1) / static_cast<f32>(hemi_rings);
            for (u32 s = 0; s < segments; ++s) {
                const f32 theta0 =
                    2.0f * pi * static_cast<f32>(s) / static_cast<f32>(segments);
                const f32 theta1 =
                    2.0f * pi * static_cast<f32>(s + 1) / static_cast<f32>(segments);
                const auto point = [&](f32 phi, f32 theta) {
                    // `n` is already the outward unit normal on the correct half:
                    // the `sign * cos(phi)` puts the lower hemisphere's pole at -Y.
                    //
                    // The normal used to be `(n.x, sign * n.y, n.z)`, applying the
                    // sign a second time. On the lower half that negated the
                    // normal's Y, so the caps were lit as if they faced the other
                    // way: the shading flipped, the winding check disagreed with
                    // the geometry, and every capsule end rendered as a dark
                    // inside-out dome.
                    const Vec3 n(std::sin(phi) * std::cos(theta), sign * std::cos(phi),
                                 std::sin(phi) * std::sin(theta));
                    const Vec3 p = n * radius + Vec3(0.0f, sign * half_height, 0.0f);
                    return Vertex{transform.transform_point(p),
                                  transform.transform_direction(n),
                                  Vec2(theta / (2.0f * pi), phi / (0.5f * pi)),
                                  Vertex::pack_color(color)};
                };
                const u32 i0 = push_vertex(point(phi0, theta0));
                const u32 i1 = push_vertex(point(phi0, theta1));
                const u32 i2 = push_vertex(point(phi1, theta1));
                const u32 i3 = push_vertex(point(phi1, theta0));
                // The two hemispheres need opposite winding.
                //
                // The mirrored point() (sign * cos(phi) in Y) reverses the ring's
                // orientation, so one order cannot serve both: the upper half is
                // outward with {i0,i1,i2} and the lower half with {i0,i2,i1}. This
                // is not symmetric-looking on paper, which is why the previous
                // version - reversed for the lower half - had one end lit and the
                // other end culled from every angle.
                if (sign > 0.0f) {
                    indices_.insert(indices_.end(), {i0, i1, i2, i0, i2, i3});
                } else {
                    indices_.insert(indices_.end(), {i0, i2, i1, i0, i3, i2});
                }
                const MaterialIndex resolved =
                    material == kDefaultMaterial && active_material_ != kDefaultMaterial
                        ? active_material_
                        : material;
                triangle_materials_.push_back(resolved);
                triangle_materials_.push_back(resolved);
            }
        }
    }
}

void MeshBuilder::add_torus(f32 major_radius, f32 minor_radius, u32 major_segments,
                            u32 minor_segments, const Transform& transform, MaterialIndex material,
                            const Vec4& color) {
    major_segments = std::max<u32>(major_segments, 3);
    minor_segments = std::max<u32>(minor_segments, 3);
    const f32 two_pi = static_cast<f32>(kPi) * 2.0f;
    for (u32 i = 0; i < major_segments; ++i) {
        const f32 u0 = two_pi * static_cast<f32>(i) / static_cast<f32>(major_segments);
        const f32 u1 = two_pi * static_cast<f32>(i + 1) / static_cast<f32>(major_segments);
        for (u32 j = 0; j < minor_segments; ++j) {
            const f32 v0 = two_pi * static_cast<f32>(j) / static_cast<f32>(minor_segments);
            const f32 v1 = two_pi * static_cast<f32>(j + 1) / static_cast<f32>(minor_segments);
            const auto point = [&](f32 u, f32 v) {
                const Vec3 n(std::cos(v) * std::cos(u), std::sin(v),
                             std::cos(v) * std::sin(u));
                const Vec3 p(major_radius * std::cos(u), 0.0f, major_radius * std::sin(u));
                return Vertex{transform.transform_point(p + n * minor_radius),
                              transform.transform_direction(n),
                              Vec2(u / two_pi, v / two_pi), Vertex::pack_color(color)};
            };
            const u32 a = push_vertex(point(u0, v0));
            const u32 b = push_vertex(point(u1, v0));
            const u32 c = push_vertex(point(u1, v1));
            const u32 d = push_vertex(point(u0, v1));
            // Reversed: with u along the major circle and v around the tube, this
            // order points into the tube. The torus is the last primitive that was
            // still inside-out, and it is small enough that the symptom was not
            // "invisible" but "the ring is dark and disappears edge-on" - a
            // generator fuel-tank strap.
            indices_.insert(indices_.end(), {a, c, b, a, d, c});
            triangle_materials_.push_back(
                material == kDefaultMaterial && active_material_ != kDefaultMaterial
                    ? active_material_
                    : material);
            triangle_materials_.push_back(triangle_materials_.back());
        }
    }
}

void MeshBuilder::add_polygon_fan(const std::vector<Vec3>& positions, MaterialIndex material,
                                  const Vec4& color) {
    if (positions.size() < 3) return;
    Vec3 normal(0.0f);
    for (usize i = 0; i < positions.size(); ++i) {
        const Vec3& current = positions[i];
        const Vec3& next = positions[(i + 1) % positions.size()];
        normal += glm::cross(current, next);
    }
    const f32 len = glm::length(normal);
    normal = len > 1e-12f ? normal / len : Vec3(0.0f, 1.0f, 0.0f);
    for (usize i = 1; i + 1 < positions.size(); ++i) {
        emit_triangle({positions[0], positions[i], positions[i + 1]}, {normal, normal, normal},
                      {Vec2(0.5f), Vec2(0.0f), Vec2(1.0f, 0.0f)}, material, color);
    }
}

void MeshBuilder::begin_submesh(MaterialIndex material) {
    AETHER_ASSERT_MSG(open_submeshes_.empty(),
                      "MeshBuilder: nested submeshes are not supported");
    open_submeshes_.push_back(OpenSubmesh{active_material_, current_index_offset()});
    active_material_ = material;
}

void MeshBuilder::end_submesh() {
    AETHER_ASSERT_MSG(!open_submeshes_.empty(), "MeshBuilder: end_submesh without begin");
    active_material_ = open_submeshes_.back().material;
    open_submeshes_.pop_back();
}

void MeshBuilder::append(const MeshData& mesh, const Transform& transform) {
    if (mesh.vertices.empty() || mesh.indices.empty()) return;
    AETHER_ASSERT(vertices_.size() + mesh.vertices.size() < 0xFFFFFFFEull);
    const u32 vertex_base = static_cast<u32>(vertices_.size());
    const u32 index_base = static_cast<u32>(indices_.size());
    const Quat normal_rotation = glm::normalize(transform.rotation);
    for (const Vertex& v : mesh.vertices) {
        vertices_.push_back(Vertex{transform.transform_point(v.position),
                                   normal_rotation * v.normal, v.uv, v.color});
    }
    for (u32 index : mesh.indices) {
        indices_.push_back(vertex_base + index);
    }
    // Carry a material for every appended triangle so submesh coverage stays exact.
    for (usize i = 0; i + 2 < mesh.indices.size(); i += 3) {
        MaterialIndex material = kDefaultMaterial;
        for (const SubMesh& sm : mesh.submeshes) {
            if (i >= sm.index_offset && i < sm.index_offset + sm.index_count) {
                material = sm.material;
                break;
            }
        }
        triangle_materials_.push_back(material);
    }
    (void)index_base;
}

void MeshBuilder::append(const MeshBuilder& other, const Transform& transform) {
    append(other.build(), transform);
}

void MeshBuilder::set_random_seed(u64 seed) { random_state_ = seed == 0 ? 1 : seed; }

f32 MeshBuilder::random_f32(f32 min_value, f32 max_value) {
    Rng rng(random_state_);
    const f32 value = rng.next_f32();
    random_state_ = rng.state();
    return min_value + (max_value - min_value) * value;
}

u32 MeshBuilder::random_u32(u32 min_value, u32 max_value) {
    Rng rng(random_state_);
    const u32 value = rng.range_u32(min_value, max_value);
    random_state_ = rng.state();
    return value;
}

MeshData MeshBuilder::build() const {
    MeshData mesh;
    mesh.vertices = vertices_;
    mesh.indices = indices_;

    // Submesh ranges are contiguous runs of the same material. This is exact by
    // construction and survives appends of other builders' geometry.
    const usize triangle_count = indices_.size() / 3;
    u32 offset = 0;
    for (usize triangle = 0; triangle < triangle_count; ++triangle) {
        const MaterialIndex material = triangle < triangle_materials_.size()
                                           ? triangle_materials_[triangle]
                                           : kDefaultMaterial;
        if (mesh.submeshes.empty() || mesh.submeshes.back().material != material) {
            mesh.submeshes.push_back(SubMesh{offset, 3, material});
        } else {
            mesh.submeshes.back().index_count += 3;
        }
        offset += 3;
    }

    if (!mesh.validate_and_finalize()) {
        mesh.clear();
    }
    return mesh;
}

// ---------------------------------------------------------------------------
// Rng
// ---------------------------------------------------------------------------
u64 Rng::next_u64() {
    // splitmix64
    state_ += 0x9E3779B97F4A7C15ull;
    u64 z = state_;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

f32 Rng::next_f32() {
    // 24 bits of mantissa -> [0,1)
    return static_cast<f32>(next_u64() >> 40) * (1.0f / 16777216.0f);
}

i32 Rng::range_i32(i32 min_value, i32 max_value) {
    if (max_value <= min_value) return min_value;
    const u32 span = static_cast<u32>(max_value - min_value) + 1u;
    return min_value + static_cast<i32>(next_u32() % span);
}

u32 Rng::range_u32(u32 min_value, u32 max_value) {
    if (max_value <= min_value) return min_value;
    const u64 span = static_cast<u64>(max_value) - min_value + 1ull;
    return min_value + static_cast<u32>(next_u64() % span);
}

}  // namespace aether

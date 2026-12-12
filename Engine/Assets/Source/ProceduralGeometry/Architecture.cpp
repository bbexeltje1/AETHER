// AETHER Engine -- procedural architecture generators.
#include <Aether/Assets/ProceduralGeometry/Architecture.h>

#include <Aether/Core/Assert.h>

#include <algorithm>
#include <cmath>

namespace aether::proc {

namespace {

/// Emits the six faces of a box whose Y range is [y_min, y_max] rather than
/// symmetric around the origin. Architecture work needs this constantly.
void add_box_span(MeshBuilder& builder, const Vec3& min_corner, const Vec3& max_corner,
                  const std::array<Vec4, 6>& colors, MaterialIndex material = kDefaultMaterial) {
    const Vec3 centre = (min_corner + max_corner) * 0.5f;
    const Vec3 half = (max_corner - min_corner) * 0.5f;
    builder.add_box_faces(half, Transform{centre}, colors, material);
}

void add_box_span(MeshBuilder& builder, const Vec3& min_corner, const Vec3& max_corner,
                  const Vec4& color, MaterialIndex material = kDefaultMaterial) {
    add_box_span(builder, min_corner, max_corner, {color, color, color, color, color, color},
                 material);
}

Vec4 shade(const Vec4& base, f32 factor) {
    return Vec4{base.x * factor, base.y * factor, base.z * factor, base.w};
}

}  // namespace

// ---------------------------------------------------------------------------
// Wall
// ---------------------------------------------------------------------------
GeneratedAsset generate_wall(const WallParams& params) {
    GeneratedAsset asset;
    asset.name = "wall";
    asset.triangle_budget = 1500;
    asset.mass_kg = 0.0f;  // static architecture

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 ht = params.thickness * 0.5f;
    const f32 band_height = params.height * 0.38f;

    if (params.with_lower_band) {
        add_box_span(b, Vec3(-hw, 0.0f, -ht), Vec3(hw, band_height, ht),
                     {shade(params.lower_color, 0.9f), shade(params.lower_color, 1.1f),
                      shade(params.lower_color, 1.15f), shade(params.lower_color, 0.7f),
                      params.lower_color, shade(params.lower_color, 0.85f)});
        add_box_span(b, Vec3(-hw, band_height, -ht),
                     Vec3(hw, band_height + 0.05f, ht + 0.03f), palette::kDarkMetal);
        add_box_span(b, Vec3(-hw, band_height + 0.05f, -ht), Vec3(hw, params.height, ht),
                     {shade(params.upper_color, 0.9f), shade(params.upper_color, 1.1f),
                      shade(params.upper_color, 1.2f), shade(params.upper_color, 0.7f),
                      params.upper_color, shade(params.upper_color, 0.85f)});
    } else {
        add_box_span(b, Vec3(-hw, 0.0f, -ht), Vec3(hw, params.height, ht),
                     {shade(params.upper_color, 0.9f), shade(params.upper_color, 1.1f),
                      shade(params.upper_color, 1.2f), shade(params.upper_color, 0.7f),
                      params.upper_color, shade(params.upper_color, 0.85f)});
    }

    // Window cut-out is represented by a recessed frame + glass panel rather
    // than boolean geometry: cheaper, and reads correctly at our silhouette level.
    if (params.with_window) {
        const f32 ww = params.window_width * 0.5f;
        const f32 wh = params.window_height * 0.5f;
        const f32 cy = params.window_center_height;
        // Recessed dark frame on both faces.
        add_box_span(b, Vec3(-ww - 0.08f, cy - wh - 0.08f, ht - 0.01f),
                     Vec3(ww + 0.08f, cy + wh + 0.08f, ht + 0.06f), palette::kDarkMetal);
        add_box_span(b, Vec3(-ww - 0.08f, cy - wh - 0.08f, -ht - 0.06f),
                     Vec3(ww + 0.08f, cy + wh + 0.08f, -ht + 0.01f), palette::kDarkMetal);
        // Glass panes.
        add_box_span(b, Vec3(-ww, cy - wh, ht - 0.03f), Vec3(ww, cy + wh, ht + 0.02f),
                     palette::kGlass);
        add_box_span(b, Vec3(-ww, cy - wh, -ht - 0.02f), Vec3(ww, cy + wh, -ht + 0.03f),
                     palette::kGlass);
    }

    if (params.with_ribs) {
        // Vertical ribs give the wall a readable industrial rhythm at distance.
        const u32 rib_count = std::max<u32>(2, static_cast<u32>(params.width / 1.0f) + 1);
        for (u32 i = 0; i < rib_count; ++i) {
            const f32 x = -hw + params.width * static_cast<f32>(i) /
                                    static_cast<f32>(rib_count - 1);
            const f32 rib_w = 0.06f;
            add_box_span(b, Vec3(x - rib_w, band_height + 0.05f, -ht - 0.045f),
                         Vec3(x + rib_w, params.height - 0.02f, ht + 0.045f),
                         palette::kDarkMetal);
        }
        // Top cap rail.
        add_box_span(b, Vec3(-hw, params.height - 0.02f, -ht - 0.05f),
                     Vec3(hw, params.height + 0.06f, ht + 0.05f), palette::kHullGrey);
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(
        Vec3(hw, params.height * 0.5f, ht), Vec3(0.0f, params.height * 0.5f, 0.0f));
    return asset;
}

// ---------------------------------------------------------------------------
// Floor
// ---------------------------------------------------------------------------
GeneratedAsset generate_floor(const FloorParams& params) {
    GeneratedAsset asset;
    asset.name = "floor";
    asset.triangle_budget = 1500;
    asset.mass_kg = 0.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hl = params.length * 0.5f;
    const f32 ht = params.thickness * 0.5f;

    // Base slab.
    add_box_span(b, Vec3(-hw, -ht, -hl), Vec3(hw, ht, hl),
                 {shade(params.color, 1.05f), shade(params.color, 0.95f),
                  shade(params.color, 1.2f), shade(params.color, 0.55f),
                  shade(params.color, 1.0f), shade(params.color, 0.9f)});

    // Deck plating seams: thin darker strips slightly above the surface.
    const u32 rows = std::max<u32>(1, params.plate_rows);
    const u32 cols = std::max<u32>(1, params.plate_columns);
    for (u32 r = 1; r < rows; ++r) {
        const f32 z = -hl + params.length * static_cast<f32>(r) / static_cast<f32>(rows);
        add_box_span(b, Vec3(-hw, ht, z - 0.015f), Vec3(hw, ht + 0.006f, z + 0.015f),
                     palette::kDarkMetal);
    }
    for (u32 c = 1; c < cols; ++c) {
        const f32 x = -hw + params.width * static_cast<f32>(c) / static_cast<f32>(cols);
        add_box_span(b, Vec3(x - 0.015f, ht, -hl), Vec3(x + 0.015f, ht + 0.006f, hl),
                     palette::kDarkMetal);
    }
    // Edge trim, also the visual cue for walkable extent.
    add_box_span(b, Vec3(-hw, ht, -hl), Vec3(hw, ht + 0.02f, -hl + 0.06f),
                 palette::kAccentAmber);
    add_box_span(b, Vec3(-hw, ht, hl - 0.06f), Vec3(hw, ht + 0.02f, hl),
                 palette::kAccentAmber);

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(Vec3(hw, ht, hl));
    return asset;
}

// ---------------------------------------------------------------------------
// Door frame and leaf
// ---------------------------------------------------------------------------
GeneratedAsset generate_door_frame(const DoorParams& params) {
    GeneratedAsset asset;
    asset.name = "door_frame";
    asset.triangle_budget = 800;
    asset.mass_kg = 0.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hd = params.frame_depth * 0.5f;
    const f32 post = 0.10f;
    const f32 h = params.height;

    // Side posts.
    add_box_span(b, Vec3(-hw - post, 0.0f, -hd), Vec3(-hw, h, hd), params.frame_color);
    add_box_span(b, Vec3(hw, 0.0f, -hd), Vec3(hw + post, h, hd), params.frame_color);
    // Lintel.
    add_box_span(b, Vec3(-hw - post, h, -hd), Vec3(hw + post, h + post, hd),
                 params.frame_color);
    // Threshold plate.
    add_box_span(b, Vec3(-hw, 0.0f, -hd), Vec3(hw, 0.02f, hd), palette::kAccentAmber);

    // Centre mullion for split doors.
    if (params.split_centre) {
        add_box_span(b, Vec3(-0.02f, 0.02f, -hd - 0.01f), Vec3(0.02f, h, hd + 0.01f),
                     palette::kDarkMetal);
    }

    if (params.powered_indicator) {
        // Small status lamp above the frame: gameplay code drives its colour by
        // swapping the material, the geometry stays identical.
        add_box_span(b, Vec3(-0.1f, h + post, hd), Vec3(0.1f, h + post + 0.08f, hd + 0.05f),
                     palette::kAccentCyan);
        add_box_span(b, Vec3(-0.12f, h + post - 0.03f, hd), Vec3(0.12f, h + post, hd + 0.03f),
                     palette::kDarkMetal);
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(Vec3(hw + post, h * 0.5f, hd),
                                                          Vec3(0.0f, h * 0.5f, 0.0f));
    return asset;
}

GeneratedAsset generate_door_leaf(const DoorLeafParams& params) {
    GeneratedAsset asset;
    asset.name = "door_leaf";
    asset.triangle_budget = 400;
    asset.mass_kg = 45.0f;  // heavy sliding plate: needs power to move

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 ht = params.thickness * 0.5f;
    const f32 h = params.height;

    add_box_span(b, Vec3(-hw, 0.0f, -ht), Vec3(hw, h, ht),
                 {shade(params.color, 0.85f), shade(params.color, 1.05f),
                  shade(params.color, 1.15f), shade(params.color, 0.7f),
                  params.color, shade(params.color, 0.9f)});

    // Horizontal stiffener ribs + a hazard stripe at the bottom edge.
    for (u32 i = 1; i <= 3; ++i) {
        const f32 y = h * static_cast<f32>(i) / 4.0f;
        add_box_span(b, Vec3(-hw + 0.04f, y - 0.02f, -ht - 0.02f),
                     Vec3(hw - 0.04f, y + 0.02f, ht + 0.02f), palette::kDarkMetal);
    }
    add_box_span(b, Vec3(-hw, 0.0f, -ht - 0.015f), Vec3(hw, 0.08f, ht + 0.015f),
                 palette::kAccentAmber);
    // Leading edge bumper (points along slide_direction).
    const f32 edge = params.slide_direction > 0.0f ? hw : -hw;
    add_box_span(b, Vec3(edge - 0.03f * params.slide_direction, 0.0f, -ht - 0.03f),
                 Vec3(edge, h, ht + 0.03f), palette::kDarkMetal);

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(Vec3(hw, h * 0.5f, ht),
                                                          Vec3(0.0f, h * 0.5f, 0.0f));
    return asset;
}

// ---------------------------------------------------------------------------
// Corridor
// ---------------------------------------------------------------------------
GeneratedAsset generate_corridor(const CorridorParams& params) {
    GeneratedAsset asset;
    asset.name = "corridor";
    asset.triangle_budget = 1500;
    asset.mass_kg = 0.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hl = params.length * 0.5f;
    const f32 wt = params.wall_thickness;

    // Floor and ceiling.
    add_box_span(b, Vec3(-hw, -wt, -hl), Vec3(hw, 0.0f, hl), palette::kDeckPlate);
    add_box_span(b, Vec3(-hw, params.height, -hl), Vec3(hw, params.height + wt, hl),
                 shade(palette::kDarkMetal, 1.1f));
    // Side walls.
    add_box_span(b, Vec3(-hw, 0.0f, -hl), Vec3(-hw + wt, params.height, hl),
                 palette::kWallPanel);
    add_box_span(b, Vec3(hw - wt, 0.0f, -hl), Vec3(hw, params.height, hl),
                 palette::kWallPanel);

    // Structural ribs.
    const u32 rib_count =
        std::max<u32>(2, static_cast<u32>(params.length / std::max(params.rib_spacing, 0.25f)));
    for (u32 i = 0; i <= rib_count; ++i) {
        const f32 z = -hl + params.length * static_cast<f32>(i) / static_cast<f32>(rib_count);
        add_box_span(b, Vec3(-hw, 0.0f, z - 0.05f), Vec3(-hw + wt + 0.06f, params.height, z + 0.05f),
                     palette::kDarkMetal);
        add_box_span(b, Vec3(hw - wt - 0.06f, 0.0f, z - 0.05f), Vec3(hw, params.height, z + 0.05f),
                     palette::kDarkMetal);
        add_box_span(b, Vec3(-hw, params.height - 0.12f, z - 0.05f),
                     Vec3(hw, params.height, z + 0.05f), palette::kDarkMetal);
    }

    if (params.light_strips) {
        // Emissive strip material is assigned by index in-game; geometry only.
        for (u32 i = 0; i < rib_count; ++i) {
            const f32 z0 = -hl + params.length * static_cast<f32>(i) / static_cast<f32>(rib_count);
            const f32 z1 =
                -hl + params.length * static_cast<f32>(i + 1) / static_cast<f32>(rib_count);
            add_box_span(b, Vec3(-0.06f, params.height - 0.02f, z0 + 0.12f),
                         Vec3(0.06f, params.height, z1 - 0.12f), palette::kAccentCyan);
        }
    }

    asset.mesh = b.build();
    // Corridor collision is a compound of floor slab + two walls, giving the
    // player a proper enclosing volume without a detailed mesh collider.
    asset.collision = CollisionShapeDescription::make_compound(
        {CollisionShapeDescription::make_box(Vec3(hw, wt * 0.5f, hl), Vec3(0.0f, -wt * 0.5f, 0.0f)),
         CollisionShapeDescription::make_box(Vec3(wt * 0.5f, params.height * 0.5f, hl),
                                             Vec3(-hw + wt * 0.5f, params.height * 0.5f, 0.0f)),
         CollisionShapeDescription::make_box(Vec3(wt * 0.5f, params.height * 0.5f, hl),
                                             Vec3(hw - wt * 0.5f, params.height * 0.5f, 0.0f)),
         CollisionShapeDescription::make_box(Vec3(hw, wt * 0.5f, hl),
                                             Vec3(0.0f, params.height + wt * 0.5f, 0.0f))});
    return asset;
}

// ---------------------------------------------------------------------------
// Platform
// ---------------------------------------------------------------------------
GeneratedAsset generate_platform(const PlatformParams& params) {
    GeneratedAsset asset;
    asset.name = "platform";
    asset.triangle_budget = 1500;
    asset.mass_kg = 0.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hd = params.depth * 0.5f;
    const f32 ht = params.thickness * 0.5f;

    add_box_span(b, Vec3(-hw, -ht, -hd), Vec3(hw, ht, hd),
                 {shade(params.color, 1.1f), shade(params.color, 0.9f),
                  shade(params.color, 1.25f), shade(params.color, 0.5f),
                  shade(params.color, 1.0f), shade(params.color, 0.85f)});

    // Under-deck trusses: cheap silhouettes that read as structure.
    const u32 truss_count = std::max<u32>(2, static_cast<u32>(params.width / 2.0f));
    for (u32 i = 0; i <= truss_count; ++i) {
        const f32 x = -hw + params.width * static_cast<f32>(i) / static_cast<f32>(truss_count);
        add_box_span(b, Vec3(x - 0.05f, -ht - 0.22f, -hd), Vec3(x + 0.05f, -ht, hd),
                     palette::kDarkMetal);
    }

    if (params.with_railing) {
        const f32 rh = params.railing_height;
        const f32 post = 0.035f;
        const u32 posts_per_side =
            std::max<u32>(2, static_cast<u32>(params.width / 1.5f) + 1);
        for (u32 i = 0; i < posts_per_side; ++i) {
            const f32 x = -hw + params.width * static_cast<f32>(i) /
                                    static_cast<f32>(posts_per_side - 1);
            add_box_span(b, Vec3(x - post, ht, -hd), Vec3(x + post, ht + rh, -hd + 0.07f),
                         palette::kAccentAmber);
        }
        add_box_span(b, Vec3(-hw, ht + rh - 0.05f, -hd), Vec3(hw, ht + rh, -hd + 0.07f),
                     palette::kAccentAmber);
        add_box_span(b, Vec3(-hw, ht + rh * 0.5f, -hd), Vec3(hw, ht + rh * 0.5f + 0.03f, -hd + 0.05f),
                     palette::kAccentAmber);
        // Side rails.
        for (int side = -1; side <= 1; side += 2) {
            const f32 x = static_cast<f32>(side) * hw;
            add_box_span(b, Vec3(x - 0.035f, ht + rh - 0.05f, -hd), Vec3(x + 0.035f, ht + rh, hd),
                         palette::kAccentAmber);
            for (u32 i = 0; i < 3; ++i) {
                const f32 z = -hd + params.depth * static_cast<f32>(i) / 2.0f;
                add_box_span(b, Vec3(x - 0.03f, ht, z - 0.03f), Vec3(x + 0.03f, ht + rh, z + 0.03f),
                             palette::kAccentAmber);
            }
        }
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(Vec3(hw, ht, hd));
    return asset;
}

// ---------------------------------------------------------------------------
// Beam (I-profile between two points)
// ---------------------------------------------------------------------------
GeneratedAsset generate_beam(const BeamParams& params) {
    GeneratedAsset asset;
    asset.name = "beam";
    asset.triangle_budget = 200;
    asset.mass_kg = 0.0f;

    const Vec3 delta = params.end - params.start;
    const f32 length = glm::length(delta);
    if (length < 1e-4f) {
        asset.mesh.clear();
        return asset;
    }

    MeshBuilder b;
    const f32 s = params.cross_section * 0.5f;
    const f32 web = s * params.web_ratio * 2.0f;

    // Build in local space along +X, then transform onto the segment.
    MeshBuilder local;
    add_box_span(local, Vec3(0.0f, -s, -web * 0.5f), Vec3(length, s, web * 0.5f), params.color);
    add_box_span(local, Vec3(0.0f, s - web, -s), Vec3(length, s, s), shade(params.color, 1.15f));
    add_box_span(local, Vec3(0.0f, -s, -s), Vec3(length, -s + web, s),
                 shade(params.color, 0.8f));

    const Vec3 direction = delta / length;
    const Vec3 up_reference = std::abs(direction.y) > 0.99f ? Vec3(1.0f, 0.0f, 0.0f)
                                                            : Vec3(0.0f, 1.0f, 0.0f);
    // Build an orthonormal basis whose local +X maps to `direction`.
    const Vec3 right = glm::normalize(glm::cross(up_reference, direction));
    const Vec3 up = glm::cross(direction, right);
    // glm::mat3(x_axis, y_axis, z_axis) treats arguments as *columns*, so
    // local X -> direction, local Y -> up, local Z -> right.
    const Mat3 basis(direction, up, right);
    const Quat rotation = glm::quat_cast(basis);
    b.append(local, Transform{params.start, rotation, Vec3(1.0f)});

    asset.mesh = b.build();
    // Bounding box collision along the beam axis (compound of two boxes when
    // diagonal, so blocks and ramps behave sensibly).
    const Vec3 centre = (params.start + params.end) * 0.5f;
    const Vec3 half = glm::abs(delta) * 0.5f + Vec3(s);
    asset.collision = CollisionShapeDescription::make_box(half, centre);
    asset.collision.rotation = Quat{1.0f, 0.0f, 0.0f, 0.0f};
    return asset;
}

// ---------------------------------------------------------------------------
// Modular building section
// ---------------------------------------------------------------------------
GeneratedAsset generate_modular_section(const ModularSectionParams& params) {
    GeneratedAsset asset;
    asset.name = "modular_section";
    asset.triangle_budget = 1500;
    asset.mass_kg = 0.0f;

    // Assembled from the wall/floor generators -- this is the reusable component
    // strategy from the brief: one room module instead of bespoke art. Edit the
    // wall generator and every room in the outpost follows.
    MeshBuilder builder;
    const f32 hw = params.width * 0.5f;
    const f32 hd = params.depth * 0.5f;

    FloorParams floor;
    floor.width = params.width;
    floor.length = params.depth;
    builder.append(generate_floor(floor).mesh);

    WallParams wall;
    wall.height = params.height;
    wall.width = params.width;
    wall.thickness = 0.15f;

    // Back wall (behind -Z).
    wall.with_window = false;
    builder.append(generate_wall(wall).mesh,
                   Transform{Vec3(0.0f, 0.0f, -hd + wall.thickness * 0.5f),
                             glm::angleAxis(0.0f, Vec3(0.0f, 1.0f, 0.0f))});

    // Side walls, rotated 90 degrees around Y.
    WallParams side = wall;
    side.width = params.depth;
    side.with_window = true;
    const Quat rotate_left = glm::angleAxis(static_cast<f32>(kPi) * 0.5f, Vec3(0.0f, 1.0f, 0.0f));
    const Quat rotate_right =
        glm::angleAxis(-static_cast<f32>(kPi) * 0.5f, Vec3(0.0f, 1.0f, 0.0f));
    builder.append(generate_wall(side).mesh,
                   Transform{Vec3(-hw + side.thickness * 0.5f, 0.0f, 0.0f), rotate_left});
    builder.append(generate_wall(side).mesh,
                   Transform{Vec3(hw - side.thickness * 0.5f, 0.0f, 0.0f), rotate_right});

    if (params.open_front) {
        // Front is a doorway wall built from two short wall segments plus a
        // lintel, mirroring how the outpost interior is actually laid out.
        const f32 side_width = (params.width - params.doorway_width) * 0.5f;
        if (side_width > 0.05f) {
            WallParams front = wall;
            front.width = side_width;
            front.height = params.height;
            front.with_ribs = false;
            const f32 offset_x = (params.doorway_width + side_width) * 0.5f;
            builder.append(generate_wall(front).mesh,
                           Transform{Vec3(-offset_x, 0.0f, hd - wall.thickness * 0.5f)});
            builder.append(generate_wall(front).mesh,
                           Transform{Vec3(offset_x, 0.0f, hd - wall.thickness * 0.5f)});
        }
        if (params.with_doorway) {
            const f32 lintel_height = params.height - params.doorway_height;
            if (lintel_height > 0.02f) {
                MeshBuilder lintel;
                add_box_span(lintel, Vec3(-params.doorway_width * 0.5f, params.doorway_height,
                                          hd - wall.thickness),
                             Vec3(params.doorway_width * 0.5f, params.height, hd),
                             palette::kWallPanel);
                builder.append(lintel.build());
            }
            DoorParams door;
            door.width = params.doorway_width;
            door.height = params.doorway_height;
            builder.append(generate_door_frame(door).mesh,
                           Transform{Vec3(0.0f, 0.0f, hd - wall.thickness * 0.5f)});
        }
    } else {
        builder.append(generate_wall(wall).mesh, Transform{Vec3(0.0f, 0.0f, hd)});
    }

    if (params.with_ceiling) {
        MeshBuilder ceiling;
        add_box_span(ceiling, Vec3(-hw, params.height, -hd), Vec3(hw, params.height + 0.12f, hd),
                     shade(palette::kDarkMetal, 1.15f));
        // Ceiling light strips: the "power restored" visual payoff.
        for (int i = -1; i <= 1; ++i) {
            const f32 z = static_cast<f32>(i) * hd * 0.45f;
            add_box_span(ceiling, Vec3(-hw * 0.35f, params.height - 0.04f, z - 0.08f),
                         Vec3(hw * 0.35f, params.height, z + 0.08f), palette::kAccentCyan);
        }
        builder.append(ceiling.build());
    }

    asset.mesh = builder.build();
    asset.collision = CollisionShapeDescription::make_compound(
        {CollisionShapeDescription::make_box(Vec3(hw, 0.06f, hd), Vec3(0.0f, -0.06f, 0.0f)),
         CollisionShapeDescription::make_box(Vec3(hw, params.height * 0.5f, 0.08f),
                                             Vec3(0.0f, params.height * 0.5f, -hd + 0.08f)),
         CollisionShapeDescription::make_box(Vec3(0.08f, params.height * 0.5f, hd),
                                             Vec3(-hw + 0.08f, params.height * 0.5f, 0.0f)),
         CollisionShapeDescription::make_box(Vec3(0.08f, params.height * 0.5f, hd),
                                             Vec3(hw - 0.08f, params.height * 0.5f, 0.0f))});
    return asset;
}

GeneratedAsset generate_stairs(const StairsParams& params) {
    GeneratedAsset asset;
    asset.name = "stairs";
    asset.triangle_budget = 1200;
    asset.mass_kg = 0.0f;

    MeshBuilder b;
    const u32 steps = std::max<u32>(2, params.step_count);
    const f32 rise = params.total_height / static_cast<f32>(steps);
    const f32 hw = params.width * 0.5f;
    const f32 total_depth = params.step_depth * static_cast<f32>(steps);

    // Treads: each step is a solid block so collision matches visuals.
    for (u32 i = 0; i < steps; ++i) {
        const f32 y0 = rise * static_cast<f32>(i);
        const f32 z0 = total_depth * 0.5f - params.step_depth * static_cast<f32>(i);
        const f32 z1 = z0 - params.step_depth;
        add_box_span(b, Vec3(-hw, y0, z1), Vec3(hw, y0 + rise, z0),
                     (i % 2 == 0) ? params.color : shade(params.color, 0.92f));
        add_box_span(b, Vec3(-hw, y0 + rise - 0.01f, z0 - 0.03f), Vec3(hw, y0 + rise, z0),
                     palette::kAccentAmber);
    }
    // Stringers on both sides.
    for (int side = -1; side <= 1; side += 2) {
        const f32 x = static_cast<f32>(side) * hw;
        add_box_span(b, Vec3(x - 0.05f, 0.0f, -total_depth * 0.5f),
                     Vec3(x + 0.0f * 0.05f, params.total_height, total_depth * 0.5f),
                     palette::kDarkMetal);
    }

    asset.mesh = b.build();
    // Collision: a ramp approximation is more pleasant to walk on than stair
    // steps, and far cheaper for the character controller.
    const f32 angle = std::atan2(params.total_height, total_depth);
    asset.collision = CollisionShapeDescription::make_box(
        Vec3(hw, 0.08f, glm::length(Vec2(total_depth, params.total_height)) * 0.5f),
        Vec3(0.0f, params.total_height * 0.5f, 0.0f));
    asset.collision.rotation = glm::angleAxis(-angle, Vec3(1.0f, 0.0f, 0.0f));
    return asset;
}

GeneratedAsset generate_window(const WindowParams& params) {
    GeneratedAsset asset;
    asset.name = "window";
    asset.triangle_budget = 300;
    asset.mass_kg = 0.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hh = params.height * 0.5f;
    const f32 ft = params.frame_thickness;

    add_box_span(b, Vec3(-hw, -hh, -0.03f), Vec3(hw, hh, 0.03f), palette::kGlass);
    // Frame bars.
    add_box_span(b, Vec3(-hw - ft, hh, -0.05f), Vec3(hw + ft, hh + ft, 0.05f), palette::kDarkMetal);
    add_box_span(b, Vec3(-hw - ft, -hh - ft, -0.05f), Vec3(hw + ft, -hh, 0.05f),
                 palette::kDarkMetal);
    add_box_span(b, Vec3(-hw - ft, -hh, -0.05f), Vec3(-hw, hh, 0.05f), palette::kDarkMetal);
    add_box_span(b, Vec3(hw, -hh, -0.05f), Vec3(hw + ft, hh, 0.05f), palette::kDarkMetal);

    if (params.mullions) {
        for (u32 i = 1; i <= params.mullion_count; ++i) {
            const f32 x = -hw + params.width * static_cast<f32>(i) /
                                   static_cast<f32>(params.mullion_count + 1);
            add_box_span(b, Vec3(x - 0.025f, -hh, -0.045f), Vec3(x + 0.025f, hh, 0.045f),
                         palette::kDarkMetal);
        }
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(Vec3(hw + ft, hh + ft, 0.05f));
    return asset;
}

GeneratedAsset generate_industrial_structure(const IndustrialStructureParams& params) {
    GeneratedAsset asset;
    asset.name = "industrial_structure";
    asset.triangle_budget = 3000;
    asset.mass_kg = 0.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hd = params.depth * 0.5f;
    const f32 h = params.height;
    const u32 bays = std::max<u32>(1, params.bay_count);

    // Four corner columns.
    const f32 post = 0.12f;
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sz = -1; sz <= 1; sz += 2) {
            const f32 x = static_cast<f32>(sx) * (hw - post);
            const f32 z = static_cast<f32>(sz) * (hd - post);
            add_box_span(b, Vec3(x - post, 0.0f, z - post), Vec3(x + post, h, z + post),
                         palette::kDarkMetal);
        }
    }

    // Horizontal bracing per bay level.
    for (u32 bay = 1; bay <= bays; ++bay) {
        const f32 y = h * static_cast<f32>(bay) / static_cast<f32>(bays);
        add_box_span(b, Vec3(-hw, y - 0.05f, -hd), Vec3(hw, y + 0.05f, -hd + 0.08f),
                     palette::kHullGrey);
        add_box_span(b, Vec3(-hw, y - 0.05f, hd - 0.08f), Vec3(hw, y + 0.05f, hd),
                     palette::kHullGrey);
        add_box_span(b, Vec3(-hw, y - 0.05f, -hd), Vec3(-hw + 0.08f, y + 0.05f, hd),
                     palette::kHullGrey);
        add_box_span(b, Vec3(hw - 0.08f, y - 0.05f, -hd), Vec3(hw, y + 0.05f, hd),
                     palette::kHullGrey);
    }

    // Diagonal cross-bracing across the back plane: real beams generated by the
    // beam generator, appended as geometry.
    for (u32 bay = 0; bay < bays; bay += 2) {
        BeamParams cross;
        cross.start = Vec3(-hw, h * static_cast<f32>(bay) / static_cast<f32>(bays), -hd + post);
        cross.end = Vec3(hw, h * static_cast<f32>(bay + 1) / static_cast<f32>(bays), -hd + post);
        cross.cross_section = 0.07f;
        b.append(generate_beam(cross).mesh);
    }

    // Floor deck at ground level.
    add_box_span(b, Vec3(-hw, -0.12f, -hd), Vec3(hw, 0.0f, hd), palette::kDeckPlate);

    // Upper deck at half height, reachable by the generated stair module.
    const f32 deck_y = h * 0.5f;
    add_box_span(b, Vec3(-hw, deck_y, -hd), Vec3(hw, deck_y + 0.12f, -hd + params.depth * 0.45f),
                 palette::kDeckPlate);

    if (params.with_stairs) {
        StairsParams sp;
        sp.total_height = deck_y + 0.12f;
        sp.step_count = static_cast<u32>(std::round(sp.total_height / 0.2f));
        sp.width = std::min(params.width * 0.35f, 1.2f);
        const auto stairs = generate_stairs(sp);
        b.append(stairs.mesh,
                 Transform{Vec3(hw - sp.width * 0.35f, 0.0f, hd - h * 0.25f - 0.2f)});
    }

    if (params.with_pipes) {
        Rng rng(params.seed);
        const u32 pipe_count = rng.range_u32(2, 4);
        for (u32 i = 0; i < pipe_count; ++i) {
            const f32 x = -hw + 0.4f + (params.width - 0.8f) * rng.next_f32();
            const f32 radius = rng.range(0.06f, 0.12f);
            const f32 y = rng.range(h * 0.15f, h * 0.85f);
            Transform t;
            t.position = Vec3(x, y, -hd + 0.15f);
            t.rotation = glm::angleAxis(static_cast<f32>(kPi) * 0.5f, Vec3(1.0f, 0.0f, 0.0f));
            b.add_cylinder(radius, radius, hd - 0.2f, 8, t, kDefaultMaterial,
                           shade(palette::kHullGrey, 0.9f), false);
        }
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(Vec3(hw, h * 0.5f, hd),
                                                          Vec3(0.0f, h * 0.5f, 0.0f));
    return asset;
}

}  // namespace aether::proc

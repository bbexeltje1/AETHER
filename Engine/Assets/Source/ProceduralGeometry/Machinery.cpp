// AETHER Engine -- procedural machinery generators.
#include <Aether/Assets/ProceduralGeometry/Machinery.h>

#include <Aether/Core/Assert.h>

#include <algorithm>
#include <cmath>

namespace aether::proc {

namespace {

void add_box_span(MeshBuilder& builder, const Vec3& min_corner, const Vec3& max_corner,
                  const Vec4& color, MaterialIndex material = kDefaultMaterial) {
    const Vec3 centre = (min_corner + max_corner) * 0.5f;
    const Vec3 half = (max_corner - min_corner) * 0.5f;
    builder.add_box_faces(half, Transform{centre},
                          {color, color, color, color, color, color}, material);
}

void add_box_span(MeshBuilder& builder, const Vec3& min_corner, const Vec3& max_corner,
                  const std::array<Vec4, 6>& face_colors,
                  MaterialIndex material = kDefaultMaterial) {
    const Vec3 centre = (min_corner + max_corner) * 0.5f;
    const Vec3 half = (max_corner - min_corner) * 0.5f;
    builder.add_box_faces(half, Transform{centre}, face_colors, material);
}

Vec4 shade(const Vec4& base, f32 factor) {
    return Vec4{base.x * factor, base.y * factor, base.z * factor, base.w};
}

/// Shared machine base: a skid with feet, so every device sits believably on
/// the deck plate and shares a visual language.
void add_skid(MeshBuilder& b, f32 hw, f32 hd, f32 y_top, const Vec4& color) {
    add_box_span(b, Vec3(-hw, 0.0f, -hd), Vec3(hw, y_top, hd), color);
    // Bolt feet at the corners.
    const f32 foot = 0.07f;
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sz = -1; sz <= 1; sz += 2) {
            const f32 x = static_cast<f32>(sx) * (hw - foot);
            const f32 z = static_cast<f32>(sz) * (hd - foot);
            add_box_span(b, Vec3(x - foot, 0.0f, z - foot), Vec3(x + foot, 0.035f, z + foot),
                         palette::kDarkMetal);
        }
    }
}

/// Service panel with status lamps, used by nearly every machine.
void add_service_panel(MeshBuilder& b, f32 x, f32 y0, f32 y1, f32 z, f32 width,
                       u32 lamps = 3) {
    add_box_span(b, Vec3(x - width * 0.5f, y0, z - 0.02f), Vec3(x + width * 0.5f, y1, z),
                 shade(palette::kDarkMetal, 1.3f));
    const f32 lamp_step = (y1 - y0) / static_cast<f32>(lamps + 1);
    for (u32 i = 0; i < lamps; ++i) {
        const f32 ly = y0 + lamp_step * static_cast<f32>(i + 1);
        const Vec4 color = (i == 0) ? palette::kAccentCyan
                                    : ((i % 2 == 0) ? palette::kAccentAmber : palette::kAccentRed);
        add_box_span(b, Vec3(x + width * 0.22f, ly - 0.022f, z),
                     Vec3(x + width * 0.34f, ly + 0.022f, z + 0.015f), color);
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// Generator
// ---------------------------------------------------------------------------
GeneratedAsset generate_generator(const GeneratorParams& params) {
    GeneratedAsset asset;
    asset.name = "generator";
    asset.triangle_budget = 3000;
    asset.mass_kg = 420.0f;  // transportable only with equipment or a rover

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hd = params.depth * 0.5f;
    const f32 h = params.height;

    add_skid(b, hw, hd, 0.08f, palette::kDarkMetal);

    // Main housing.
    add_box_span(b, Vec3(-hw, 0.08f, -hd), Vec3(hw, h, hd),
                 {shade(palette::kHullGrey, 0.88f), shade(palette::kHullGrey, 1.0f),
                  shade(palette::kHullGrey, 1.18f), shade(palette::kHullGrey, 0.5f),
                  shade(palette::kHullGrey, 0.96f), shade(palette::kHullGrey, 0.82f)});

    // Shoulder chamfer: a thin sloped band reads as "machinery" without polys.
    add_box_span(b, Vec3(-hw, h, -hd), Vec3(hw, h + 0.07f, hd), shade(palette::kHullGrey, 1.1f));

    // Front grille / radiator.
    const f32 grille_y0 = h * 0.25f;
    const f32 grille_y1 = h * 0.8f;
    add_box_span(b, Vec3(-hw * 0.62f, grille_y0, hd), Vec3(hw * 0.62f, grille_y1, hd + 0.03f),
                 shade(palette::kDarkMetal, 0.85f));
    const u32 grille_slats = 7;
    for (u32 i = 0; i < grille_slats; ++i) {
        const f32 y = grille_y0 + (grille_y1 - grille_y0) * (static_cast<f32>(i) + 0.5f) /
                                       static_cast<f32>(grille_slats);
        add_box_span(b, Vec3(-hw * 0.6f, y - 0.012f, hd + 0.02f),
                     Vec3(hw * 0.6f, y + 0.012f, hd + 0.045f), palette::kDarkMetal);
    }

    if (params.with_cooling_fins) {
        const u32 fins = 9;
        for (u32 i = 0; i < fins; ++i) {
            const f32 z = -hd + params.depth * (static_cast<f32>(i) + 0.5f) /
                                    static_cast<f32>(fins);
            add_box_span(b, Vec3(-hw - 0.05f, 0.16f, z - 0.012f),
                         Vec3(-hw, h * 0.9f, z + 0.012f), shade(palette::kHullGrey, 0.72f));
        }
    }

    if (params.with_fuel_tank) {
        const f32 tank_radius = std::min(params.depth * 0.22f, 0.22f);
        Transform tank;
        tank.position = Vec3(hw * 0.55f, h + 0.07f + tank_radius, 0.0f);
        tank.rotation = glm::angleAxis(static_cast<f32>(kPi) * 0.5f, Vec3(1.0f, 0.0f, 0.0f));
        b.add_cylinder(tank_radius, tank_radius, params.depth * 0.35f, 12, tank,
                       kDefaultMaterial, shade(palette::kCrateDark, 1.3f));
        // Strap.
        Transform strap;
        strap.position = tank.position;
        strap.rotation = tank.rotation;
        b.add_torus(tank_radius + 0.012f, 0.018f, 12, 6, strap, kDefaultMaterial,
                    palette::kDarkMetal);
    }

    if (params.with_exhaust) {
        Transform exhaust;
        exhaust.position = Vec3(-hw * 0.55f, h + 0.25f, -hd * 0.5f);
        b.add_cylinder(0.09f, 0.075f, 0.22f, 10, exhaust, kDefaultMaterial,
                       shade(palette::kDarkMetal, 1.4f));
        add_box_span(b, Vec3(-hw * 0.55f - 0.11f, h - 0.05f, -hd * 0.5f - 0.11f),
                     Vec3(-hw * 0.55f + 0.11f, h + 0.06f, -hd * 0.5f + 0.11f),
                     palette::kDarkMetal);
    }

    add_service_panel(b, 0.0f, h * 0.35f, h * 0.75f, hd + 0.035f, hw * 0.9f, 3);
    // Power outlet stub on the side: connectors attach here at runtime.
    add_box_span(b, Vec3(hw - 0.02f, h * 0.45f, -0.1f), Vec3(hw + 0.06f, h * 0.62f, 0.1f),
                 palette::kAccentAmber);

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_compound(
        {CollisionShapeDescription::make_box(Vec3(hw, h * 0.5f, hd),
                                             Vec3(0.0f, h * 0.5f, 0.0f)),
         CollisionShapeDescription::make_box(Vec3(hw * 0.3f, 0.14f, hd * 0.4f),
                                             Vec3(-hw * 0.55f, h + 0.25f, -hd * 0.5f))});
    return asset;
}

// ---------------------------------------------------------------------------
// Battery / power cell
// ---------------------------------------------------------------------------
GeneratedAsset generate_battery(const BatteryParams& params) {
    GeneratedAsset asset;
    asset.name = params.portable ? "power_cell" : "battery_bank";
    asset.triangle_budget = 800;
    asset.mass_kg = params.portable ? 22.0f : 160.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hd = params.depth * 0.5f;
    const f32 h = params.height;

    // Body with a darker lid and a bright charge window: instantly readable.
    add_box_span(b, Vec3(-hw, 0.0f, -hd), Vec3(hw, h * 0.86f, hd),
                 {shade(palette::kBattery, 1.1f), shade(palette::kBattery, 0.9f),
                  shade(palette::kBattery, 1.2f), shade(palette::kBattery, 0.6f),
                  shade(palette::kBattery, 1.0f), shade(palette::kBattery, 0.85f)});
    add_box_span(b, Vec3(-hw - 0.015f, h * 0.86f, -hd - 0.015f),
                 Vec3(hw + 0.015f, h, hd + 0.015f), palette::kDarkMetal);

    // Charge indicator bars on the front face.
    const f32 bar_width = (params.width * 0.8f) / static_cast<f32>(
                              std::max<u32>(1, params.charge_indicator_bars));
    for (u32 i = 0; i < params.charge_indicator_bars; ++i) {
        const f32 x0 = -hw + params.width * 0.1f + bar_width * static_cast<f32>(i);
        add_box_span(b, Vec3(x0 + 0.008f, h * 0.3f, hd),
                     Vec3(x0 + bar_width - 0.008f, h * 0.62f, hd + 0.012f),
                     palette::kAccentCyan);
    }

    // Terminal posts on the lid (where cables physically connect).
    for (int side = -1; side <= 1; side += 2) {
        const f32 x = static_cast<f32>(side) * hw * 0.5f;
        Transform post;
        post.position = Vec3(x, h + 0.03f, 0.0f);
        b.add_cylinder(0.028f, 0.028f, 0.03f, 8, post, kDefaultMaterial, palette::kAccentAmber);
    }

    if (params.portable) {
        // Carry handle: the interaction affordance.
        const f32 handle_y = h + 0.09f;
        add_box_span(b, Vec3(-hw * 0.45f, h, -0.02f), Vec3(-hw * 0.45f + 0.04f, handle_y, 0.02f),
                     palette::kDarkMetal);
        add_box_span(b, Vec3(hw * 0.45f - 0.04f, h, -0.02f), Vec3(hw * 0.45f, handle_y, 0.02f),
                     palette::kDarkMetal);
        add_box_span(b, Vec3(-hw * 0.45f, handle_y - 0.035f, -0.025f),
                     Vec3(hw * 0.45f, handle_y, 0.025f), palette::kDarkMetal);
    } else {
        // Rack ears + mounting bolts.
        for (int side = -1; side <= 1; side += 2) {
            const f32 x = static_cast<f32>(side) * hw;
            add_box_span(b, Vec3(x, 0.1f, -hd), Vec3(x + 0.06f * static_cast<f32>(side), 0.5f, hd),
                         palette::kDarkMetal);
        }
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(Vec3(hw, h * 0.5f, hd),
                                                          Vec3(0.0f, h * 0.5f, 0.0f));
    return asset;
}

// ---------------------------------------------------------------------------
// Storage unit
// ---------------------------------------------------------------------------
GeneratedAsset generate_storage_unit(const StorageUnitParams& params) {
    GeneratedAsset asset;
    asset.name = "storage_unit";
    asset.triangle_budget = 800;
    asset.mass_kg = 85.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hd = params.depth * 0.5f;
    const f32 h = params.height;

    // Carcass.
    add_box_span(b, Vec3(-hw, 0.0f, -hd), Vec3(hw, h, hd), shade(palette::kHullGrey, 0.9f));
    // Recessed front.
    add_box_span(b, Vec3(-hw + 0.04f, 0.06f, hd - 0.02f), Vec3(hw - 0.04f, h - 0.06f, hd + 0.01f),
                 shade(palette::kDarkMetal, 0.9f));

    if (params.with_drawers) {
        const u32 drawers = std::max<u32>(1, params.shelf_count);
        const f32 dh = (h - 0.14f) / static_cast<f32>(drawers);
        for (u32 i = 0; i < drawers; ++i) {
            const f32 y0 = 0.07f + dh * static_cast<f32>(i);
            add_box_span(b, Vec3(-hw + 0.05f, y0 + 0.012f, hd - 0.01f),
                         Vec3(hw - 0.05f, y0 + dh - 0.012f, hd + 0.035f),
                         (i % 2 == 0) ? shade(palette::kHullGrey, 1.02f)
                                      : shade(palette::kHullGrey, 0.94f));
            // Handle.
            add_box_span(b, Vec3(-hw * 0.3f, y0 + dh * 0.5f - 0.012f, hd + 0.035f),
                         Vec3(hw * 0.3f, y0 + dh * 0.5f + 0.012f, hd + 0.055f),
                         palette::kAccentAmber);
        }
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(Vec3(hw, h * 0.5f, hd),
                                                          Vec3(0.0f, h * 0.5f, 0.0f));
    return asset;
}

// ---------------------------------------------------------------------------
// Industrial control panel
// ---------------------------------------------------------------------------
GeneratedAsset generate_industrial_panel(const PanelParams& params) {
    GeneratedAsset asset;
    asset.name = "control_panel";
    asset.triangle_budget = 800;
    asset.mass_kg = 35.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hd = params.depth * 0.5f;
    const f32 h = params.height;

    add_box_span(b, Vec3(-hw, 0.0f, -hd), Vec3(hw, h, hd), palette::kDarkMetal);

    // Screens.
    const u32 screens = std::max<u32>(1, params.screen_count);
    const f32 screen_width = params.width * 0.86f / static_cast<f32>(screens);
    for (u32 i = 0; i < screens; ++i) {
        const f32 x0 = -hw + params.width * 0.07f + screen_width * static_cast<f32>(i);
        add_box_span(b, Vec3(x0 + 0.01f, h * 0.42f, hd),
                     Vec3(x0 + screen_width - 0.01f, h * 0.92f, hd + 0.008f),
                     palette::kSolarBlue);
        // Scanning line for readability at distance.
        add_box_span(b, Vec3(x0 + 0.03f, h * 0.63f, hd + 0.008f),
                     Vec3(x0 + screen_width - 0.03f, h * 0.65f, hd + 0.012f),
                     palette::kAccentCyan);
    }

    // Button grid.
    for (u32 r = 0; r < params.button_rows; ++r) {
        for (u32 c = 0; c < params.buttons_per_row; ++c) {
            const f32 x = -hw + params.width * (static_cast<f32>(c) + 0.5f) /
                                    static_cast<f32>(params.buttons_per_row);
            const f32 y = h * 0.28f - static_cast<f32>(r) * h * 0.09f;
            const Vec4 color = ((r + c) % 3 == 0) ? palette::kAccentAmber : palette::kHullGrey;
            add_box_span(b, Vec3(x - 0.025f, y - 0.018f, hd), Vec3(x + 0.025f, y + 0.018f, hd + 0.015f),
                         color);
        }
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(Vec3(hw, h * 0.5f, hd),
                                                          Vec3(0.0f, h * 0.5f, 0.0f));
    return asset;
}

// ---------------------------------------------------------------------------
// Pipe
// ---------------------------------------------------------------------------
GeneratedAsset generate_pipe(const PipeParams& params) {
    GeneratedAsset asset;
    asset.name = "pipe";
    asset.triangle_budget = 400;
    asset.mass_kg = 0.0f;  // decorative/structure: no dynamic body by default

    MeshBuilder b;
    Transform along_z;
    along_z.rotation = glm::angleAxis(static_cast<f32>(kPi) * 0.5f, Vec3(1.0f, 0.0f, 0.0f));
    b.add_cylinder(params.radius, params.radius, params.length * 0.5f, params.segments,
                   along_z, kDefaultMaterial, params.color);

    for (u32 i = 0; i < params.flange_count; ++i) {
        const f32 z = -params.length * 0.5f +
                      params.length * (static_cast<f32>(i) + 0.5f) /
                          static_cast<f32>(std::max<u32>(1, params.flange_count));
        Transform flange = along_z;
        flange.position = Vec3(0.0f, 0.0f, z);
        b.add_cylinder(params.radius * 1.35f, params.radius * 1.35f, 0.03f, params.segments,
                       flange, kDefaultMaterial, shade(params.color, 0.8f));
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_cylinder(params.radius, params.length * 0.5f);
    asset.collision.rotation = glm::angleAxis(static_cast<f32>(kPi) * 0.5f, Vec3(1.0f, 0.0f, 0.0f));
    return asset;
}

// ---------------------------------------------------------------------------
// Cable (static sagging tube)
// ---------------------------------------------------------------------------
GeneratedAsset generate_cable(const Vec3& start, const Vec3& end, const CableParams& params) {
    GeneratedAsset asset;
    asset.name = "cable";
    asset.triangle_budget = 600;
    asset.mass_kg = 1.5f;

    const u32 segments = std::max<u32>(2, params.segments);
    const Vec3 delta = end - start;
    const f32 span = glm::length(delta);
    if (span < 1e-4f) {
        asset.mesh.clear();
        return asset;
    }
    // Sag proportional to span: physically the curve is a catenary, but a
    // parabola looks identical at our scale and is much cheaper.
    MeshBuilder b;
    Vec3 previous = start;
    for (u32 i = 1; i <= segments; ++i) {
        const f32 t = static_cast<f32>(i) / static_cast<f32>(segments);
        const Vec3 point = start + delta * t - Vec3(0.0f, params.sag * 4.0f * t * (1.0f - t), 0.0f);
        const Vec3 dir = point - previous;
        const f32 length = glm::length(dir);
        if (length > 1e-5f) {
            const Vec3 unit = dir / length;
            const Vec3 up_reference =
                std::abs(unit.y) > 0.99f ? Vec3(1.0f, 0.0f, 0.0f) : Vec3(0.0f, 1.0f, 0.0f);
            // The cylinder primitive runs along local +Y, so the basis must map
            // local +Y onto the segment direction.
            const Vec3 local_x = glm::normalize(glm::cross(up_reference, unit));
            const Vec3 local_z = glm::normalize(glm::cross(local_x, unit));
            // glm::mat3(a, b, c) takes *columns*: X -> local_x, Y -> unit, Z -> local_z.
            const Mat3 basis(local_x, unit, local_z);
            Transform t2;
            t2.position = (previous + point) * 0.5f;
            t2.rotation = glm::quat_cast(basis);
            b.add_cylinder(params.radius, params.radius, length * 0.5f, 6, t2,
                           kDefaultMaterial, params.color, false);
        }
        previous = point;
    }

    asset.mesh = b.build();
    // Cables never contribute a solid collider: they are a soft constraint.
    asset.collision = CollisionShapeDescription{};
    return asset;
}

// ---------------------------------------------------------------------------
// Machine housing
// ---------------------------------------------------------------------------
GeneratedAsset generate_machine_housing(const HousingParams& params) {
    GeneratedAsset asset;
    asset.name = "machine_housing";
    asset.triangle_budget = 1500;
    asset.mass_kg = 260.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hd = params.depth * 0.5f;
    const f32 h = params.height;

    add_skid(b, hw, hd, 0.06f, palette::kDarkMetal);
    add_box_span(b, Vec3(-hw, 0.06f, -hd), Vec3(hw, h, hd),
                 {shade(palette::kHullGrey, 0.85f), shade(palette::kHullGrey, 0.95f),
                  shade(palette::kHullGrey, 1.15f), shade(palette::kHullGrey, 0.55f),
                  shade(palette::kHullGrey, 0.92f), shade(palette::kHullGrey, 0.8f)});

    if (params.with_vent_grill) {
        const u32 slats = 6;
        for (u32 i = 0; i < slats; ++i) {
            const f32 y = h * 0.2f + (h * 0.6f) * static_cast<f32>(i) /
                                       static_cast<f32>(slats);
            add_box_span(b, Vec3(hw, y, -hd * 0.7f), Vec3(hw + 0.03f, y + 0.03f, hd * 0.7f),
                         palette::kDarkMetal);
        }
    }

    if (params.with_access_hatch) {
        add_box_span(b, Vec3(-hw * 0.6f, h * 0.15f, hd), Vec3(hw * 0.6f, h * 0.75f, hd + 0.03f),
                     shade(palette::kDarkMetal, 1.2f));
        add_box_span(b, Vec3(-0.05f, h * 0.42f, hd + 0.03f), Vec3(0.05f, h * 0.5f, hd + 0.06f),
                     palette::kAccentAmber);
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(Vec3(hw, h * 0.5f, hd),
                                                          Vec3(0.0f, h * 0.5f, 0.0f));
    return asset;
}

// ---------------------------------------------------------------------------
// Robotic arm (base + articulated links)
// ---------------------------------------------------------------------------
GeneratedAsset generate_robotic_arm_base(const RoboticArmParams& params) {
    GeneratedAsset asset;
    asset.name = "robotic_arm_base";
    asset.triangle_budget = 800;
    asset.mass_kg = 180.0f;

    MeshBuilder b;
    const f32 radius = 0.28f;
    Transform mount;
    mount.position = Vec3(0.0f, 0.03f, 0.0f);
    b.add_cylinder(radius, radius * 0.92f, 0.03f, 16, mount, kDefaultMaterial,
                   palette::kDarkMetal);
    Transform turret;
    turret.position = Vec3(0.0f, params.base_height * 0.5f, 0.0f);
    b.add_cylinder(radius * 0.78f, radius * 0.62f, params.base_height * 0.5f, 16, turret,
                   kDefaultMaterial, palette::kHullGrey);
    Transform joint;
    joint.position = Vec3(0.0f, params.base_height, 0.0f);
    b.add_sphere(params.joint_radius * 1.15f, 12, 8, joint, kDefaultMaterial,
                 palette::kAccentAmber);

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_cylinder(radius, params.base_height * 0.5f,
                                                               Vec3(0.0f, params.base_height * 0.5f, 0.0f));
    return asset;
}

GeneratedAsset generate_robotic_arm_link(u32 link_index, const RoboticArmParams& params) {
    GeneratedAsset asset;
    asset.name = link_index == 0 ? "robotic_arm_upper" : "robotic_arm_forearm";
    asset.triangle_budget = 800;
    asset.mass_kg = link_index == 0 ? 45.0f : 28.0f;

    const f32 length = link_index == 0 ? params.upper_arm_length : params.forearm_length;
    MeshBuilder b;

    // Link local space: starts at origin, extends along +Y.
    Transform shaft;
    shaft.position = Vec3(0.0f, length * 0.5f, 0.0f);
    b.add_cylinder(params.arm_thickness * 0.7f, params.arm_thickness * 0.6f, length * 0.5f, 10,
                   shaft, kDefaultMaterial, palette::kHullGrey);
    // Hydraulic actuator alongside the shaft.
    Transform actuator;
    actuator.position = Vec3(params.arm_thickness * 0.9f, length * 0.5f, 0.0f);
    b.add_cylinder(params.arm_thickness * 0.3f, params.arm_thickness * 0.3f, length * 0.32f, 8,
                   actuator, kDefaultMaterial, shade(palette::kDarkMetal, 1.6f));

    Transform elbow;
    elbow.position = Vec3(0.0f, length, 0.0f);
    b.add_sphere(params.joint_radius, 12, 8, elbow, kDefaultMaterial, palette::kAccentAmber);

    if (link_index == 1) {
        // Gripper: two jaws. Interaction code animates them by swapping meshes.
        for (int side = -1; side <= 1; side += 2) {
            const f32 x = static_cast<f32>(side) * 0.075f;
            add_box_span(b, Vec3(x - 0.035f, length, -0.05f), Vec3(x + 0.035f, length + 0.22f, 0.05f),
                         palette::kDarkMetal);
        }
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_capsule(
        params.arm_thickness * 0.7f, length * 0.5f, Vec3(0.0f, length * 0.5f, 0.0f));
    return asset;
}

// ---------------------------------------------------------------------------
// Terminal
// ---------------------------------------------------------------------------
GeneratedAsset generate_terminal(const TerminalParams& params) {
    GeneratedAsset asset;
    asset.name = "terminal";
    asset.triangle_budget = 800;
    asset.mass_kg = 60.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hd = params.depth * 0.5f;
    const f32 h = params.height;

    // Pedestal.
    add_box_span(b, Vec3(-hw * 0.55f, 0.0f, -hd * 0.8f), Vec3(hw * 0.55f, h * 0.55f, hd * 0.8f),
                 palette::kDarkMetal);
    // Screen head, tilted back by screen_tilt_degrees.
    const f32 tilt = radians(params.screen_tilt_degrees);
    MeshBuilder head;
    add_box_span(head, Vec3(-hw, -h * 0.22f, -0.06f), Vec3(hw, h * 0.22f, 0.06f),
                 palette::kDarkMetal);
    add_box_span(head, Vec3(-hw + 0.04f, -h * 0.18f, 0.06f), Vec3(hw - 0.04f, h * 0.18f, 0.07f),
                 palette::kSolarBlue);
    add_box_span(head, Vec3(-hw + 0.08f, -h * 0.02f, 0.07f), Vec3(hw - 0.08f, h * 0.0f, 0.075f),
                 palette::kAccentCyan);
    const Quat tilt_q = glm::angleAxis(-tilt, Vec3(1.0f, 0.0f, 0.0f));
    b.append(head.build(), Transform{Vec3(0.0f, h * 0.72f, 0.0f), tilt_q});

    if (params.with_keyboard) {
        const Quat flat = glm::angleAxis(-tilt * 0.6f, Vec3(1.0f, 0.0f, 0.0f));
        MeshBuilder kb;
        add_box_span(kb, Vec3(-hw * 0.8f, -0.02f, -0.12f), Vec3(hw * 0.8f, 0.02f, 0.12f),
                     shade(palette::kDarkMetal, 1.25f));
        b.append(kb.build(), Transform{Vec3(0.0f, h * 0.56f, hd * 0.45f), flat});
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_box(Vec3(hw, h * 0.5f, hd),
                                                          Vec3(0.0f, h * 0.5f, 0.0f));
    return asset;
}

// ---------------------------------------------------------------------------
// Solar panel
// ---------------------------------------------------------------------------
GeneratedAsset generate_solar_panel(const SolarPanelParams& params) {
    GeneratedAsset asset;
    asset.name = "solar_panel";
    asset.triangle_budget = 1500;
    asset.mass_kg = 120.0f;

    MeshBuilder b;
    const f32 hw = params.width * 0.5f;
    const f32 hd = params.depth * 0.5f;
    const f32 frame_y = params.mast_height;

    // Mast and cross-brace.
    Transform mast;
    mast.position = Vec3(0.0f, frame_y * 0.5f, 0.0f);
    b.add_cylinder(0.09f, 0.075f, frame_y * 0.5f, 10, mast, kDefaultMaterial,
                   palette::kDarkMetal);
    add_box_span(b, Vec3(-0.5f, 0.0f, -0.5f), Vec3(0.5f, 0.06f, 0.5f), palette::kDarkMetal);

    // Panel frame.
    add_box_span(b, Vec3(-hw, frame_y, -hd), Vec3(hw, frame_y + params.height, hd),
                 palette::kHullGrey);
    // Cell grid: dark blue cells with thin silver gaps. Deterministic, readable.
    const u32 cols = std::max<u32>(1, params.cell_columns);
    const u32 rows = std::max<u32>(1, params.cell_rows);
    for (u32 r = 0; r < rows; ++r) {
        for (u32 c = 0; c < cols; ++c) {
            const f32 x0 = -hw + 0.08f + (params.width - 0.16f) * static_cast<f32>(c) /
                                        static_cast<f32>(cols);
            const f32 x1 = -hw + 0.08f + (params.width - 0.16f) * static_cast<f32>(c + 1) /
                                        static_cast<f32>(cols);
            const f32 z0 = -hd + 0.08f + (params.depth - 0.16f) * static_cast<f32>(r) /
                                        static_cast<f32>(rows);
            const f32 z1 = -hd + 0.08f + (params.depth - 0.16f) * static_cast<f32>(r + 1) /
                                        static_cast<f32>(rows);
            add_box_span(b, Vec3(x0 + 0.012f, frame_y + params.height,
                                 z0 + 0.012f),
                         Vec3(x1 - 0.012f, frame_y + params.height + 0.012f, z1 - 0.012f),
                         palette::kSolarBlue);
        }
    }

    asset.mesh = b.build();
    asset.collision = CollisionShapeDescription::make_compound(
        {CollisionShapeDescription::make_cylinder(0.09f, frame_y * 0.5f,
                                                  Vec3(0.0f, frame_y * 0.5f, 0.0f)),
         CollisionShapeDescription::make_box(Vec3(hw, params.height * 0.5f + 0.02f, hd),
                                             Vec3(0.0f, frame_y + params.height * 0.5f, 0.0f))});
    return asset;
}

}  // namespace aether::proc

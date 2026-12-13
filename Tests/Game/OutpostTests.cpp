// AETHER: OUTPOST -- outpost layout, layout validation and view reconstruction.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Aether/Game/Outpost/OutpostBuilder.h>
#include <Aether/Game/Outpost/OutpostView.h>
#include <Aether/Renderer/SceneRenderer.h>

#include <set>

using namespace aether;
using namespace aether::game;
using Catch::Approx;

namespace {

OutpostLayoutSettings small_layout() {
    OutpostLayoutSettings settings;
    settings.pad_center = Vec3(0.0f, 0.0f, 0.0f);
    settings.pad_height = 0.0f;
    settings.hab_modules = 2;
    settings.solar_rows = 1;
    settings.solar_columns = 2;
    settings.scattered_crates = 3;
    settings.scattered_rocks = 4;
    settings.scattered_debris = 2;
    settings.spawn_rover = true;
    return settings;
}

usize count_kind(const Outpost& outpost, PropKind kind) {
    usize count = 0;
    for (const OutpostPlacement& placement : outpost.placements) {
        if (placement.kind == kind) ++count;
    }
    return count;
}

}  // namespace

TEST_CASE("Scattered props follow the terrain instead of the pad height",
          "[game][outpost][layout]") {
    // The scatter ring reaches 34 m out while the pad is levelled to 13-20 m, so
    // placing props at pad height left roughly half of them floating above (or
    // buried in) the dunes. Every numeric check still passed - the layout was
    // valid - and the fault only showed up in a rendered frame, so pin it here.
    OutpostLayoutSettings layout = small_layout();
    layout.scattered_rocks = 12;
    layout.scattered_crates = 8;
    layout.scattered_debris = 8;

    // A dune profile that rises with distance from the pad: anything placed at pad
    // height instead of on the ground ends up far below the dune top.
    const auto dune = [](f32 x, f32 z, void* user) {
        const f32 radius = std::sqrt(x * x + z * z);
        return *static_cast<const f32*>(user) + radius * 0.25f;
    };
    f32 base = 0.0f;
    OutpostLayoutSettings on_terrain = layout;
    on_terrain.ground_height = dune;
    on_terrain.ground_height_user = &base;

    const Outpost flat = build_outpost(layout);
    const Outpost grounded = build_outpost(on_terrain);
    REQUIRE(flat.placements.size() == grounded.placements.size());

    const auto is_scatter = [](PropKind kind) {
        return kind == PropKind::Rock || kind == PropKind::Debris || kind == PropKind::Crate;
    };

    // Without a lookup the props are all at pad height, whatever the terrain says.
    for (const OutpostPlacement& placement : flat.placements) {
        if (!is_scatter(placement.kind)) continue;
        REQUIRE(std::abs(placement.transform.position.y) < 1.5f);
    }

    // With one, each prop is on its own dune height. Rocks are sunk slightly and
    // crates raised by their half-size, so the tolerance covers the offsets.
    for (const OutpostPlacement& placement : grounded.placements) {
        if (!is_scatter(placement.kind)) continue;
        const Vec3& p = placement.transform.position;
        const f32 radius = std::sqrt(p.x * p.x + p.z * p.z);
        REQUIRE(p.y == Approx(radius * 0.25f).margin(1.5f));
    }
}

TEST_CASE("Prop kinds round trip through their names", "[game][outpost]") {
    for (int i = 0; i <= static_cast<int>(PropKind::LandingPad); ++i) {
        const auto kind = static_cast<PropKind>(i);
        PropKind parsed = PropKind::Crate;
        REQUIRE(parse_prop_kind(to_string(kind), parsed));
        REQUIRE(parsed == kind);
    }
    PropKind parsed = PropKind::Crate;
    REQUIRE_FALSE(parse_prop_kind("warp_core", parsed));
}

TEST_CASE("Collision shape kinds have distinct names", "[game][outpost]") {
    std::set<std::string> names;
    for (int i = 0; i <= static_cast<int>(CollisionShapeKind::Compound); ++i) {
        names.insert(to_string(static_cast<CollisionShapeKind>(i)));
    }
    REQUIRE(names.size() == 7);
}

TEST_CASE("An outpost is built with every requested category", "[game][outpost]") {
    const OutpostLayoutSettings settings = small_layout();
    const Outpost outpost = build_outpost(settings);

    REQUIRE_FALSE(outpost.placements.empty());
    REQUIRE(count_kind(outpost, PropKind::HabModule) == 2);
    REQUIRE(count_kind(outpost, PropKind::Generator) == 2);
    REQUIRE(count_kind(outpost, PropKind::Battery) == 2);
    REQUIRE(count_kind(outpost, PropKind::SolarPanel) == 2);
    // Counts come from OutpostLayoutSettings: the clutter ring was trimmed from
    // 6/10/8 to 4/6/3 because 24 loose props on 29 structures read as a tip.
    REQUIRE(count_kind(outpost, PropKind::Crate) == settings.scattered_crates);
    REQUIRE(count_kind(outpost, PropKind::Rock) == settings.scattered_rocks);
    REQUIRE(count_kind(outpost, PropKind::Debris) == settings.scattered_debris);
    REQUIRE(settings.scattered_crates + settings.scattered_rocks + settings.scattered_debris <=
            14);
    REQUIRE(count_kind(outpost, PropKind::LandingPad) == 1);
    REQUIRE(count_kind(outpost, PropKind::RoverChassis) == 1);
    REQUIRE(count_kind(outpost, PropKind::RoverWheel) == 4);
    // One light bar per hab module, so power loss is visible on each one.
    REQUIRE(count_kind(outpost, PropKind::LightBar) == 2);
}

TEST_CASE("Outpost layout is deterministic for a seed", "[game][outpost]") {
    const OutpostLayoutSettings settings = small_layout();
    const Outpost first = build_outpost(settings);
    const Outpost second = build_outpost(settings);

    REQUIRE(first.placements.size() == second.placements.size());
    for (usize i = 0; i < first.placements.size(); ++i) {
        REQUIRE(first.placements[i].kind == second.placements[i].kind);
        REQUIRE(first.placements[i].stable_id == second.placements[i].stable_id);
        REQUIRE(glm::distance(first.placements[i].transform.position,
                              second.placements[i].transform.position) < 1e-5f);
    }

    // A different seed moves the scattered props but keeps the buildings where
    // the layout puts them.
    OutpostLayoutSettings other_settings = settings;
    other_settings.seed = settings.seed + 1;
    const Outpost other = build_outpost(other_settings);
    REQUIRE(other.placements.size() == first.placements.size());
    bool scattered_moved = false;
    for (usize i = 0; i < first.placements.size(); ++i) {
        if (first.placements[i].kind == PropKind::Crate &&
            glm::distance(first.placements[i].transform.position,
                          other.placements[i].transform.position) > 1e-3f) {
            scattered_moved = true;
        }
    }
    REQUIRE(scattered_moved);
}

TEST_CASE("Stable ids are unique and non-zero", "[game][outpost]") {
    const Outpost outpost = build_outpost(small_layout());
    std::set<u32> ids;
    for (const OutpostPlacement& placement : outpost.placements) {
        REQUIRE(placement.stable_id != 0);
        REQUIRE(ids.insert(placement.stable_id).second);
    }
    REQUIRE(ids.size() == outpost.placements.size());
}

TEST_CASE("A valid outpost validates cleanly", "[game][outpost]") {
    const Outpost outpost = build_outpost(small_layout());
    REQUIRE(validate_outpost(outpost).empty());
}

TEST_CASE("Validation rejects structural problems", "[game][outpost]") {
    Outpost outpost = build_outpost(small_layout());

    SECTION("empty outpost") {
        Outpost empty;
        REQUIRE_FALSE(validate_outpost(empty).empty());
    }
    SECTION("placement referencing a missing node") {
        outpost.placements[0].electrical_node = 99999;
        const std::string error = validate_outpost(outpost);
        REQUIRE_FALSE(error.empty());
        REQUIRE(error.find("missing electrical node") != std::string::npos);
    }
    SECTION("duplicate stable ids") {
        outpost.placements[1].stable_id = outpost.placements[0].stable_id;
        const std::string error = validate_outpost(outpost);
        REQUIRE_FALSE(error.empty());
        REQUIRE(error.find("duplicate") != std::string::npos);
    }
    SECTION("non-finite transform") {
        outpost.placements[0].transform.position = Vec3(std::nanf(""), 0.0f, 0.0f);
        REQUIRE_FALSE(validate_outpost(outpost).empty());
    }
    SECTION("missing collision on a solid prop") {
        outpost.placements[0].collision.kind = CollisionShapeKind::None;
        const std::string error = validate_outpost(outpost);
        REQUIRE_FALSE(error.empty());
        REQUIRE(error.find("collision") != std::string::npos);
    }
    SECTION("zero-size collision") {
        outpost.placements[0].collision.half_extents = Vec3(0.0f);
        REQUIRE_FALSE(validate_outpost(outpost).empty());
    }
    SECTION("placement absurdly far away") {
        outpost.placements[0].transform.position = Vec3(1.0e6f, 0.0f, 0.0f);
        REQUIRE_FALSE(validate_outpost(outpost).empty());
    }
}

TEST_CASE("Every powered placement is wired to a node that exists",
          "[game][outpost]") {
    const Outpost outpost = build_outpost(small_layout());
    u32 powered_placements = 0;
    for (const OutpostPlacement& placement : outpost.placements) {
        if (placement.electrical_node == kInvalidNode) continue;
        ++powered_placements;
        REQUIRE(outpost.power.has_node(placement.electrical_node));
        const ElectricalNode* node = outpost.power.node(placement.electrical_node);
        REQUIRE(node != nullptr);
        REQUIRE(node->kind != NodeKind::Bus);  // devices, not junctions
    }
    REQUIRE(powered_placements > 0);
}

TEST_CASE("The outpost powers up at boot and survives a cable pull",
          "[game][outpost][electrical]") {
    Outpost outpost = build_outpost(small_layout());
    outpost.power.solve();
    REQUIRE(outpost.power.is_powered(outpost.lights_node));

    // The player pulls the main feed: the hab goes dark but the bus itself stays
    // alive because the generator is on the other side of the pull.
    REQUIRE(outpost.power.set_cable_connected(outpost.generator_node, outpost.main_bus, false));
    outpost.power.solve();
    // Solar still feeds the bus, so only a full isolation makes it dark.
    outpost.power.set_cable_connected(outpost.solar_node, outpost.main_bus, false);
    outpost.power.set_cable_connected(outpost.battery_node, outpost.main_bus, false);
    outpost.power.solve();
    REQUIRE_FALSE(outpost.power.is_powered(outpost.lights_node));
    REQUIRE_FALSE(outpost.power.stats().total_demand_watts > 0.0f);

    // Reconnecting one source restores it.
    REQUIRE(outpost.power.set_cable_connected(outpost.battery_node, outpost.main_bus, true));
    outpost.power.solve();
    REQUIRE(outpost.power.is_powered(outpost.lights_node));
}

TEST_CASE("The hab isolator switch gates the whole hab", "[game][outpost][electrical]") {
    Outpost outpost = build_outpost(small_layout());
    outpost.power.solve();
    REQUIRE(outpost.power.is_powered(outpost.lights_node));

    outpost.power.node(outpost.isolator_node)->closed = false;
    outpost.power.solve();
    REQUIRE_FALSE(outpost.power.is_powered(outpost.lights_node));
    REQUIRE_FALSE(outpost.power.is_powered(outpost.door_node));
    // The main bus is still live: the player can keep the solar array charging.
    REQUIRE(outpost.power.is_powered(outpost.solar_node));

    outpost.power.node(outpost.isolator_node)->closed = true;
    outpost.power.solve();
    REQUIRE(outpost.power.is_powered(outpost.door_node));
}

TEST_CASE("Solar output in the outpost responds to weather efficiency",
          "[game][outpost][electrical][weather]") {
    Outpost outpost = build_outpost(small_layout());
    // Turn the generator off so solar is the only source, as during a refuel.
    outpost.power.node(outpost.generator_node)->running = false;
    outpost.power.node(outpost.battery_node)->charge_joules = 0.0f;
    outpost.power.node(outpost.battery_node)->max_discharge_watts = 0.0f;

    outpost.power.set_solar_efficiency(1.0f);
    outpost.power.solve();
    const f32 full_sun_supply = outpost.power.stats().total_supply_watts;
    REQUIRE(outpost.power.is_powered(outpost.lights_node));

    outpost.power.set_solar_efficiency(0.02f);  // heavy dust storm
    outpost.power.solve();
    REQUIRE(outpost.power.stats().total_supply_watts < full_sun_supply);
    REQUIRE_FALSE(outpost.power.is_powered(outpost.lights_node));
}

TEST_CASE("Outpost bounds cover every placement", "[game][outpost]") {
    const Outpost outpost = build_outpost(small_layout());
    const Aabb bounds = outpost.bounds();
    REQUIRE(bounds.is_valid());
    for (const OutpostPlacement& placement : outpost.placements) {
        // The centre of every placement is inside the overall bounds.
        REQUIRE(bounds.contains(placement.transform.position));
    }
    REQUIRE(bounds.size().x > 10.0f);
    REQUIRE(bounds.size().z > 10.0f);
}

TEST_CASE("Every prop kind generates real geometry", "[game][outpost][assets]") {
    for (int i = 0; i <= static_cast<int>(PropKind::LandingPad); ++i) {
        const auto kind = static_cast<PropKind>(i);
        const MeshData mesh = generate_prop_mesh(kind, 1234);
        INFO("prop kind: " << to_string(kind));
        REQUIRE_FALSE(mesh.vertices.empty());
        REQUIRE_FALSE(mesh.indices.empty());
        REQUIRE(mesh.indices.size() % 3 == 0);
        REQUIRE(mesh.bounds.is_valid());
        // Every mesh must be inside a sane triangle budget for its class.
        REQUIRE(mesh.triangle_count() <= 3000);
        // Shared material runs must cover the index buffer exactly.
        usize covered = 0;
        for (const SubMesh& submesh : mesh.submeshes) covered += submesh.index_count;
        REQUIRE(covered == mesh.indices.size());
    }
}

TEST_CASE("Prop meshes are deterministic", "[game][outpost][assets]") {
    for (PropKind kind : {PropKind::Crate, PropKind::Rock, PropKind::Generator}) {
        const MeshData first = generate_prop_mesh(kind, 77);
        const MeshData second = generate_prop_mesh(kind, 77);
        REQUIRE(first.vertices.size() == second.vertices.size());
        REQUIRE(first.indices == second.indices);
        for (usize i = 0; i < first.vertices.size(); ++i) {
            REQUIRE(glm::distance(first.vertices[i].position, second.vertices[i].position) <
                    1e-6f);
        }
    }
}

TEST_CASE("The view shares meshes across placements of the same kind",
          "[game][outpost][render]") {
    render::SceneRenderer scene;
    std::string error;
    render::RenderSettings settings;
    settings.width = 64;
    settings.height = 48;
    settings.supersample = 1;
    REQUIRE(scene.initialize(settings, &error));

    OutpostLayoutSettings layout = small_layout();
    layout.scattered_rocks = 12;
    layout.scattered_crates = 9;
    const Outpost outpost = build_outpost(layout);

    OutpostView view;
    view.build_meshes(outpost, scene);
    // 53-ish placements must not mean 53 meshes: instancing is the point.
    REQUIRE(view.mesh_count() < outpost.placements.size());
    REQUIRE(view.mesh_count() > 0);
    REQUIRE(scene.mesh_count() == view.mesh_count());
}

TEST_CASE("The view emits one instance per placement it can draw",
          "[game][outpost][render]") {
    render::SceneRenderer scene;
    std::string error;
    render::RenderSettings settings;
    settings.width = 32;
    settings.height = 24;
    settings.supersample = 1;
    REQUIRE(scene.initialize(settings, &error));

    const Outpost outpost = build_outpost(small_layout());
    OutpostView view;
    view.build_meshes(outpost, scene);
    std::vector<render::SceneInstance> instances;
    view.build_instances(outpost, instances);
    REQUIRE(instances.size() == outpost.placements.size());
    for (const render::SceneInstance& instance : instances) {
        REQUIRE(instance.mesh != render::kInvalidMesh);
        REQUIRE(scene.mesh(instance.mesh) != nullptr);
    }
}

TEST_CASE("Light bars dim when their electrical node loses power",
          "[game][outpost][render]") {
    render::SceneRenderer scene;
    std::string error;
    render::RenderSettings settings;
    settings.width = 32;
    settings.height = 24;
    settings.supersample = 1;
    REQUIRE(scene.initialize(settings, &error));

    Outpost outpost = build_outpost(small_layout());
    OutpostView view;
    view.build_meshes(outpost, scene);

    std::vector<render::SceneInstance> powered_instances;
    view.build_instances(outpost, powered_instances);

    // Find the light bars and record their brightness while powered.
    std::vector<f32> powered_brightness;
    for (usize i = 0; i < outpost.placements.size(); ++i) {
        if (outpost.placements[i].kind != PropKind::LightBar) continue;
        powered_brightness.push_back(powered_instances[i].tint.x);
    }
    REQUIRE_FALSE(powered_brightness.empty());

    // Kill the hab branch and rebuild the instances.
    outpost.power.node(outpost.isolator_node)->closed = false;
    outpost.power.solve();
    std::vector<render::SceneInstance> dark_instances;
    view.build_instances(outpost, dark_instances);

    usize light_index = 0;
    for (usize i = 0; i < outpost.placements.size(); ++i) {
        if (outpost.placements[i].kind != PropKind::LightBar) continue;
        // Powered bars are emissive (tint above 1); dark bars are dim.
        REQUIRE(powered_brightness[light_index] > 2.0f);
        REQUIRE(dark_instances[i].tint.x < 0.3f);
        ++light_index;
    }
}

TEST_CASE("An outpost renders to a real frame", "[game][outpost][render]") {
    render::SceneRenderer scene;
    std::string error;
    render::RenderSettings settings;
    settings.width = 320;
    settings.height = 200;
    settings.supersample = 1;
    settings.exposure = 1.15f;
    REQUIRE(scene.initialize(settings, &error));

    const OutpostLayoutSettings layout_settings = small_layout();
    const Outpost outpost = build_outpost(layout_settings);
    OutpostView view;
    view.build_meshes(outpost, scene);
    std::vector<render::SceneInstance> instances;
    view.build_instances(outpost, instances);

    // A ground plane so the outpost is not floating in the sky.
    MeshBuilder ground_builder;
    ground_builder.add_box(Vec3(60.0f, 0.2f, 60.0f));
    render::TerrainDraw ground;
    ground.mesh = scene.add_mesh(ground_builder.build());
    ground.transform.position = Vec3(0.0f, -0.2f, 0.0f);
    ground.world_bounds = Aabb(Vec3(-60.0f, -0.4f, -60.0f), Vec3(60.0f, 0.0f, 60.0f));

    const CameraParams camera = outpost_establishing_shot(outpost);
    render::AtmosphereSettings atmosphere;
    const render::FrameResult result =
        scene.render_frame(camera, instances, {ground}, atmosphere, 0.0f, 0.85f);
    REQUIRE(result.instances_drawn == instances.size());
    REQUIRE(result.stats.triangles_rasterized > 100);
    REQUIRE(result.stats.pixels_shaded > 1000);

    // The frame is not a flat colour: at least two distinct luminance levels mean
    // geometry was actually shaded.
    f32 minimum = 1.0f;
    f32 maximum = 0.0f;
    for (u32 y = 0; y < settings.height; y += 3) {
        for (u32 x = 0; x < settings.width; x += 3) {
            const Vec4 pixel = scene.framebuffer().get(x, y);
            const f32 luminance = 0.2126f * pixel.x + 0.7152f * pixel.y + 0.0722f * pixel.z;
            minimum = std::min(minimum, luminance);
            maximum = std::max(maximum, luminance);
        }
    }
    REQUIRE(maximum - minimum > 0.05f);
}

TEST_CASE("The two camera presets frame the outpost", "[game][outpost][render]") {
    const Outpost outpost = build_outpost(small_layout());
    const CameraParams establishing = outpost_establishing_shot(outpost);
    const CameraParams ground = outpost_ground_shot(outpost);

    const Aabb bounds = outpost.bounds();
    const Vec3 centre = bounds.center();
    // The establishing shot looks at the middle of the outpost from outside it.
    REQUIRE(glm::distance(establishing.target, centre) < bounds.radius() * 2.0f);
    REQUIRE(establishing.position.y > centre.y);
    // The ground shot is at standing height relative to the pad.
    REQUIRE(ground.position.y == Approx(outpost.settings.pad_height + 1.65f).margin(0.01f));
    REQUIRE(ground.vertical_fov_degrees > establishing.vertical_fov_degrees);
    // Both cameras are finite and sane.
    for (const CameraParams* camera : {&establishing, &ground}) {
        REQUIRE(std::isfinite(camera->position.x));
        REQUIRE(camera->far_plane > camera->near_plane);
        REQUIRE(glm::length(camera->target - camera->position) > 1.0f);
    }
}

namespace {

/// Triangles whose geometric normal disagrees with the vertex normals they carry.
/// The renderer culls back faces in screen space, so an inward-wound triangle is
/// never drawn at all.
struct PropWindingTally {
    u32 outward = 0;
    u32 inward = 0;
};

PropWindingTally prop_winding(const MeshData& mesh) {
    PropWindingTally tally;
    for (usize i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const Vertex& a = mesh.vertices[mesh.indices[i]];
        const Vertex& b = mesh.vertices[mesh.indices[i + 1]];
        const Vertex& c = mesh.vertices[mesh.indices[i + 2]];
        if (glm::length(a.position - b.position) < 1e-4f ||
            glm::length(b.position - c.position) < 1e-4f ||
            glm::length(a.position - c.position) < 1e-4f) {
            continue;
        }
        const Vec3 face = glm::cross(b.position - a.position, c.position - a.position);
        if (glm::length2(face) < 1e-12f) continue;
        const Vec3 average_normal = a.normal + b.normal + c.normal;
        if (glm::dot(face, average_normal) >= 0.0f) {
            ++tally.outward;
        } else {
            ++tally.inward;
        }
    }
    return tally;
}

}  // namespace

TEST_CASE("Every generated prop is wound outward and has real bounds", "[outpost][winding]") {
    // Regression guard for the props that disappeared at some camera angles: the
    // renderer's back-face test rejects inward-wound triangles, so the rover wheel
    // was completely invisible (it is a cylinder) and one end of every capsule was
    // dark. Also asserts the bounds are real, because an unset AABB is treated as
    // "unknown extents" and defeats frustum culling entirely.
    const PropKind kinds[] = {
        PropKind::HabModule,  PropKind::ServiceModule, PropKind::Generator,
        PropKind::Battery,    PropKind::SolarPanel,    PropKind::Terminal,
        PropKind::Crate,      PropKind::Container,     PropKind::Rock,
        PropKind::Debris,     PropKind::Catwalk,       PropKind::Ladder,
        PropKind::DoorFrame,  PropKind::LightBar,      PropKind::RoverChassis,
        PropKind::RoverWheel, PropKind::LandingPad,
    };
    for (PropKind kind : kinds) {
        const MeshData mesh = generate_prop_mesh(kind, 1u + static_cast<u32>(kind));
        REQUIRE(!mesh.vertices.empty());
        const PropWindingTally tally = prop_winding(mesh);
        INFO(to_string(kind) << ": outward " << tally.outward << ", inward " << tally.inward);
        CHECK(tally.outward > 0u);
        CHECK(tally.inward == 0u);
        CHECK(mesh.bounds.bounds.is_valid());
        Aabb actual;
        for (const Vertex& v : mesh.vertices) actual.grow(v.position);
        const Aabb declared = mesh.bounds.bounds;
        CHECK(declared.min.x <= actual.min.x + 1e-3f);
        CHECK(declared.min.y <= actual.min.y + 1e-3f);
        CHECK(declared.min.z <= actual.min.z + 1e-3f);
        CHECK(declared.max.x >= actual.max.x - 1e-3f);
        CHECK(declared.max.y >= actual.max.y - 1e-3f);
        CHECK(declared.max.z >= actual.max.z - 1e-3f);
    }
}


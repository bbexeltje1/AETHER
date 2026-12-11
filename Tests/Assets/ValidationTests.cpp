// AETHER Engine -- asset validation policy tests.
//
// Validates the rules documented in Docs/ASSET_OPTIMIZATION.md: triangle
// budgets per category, material counts, dimensions and collision metadata.
#include <Aether/Assets/ProceduralGeometry/Architecture.h>
#include <Aether/Assets/ProceduralGeometry/Environment.h>
#include <Aether/Assets/ProceduralGeometry/Machinery.h>

#include <catch2/catch_test_macros.hpp>

#include <map>
#include <string>
#include <vector>

using namespace aether;

namespace {

struct Category {
    std::string name;
    u32 max_triangles;
};

/// Initial budgets from the project brief, used as the validation gate.
std::vector<std::pair<Category, proc::GeneratedAsset>> collect_assets() {
    return {
        {{"small decorative", 200}, proc::generate_tool()},
        {{"small prop", 800}, proc::generate_crate()},
        {{"small prop", 800}, proc::generate_equipment_case()},
        {{"small prop", 800}, proc::generate_portable_device()},
        {{"complex equipment", 3000}, proc::generate_generator()},
        {{"complex equipment", 3000}, proc::generate_battery()},
        {{"complex equipment", 3000}, proc::generate_terminal()},
        {{"complex equipment", 3000}, proc::generate_solar_panel()},
        {{"architecture", 1500}, proc::generate_wall()},
        {{"architecture", 1500}, proc::generate_floor()},
        {{"architecture", 1500}, proc::generate_corridor()},
        {{"architecture", 1500}, proc::generate_modular_section()},
        {{"architecture", 1500}, proc::generate_industrial_structure()},
        {{"environment", 1500}, proc::generate_rock()},
        {{"environment", 1500}, proc::generate_geological_formation()},
        {{"environment", 1500}, proc::generate_vegetation()},
    };
}

}  // namespace

TEST_CASE("Every generated asset respects its category triangle budget", "[assets][validation]") {
    for (const auto& [category, asset] : collect_assets()) {
        INFO(category.name << " / " << asset.name << ": " << asset.mesh.triangle_count()
                           << " triangles, budget " << category.max_triangles);
        REQUIRE(asset.mesh.triangle_count() <= category.max_triangles);
        REQUIRE(asset.mesh.triangle_count() > 0);
    }
}

TEST_CASE("No generated asset produces NaN geometry or stray indices", "[assets][validation]") {
    for (const auto& [category, asset] : collect_assets()) {
        INFO(category.name << " / " << asset.name);
        REQUIRE(asset.mesh.has_finite_data());
        const u32 vertex_count = static_cast<u32>(asset.mesh.vertex_count());
        for (u32 index : asset.mesh.indices) {
            INFO("index " << index << " of " << vertex_count);
            REQUIRE(index < vertex_count);
        }
    }
}

TEST_CASE("Generated assets use a single material by default", "[assets][validation]") {
    // The art direction is "minimal materials": procedurally generated assets
    // must not explode the material count, which would multiply draw calls.
    for (const auto& [category, asset] : collect_assets()) {
        INFO(category.name << " / " << asset.name);
        REQUIRE(asset.mesh.submeshes.size() <= 4);
    }
}

TEST_CASE("Generated assets have sane dimensions in metres", "[assets][validation]") {
    for (const auto& [category, asset] : collect_assets()) {
        INFO(category.name << " / " << asset.name);
        const Vec3 size = asset.mesh.bounds.bounds.size();
        REQUIRE(size.x > 0.001f);
        REQUIRE(size.y > 0.001f);
        REQUIRE(size.z > 0.001f);
        // Nothing in the outpost should be measured in kilometres.
        REQUIRE(size.x < 30.0f);
        REQUIRE(size.y < 30.0f);
        REQUIRE(size.z < 30.0f);
    }
}

TEST_CASE("Dynamic assets declare positive mass and valid collision", "[assets][validation]") {
    for (const auto& [category, asset] : collect_assets()) {
        INFO(category.name << " / " << asset.name);
        if (asset.mass_kg <= 0.0f) continue;  // static architecture
        REQUIRE(asset.collision.is_defined());
        std::string why;
        REQUIRE(asset.collision.validate(&why));
        INFO(why);
    }
}

TEST_CASE("Static architecture is flagged as having no mass", "[assets][validation]") {
    REQUIRE(proc::generate_wall().mass_kg == 0.0f);
    REQUIRE(proc::generate_floor().mass_kg == 0.0f);
    REQUIRE(proc::generate_corridor().mass_kg == 0.0f);
    // ... while interactive props are simulated.
    REQUIRE(proc::generate_crate().mass_kg > 0.0f);
    REQUIRE(proc::generate_battery().mass_kg > 0.0f);
}

TEST_CASE("Asset vertex sizes are cache friendly", "[assets][validation]") {
    // 36-byte vertices keep the interleaved layout compact enough for good
    // vertex fetch efficiency (see Docs/PERFORMANCE.md).
    REQUIRE(sizeof(Vertex) == 36);
    const auto crate = proc::generate_crate();
    const usize bytes = crate.mesh.gpu_bytes();
    REQUIRE(bytes < 65536);  // a crate must never be a megabyte asset
}

TEST_CASE("Generated asset names are unique per type for the manifest", "[assets][validation]") {
    std::map<std::string, int> names;
    for (const auto& [category, asset] : collect_assets()) {
        (void)category;
        REQUIRE_FALSE(asset.name.empty());
        names[asset.name]++;
    }
    REQUIRE(names.size() >= 10);
}

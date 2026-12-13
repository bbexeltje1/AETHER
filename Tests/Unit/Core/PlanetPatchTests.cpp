#include <Aether/World/PlanetPatch.h>

#include <catch2/catch_test_macros.hpp>

#include <vector>

using aether::world::ChunkKey;
using aether::world::CubeFace;
using aether::world::PlanetPatch;
using aether::world::PlanetPatchBuilder;
using aether::world::PlanetTerrainBiomeSample;
using aether::world::PlanetTerrainBiomeSettings;
using aether::world::PlanetTerrainBiomeSystem;
using aether::world::PlanetTerrainSettings;

TEST_CASE("Planet patch generation creates finite outward-facing triangle meshes", "[world][terrain]") {
    PlanetTerrainSettings settings;
    settings.seed = 8675309;
    for (aether::u8 face = 0; face < 6; ++face) {
        const auto key = ChunkKey::make(9, static_cast<CubeFace>(face), 0, 0, 0);
        REQUIRE(key.has_value());
        PlanetPatch patch;
        REQUIRE(PlanetPatchBuilder::build(settings, *key, 8, patch));
        REQUIRE(patch.vertices.size() == 81);
        REQUIRE(patch.indices.size() == 8 * 8 * 6);
        for (const auto& vertex : patch.vertices) {
            REQUIRE(std::isfinite(vertex.position_m.x));
            REQUIRE(std::isfinite(vertex.normal.x));
            REQUIRE(std::abs(glm::length(vertex.normal) - 1.0) < 1e-8);
            REQUIRE(glm::length(vertex.position_m) >= settings.radius_m - settings.relief_m - 1e-6);
            REQUIRE(glm::length(vertex.position_m) <= settings.radius_m + settings.relief_m + 1e-6);
        }
        for (aether::usize i = 0; i < patch.indices.size(); i += 3) {
            const auto& a = patch.vertices[patch.indices[i]].position_m;
            const auto& b = patch.vertices[patch.indices[i + 1]].position_m;
            const auto& c = patch.vertices[patch.indices[i + 2]].position_m;
            REQUIRE(glm::dot(glm::cross(b - a, c - a), a + b + c) > 0.0);
        }
    }
}

TEST_CASE("Planet patches can add camera-hiding LOD skirts on all four edges", "[world][terrain]") {
    PlanetTerrainSettings settings;
    const auto key = ChunkKey::make(3, CubeFace::PositiveZ, 2, 1, 1);
    REQUIRE(key);
    PlanetPatch patch;
    REQUIRE(PlanetPatchBuilder::build(settings, *key, 8, patch, true));
    REQUIRE(patch.vertices.size() == 9 * 9 + 4 * 9);
    REQUIRE(patch.indices.size() == 8 * 8 * 6 + 4 * 8 * 6);
    for (aether::u32 i = 81; i < patch.vertices.size(); ++i) {
        REQUIRE(glm::length(patch.vertices[i].position_m) < settings.radius_m + settings.relief_m);
        REQUIRE(glm::length(patch.vertices[i].position_m) > 0.0);
    }
}

TEST_CASE("Adjacent same-face patches share exact edge samples", "[world][terrain]") {
    PlanetTerrainSettings settings;
    const auto left_key = ChunkKey::make(1, CubeFace::PositiveZ, 2, 1, 1);
    const auto right_key = ChunkKey::make(1, CubeFace::PositiveZ, 2, 2, 1);
    REQUIRE(left_key.has_value());
    REQUIRE(right_key.has_value());
    PlanetPatch left;
    PlanetPatch right;
    REQUIRE(PlanetPatchBuilder::build(settings, *left_key, 16, left));
    REQUIRE(PlanetPatchBuilder::build(settings, *right_key, 16, right));
    for (aether::u32 row = 0; row <= 16; ++row) {
        const auto& a = left.vertices[row * 17 + 16].position_m;
        const auto& b = right.vertices[row * 17].position_m;
        REQUIRE(a.x == b.x);
        REQUIRE(a.y == b.y);
        REQUIRE(a.z == b.z);
    }
}

TEST_CASE("Planet patch builder rejects invalid requests and leaves output unchanged", "[world][terrain]") {
    PlanetTerrainSettings settings;
    PlanetPatch patch;
    patch.resolution = 77;
    const auto key = ChunkKey::make(1, CubeFace::PositiveX, 0, 0, 0);
    REQUIRE(key.has_value());
    REQUIRE_FALSE(PlanetPatchBuilder::build(settings, *key, 0, patch));
    REQUIRE(patch.resolution == 77);
    REQUIRE_FALSE(PlanetPatchBuilder::build(settings, *key, PlanetPatchBuilder::kMaxResolution + 1, patch));
    REQUIRE(patch.resolution == 77);
}

TEST_CASE("Biome-backed patches carry deterministic surface material data",
          "[world][terrain][biome]") {
    PlanetTerrainSettings geometry;
    geometry.radius_m = 1'737'400.0;
    geometry.relief_m = 9'000.0;
    geometry.seed = 0xB10E5ULL;

    PlanetTerrainBiomeSettings biome_settings;
    biome_settings.radius_m = geometry.radius_m;
    biome_settings.relief_m = geometry.relief_m;
    biome_settings.seed = geometry.seed;
    biome_settings.has_oceans = false;
    PlanetTerrainBiomeSystem first(biome_settings);
    PlanetTerrainBiomeSystem second(biome_settings);
    REQUIRE(first.valid());

    const auto key = ChunkKey::make(12, CubeFace::PositiveZ, 2, 1, 3);
    REQUIRE(key);
    PlanetPatch a;
    PlanetPatch b;
    REQUIRE(PlanetPatchBuilder::build(geometry, *key, 16, a, true, &first));
    REQUIRE(PlanetPatchBuilder::build(geometry, *key, 16, b, true, &second));
    REQUIRE(a.vertices.size() == b.vertices.size());
    REQUIRE(a.indices == b.indices);

    bool saw_land = false;
    for (aether::usize i = 0; i < 17 * 17; ++i) {
        const auto& va = a.vertices[i];
        const auto& vb = b.vertices[i];
        REQUIRE(va.position_m.x == vb.position_m.x);
        REQUIRE(va.position_m.y == vb.position_m.y);
        REQUIRE(va.position_m.z == vb.position_m.z);
        REQUIRE(va.albedo == vb.albedo);
        REQUIRE(va.roughness == vb.roughness);
        REQUIRE(va.water == vb.water);
        REQUIRE(va.albedo.w == 1.0f);
        REQUIRE(va.albedo.x >= 0.0f);
        REQUIRE(va.albedo.y >= 0.0f);
        REQUIRE(va.albedo.z >= 0.0f);
        REQUIRE(va.roughness >= 0.0f);
        REQUIRE(va.roughness <= 1.0f);
        REQUIRE(va.water == 0.0f);  // has_oceans == false
        saw_land = true;
    }
    REQUIRE(saw_land);
}

TEST_CASE("Biome-backed adjacent patches share exact edge heights and colours",
          "[world][terrain][biome]") {
    PlanetTerrainSettings geometry;
    PlanetTerrainBiomeSettings biome_settings;
    biome_settings.seed = 0xED6E5ULL;
    PlanetTerrainBiomeSystem biome(biome_settings);

    const auto left_key = ChunkKey::make(1, CubeFace::PositiveZ, 2, 1, 1);
    const auto right_key = ChunkKey::make(1, CubeFace::PositiveZ, 2, 2, 1);
    REQUIRE(left_key);
    REQUIRE(right_key);
    PlanetPatch left;
    PlanetPatch right;
    REQUIRE(PlanetPatchBuilder::build(geometry, *left_key, 16, left, false, &biome));
    REQUIRE(PlanetPatchBuilder::build(geometry, *right_key, 16, right, false, &biome));
    for (aether::u32 row = 0; row <= 16; ++row) {
        const auto& a = left.vertices[row * 17 + 16];
        const auto& b = right.vertices[row * 17];
        REQUIRE(a.position_m.x == b.position_m.x);
        REQUIRE(a.position_m.y == b.position_m.y);
        REQUIRE(a.position_m.z == b.position_m.z);
        REQUIRE(a.albedo == b.albedo);
        REQUIRE(a.roughness == b.roughness);
        REQUIRE(a.water == b.water);
    }
}

TEST_CASE("Ocean vertices form a flat sea-level shell with radial normals",
          "[world][terrain][biome][ocean]") {
    PlanetTerrainSettings geometry;
    geometry.radius_m = 6'371'000.0;
    geometry.relief_m = 8'848.0;
    geometry.seed = 0x0CEA4ULL;

    PlanetTerrainBiomeSettings biome_settings;
    biome_settings.radius_m = geometry.radius_m;
    biome_settings.relief_m = geometry.relief_m;
    biome_settings.seed = geometry.seed;
    biome_settings.has_oceans = true;
    biome_settings.sea_level_m = 0.0;
    PlanetTerrainBiomeSystem biome(biome_settings);
    REQUIRE(biome.valid());

    const aether::f64 sea_radius = biome_settings.radius_m + biome_settings.sea_level_m;
    aether::usize water_count = 0;
    aether::usize land_count = 0;
    for (aether::u8 face = 0; face < 6; ++face) {
        const auto key = ChunkKey::make(0x0CEA4ULL, static_cast<CubeFace>(face), 2,
                                        static_cast<aether::u32>(face) % 4,
                                        (static_cast<aether::u32>(face) * 3) % 4);
        REQUIRE(key);
        PlanetPatch patch;
        REQUIRE(PlanetPatchBuilder::build(geometry, *key, 16, patch, false, &biome));
        REQUIRE(patch.vertices.size() == 17 * 17);
        for (const auto& vertex : patch.vertices) {
            REQUIRE(std::abs(glm::length(vertex.direction) - 1.0) < 1e-9);
            if (vertex.water > 0.5f) {
                ++water_count;
                // Every ocean vertex is pinned to the sea-level shell; the seabed
                // height is still carried in the vertex for shading/streaming.
                // Exactly the sea-level radius up to the unit-length rounding of
                // direction (~1e-16 relative, i.e. sub-micrometre here).
                REQUIRE(std::abs(glm::length(vertex.position_m) - sea_radius) < 1e-6);
                REQUIRE(std::abs(glm::length(vertex.normal) - 1.0) < 1e-9);
                const aether::f64 alignment =
                    glm::dot(vertex.normal, glm::normalize(vertex.direction));
                REQUIRE(std::abs(alignment - 1.0) < 1e-12);
                REQUIRE(vertex.height_m < biome_settings.sea_level_m);
            } else {
                ++land_count;
                REQUIRE(glm::length(vertex.position_m) > sea_radius);
            }
        }
    }
    REQUIRE(water_count > 0);
    REQUIRE(land_count > 0);
}

TEST_CASE("Invalid biome settings reject a patch without touching output",
          "[world][terrain][biome]") {
    PlanetTerrainSettings geometry;
    PlanetTerrainBiomeSettings biome_settings;
    biome_settings.radius_m = 0.0;
    PlanetTerrainBiomeSystem invalid(biome_settings);
    REQUIRE_FALSE(invalid.valid());

    PlanetPatch output;
    output.resolution = 33;
    const auto key = ChunkKey::make(1, CubeFace::PositiveX, 0, 0, 0);
    REQUIRE(key);
    REQUIRE_FALSE(PlanetPatchBuilder::build(geometry, *key, 8, output, true, &invalid));
    REQUIRE(output.resolution == 33);
}

TEST_CASE("Adjacent square patches share analytic edge normals",
          "[world][terrain][normals]") {
    PlanetTerrainSettings settings;
    settings.seed = 0x5EED51DEULL;
    const auto left_key = ChunkKey::make(1, CubeFace::PositiveZ, 2, 1, 1);
    const auto right_key = ChunkKey::make(1, CubeFace::PositiveZ, 2, 2, 1);
    REQUIRE(left_key);
    REQUIRE(right_key);
    PlanetPatch left;
    PlanetPatch right;
    REQUIRE(PlanetPatchBuilder::build(settings, *left_key, 16, left));
    REQUIRE(PlanetPatchBuilder::build(settings, *right_key, 16, right));
    for (aether::u32 row = 0; row <= 16; ++row) {
        const auto& a = left.vertices[row * 17 + 16].normal;
        const auto& b = right.vertices[row * 17].normal;
        REQUIRE(a.x == b.x);
        REQUIRE(a.y == b.y);
        REQUIRE(a.z == b.z);
        REQUIRE(std::abs(glm::length(a) - 1.0) < 1e-12);
    }
}

TEST_CASE("Geomorph offsets vanish on the parent lattice and are zero for odd resolutions",
          "[world][terrain][lod][morph]") {
    PlanetTerrainSettings settings;
    settings.radius_m = 6'371'000.0;
    settings.relief_m = 8'848.0;
    settings.seed = 0x60E5ULL;
    const auto key = ChunkKey::make(0x60E5ULL, CubeFace::PositiveZ, 4, 5, 9);
    REQUIRE(key);

    PlanetPatch even;
    REQUIRE(PlanetPatchBuilder::build(settings, *key, 16, even));
    REQUIRE(even.morphable);

    // Even rows/columns lie exactly on the parent's lattice, so the child already
    // draws the parent's value there and the offset must be exactly zero.
    for (aether::u32 row = 0; row <= 16; row += 2) {
        for (aether::u32 column = 0; column <= 16; column += 2) {
            const auto& vertex = even.vertices[row * 17 + column];
            REQUIRE(vertex.morph_offset_m.x == 0.0);
            REQUIRE(vertex.morph_offset_m.y == 0.0);
            REQUIRE(vertex.morph_offset_m.z == 0.0);
        }
    }

    // Odd rows/columns sit between parent samples and must actually be pulled
    // toward the parent's flat triangle; a zero offset there would mean the
    // geomorph does nothing.
    aether::usize displaced = 0;
    for (aether::u32 row = 0; row <= 16; ++row) {
        for (aether::u32 column = 0; column <= 16; ++column) {
            if (row % 2 == 0 && column % 2 == 0) continue;
            const auto& vertex = even.vertices[row * 17 + column];
            REQUIRE(std::isfinite(vertex.morph_offset_m.x));
            REQUIRE(std::isfinite(vertex.morph_offset_m.y));
            REQUIRE(std::isfinite(vertex.morph_offset_m.z));
            if (glm::length(vertex.morph_offset_m) > 0.0) ++displaced;
        }
    }
    REQUIRE(displaced > 100);

    // Odd resolutions cannot express the parent lattice, so they must fall back
    // to skirts rather than silently producing a broken morphed surface.
    PlanetPatch odd;
    REQUIRE(PlanetPatchBuilder::build(settings, *key, 15, odd));
    REQUIRE_FALSE(odd.morphable);
    for (const auto& vertex : odd.vertices) {
        REQUIRE(glm::length(vertex.morph_offset_m) == 0.0);
    }
}

TEST_CASE("Morphed vertices land exactly on the coarser mesh's surface",
          "[world][terrain][lod][morph]") {
    PlanetTerrainSettings settings;
    settings.radius_m = 6'371'000.0;
    settings.relief_m = 8'848.0;
    settings.seed = 0x60E5ULL;
    const auto key = ChunkKey::make(0x60E5ULL, CubeFace::PositiveZ, 3, 2, 5);
    REQUIRE(key);

    // Same footprint at two resolutions: the fine patch must morph onto the
    // coarse patch's bilinear surface, which is the property the shader relies
    // on to hide the LOD crack without a stitching pass.
    PlanetPatch coarse;
    PlanetPatch fine;
    REQUIRE(PlanetPatchBuilder::build(settings, *key, 8, coarse));
    REQUIRE(PlanetPatchBuilder::build(settings, *key, 16, fine));
    REQUIRE(fine.morphable);
    REQUIRE(coarse.vertices.size() == 9 * 9);

    aether::usize checked = 0;
    for (aether::u32 row = 0; row <= 16; ++row) {
        for (aether::u32 column = 0; column <= 16; ++column) {
            const auto& vertex = fine.vertices[row * 17 + column];
            const aether::u32 base_column = column / 2;
            const aether::u32 base_row = row / 2;
            const aether::u32 far_column = std::min(base_column + 1u, 8u);
            const aether::u32 far_row = std::min(base_row + 1u, 8u);
            const aether::f64 fx = (column % 2 == 0) ? 0.0 : 0.5;
            const aether::f64 fy = (row % 2 == 0) ? 0.0 : 0.5;
            const auto at = [&](aether::u32 c, aether::u32 r) -> const aether::DVec3& {
                return coarse.vertices[r * 9 + c].position_m;
            };
            const aether::DVec3 near_row = at(base_column, base_row) +
                (at(far_column, base_row) - at(base_column, base_row)) * fx;
            const aether::DVec3 far_row_point = at(base_column, far_row) +
                (at(far_column, far_row) - at(base_column, far_row)) * fx;
            const aether::DVec3 expected = near_row + (far_row_point - near_row) * fy;

            // Weight 1 is the fully-coarse end of the morph.
            const aether::DVec3 morphed = vertex.position_m + vertex.morph_offset_m;
            REQUIRE(morphed.x == expected.x);
            REQUIRE(morphed.y == expected.y);
            REQUIRE(morphed.z == expected.z);
            ++checked;
        }
    }
    REQUIRE(checked == 17 * 17);
}

TEST_CASE("Geomorph carries a parent-scale normal so lighting does not pop",
          "[world][terrain][lod][morph]") {
    PlanetTerrainSettings settings;
    settings.radius_m = 6'371'000.0;
    settings.relief_m = 8'848.0;
    settings.seed = 0x60E5ULL;
    const auto key = ChunkKey::make(0x60E5ULL, CubeFace::PositiveZ, 5, 11, 7);
    REQUIRE(key);

    PlanetPatch patch;
    REQUIRE(PlanetPatchBuilder::build(settings, *key, 16, patch));
    REQUIRE(patch.morphable);
    for (const auto& vertex : patch.vertices) {
        // Real unit normals on both sides, not a default-constructed placeholder.
        REQUIRE(std::abs(glm::length(vertex.normal) - 1.0) < 1e-9);
        REQUIRE(std::abs(glm::length(vertex.parent_normal) - 1.0) < 1e-9);
        // Both must be outward-facing hemispheres, or shading would invert.
        REQUIRE(glm::dot(vertex.normal, glm::normalize(vertex.direction)) > 0.0);
        REQUIRE(glm::dot(vertex.parent_normal, glm::normalize(vertex.direction)) > 0.0);
    }

    // The parent-scale normal must actually differ somewhere: if it were identical
    // to the detail normal the geomorph would be positional-only and lighting would
    // still pop at the transition.
    aether::usize differing = 0;
    for (const auto& vertex : patch.vertices) {
        if (glm::length(vertex.parent_normal - vertex.normal) > 1e-6) ++differing;
    }
    REQUIRE(differing > patch.vertices.size() / 2);
}

TEST_CASE("The geomorph normal blend stays unit length and outward at every weight",
          "[world][terrain][lod][morph]") {
    // CPU replica of the blend in PlanetTerrain.vert: mix(local_normal,
    // parent_normal, weight) then normalise. The shader itself cannot be executed in
    // this environment (no Vulkan ICD), so this pins the arithmetic it performs on
    // exactly the data the CPU produces. A NaN here would render as a black or
    // garbage pixel that is very hard to attribute on a real GPU.
    PlanetTerrainSettings settings;
    settings.radius_m = 6'371'000.0;
    settings.relief_m = 8'848.0;
    settings.seed = 0x60E5ULL;
    const auto key = ChunkKey::make(0x60E5ULL, CubeFace::PositiveZ, 5, 11, 7);
    REQUIRE(key);
    PlanetPatch patch;
    REQUIRE(PlanetPatchBuilder::build(settings, *key, 16, patch));

    const auto blend = [](const aether::DVec3& detail, const aether::DVec3& parent,
                          double weight) {
        const aether::DVec3 mixed = detail + (parent - detail) * weight;
        const double length_squared = glm::dot(mixed, mixed);
        // The shader's guard: fall back rather than normalise a collapsed vector.
        return length_squared > 1e-12 ? mixed / std::sqrt(length_squared)
                                      : glm::normalize(detail);
    };

    aether::usize checked = 0;
    for (const double weight : {0.0, 0.25, 0.5, 0.75, 1.0}) {
        for (const auto& vertex : patch.vertices) {
            if (vertex.water > 0.5f) continue;  // ocean normals are radial by design
            const aether::DVec3 morphed =
                blend(vertex.normal, vertex.parent_normal, weight);
            REQUIRE(std::isfinite(morphed.x));
            REQUIRE(std::isfinite(morphed.y));
            REQUIRE(std::isfinite(morphed.z));
            REQUIRE(std::abs(glm::length(morphed) - 1.0) < 1e-9);
            // Never flips to the far hemisphere mid-transition.
            REQUIRE(glm::dot(morphed, glm::normalize(vertex.direction)) > 0.5);
            ++checked;
        }
    }
    REQUIRE(checked > 1000);

    // Ends match their sources exactly, so weight 0 and weight 1 are the two LODs.
    for (const auto& vertex : patch.vertices) {
        if (vertex.water > 0.5f) continue;
        const aether::DVec3 detail =
            blend(vertex.normal, vertex.parent_normal, 0.0);
        const aether::DVec3 parent =
            blend(vertex.normal, vertex.parent_normal, 1.0);
        REQUIRE(glm::dot(detail, glm::normalize(vertex.normal)) > 1.0 - 1e-9);
        REQUIRE(glm::dot(parent, glm::normalize(vertex.parent_normal)) > 1.0 - 1e-9);
    }

    // Degenerate input: opposing normals collapse the blend, and the guard must
    // return a usable normal instead of NaN.
    const aether::DVec3 fallback = blend(aether::DVec3(0.0, 0.0, 1.0),
                                        aether::DVec3(0.0, 0.0, -1.0), 0.5);
    REQUIRE(std::isfinite(fallback.x));
    REQUIRE(std::isfinite(fallback.y));
    REQUIRE(std::isfinite(fallback.z));
}

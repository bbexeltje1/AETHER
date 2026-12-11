// AETHER: OUTPOST -- outpost to scene glue.
#include <Aether/Game/Outpost/OutpostView.h>

#include <Aether/Core/Log.h>

#include <algorithm>

namespace aether::game {

namespace {

/// Deterministic seed for a prop variation: the same outpost always builds the
/// same geometry, which keeps screenshots and tests stable.
u64 variation_seed(u64 outpost_seed, PropKind kind, u8 variation) {
    return outpost_seed * 0x9E3779B97F4A7C15ull +
           static_cast<u64>(kind) * 0xBF58476D1CE4E5B9ull + variation;
}

/// How many visual variants exist for a kind. Crates get a few so a stack does not
/// look stamped; everything else is a single deterministic mesh.
u8 variation_count(PropKind kind) {
    switch (kind) {
        case PropKind::Crate: return 4;
        case PropKind::Rock: return 5;
        case PropKind::Debris: return 4;
        default: return 1;
    }
}

u8 variation_for(const OutpostPlacement& placement) {
    const u8 count = variation_count(placement.kind);
    if (count <= 1) return 0;
    return static_cast<u8>(placement.stable_id % count);
}

}  // namespace

render::MeshHandle OutpostView::ensure_mesh(PropKind kind, u8 variation, u64 outpost_seed,
                                            render::SceneRenderer& renderer) {
    const MeshKey key{kind, variation};
    const auto existing = meshes_.find(key);
    if (existing != meshes_.end()) return existing->second;

    const MeshData mesh = generate_prop_mesh(kind, variation_seed(outpost_seed, kind, variation));
    if (mesh.vertices.empty() || mesh.indices.empty()) {
        AETHER_WARN("outpost") << "prop " << to_string(kind) << " produced an empty mesh";
        meshes_[key] = render::kInvalidMesh;
        return render::kInvalidMesh;
    }
    const render::MeshHandle handle = renderer.add_mesh(mesh);
    meshes_[key] = handle;
    ++mesh_count_;
    return handle;
}

void OutpostView::build_meshes(const Outpost& outpost, render::SceneRenderer& renderer) {
    meshes_.clear();
    mesh_count_ = 0;
    for (const OutpostPlacement& placement : outpost.placements) {
        ensure_mesh(placement.kind, variation_for(placement), outpost.settings.seed, renderer);
    }
    AETHER_INFO("outpost") << "registered " << mesh_count_ << " shared prop meshes for "
                           << outpost.placements.size() << " placements";
}

render::MeshHandle OutpostView::handle_for(PropKind kind, u8 variation) const {
    const auto found = meshes_.find(MeshKey{kind, variation});
    return found == meshes_.end() ? render::kInvalidMesh : found->second;
}

void OutpostView::build_instances(const Outpost& outpost,
                                  std::vector<render::SceneInstance>& out) const {
    out.clear();
    out.reserve(outpost.placements.size());
    usize rendered = 0;
    for (const OutpostPlacement& placement : outpost.placements) {
        const render::MeshHandle handle = handle_for(placement.kind, variation_for(placement));
        if (handle == render::kInvalidMesh) continue;

        Vec4 tint = placement.tint;
        // Emissive props reflect power state directly in their colour. This is the
        // link that makes the gameplay loop visible: cut the cable, the hab goes
        // dark in the rendered frame, not just in the network graph.
        if (placement.kind == PropKind::LightBar && placement.electrical_node != kInvalidNode) {
            const ElectricalNode* node = outpost.power.node(placement.electrical_node);
            const bool powered = node != nullptr && node->powered;
            if (powered) {
                // Drive the tint above 1.0 so the tone mapper blooms it towards
                // white while keeping the warm hue.
                tint = Vec4(2.6f, 2.25f, 1.45f, 1.0f);
            } else {
                tint = Vec4(0.18f, 0.17f, 0.16f, 1.0f);
            }
        }

        render::SceneInstance instance;
        instance.mesh = handle;
        instance.transform = placement.transform;
        instance.tint = tint;
        out.push_back(instance);
        ++rendered;
    }
    placements_rendered_ = rendered;
}

CameraParams outpost_establishing_shot(const Outpost& outpost) {
    const Aabb bounds = outpost.bounds();
    const Vec3 centre = bounds.is_valid() ? bounds.center() : outpost.settings.pad_center;
    const f32 radius = bounds.is_valid() ? std::max(bounds.radius(), 12.0f) : 20.0f;

    CameraParams camera;
    // Three-quarter view from above, slightly to the side, so the hab row, the
    // power plant and the solar array are all visible at once.
    camera.position = centre + Vec3(-radius * 0.95f, radius * 0.48f, radius * 1.05f);
    camera.target = centre + Vec3(0.0f, 1.0f, 0.0f);
    camera.far_plane = std::max(2000.0f, radius * 12.0f);
    camera.vertical_fov_degrees = 52.0f;
    return camera;
}

CameraParams outpost_ground_shot(const Outpost& outpost) {
    CameraParams camera;
    const Vec3 pad = outpost.settings.pad_center;
    camera.position = Vec3(pad.x - 4.0f, outpost.settings.pad_height + 1.65f, pad.z + 14.0f);
    camera.target = Vec3(pad.x - 2.0f, outpost.settings.pad_height + 1.3f, pad.z - 6.0f);
    camera.vertical_fov_degrees = 70.0f;
    return camera;
}

}  // namespace aether::game

#pragma once
// AETHER: OUTPOST -- turns an Outpost into renderable scene data.
//
// Keeps the glue between gameplay data and the renderer in the game module, not
// the engine: the engine renders meshes and has no idea what a hab module is.
//
// Meshes are generated once per PropKind and shared by every placement of that
// kind, which is the instancing requirement: forty crates cost one mesh.

#include <Aether/Game/Outpost/OutpostBuilder.h>
#include <Aether/Renderer/SceneRenderer.h>

#include <unordered_map>
#include <vector>

namespace aether::game {

/// Caches one mesh per (PropKind, variation) and builds the per-frame instance
/// list. Emissive props (light bars) are tinted by their electrical node's power
/// state, so power loss is visible in the frame.
class OutpostView {
public:
    /// Registers every prop mesh the outpost uses. Call once after construction.
    void build_meshes(const Outpost& outpost, render::SceneRenderer& renderer);

    /// Builds the scene instance list for the current simulation state.
    /// Light bars and other emissive props read their node's power state, so this
    /// must be called every frame (it is cheap: one pass over placements).
    void build_instances(const Outpost& outpost,
                         std::vector<render::SceneInstance>& out) const;

    usize mesh_count() const { return mesh_count_; }
    usize placements_rendered() const { return placements_rendered_; }

private:
    /// Key = PropKind plus a small variation index, so crates can differ.
    struct MeshKey {
        PropKind kind;
        u8 variation;

        bool operator==(const MeshKey& other) const {
            return kind == other.kind && variation == other.variation;
        }
    };

    struct MeshKeyHash {
        usize operator()(const MeshKey& key) const {
            return (static_cast<usize>(key.kind) * 131u) ^ (static_cast<usize>(key.variation) * 7u);
        }
    };

    std::unordered_map<MeshKey, render::MeshHandle, MeshKeyHash> meshes_;
    usize mesh_count_ = 0;
    mutable usize placements_rendered_ = 0;

    render::MeshHandle handle_for(PropKind kind, u8 variation) const;
    /// Registers a mesh for the key if absent, using a deterministic seed derived
    /// from the key so a variation always produces the same geometry.
    render::MeshHandle ensure_mesh(PropKind kind, u8 variation, u64 outpost_seed,
                                   render::SceneRenderer& renderer);
};

/// A camera preset for showing the outpost: an establishing shot from the pad
/// looking back at the hab row. Used by the game's screenshot mode and tests.
CameraParams outpost_establishing_shot(const Outpost& outpost);

/// A first-person style view standing on the pad, for checking scale.
CameraParams outpost_ground_shot(const Outpost& outpost);

}  // namespace aether::game

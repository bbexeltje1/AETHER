#pragma once

#include <Aether/World/PlanetLodSelector.h>
#include <Aether/World/PlanetStreamer.h>

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace aether::world {

/// Bounded CPU-side residency and coverage policy between view-dependent LOD,
/// asynchronous generation, and a renderer. GPU upload is intentionally exposed
/// as a per-frame budgeted drain so renderer backends never block on workers.
class PlanetPatchCache {
public:
    explicit PlanetPatchCache(usize capacity) : capacity_(std::max<usize>(capacity, 6)) {}

    /// Replaces the desired leaf set (does not append stale camera requests),
    /// prioritizes coarse ancestors before refinement, and admits bounded work.
    void update(const std::vector<ChunkKey>& desired, PlanetStreamer& streamer) {
        std::unordered_set<ChunkKey, ChunkKeyHash> next_desired(desired.begin(), desired.end());
        // If view selection exceeds the cache's bounded working set, fall back
        // to the six resident-capable root faces rather than creating holes by
        // arbitrarily truncating fine leaves.
        if (next_desired.size() > capacity_) {
            ObjectId body = kInvalidObjectId;
            for (const ChunkKey& key : next_desired) {
                if (key.valid()) { body = key.body_id; break; }
            }
            next_desired.clear();
            for (u8 face = 0; face < 6 && body != kInvalidObjectId; ++face) {
                if (const auto root = ChunkKey::make(body, static_cast<CubeFace>(face), 0, 0, 0))
                    next_desired.insert(*root);
            }
        }
        desired_ = std::move(next_desired);
        active_body_ = kInvalidObjectId;
        for (const ChunkKey& key : desired_) {
            if (key.valid()) { active_body_ = key.body_id; break; }
        }
        ++frame_;

        std::unordered_map<ChunkKey, i32, ChunkKeyHash> needed;
        for (const ChunkKey& leaf : desired_) {
            if (!leaf.valid()) continue;
            ChunkKey node = leaf;
            while (true) {
                const i32 priority = 1'000'000 - static_cast<i32>(node.level) * 100 +
                                     static_cast<i32>(leaf.level);
                auto [it, inserted] = needed.emplace(node, priority);
                if (!inserted) it->second = std::max(it->second, priority);
                const auto parent = node.parent();
                if (!parent) break;
                node = *parent;
            }
        }
        for (const ChunkKey& previous : requested_) {
            if (!needed.contains(previous)) streamer.cancel(previous);
        }
        requested_.clear();
        for (const auto& [key, priority] : needed) {
            requested_.insert(key);
            if (!resident_.contains(key)) streamer.request(key, priority);
        }

        for (PlanetChunkResult& result : streamer.take_completed()) {
            if (!result.success || !needed.contains(result.key)) continue;
            resident_.insert_or_assign(result.key, Resident{std::move(result.patch), frame_, true});
        }
        evict_unneeded();
    }

    /// Dispatch only as many generation jobs as the worker pool has capacity for.
    usize dispatch(PlanetStreamer& streamer) { return streamer.dispatch_available(); }

    /// Current non-overlapping draw coverage. A missing descendant resolves to
    /// its nearest resident ancestor; keys are deduplicated to avoid drawing a
    /// fallback parent multiple times for sibling leaves.
    std::vector<const PlanetPatch*> visible_patches() {
        std::unordered_set<ChunkKey, ChunkKeyHash> visible_keys;
        if (active_body_ != kInvalidObjectId) {
            for (u8 face = 0; face < 6; ++face) {
                const auto root = ChunkKey::make(active_body_, static_cast<CubeFace>(face), 0, 0, 0);
                if (root) collect_visible(*root, visible_keys);
            }
        }
        std::vector<const PlanetPatch*> result;
        result.reserve(visible_keys.size());
        for (const ChunkKey& key : visible_keys) {
            auto found = resident_.find(key);
            if (found == resident_.end()) continue;
            found->second.last_used_frame = frame_;
            result.push_back(&found->second.patch);
        }
        std::sort(result.begin(), result.end(), [](const PlanetPatch* a, const PlanetPatch* b) {
            return a->key < b->key;
        });
        return result;
    }

    /// Returns at most max_uploads resident patches that still need GPU upload.
    /// The caller calls mark_uploaded only after its Vulkan upload succeeds.
    std::vector<const PlanetPatch*> pending_uploads(usize max_uploads) const {
        std::vector<const Resident*> pending;
        for (const auto& [key, resident] : resident_) {
            (void)key;
            if (resident.upload_pending) pending.push_back(&resident);
        }
        std::sort(pending.begin(), pending.end(), [](const Resident* a, const Resident* b) {
            if (a->patch.key.level != b->patch.key.level)
                return a->patch.key.level < b->patch.key.level;
            return a->patch.key < b->patch.key;
        });
        std::vector<const PlanetPatch*> batch;
        const usize count = std::min(max_uploads, pending.size());
        batch.reserve(count);
        for (usize i = 0; i < count; ++i) batch.push_back(&pending[i]->patch);
        return batch;
    }

    void mark_uploaded(const ChunkKey& key) {
        const auto found = resident_.find(key);
        if (found != resident_.end()) found->second.upload_pending = false;
    }

    usize resident_count() const { return resident_.size(); }
    usize desired_count() const { return desired_.size(); }
    usize capacity() const { return capacity_; }

private:
    struct Resident {
        PlanetPatch patch;
        u64 last_used_frame = 0;
        bool upload_pending = true;
    };

    bool has_desired_below(const ChunkKey& node) const {
        for (const ChunkKey& leaf : desired_) {
            if (leaf == node) return true;
            ChunkKey ancestor = leaf;
            while (const auto parent = ancestor.parent()) {
                if (*parent == node) return true;
                ancestor = *parent;
            }
        }
        return false;
    }

    bool subtree_ready(const ChunkKey& node) const {
        if (desired_.contains(node)) return resident_.contains(node);
        if (!has_desired_below(node)) return true;
        for (u8 quadrant = 0; quadrant < 4; ++quadrant) {
            const auto child = node.child(quadrant);
            if (!child || !subtree_ready(*child)) return false;
        }
        return true;
    }

    void collect_visible(const ChunkKey& node,
                         std::unordered_set<ChunkKey, ChunkKeyHash>& visible) const {
        if (!has_desired_below(node)) return;
        if (desired_.contains(node)) {
            if (resident_.contains(node)) visible.insert(node);
            return;
        }
        bool children_ready = true;
        for (u8 quadrant = 0; quadrant < 4; ++quadrant) {
            const auto child = node.child(quadrant);
            if (!child || !subtree_ready(*child)) { children_ready = false; break; }
        }
        if (children_ready) {
            for (u8 quadrant = 0; quadrant < 4; ++quadrant) {
                if (const auto child = node.child(quadrant)) collect_visible(*child, visible);
            }
        } else if (resident_.contains(node)) {
            // Atomic sibling refinement: never overlap a partially refined
            // parent's full mesh with only some of its children.
            visible.insert(node);
        } else {
            // Only used before root residency. Continue downward; absent areas
            // remain unavailable, but resident siblings can still appear.
            for (u8 quadrant = 0; quadrant < 4; ++quadrant) {
                if (const auto child = node.child(quadrant)) collect_visible(*child, visible);
            }
        }
    }

    void evict_unneeded() {
        while (resident_.size() > capacity_) {
            auto victim = resident_.end();
            for (auto it = resident_.begin(); it != resident_.end(); ++it) {
                if (desired_.contains(it->first) ||
                    (it->first.body_id == active_body_ && it->first.level == 0)) continue;
                if (victim == resident_.end() ||
                    it->second.last_used_frame < victim->second.last_used_frame) victim = it;
            }
            if (victim == resident_.end()) break;
            resident_.erase(victim);
        }
    }

    const usize capacity_;
    u64 frame_ = 0;
    ObjectId active_body_ = kInvalidObjectId;
    std::unordered_set<ChunkKey, ChunkKeyHash> desired_;
    std::unordered_set<ChunkKey, ChunkKeyHash> requested_;
    std::unordered_map<ChunkKey, Resident, ChunkKeyHash> resident_;
};

} // namespace aether::world

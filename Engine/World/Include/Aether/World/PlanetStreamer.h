#pragma once

#include <Aether/Core/JobSystem.h>
#include <Aether/World/ChunkRequestQueue.h>
#include <Aether/World/PlanetPatch.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace aether::world {

struct PlanetChunkResult {
    ChunkKey key;
    bool success = false;
    PlanetPatch patch;
};

/// Connects bounded priority requests to CPU planet patch generation. Dispatch
/// is explicit so the game loop controls work admission; only up to one job per
/// worker is in flight, keeping the worker pool's unbounded internal queue from
/// becoming an accidental terrain backlog. Cancellation of active generation is
/// cooperative at completion (build work is discarded, not interrupted).
class PlanetStreamer {
public:
    PlanetStreamer(PlanetTerrainSettings settings, usize worker_count,
                   usize request_capacity, u32 patch_resolution = 16)
        : settings_(settings),
          patch_resolution_(patch_resolution == 0 ? 16 : patch_resolution),
          jobs_(worker_count), requests_(request_capacity) {}

    PlanetStreamer(const PlanetStreamer&) = delete;
    PlanetStreamer& operator=(const PlanetStreamer&) = delete;

    ~PlanetStreamer() { jobs_.shutdown(); }

    /// Installs an immutable biome sampler shared by every worker. Call before
    /// dispatching requests; already-generated patches keep the recipe they
    /// were built with.
    void set_biome_system(std::shared_ptr<const PlanetTerrainBiomeSystem> biome) {
        std::lock_guard<std::mutex> lock(mutex_);
        biome_ = std::move(biome);
    }

    bool has_biome_system() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return biome_ != nullptr;
    }

    QueueRequestResult request(const ChunkKey& key, i32 priority) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (in_flight_.contains(key)) return QueueRequestResult::AlreadyQueued;
        return requests_.request(key, priority);
    }

    bool cancel(const ChunkKey& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        const bool queued = requests_.cancel(key);
        const auto found = in_flight_.find(key);
        if (found != in_flight_.end()) {
            found->second->store(true, std::memory_order_relaxed);
            return true;
        }
        return queued;
    }

    /// Move as many top-priority requests as there are currently idle workers.
    usize dispatch_available() {
        std::lock_guard<std::mutex> lock(mutex_);
        usize dispatched = 0;
        while (in_flight_.size() < jobs_.worker_count()) {
            const auto request = requests_.try_pop();
            if (!request) break;
            auto canceled = std::make_shared<std::atomic<bool>>(false);
            in_flight_.emplace(request->key, canceled);
            try {
                jobs_.submit([this, key = request->key, canceled, biome = biome_] {
                    PlanetChunkResult result;
                    result.key = key;
                    result.success = PlanetPatchBuilder::build(settings_, key, patch_resolution_,
                                                               result.patch, true, biome.get());
                    std::lock_guard<std::mutex> completion_lock(mutex_);
                    const auto found = in_flight_.find(key);
                    if (found != in_flight_.end() && found->second == canceled) {
                        in_flight_.erase(found);
                        if (!canceled->load(std::memory_order_relaxed)) {
                            completed_.push_back(std::move(result));
                        }
                    }
                });
                ++dispatched;
            } catch (...) {
                in_flight_.erase(request->key);
                requests_.request(request->key, request->priority);
                throw;
            }
        }
        return dispatched;
    }

    std::vector<PlanetChunkResult> take_completed() {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<PlanetChunkResult> result;
        result.swap(completed_);
        return result;
    }

    void wait_idle() { jobs_.wait_idle(); }

    usize queued_count() const { return requests_.size(); }

    usize in_flight_count() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return in_flight_.size();
    }

    usize worker_count() const { return jobs_.worker_count(); }

private:
    PlanetTerrainSettings settings_;
    u32 patch_resolution_ = 16;
    std::shared_ptr<const PlanetTerrainBiomeSystem> biome_;
    JobSystem jobs_;
    ChunkRequestQueue requests_;
    mutable std::mutex mutex_;
    std::unordered_map<ChunkKey, std::shared_ptr<std::atomic<bool>>, ChunkKeyHash> in_flight_;
    std::vector<PlanetChunkResult> completed_;
};

} // namespace aether::world

#pragma once

#include <Aether/World/ChunkKey.h>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <queue>
#include <unordered_set>
#include <vector>

namespace aether::world {

struct ChunkKeyHash {
    std::size_t operator()(const ChunkKey& key) const noexcept {
        return static_cast<std::size_t>(key.stable_hash());
    }
};

struct ChunkRequest {
    ChunkKey key;
    i32 priority = 0; // Larger values are serviced first.
    u64 sequence = 0; // Stable FIFO order for equal priorities.
};

enum class QueueRequestResult { Accepted, AlreadyQueued, Full, InvalidKey };

/// Thread-safe bounded priority queue for terrain/region work. It owns no worker
/// threads: request production and job execution remain separate so streaming
/// policy can be tested without tying it to a particular renderer or scheduler.
class ChunkRequestQueue {
public:
    explicit ChunkRequestQueue(usize capacity) : capacity_(capacity) {}

    QueueRequestResult request(const ChunkKey& key, i32 priority) {
        if (!key.valid()) return QueueRequestResult::InvalidKey;
        std::lock_guard<std::mutex> lock(mutex_);
        if (queued_.contains(key)) return QueueRequestResult::AlreadyQueued;
        if (queued_.size() >= capacity_) return QueueRequestResult::Full;
        const u64 sequence = next_sequence_++;
        requests_.push(ChunkRequest{key, priority, sequence});
        queued_.insert(key);
        return QueueRequestResult::Accepted;
    }

    std::optional<ChunkRequest> try_pop() {
        std::lock_guard<std::mutex> lock(mutex_);
        while (!requests_.empty()) {
            ChunkRequest request = requests_.top();
            requests_.pop();
            const auto found = queued_.find(request.key);
            if (found == queued_.end()) continue; // canceled stale entry
            queued_.erase(found);
            return request;
        }
        return std::nullopt;
    }

    /// Cancels queued work. An already-popped/in-flight request is not affected.
    bool cancel(const ChunkKey& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        return queued_.erase(key) != 0;
    }

    usize size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return queued_.size();
    }

    usize capacity() const { return capacity_; }

private:
    struct LowerPriority {
        bool operator()(const ChunkRequest& a, const ChunkRequest& b) const {
            if (a.priority != b.priority) return a.priority < b.priority;
            return a.sequence > b.sequence;
        }
    };

    const usize capacity_;
    mutable std::mutex mutex_;
    std::priority_queue<ChunkRequest, std::vector<ChunkRequest>, LowerPriority> requests_;
    std::unordered_set<ChunkKey, ChunkKeyHash> queued_;
    u64 next_sequence_ = 0;
};

} // namespace aether::world

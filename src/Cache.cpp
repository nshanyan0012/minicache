#include "Cache.h"

#include "Policies.h"

#include <stdexcept>
#include <utility>

Cache::Cache(const CacheConfig& cfg) : Cache(cfg, nullptr) {}

Cache::Cache(const CacheConfig& cfg, std::unique_ptr<ReplacementPolicy> policy)
    : config_(cfg), policy_(std::move(policy)) {
    if (!config_.isValid()) {
        throw std::invalid_argument("Invalid cache configuration");
    }

    numLines_ = config_.numLines();
    offsetBits_ = config_.offsetBits();
    indexBits_ = config_.indexBits();
    indexMask_ = config_.numSets() - 1;

    // Create / check the policy BEFORE new[]: if this throws, nothing leaks.
    if (!policy_) {
        policy_ = makePolicy(config_.policy, config_.numSets(), config_.associativity);
    }
    if (policy_->numSets() != config_.numSets() || policy_->ways() != config_.associativity) {
        throw std::invalid_argument("Replacement policy was built for a different cache shape");
    }
    config_.policy = policy_->name();

    lines_ = new CacheLine[numLines_]{};
}

Cache::~Cache() {
    delete[] lines_;  // only lines_, never next_ (we don't own it); policy_ frees itself
}

bool Cache::access(std::uint64_t addr) {
    const auto index = static_cast<std::size_t>((addr >> offsetBits_) & indexMask_);
    const std::uint64_t tag = addr >> (offsetBits_ + indexBits_);
    const std::size_t setStart = index * config_.associativity;

    policy_->onAccess(AccessInfo{addr >> offsetBits_, seq_});
    ++seq_;

    // 1) Search for a hit.
    for (std::size_t way = 0; way < config_.associativity; ++way) {
        CacheLine& line = lines_[setStart + way];
        if (line.valid && line.tag == tag) {
            policy_->onHit(index, way);
            ++hits_;
            return true;  // a hit never reaches the next level
        }
    }

    // 2) Miss.
    ++misses_;

    // L2: ask the next level (if there is one) for the same address.
    if (next_ != nullptr) {
        next_->access(addr);
    }

    // 3) Use an empty line if there is one; otherwise ask the policy for a victim.
    std::size_t target = config_.associativity;
    for (std::size_t way = 0; way < config_.associativity; ++way) {
        if (!lines_[setStart + way].valid) {
            target = way;
            break;
        }
    }
    if (target == config_.associativity) {
        target = policy_->chooseVictim(index);
    }

    CacheLine& line = lines_[setStart + target];
    line.valid = true;
    line.tag = tag;
    policy_->onFill(index, target);

    return false;
}

void Cache::reset() {
    for (std::size_t i = 0; i < numLines_; ++i) {
        lines_[i] = CacheLine{};
    }
    policy_->reset();
    seq_ = 0;
    hits_ = 0;
    misses_ = 0;
}

std::uint64_t Cache::hits() const {
    return hits_;
}

std::uint64_t Cache::misses() const {
    return misses_;
}

double Cache::hitRate() const {
    const std::uint64_t total = hits_ + misses_;
    if (total == 0) {
        return 0.0;
    }
    return static_cast<double>(hits_) / static_cast<double>(total);
}

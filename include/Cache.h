#pragma once

#include "CacheConfig.h"
#include "ReplacementPolicy.h"

#include <cstddef>
#include <cstdint>
#include <memory>

struct CacheLine {
    bool valid = false;
    std::uint64_t tag = 0;
    // No replacement metadata here: each ReplacementPolicy keeps its own.
};

class Cache {
private:
    CacheConfig config_;

    std::size_t numLines_ = 0;
    unsigned offsetBits_ = 0;
    unsigned indexBits_ = 0;
    std::uint64_t indexMask_ = 0;

    CacheLine* lines_ = nullptr;                  // OWNED: created with new[], freed with delete[]
    std::unique_ptr<ReplacementPolicy> policy_;   // OWNED: decides which line to evict
    Cache* next_ = nullptr;                       // NOT owned: the next level (e.g. L2), never deleted here

    std::uint64_t seq_ = 0;  // number of accesses so far (index of the next access)

    std::uint64_t hits_ = 0;
    std::uint64_t misses_ = 0;

public:
    // Uses the policy named in cfg.policy (default "lru").
    explicit Cache(const CacheConfig& cfg);
    // Uses a policy object created by the caller (e.g. OptimalPolicy).
    Cache(const CacheConfig& cfg, std::unique_ptr<ReplacementPolicy> policy);
    ~Cache();

    // The cache owns raw memory: forbid copying to avoid a double delete[].
    Cache(const Cache&) = delete;
    Cache& operator=(const Cache&) = delete;

    // Connect the next level. The next cache must live longer than this one.
    void setNext(Cache* next) { next_ = next; }

    bool access(std::uint64_t addr);  // true = hit, false = miss
    void reset();                     // empty all lines, counters = 0

    std::uint64_t hits() const;
    std::uint64_t misses() const;
    double hitRate() const;

    const CacheConfig& config() const { return config_; }
    const ReplacementPolicy& policy() const { return *policy_; }
};

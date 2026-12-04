#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Information about the current access that a policy may need.
// Most policies ignore it; Belady OPT uses `seq` to look into the future.
struct AccessInfo {
    std::uint64_t blockAddr;  // address >> offsetBits (which memory block)
    std::uint64_t seq;        // 0, 1, 2, ... : index of this access in the stream
};

// A replacement policy decides WHICH line of a full set to evict.
//
// The Cache calls the policy like this on every access:
//   1. onAccess(info)               - always, before anything else
//   2a. hit:  onHit(set, way)
//   2b. miss: if the set has an empty line, the Cache fills it (no victim needed);
//             otherwise way = chooseVictim(set) and the line is replaced;
//             then onFill(set, way) is called for the new line.
//
// Each policy keeps its own metadata (ages, bits, counters), so CacheLine
// stores only valid + tag.
class ReplacementPolicy {
public:
    ReplacementPolicy(std::size_t numSets, std::size_t ways) : numSets_(numSets), ways_(ways) {}
    virtual ~ReplacementPolicy() = default;

    ReplacementPolicy(const ReplacementPolicy&) = delete;
    ReplacementPolicy& operator=(const ReplacementPolicy&) = delete;

    virtual void onAccess(const AccessInfo& /*info*/) {}
    virtual void onHit(std::size_t set, std::size_t way) = 0;
    virtual void onFill(std::size_t set, std::size_t way) = 0;
    virtual std::size_t chooseVictim(std::size_t set) = 0;
    virtual void reset() = 0;  // forget all history (the cache was emptied)

    virtual std::string name() const = 0;

    // false only for policies that need the future (Belady OPT).
    virtual bool realizable() const { return true; }

    // Hardware cost of the metadata, used for the cost model.
    virtual std::size_t bitsPerSet() const = 0;     // stored in EVERY set
    virtual std::size_t globalBits() const { return 0; }  // shared by the whole cache

    std::size_t totalBits() const { return bitsPerSet() * numSets_ + globalBits(); }

    std::size_t numSets() const { return numSets_; }
    std::size_t ways() const { return ways_; }

protected:
    std::size_t numSets_;
    std::size_t ways_;
};

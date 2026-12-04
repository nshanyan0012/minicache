#pragma once

#include "CacheConfig.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct SimResult {
    std::string policy;
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::size_t bitsPerSet = 0;  // replacement metadata per set
    std::size_t totalBits = 0;   // per set * sets + global counters
    bool realizable = true;      // false for OPT

    double hitRate() const {
        const std::uint64_t total = hits + misses;
        return total == 0 ? 0.0 : static_cast<double>(hits) / static_cast<double>(total);
    }
    // Misses per 1000 instructions; returns -1 if the instruction count is unknown.
    double mpki(std::uint64_t instructions) const {
        return instructions == 0 ? -1.0 : 1000.0 * static_cast<double>(misses) / static_cast<double>(instructions);
    }
};

// Runs one single-level cache over a sequence of line addresses (see lineAddresses()).
// `policy` is any name from policyNames() or "opt" (Belady). cfg.policy is ignored.
SimResult simulate(const CacheConfig& cfg, const std::string& policy,
                   const std::vector<std::uint64_t>& lineAddrs);

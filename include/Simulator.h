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

// Hits and misses inside one window (phase) of the access stream.
struct WindowStats {
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
};

// Like simulate(), but also splits the stream into windows of `windowSize` line
// accesses and records hits/misses per window. The cache is NOT reset between
// windows: each window sees the state left by the previous one, as in a real run.
// The last window may be shorter.
SimResult simulateWindows(const CacheConfig& cfg, const std::string& policy,
                          const std::vector<std::uint64_t>& lineAddrs, std::size_t windowSize,
                          std::vector<WindowStats>& windows);

// Runs one single-level cache over a sequence of line addresses (see lineAddresses()).
// `policy` is any name from policyNames() or "opt" (Belady). cfg.policy is ignored.
SimResult simulate(const CacheConfig& cfg, const std::string& policy,
                   const std::vector<std::uint64_t>& lineAddrs);

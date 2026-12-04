#include "Simulator.h"

#include "Cache.h"
#include "Policies.h"

#include <memory>
#include <stdexcept>

SimResult simulate(const CacheConfig& cfg, const std::string& policy,
                   const std::vector<std::uint64_t>& lineAddrs) {
    std::vector<WindowStats> unused;
    return simulateWindows(cfg, policy, lineAddrs, 0, unused);
}

SimResult simulateWindows(const CacheConfig& cfg, const std::string& policy,
                          const std::vector<std::uint64_t>& lineAddrs, std::size_t windowSize,
                          std::vector<WindowStats>& windows) {
    windows.clear();
    if (!cfg.isValid()) {
        throw std::invalid_argument("Invalid cache configuration");
    }

    std::unique_ptr<ReplacementPolicy> p;
    if (policy == "opt") {
        std::vector<std::uint64_t> blocks;
        blocks.reserve(lineAddrs.size());
        const unsigned offsetBits = cfg.offsetBits();
        for (std::uint64_t a : lineAddrs) {
            blocks.push_back(a >> offsetBits);
        }
        p = std::make_unique<OptimalPolicy>(cfg.numSets(), cfg.associativity, blocks);
    } else {
        p = makePolicy(policy, cfg.numSets(), cfg.associativity);
    }

    Cache cache(cfg, std::move(p));
    for (std::size_t i = 0; i < lineAddrs.size(); ++i) {
        const bool hit = cache.access(lineAddrs[i]);
        if (windowSize != 0) {
            if (i % windowSize == 0) {
                windows.emplace_back();
            }
            (hit ? windows.back().hits : windows.back().misses) += 1;
        }
    }

    SimResult r;
    r.policy = cache.policy().name();
    r.hits = cache.hits();
    r.misses = cache.misses();
    r.bitsPerSet = cache.policy().bitsPerSet();
    r.totalBits = cache.policy().totalBits();
    r.realizable = cache.policy().realizable();
    return r;
}

#pragma once

#include "ReplacementPolicy.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// ---------------- LRU: evict the line unused for the longest time ----------------
// Hardware: each line stores its age rank, log2(ways) bits per line.
class LruPolicy : public ReplacementPolicy {
public:
    LruPolicy(std::size_t numSets, std::size_t ways);
    void onHit(std::size_t set, std::size_t way) override;
    void onFill(std::size_t set, std::size_t way) override;
    std::size_t chooseVictim(std::size_t set) override;
    void reset() override;
    std::string name() const override { return "lru"; }
    std::size_t bitsPerSet() const override;

private:
    std::vector<std::uint64_t> lastUsed_;  // simulator shortcut: a timestamp per line
    std::uint64_t clock_ = 0;
};

// ---------------- FIFO: evict the line that came in first ----------------
// Hardware: one round-robin pointer per set, log2(ways) bits.
class FifoPolicy : public ReplacementPolicy {
public:
    FifoPolicy(std::size_t numSets, std::size_t ways);
    void onHit(std::size_t, std::size_t) override {}  // hits do not change the order
    void onFill(std::size_t set, std::size_t way) override;
    std::size_t chooseVictim(std::size_t set) override;
    void reset() override;
    std::string name() const override { return "fifo"; }
    std::size_t bitsPerSet() const override;

private:
    std::vector<std::size_t> next_;  // next way to evict, per set
};

// ---------------- Random: evict a pseudo-random line ----------------
// Hardware: one 16-bit LFSR for the whole cache, no bits per set.
// The LFSR makes results reproducible and matches a real hardware design.
class RandomPolicy : public ReplacementPolicy {
public:
    RandomPolicy(std::size_t numSets, std::size_t ways, std::uint16_t seed = 0xACE1);
    void onHit(std::size_t, std::size_t) override {}
    void onFill(std::size_t, std::size_t) override {}
    std::size_t chooseVictim(std::size_t set) override;
    void reset() override;
    std::string name() const override { return "random"; }
    std::size_t bitsPerSet() const override { return 0; }
    std::size_t globalBits() const override { return 16; }

private:
    std::uint16_t seed_;
    std::uint16_t lfsr_;
};

// ---------------- Tree-PLRU: binary tree of "go left / go right" bits ----------------
// Hardware: ways - 1 bits per set. Requires ways to be a power of two.
class TreePlruPolicy : public ReplacementPolicy {
public:
    TreePlruPolicy(std::size_t numSets, std::size_t ways);
    void onHit(std::size_t set, std::size_t way) override { touch(set, way); }
    void onFill(std::size_t set, std::size_t way) override { touch(set, way); }
    std::size_t chooseVictim(std::size_t set) override;
    void reset() override;
    std::string name() const override { return "plru"; }
    std::size_t bitsPerSet() const override { return ways_ - 1; }

private:
    void touch(std::size_t set, std::size_t way);
    unsigned levels_ = 0;
    // Tree nodes 1 .. ways-1 of each set (heap layout, node 0 unused).
    // bit 0 = the victim is in the LEFT subtree, 1 = in the RIGHT subtree.
    std::vector<std::uint8_t> bits_;
};

// ---------------- RRIP family (Jaleel et al., ISCA 2010) ----------------
// Each line has a 2-bit RRPV ("how soon do we expect it to be re-used"):
// 0 = very soon ... 3 = distant future. Evict a line with RRPV = 3.
//   SRRIP: insert with RRPV = 2.                 Good against scans.
//   BRRIP: insert with RRPV = 3 (2 once in 32).  Good against thrashing.
//   DRRIP: set dueling chooses SRRIP or BRRIP at run time.
// Hardware: 2 bits per line, plus small global counters for BRRIP/DRRIP.
class RripPolicy : public ReplacementPolicy {
public:
    enum class Mode { Static, Bimodal, Dynamic };

    RripPolicy(std::size_t numSets, std::size_t ways, Mode mode);
    void onHit(std::size_t set, std::size_t way) override;
    void onFill(std::size_t set, std::size_t way) override;
    std::size_t chooseVictim(std::size_t set) override;
    void reset() override;
    std::string name() const override;
    std::size_t bitsPerSet() const override { return 2 * ways_; }
    std::size_t globalBits() const override;

    // For tests and analysis: which insertion the follower sets use right now.
    bool followersUseBimodal() const { return psel_ >= kPselMid; }

private:
    static constexpr std::uint8_t kMaxRrpv = 3;   // 2-bit RRPV
    static constexpr unsigned kBimodalPeriod = 32;  // BRRIP inserts "long" once in 32
    static constexpr unsigned kPselMax = 1023;     // 10-bit saturating counter
    static constexpr unsigned kPselMid = 512;

    enum class SetRole { Follower, StaticLeader, BimodalLeader };
    SetRole roleOf(std::size_t set) const;
    bool useBimodal(std::size_t set) const;

    Mode mode_;
    std::vector<std::uint8_t> rrpv_;
    unsigned bimodalCounter_ = 0;
    unsigned psel_ = kPselMid;
    std::size_t leaderPeriod_ = 0;  // 0 = no set dueling possible (too few sets)
};

// ---------------- Belady OPT (MIN): evict the line used furthest in the future ----------------
// NOT implementable in hardware (it needs the future); used as the upper bound.
// It must be given the exact sequence of block addresses this cache will see.
class OptimalPolicy : public ReplacementPolicy {
public:
    OptimalPolicy(std::size_t numSets, std::size_t ways,
                  const std::vector<std::uint64_t>& blockSequence);
    void onAccess(const AccessInfo& info) override;
    void onHit(std::size_t set, std::size_t way) override;
    void onFill(std::size_t set, std::size_t way) override;
    std::size_t chooseVictim(std::size_t set) override;
    void reset() override;
    std::string name() const override { return "opt"; }
    std::size_t bitsPerSet() const override { return 0; }
    bool realizable() const override { return false; }

private:
    static constexpr std::uint64_t kNever = UINT64_MAX;
    std::vector<std::uint64_t> sequence_;
    std::vector<std::uint64_t> nextUse_;   // nextUse_[i] = next index with the same block
    std::vector<std::uint64_t> lineNext_;  // per line: when it is needed next
    std::uint64_t current_ = kNever;
};

// ---------------- MissSelector: the "learner" shared by both online selectors ----------------
// N saturating 10-bit miss counters. miss(i) adds one miss to candidate i; when a
// counter reaches 1023 all counters are halved (exponential forgetting).
// update() picks the candidate with the fewest misses; ties keep the current one.
// The Verilog module hw/rtl/miss_selector.v implements exactly this.
class MissSelector {
public:
    static constexpr unsigned kCounterMax = 1023;

    explicit MissSelector(std::size_t n) : misses_(n, 0) {}
    void miss(std::size_t i) {
        if (++misses_[i] >= kCounterMax) {
            for (unsigned& m : misses_) m /= 2;
        }
    }
    // Hardware-friendly version: all misses of one access are added in parallel,
    // then one check halves all counters if any reached the maximum.
    void missMask(unsigned mask) {
        bool full = false;
        for (std::size_t i = 0; i < misses_.size(); ++i) {
            if (mask & (1u << i)) full |= (++misses_[i] >= kCounterMax);
        }
        if (full) {
            for (unsigned& m : misses_) m /= 2;
        }
    }
    void update() {
        std::size_t best = selected_;
        for (std::size_t i = 0; i < misses_.size(); ++i) {
            if (misses_[i] < misses_[best]) best = i;
        }
        if (best != selected_) {
            selected_ = best;
            ++switches_;
        }
    }
    void reset() {
        std::fill(misses_.begin(), misses_.end(), 0u);
        selected_ = 0;
        switches_ = 0;
    }
    std::size_t selected() const { return selected_; }
    std::size_t switches() const { return switches_; }
    unsigned count(std::size_t i) const { return misses_[i]; }
    std::size_t size() const { return misses_.size(); }

private:
    std::vector<unsigned> misses_;
    std::size_t selected_ = 0;
    std::size_t switches_ = 0;
};

// ---------------- Dueling: online choice among N policies ----------------
// Generalised set dueling (DIP/DRRIP use it for 2 policies). A few "leader" sets
// always use candidate i and count their misses in counter i. All other
// ("follower") sets use the candidate whose counter is currently the smallest.
// Counters are 10-bit; when one saturates all are halved, so old behaviour is
// forgotten exponentially - an online learner that adapts to program phases.
//
// Every candidate keeps its metadata for every set (a follower may switch to any
// of them at any time), so the cost is the SUM of the candidates' bits.
// Leaders: in each group of P = min(32, sets) consecutive sets, set i (< N) leads
// for candidate i. Needs at least N + 1 sets; otherwise candidate 0 is used always.
class DuelingPolicy : public ReplacementPolicy {
public:
    DuelingPolicy(std::size_t numSets, std::size_t ways, const std::vector<std::string>& candidates);
    void onAccess(const AccessInfo& info) override;
    void onHit(std::size_t set, std::size_t way) override;
    void onFill(std::size_t set, std::size_t way) override;
    std::size_t chooseVictim(std::size_t set) override;
    void reset() override;
    std::string name() const override;
    std::size_t bitsPerSet() const override;
    std::size_t globalBits() const override;

    std::size_t selected() const { return sel_.selected(); }  // current follower policy
    std::size_t switches() const { return sel_.switches(); }  // how often it changed
    const ReplacementPolicy& candidate(std::size_t i) const { return *cands_[i]; }

private:
    // Leader of which candidate is this set? Returns cands_.size() for followers.
    std::size_t leaderOf(std::size_t set) const;

    std::vector<std::unique_ptr<ReplacementPolicy>> cands_;
    MissSelector sel_;
    std::size_t period_ = 0;  // 0 = no dueling possible
};

// ---------------- Shadow selector: online choice using shadow tags ----------------
// Like DuelingPolicy, but candidates are measured in small SHADOW tag arrays
// (an auxiliary tag directory, the hardware analogue of LeCaR's ghost lists):
// on `kSamples` sampled sets, every candidate runs on its own copy of the tags,
// and its misses there are counted (10-bit counters, halved on saturation).
// The real cache never has to run a bad policy just to measure it: ALL real sets
// follow the candidate with the fewest shadow misses.
//
// Cost: real metadata of all candidates (sum) + per candidate, the shadow tags and
// metadata of the sampled sets. Full tag width assumes 32-bit addresses and 64-byte lines.
//
// Cheaper variants (name suffix "@sNtM", e.g. "shadow:lru+random@s8t8"):
//   sN  sample only N sets (default 16; all sets if the cache has fewer)
//   tM  store M-bit partial tags (XOR-folded) instead of full tags (default: full).
//       Different blocks may then look equal in the shadow - a small, cheap error.
//   d   pipelined learner, as in hardware (hw/rtl/units.v, DELAY = 1): the shadow
//       misses of an access are registered and added (in parallel) one access later;
//       the choice is the minimum of the registered counters, and the victim uses
//       the registered choice. The learner then lags ~2 accesses behind, but it is
//       off the critical path.
class ShadowSelectorPolicy : public ReplacementPolicy {
public:
    static constexpr std::size_t kDefaultSamples = 16;

    ShadowSelectorPolicy(std::size_t numSets, std::size_t ways, const std::vector<std::string>& candidates,
                         std::size_t samples = kDefaultSamples, unsigned partialTagBits = 0,
                         bool delayedChoice = false);
    void onAccess(const AccessInfo& info) override;
    void onHit(std::size_t set, std::size_t way) override;
    void onFill(std::size_t set, std::size_t way) override;
    std::size_t chooseVictim(std::size_t set) override;
    void reset() override;
    std::string name() const override;
    std::size_t bitsPerSet() const override;
    std::size_t globalBits() const override;

    std::size_t selected() const { return sel_.selected(); }
    std::size_t switches() const { return sel_.switches(); }

private:
    struct Shadow {
        std::unique_ptr<ReplacementPolicy> policy;  // runs on the sampled sets only
        std::vector<std::uint64_t> tags;
        std::vector<std::uint8_t> valid;
    };

    std::vector<std::unique_ptr<ReplacementPolicy>> cands_;  // real metadata, all sets
    std::vector<Shadow> shadows_;
    MissSelector sel_;
    std::uint64_t shadowTag(std::uint64_t blockAddr) const;

    std::size_t samples_;
    unsigned partialTagBits_;  // 0 = full tags
    bool delayed_;
    std::size_t victimChoice_ = 0;  // choice used by chooseVictim when delayed_
    unsigned pendingMisses_ = 0;    // shadow misses not learned yet (delayed_ only)
    std::size_t sampleEvery_ = 1;
    std::size_t numSampled_ = 0;
    unsigned setBits_ = 0;
};

// ---------------- Factory ----------------

// Names of all hardware-realizable policies: lru, fifo, random, plru, srrip, brrip, drrip.
const std::vector<std::string>& policyNames();

// Creates a policy by name. Throws std::invalid_argument for unknown names.
// "duel:a+b+c" creates a DuelingPolicy over the named base policies,
// "shadow:a+b+c" a ShadowSelectorPolicy ("shadow:a+b+c@s8t8" for a cheaper variant).
// "opt" cannot be created here because it needs the future access sequence.
std::unique_ptr<ReplacementPolicy> makePolicy(const std::string& name,
                                              std::size_t numSets, std::size_t ways);

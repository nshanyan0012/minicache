#include "Cache.h"
#include "CacheConfig.h"
#include "Policies.h"
#include "Simulator.h"
#include "Trace.h"

#include <zlib.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// ---------------- Tiny test helpers ----------------

int failures = 0;

void check(bool condition, const char* name) {
    if (condition) {
        std::cout << "PASS  " << name << '\n';
    } else {
        std::cout << "FAIL  " << name << '\n';
        ++failures;
    }
}

void checkEqual(std::uint64_t actual, std::uint64_t expected, const char* name) {
    if (actual == expected) {
        std::cout << "PASS  " << name << '\n';
    } else {
        std::cout << "FAIL  " << name << ": expected " << expected
                  << ", got " << actual << '\n';
        ++failures;
    }
}

// ---------------- Shared settings and patterns ----------------

const CacheConfig kL1{32 * 1024, 64, 8};  // 64 sets, 8 ways
const std::uint64_t kSetStride = 4096;    // 64 sets * 64 bytes -> always set 0

// A at address 0, B at 32 KB. A[i] and B[i] map to the SAME set.
// Read A[0], B[0], A[1], B[1], ... over 4 KB each, two rounds.
void pingPong(Cache& cache) {
    const std::uint64_t arrayB = 32 * 1024;
    for (int round = 0; round < 2; ++round) {
        for (std::uint64_t offset = 0; offset < 4096; offset += 4) {
            cache.access(offset);           // A
            cache.access(arrayB + offset);  // B
        }
    }
}

// ---------------- CacheConfig tests ----------------

void testConfigValid() {
    const CacheConfig cfg{32 * 1024, 64, 8};
    check(cfg.isValid(), "config 32KB/64/8 is valid");
    checkEqual(cfg.numLines(), 512, "config: number of lines");
    checkEqual(cfg.numSets(), 64, "config: number of sets");
    checkEqual(cfg.offsetBits(), 6, "config: offset bits");
    checkEqual(cfg.indexBits(), 6, "config: index bits");
}

void testConfigInvalid() {
    check(!CacheConfig{32 * 1024, 48, 8}.isValid(), "config: line size 48 is invalid");
    check(!CacheConfig{0, 64, 8}.isValid(), "config: cache size 0 is invalid");
    check(!CacheConfig{24 * 1024, 64, 8}.isValid(), "config: 48 sets is invalid");
}

void testSplitAddress() {
    const AddressParts p = splitAddress(0x12345, kL1);
    checkEqual(p.tag, 18, "splitAddress: tag");
    checkEqual(p.index, 13, "splitAddress: index");
    checkEqual(p.offset, 5, "splitAddress: offset");
}

// ---------------- Cache tests ----------------

void testEmptyHitRate() {
    const Cache c(kL1);
    check(c.hitRate() == 0.0, "empty cache: hit rate is 0");
}

void testSameAddress() {
    Cache c(kL1);
    for (int i = 0; i < 10; ++i) {
        c.access(0x1000);
    }
    checkEqual(c.hits(), 9, "same address x10: hits");
    checkEqual(c.misses(), 1, "same address x10: misses");
}

void testSequential() {
    Cache c(kL1);
    for (std::uint64_t addr = 0; addr < 4096; addr += 4) {
        c.access(addr);
    }
    checkEqual(c.hits(), 960, "sequential 4KB: hits");
    checkEqual(c.misses(), 64, "sequential 4KB: misses");
}

void testFitsInSet() {
    Cache c(kL1);
    for (int round = 0; round < 2; ++round) {
        for (std::uint64_t i = 0; i < 8; ++i) {
            c.access(i * kSetStride);
        }
    }
    checkEqual(c.hits(), 8, "8 blocks in one set x2: hits");
    checkEqual(c.misses(), 8, "8 blocks in one set x2: misses");
}

void testThrashingLRU() {
    Cache c(kL1);
    for (int round = 0; round < 2; ++round) {
        for (std::uint64_t i = 0; i < 9; ++i) {
            c.access(i * kSetStride);
        }
    }
    checkEqual(c.hits(), 0, "9 blocks in one set x2 (LRU thrashing): hits");
    checkEqual(c.misses(), 18, "9 blocks in one set x2 (LRU thrashing): misses");
}

void testHotBlockLRU() {
    Cache c(kL1);
    for (std::uint64_t i = 0; i < 8; ++i) {
        c.access(i * kSetStride);
    }
    for (std::uint64_t i = 8; i < 16; ++i) {
        c.access(0);               // the hot block
        c.access(i * kSetStride);  // a new block
    }
    checkEqual(c.hits(), 8, "hot block (LRU keeps it): hits");
    checkEqual(c.misses(), 16, "hot block (LRU keeps it): misses");
}

void testReset() {
    Cache c(kL1);
    c.access(0x1000);
    c.access(0x1000);
    c.reset();
    c.access(0x1000);  // the cache was emptied, so this must be a miss
    checkEqual(c.hits(), 0, "after reset: hits");
    checkEqual(c.misses(), 1, "after reset: misses");
}

void testInvalidThrows() {
    try {
        Cache bad(CacheConfig{32 * 1024, 48, 8});
        check(false, "invalid config throws invalid_argument");
    } catch (const std::invalid_argument&) {
        check(true, "invalid config throws invalid_argument");
    }
}

void testDirectMappedConflict() {
    Cache c(CacheConfig{32 * 1024, 64, 1});
    pingPong(c);
    checkEqual(c.hits(), 0, "ping-pong, 1 way (direct-mapped): hits");
    checkEqual(c.misses(), 4096, "ping-pong, 1 way (direct-mapped): misses");
}

void testTwoWayNoConflict() {
    Cache c(CacheConfig{32 * 1024, 64, 2});
    pingPong(c);
    checkEqual(c.hits(), 3968, "ping-pong, 2 ways: hits");
    checkEqual(c.misses(), 128, "ping-pong, 2 ways: misses");
}
// Read 64 KB, one access per 64-byte line, 2 rounds.
void read64KBTwice(Cache& l1) {
    for (int round = 0; round < 2; ++round) {
        for (std::uint64_t addr = 0; addr < 64 * 1024; addr += 64) {
            l1.access(addr);
        }
    }
}

void testL2CatchesL1Misses() {
    Cache l2(CacheConfig{256 * 1024, 64, 8});  // create L2 FIRST: it must live longer
    Cache l1(kL1);
    l1.setNext(&l2);

    read64KBTwice(l1);

    checkEqual(l1.hits(), 0, "L1+L2, 64 KB x2: L1 hits");
    checkEqual(l1.misses(), 2048, "L1+L2, 64 KB x2: L1 misses");
    checkEqual(l2.hits(), 1024, "L1+L2, 64 KB x2: L2 hits");
    checkEqual(l2.misses(), 1024, "L1+L2, 64 KB x2: L2 misses");
}

void testL2SeesOnlyL1Misses() {
    Cache l2(CacheConfig{256 * 1024, 64, 8});
    Cache l1(kL1);
    l1.setNext(&l2);

    read64KBTwice(l1);

    checkEqual(l2.hits() + l2.misses(), l1.misses(),
               "L2 accesses == L1 misses");
}

// ---------------- Replacement policy tests ----------------

// Fully associative cache with `frames` lines: page p lives at address p * 64.
std::vector<std::uint64_t> pages(const std::vector<std::uint64_t>& refs) {
    std::vector<std::uint64_t> out;
    for (std::uint64_t p : refs) {
        out.push_back(p * 64);
    }
    return out;
}

std::uint64_t missesFor(const std::string& policy, std::size_t frames,
                        const std::vector<std::uint64_t>& addrs) {
    return simulate(CacheConfig{frames * 64, 64, frames}, policy, addrs).misses;
}

// The classic textbook reference string (Silberschatz, "Operating System Concepts").
const std::vector<std::uint64_t> kBeladyRefs = {1, 2, 3, 4, 1, 2, 5, 1, 2, 3, 4, 5};

void testTextbookThreeFrames() {
    const auto a = pages(kBeladyRefs);
    checkEqual(missesFor("fifo", 3, a), 9, "textbook string, 3 frames: FIFO misses");
    checkEqual(missesFor("lru", 3, a), 10, "textbook string, 3 frames: LRU misses");
    checkEqual(missesFor("opt", 3, a), 7, "textbook string, 3 frames: OPT misses");
}

void testBeladyAnomaly() {
    const auto a = pages(kBeladyRefs);
    // More memory, MORE misses for FIFO: Belady's anomaly.
    checkEqual(missesFor("fifo", 4, a), 10, "Belady anomaly: FIFO 4 frames = 10 misses (> 9)");
    checkEqual(missesFor("lru", 4, a), 8, "textbook string, 4 frames: LRU misses");
    checkEqual(missesFor("opt", 4, a), 6, "textbook string, 4 frames: OPT misses");
}

// After filling ways 0..3 and touching way 2, then way 0:
// true LRU evicts way 1, but Tree-PLRU evicts way 3.
void testPlruDiffersFromLru() {
    TreePlruPolicy plru(1, 4);
    LruPolicy lru(1, 4);
    for (std::size_t w = 0; w < 4; ++w) {
        plru.onFill(0, w);
        lru.onFill(0, w);
    }
    plru.onHit(0, 2);
    plru.onHit(0, 0);
    lru.onHit(0, 2);
    lru.onHit(0, 0);
    checkEqual(lru.chooseVictim(0), 1, "LRU victim after fills 0-3, hits 2,0");
    checkEqual(plru.chooseVictim(0), 3, "PLRU victim after fills 0-3, hits 2,0");
}

void testPlruNeverEvictsJustUsed() {
    TreePlruPolicy plru(1, 8);
    bool ok = true;
    for (std::size_t w = 0; w < 8; ++w) {
        plru.onFill(0, w);
    }
    for (std::size_t i = 0; i < 100; ++i) {
        const std::size_t w = (i * 5) % 8;
        plru.onHit(0, w);
        ok = ok && plru.chooseVictim(0) != w;
    }
    check(ok, "PLRU never evicts the most recently used way");
}

void testFifoIgnoresHits() {
    FifoPolicy fifo(1, 4);
    for (std::size_t w = 0; w < 4; ++w) {
        fifo.onFill(0, w);
    }
    fifo.onHit(0, 0);
    checkEqual(fifo.chooseVictim(0), 0, "FIFO evicts the oldest even if it was just hit");
    fifo.onFill(0, 0);
    checkEqual(fifo.chooseVictim(0), 1, "FIFO then moves to the next way");
}

void testSrripVictim() {
    RripPolicy srrip(1, 4, RripPolicy::Mode::Static);
    for (std::size_t w = 0; w < 4; ++w) {
        srrip.onFill(0, w);  // RRPV = 2
    }
    srrip.onHit(0, 0);       // RRPV = 0
    // Nobody has RRPV 3 -> age everyone: 1,3,3,3 -> first with 3 is way 1.
    checkEqual(srrip.chooseVictim(0), 1, "SRRIP victim after aging");
}

void testBrripInsertsDistant() {
    RripPolicy brrip(1, 4, RripPolicy::Mode::Bimodal);
    for (std::size_t w = 0; w < 4; ++w) {
        brrip.onFill(0, w);  // first fill RRPV 2, the rest RRPV 3
    }
    checkEqual(brrip.chooseVictim(0), 1, "BRRIP: the first distant-inserted line is the victim");
}

// Cyclic access to 5 blocks per set in a 4-way cache: LRU never hits.
std::vector<std::uint64_t> cyclicThrash() {
    std::vector<std::uint64_t> a;
    const std::uint64_t numSets = 64;
    for (int round = 0; round < 50; ++round) {
        for (std::uint64_t b = 0; b < 5 * numSets; ++b) {
            a.push_back(b * 64);
        }
    }
    return a;
}

void testDrripChoosesBimodalOnThrash() {
    const CacheConfig cfg{16 * 1024, 64, 4};  // 64 sets
    const auto a = cyclicThrash();
    const SimResult lru = simulate(cfg, "lru", a);
    const SimResult brrip = simulate(cfg, "brrip", a);
    const SimResult drrip = simulate(cfg, "drrip", a);
    const SimResult opt = simulate(cfg, "opt", a);
    checkEqual(lru.hits, 0, "thrashing: LRU gets no hits");
    check(brrip.hits > a.size() / 2, "thrashing: BRRIP keeps part of the working set");
    check(drrip.hits > a.size() / 2, "thrashing: DRRIP learns to behave like BRRIP");
    check(opt.hits >= brrip.hits && opt.hits >= drrip.hits, "thrashing: OPT is the best");

    Cache c(cfg, std::make_unique<RripPolicy>(cfg.numSets(), cfg.associativity, RripPolicy::Mode::Dynamic));
    for (std::uint64_t x : a) {
        c.access(x);
    }
    const auto& d = static_cast<const RripPolicy&>(c.policy());
    check(d.followersUseBimodal(), "thrashing: DRRIP PSEL selects BRRIP for followers");
}

void testRandomIsReproducible() {
    const CacheConfig cfg{8 * 1024, 64, 4};
    std::vector<std::uint64_t> a;
    std::uint64_t x = 12345;
    for (int i = 0; i < 20000; ++i) {
        x = x * 6364136223846793005ULL + 1442695040888963407ULL;
        a.push_back((x >> 33) % (64 * 1024));
    }
    const SimResult r1 = simulate(cfg, "random", a);
    const SimResult r2 = simulate(cfg, "random", a);
    checkEqual(r1.misses, r2.misses, "Random: same trace -> same result (LFSR)");

    RandomPolicy p(1, 8);
    bool inRange = true;
    for (int i = 0; i < 1000; ++i) {
        inRange = inRange && p.chooseVictim(0) < 8;
    }
    check(inRange, "Random: victim is always a valid way");
}

// Property: Belady OPT is never worse than any other policy.
void testOptIsOptimal() {
    bool ok = true;
    std::uint64_t x = 777;
    for (std::size_t ways : {1, 2, 4, 8}) {
        const CacheConfig cfg{ways * 16 * 64, 64, ways};  // 16 sets
        std::vector<std::uint64_t> a;
        for (int i = 0; i < 20000; ++i) {
            x = x * 6364136223846793005ULL + 1442695040888963407ULL;
            // mix of a hot region and a wide region
            const std::uint64_t r = (x >> 33);
            a.push_back((r % 4 == 0) ? (r % (ways * 1024 * 4)) : (r % (ways * 1024)));
        }
        const std::uint64_t opt = simulate(cfg, "opt", a).misses;
        for (const std::string& name : policyNames()) {
            if (name == "plru" && (ways & (ways - 1)) != 0) continue;
            if (simulate(cfg, name, a).misses < opt) {
                ok = false;
                std::cout << "      OPT beaten by " << name << " at " << ways << " ways\n";
            }
        }
    }
    check(ok, "OPT has the fewest misses for every policy and associativity");
}

void testWindowsAddUp() {
    const auto a = cyclicThrash();  // 16000 accesses
    std::vector<WindowStats> w;
    const SimResult total = simulateWindows(CacheConfig{16 * 1024, 64, 4}, "drrip", a, 3000, w);
    std::uint64_t hits = 0, misses = 0;
    for (const WindowStats& x : w) {
        hits += x.hits;
        misses += x.misses;
    }
    checkEqual(w.size(), 6, "windows: 16000 accesses / 3000 = 6 windows");
    checkEqual(w.back().hits + w.back().misses, 1000, "windows: last window is shorter");
    checkEqual(hits, total.hits, "windows: hits add up to the total");
    checkEqual(misses, total.misses, "windows: misses add up to the total");
}

void testOptRejectsWrongStream() {
    Cache c(CacheConfig{256, 64, 4},
            std::make_unique<OptimalPolicy>(1, 4, std::vector<std::uint64_t>{1, 2}));
    c.access(64);  // block 1: matches
    try {
        c.access(64 * 7);  // block 7, but OPT expected block 2
        check(false, "OPT throws if the access stream differs");
    } catch (const std::logic_error&) {
        check(true, "OPT throws if the access stream differs");
    }
}

void testBitsPerSet() {
    checkEqual(LruPolicy(1, 8).bitsPerSet(), 24, "bits/set: LRU 8-way = 8 x 3");
    checkEqual(FifoPolicy(1, 8).bitsPerSet(), 3, "bits/set: FIFO 8-way = 3");
    checkEqual(TreePlruPolicy(1, 8).bitsPerSet(), 7, "bits/set: PLRU 8-way = 7");
    checkEqual(RripPolicy(1, 8, RripPolicy::Mode::Static).bitsPerSet(), 16, "bits/set: SRRIP 8-way = 16");
    checkEqual(RandomPolicy(1, 8).bitsPerSet(), 0, "bits/set: Random = 0");
    checkEqual(RandomPolicy(64, 8).totalBits(), 16, "total bits: Random = one 16-bit LFSR");
    checkEqual(RripPolicy(64, 8, RripPolicy::Mode::Dynamic).totalBits(), 64 * 16 + 15,
               "total bits: DRRIP = sets x 16 + PSEL + counter");
    checkEqual(LruPolicy(1, 1).bitsPerSet(), 0, "bits/set: LRU direct-mapped = 0");
}

void testFactoryAndConfig() {
    try {
        makePolicy("plru", 1, 3);
        check(false, "PLRU with 3 ways throws");
    } catch (const std::invalid_argument&) {
        check(true, "PLRU with 3 ways throws");
    }
    try {
        makePolicy("magic", 1, 4);
        check(false, "unknown policy name throws");
    } catch (const std::invalid_argument&) {
        check(true, "unknown policy name throws");
    }
    CacheConfig cfg{32 * 1024, 64, 8};
    cfg.policy = "fifo";
    const Cache c(cfg);
    check(c.policy().name() == "fifo", "CacheConfig.policy selects the policy");
    check(Cache(kL1).policy().name() == "lru", "default policy is LRU");
}

// ---------------- Dueling (online selection) tests ----------------

std::vector<std::uint64_t> randomTrace(std::uint64_t seed, int n, std::uint64_t range) {
    std::vector<std::uint64_t> a;
    std::uint64_t x = seed;
    for (int i = 0; i < n; ++i) {
        x = x * 6364136223846793005ULL + 1442695040888963407ULL;
        a.push_back((x >> 33) % range);
    }
    return a;
}

void testDuelSingleCandidateIsThatPolicy() {
    const CacheConfig cfg{8 * 1024, 64, 4};
    const auto a = randomTrace(99, 30000, 64 * 1024);
    for (const std::string p : {"lru", "brrip", "plru"}) {
        checkEqual(simulate(cfg, "duel:" + p, a).misses, simulate(cfg, p, a).misses,
                   ("duel with one candidate == " + p).c_str());
    }
}

void testDuelTooFewSetsUsesFirst() {
    const CacheConfig cfg{4 * 64, 64, 4};  // 1 set: no room for leader sets
    const auto a = pages(kBeladyRefs);
    checkEqual(simulate(cfg, "duel:lru+fifo", a).misses, simulate(cfg, "lru", a).misses,
               "duel with 1 set falls back to the first candidate");
}

void testDuelLearnsBrripOnThrash() {
    const CacheConfig cfg{16 * 1024, 64, 4};  // 64 sets
    const auto a = cyclicThrash();
    Cache c(cfg, makePolicy("duel:lru+brrip", cfg.numSets(), cfg.associativity));
    for (std::uint64_t x : a) {
        c.access(x);
    }
    const auto& d = static_cast<const DuelingPolicy&>(c.policy());
    checkEqual(d.selected(), 1, "duel lru+brrip on thrash: followers use BRRIP");
    check(c.hits() > a.size() / 2, "duel lru+brrip on thrash: keeps part of the working set");
    check(c.hits() > simulate(cfg, "lru", a).hits, "duel lru+brrip beats LRU on thrash");
}

void testDuelCostAndName() {
    const auto p = makePolicy("duel:lru+random+brrip", 64, 8);
    check(p->name() == "duel:lru+random+brrip", "duel name");
    checkEqual(p->bitsPerSet(), 24 + 0 + 16, "duel bits/set = sum of candidates");
    checkEqual(p->globalBits(), 3 * 10 + 2 + 16 + 5, "duel global bits = counters + selector + candidates");
    try {
        makePolicy("duel:lru+opt", 64, 8);
        check(false, "duel rejects opt");
    } catch (const std::invalid_argument&) {
        check(true, "duel rejects opt");
    }
}

void testShadowSelector() {
    const CacheConfig cfg{16 * 1024, 64, 4};  // 64 sets, 16 sampled (every 4th)
    const auto a = randomTrace(5, 30000, 64 * 1024);
    checkEqual(simulate(cfg, "shadow:plru", a).misses, simulate(cfg, "plru", a).misses,
               "shadow with one candidate == that policy");

    const auto t = cyclicThrash();
    Cache c(cfg, makePolicy("shadow:lru+brrip", cfg.numSets(), cfg.associativity));
    for (std::uint64_t x : t) {
        c.access(x);
    }
    const auto& sp = static_cast<const ShadowSelectorPolicy&>(c.policy());
    checkEqual(sp.selected(), 1, "shadow lru+brrip on thrash: selects BRRIP");
    check(c.hits() > simulate(cfg, "duel:lru+brrip", t).hits,
          "shadow beats leader-set dueling on thrash (no sets stuck with LRU)");

    // Tiny cache (4 sets): shadow still works, dueling cannot
    const CacheConfig tiny{1024, 64, 4};
    std::vector<std::uint64_t> tt;
    for (int r = 0; r < 200; ++r)
        for (std::uint64_t b = 0; b < 20; ++b) tt.push_back(b * 64);
    check(simulate(tiny, "shadow:lru+brrip", tt).hits > simulate(tiny, "lru", tt).hits,
          "shadow lru+brrip beats LRU on thrash in a 4-set cache");

    const auto p = makePolicy("shadow:lru+random", 64, 8);
    // 16 sampled sets x 8 ways x (32-6-6 tag + 1 valid) per candidate, + shadow metadata
    checkEqual(p->globalBits(), 2 * 10 + 1 + 16 + (16 * 8 * 21 + 16 * 24) + (16 * 8 * 21 + 16), "shadow cost");
}

void testShadowVariants() {
    const CacheConfig cfg{64 * 1024, 64, 8};  // 128 sets
    const auto a = randomTrace(17, 40000, 512 * 1024);
    checkEqual(simulate(cfg, "shadow:lru+brrip@s16", a).misses, simulate(cfg, "shadow:lru+brrip", a).misses,
               "shadow @s16 == default");
    check(makePolicy("shadow:lru+brrip@s16", 128, 8)->name() == "shadow:lru+brrip", "default variant has plain name");
    check(makePolicy("shadow:lru+brrip@s8t8", 128, 8)->name() == "shadow:lru+brrip@s8t8", "variant name");
    // cost: 8 samples x 8 ways x (8 tag + 1 valid) per candidate + shadow metadata (8 sets)
    const auto p = makePolicy("shadow:lru+random@s8t8", 128, 8);
    checkEqual(p->globalBits(), 2 * 10 + 1 + 16 + (8 * 8 * 9 + 8 * 24) + (8 * 8 * 9 + 16), "variant cost");
    // a 32-bit partial tag of a < 32-bit tag is the tag itself: same result as full tags
    checkEqual(simulate(cfg, "shadow:lru+random@s16t32", a).misses, simulate(cfg, "shadow:lru+random", a).misses,
               "32-bit partial tags == full tags here");
    check(makePolicy("shadow:lru+brrip@s8t8d", 128, 8)->name() == "shadow:lru+brrip@s8t8d", "delayed variant name");
    const SimResult now = simulate(cfg, "shadow:lru+random+brrip@s8t8", a);
    const SimResult late = simulate(cfg, "shadow:lru+random+brrip@s8t8d", a);
    const double diff = std::abs(static_cast<double>(late.misses) - static_cast<double>(now.misses)) / now.misses;
    check(diff < 0.01, "delayed choice changes misses by < 1 % on a random trace");
    try {
        makePolicy("shadow:lru+brrip@x3", 128, 8);
        check(false, "bad shadow option throws");
    } catch (const std::invalid_argument&) {
        check(true, "bad shadow option throws");
    }
}

// ---------------- Trace tests ----------------

std::string writeTempTrace(const std::string& text) {
    const auto path = std::filesystem::temp_directory_path() / "minicache_test.trace";
    std::ofstream(path) << text;
    return path.string();
}

void testLoadLackeyTrace() {
    const std::string path = writeTempTrace(
        "==123== Lackey, an example Valgrind tool\n"
        "I  0400d7d4,8\n"
        " L 04222cac,4\n"
        " S 04222cb0,8\n"
        " M 0421e9b0,4\n"
        "I  0400d7dc,3\n"
        " L 0000003e,4\n"   // bytes 0x3e..0x41 cross the 64-byte line boundary
        "# a comment\n"
        "\n"
        "0x1000\n"
        "W 2000\n");

    const Trace t = loadTrace(path);
    checkEqual(t.instructions, 2, "trace: instruction count");
    checkEqual(t.accesses.size(), 6, "trace: data accesses (I skipped)");
    checkEqual(t.accesses[0].addr, 0x04222cac, "trace: first load address");
    check(t.accesses[2].kind == 'M', "trace: modify kept as one access");
    checkEqual(t.accesses[5].addr, 0x2000, "trace: simple format with W");

    const std::vector<std::uint64_t> lines = lineAddresses(t, 64);
    checkEqual(lines.size(), 7, "trace: line-crossing access touches 2 lines");
    checkEqual(lines[0], 0x04222c80, "trace: line-aligned address");
    checkEqual(lines[3], 0x0, "trace: crossing access, first line");
    checkEqual(lines[4], 0x40, "trace: crossing access, second line");

    checkEqual(loadTrace(path, true).accesses.size(), 8, "trace: with instruction fetches");
    std::filesystem::remove(path);
}

void testLoadGzipTrace() {
    const std::string text = " L 1000,4\n S 2000,8\nI  400000,4\n L 3000,4\n";
    const auto path = (std::filesystem::temp_directory_path() / "minicache_test.trace.gz").string();
    gzFile f = gzopen(path.c_str(), "wb");
    gzwrite(f, text.data(), static_cast<unsigned>(text.size()));
    gzclose(f);

    const Trace t = loadTrace(path);
    checkEqual(t.accesses.size(), 3, "gzip trace: data accesses");
    checkEqual(t.instructions, 1, "gzip trace: instructions");
    checkEqual(t.accesses[2].addr, 0x3000, "gzip trace: last address");
    std::filesystem::remove(path);
}

void testBadTraceThrows() {
    for (const std::string bad : {"Z 1234\n", " L 12zz,4\n", " L 1234,\n"}) {
        const std::string path = writeTempTrace(bad);
        try {
            loadTrace(path);
            check(false, "bad trace line throws");
        } catch (const std::runtime_error&) {
            check(true, "bad trace line throws");
        }
        std::filesystem::remove(path);
    }
}

}  // namespace

int main() {
    testConfigValid();
    testConfigInvalid();
    testSplitAddress();
    testEmptyHitRate();
    testSameAddress();
    testSequential();
    testFitsInSet();
    testThrashingLRU();
    testHotBlockLRU();
    testReset();
    testInvalidThrows();
    testDirectMappedConflict();
    testTwoWayNoConflict();
    testL2CatchesL1Misses();
    testL2SeesOnlyL1Misses();

    testTextbookThreeFrames();
    testBeladyAnomaly();
    testPlruDiffersFromLru();
    testPlruNeverEvictsJustUsed();
    testFifoIgnoresHits();
    testSrripVictim();
    testBrripInsertsDistant();
    testDrripChoosesBimodalOnThrash();
    testRandomIsReproducible();
    testOptIsOptimal();
    testOptRejectsWrongStream();
    testWindowsAddUp();
    testDuelSingleCandidateIsThatPolicy();
    testDuelTooFewSetsUsesFirst();
    testDuelLearnsBrripOnThrash();
    testDuelCostAndName();
    testShadowSelector();
    testShadowVariants();
    testBitsPerSet();
    testFactoryAndConfig();

    testLoadLackeyTrace();
    testLoadGzipTrace();
    testBadTraceThrows();

    std::cout << '\n';
    if (failures == 0) {
        std::cout << "All tests passed\n";
        return 0;
    }
    std::cout << failures << " test(s) failed\n";
    return 1;
}
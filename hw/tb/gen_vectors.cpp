// Generates test vectors for the Verilog policy cores from the C++ reference
// classes in include/Policies.h, for ONE cache set.
//
//   gen_vectors POLICY WAYS N SEED > vectors.txt    POLICY: lru plru fifo random srrip brrip
//   gen_vectors selector N_CAND N SEED > vectors.txt
//   gen_vectors shadow 8 N SEED > vectors.txt       (shadow:lru+random+brrip@t8, 1 set)
//   gen_vectors shadowd 8 N SEED > vectors.txt      (the same with the delayed choice, @t8d)
//
// Policy lines: "op way victim" (hex). op 2 = fill an empty way (the first
// WAYS operations), op 1 = hit on `way`, op 3 = miss in a full set: `victim`
// is what the C++ policy evicts (the Verilog must evict the same way).
// Selector lines: "miss_mask selected" after the access.
// Shadow lines: "op way tag8 victim selected" for a 1-set, 8-way cache whose
// real side is simulated here exactly like Cache::access().
#include "Policies.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 5) {
        std::fprintf(stderr, "usage: gen_vectors POLICY|selector WAYS|N_CAND N SEED\n");
        return 1;
    }
    const std::string kind = argv[1];
    const std::size_t ways = std::strtoul(argv[2], nullptr, 10);
    const long n = std::strtol(argv[3], nullptr, 10);
    std::uint64_t x = std::strtoull(argv[4], nullptr, 10);
    auto rnd = [&x]() {
        x = x * 6364136223846793005ULL + 1442695040888963407ULL;
        return x >> 33;
    };

    if (kind == "selector") {
        MissSelector sel(ways);
        for (long i = 0; i < n; ++i) {
            // Phases with a different "bad" candidate so the selection changes.
            const std::size_t bad = static_cast<std::size_t>(i / 700) % ways;
            unsigned mask = 0;
            for (std::size_t c = 0; c < ways; ++c) {
                const unsigned p = (c == bad) ? 80 : 30;  // miss probability in %
                if (rnd() % 100 < p) mask |= 1u << c;
            }
            for (std::size_t c = 0; c < ways; ++c)
                if (mask & (1u << c)) sel.miss(c);
            sel.update();
            std::printf("%x %x\n", mask, static_cast<unsigned>(sel.selected()));
        }
        return 0;
    }

    if (kind == "shadow" || kind == "shadowd") {
        auto pol = makePolicy(kind == "shadow" ? "shadow:lru+random+brrip@t8" : "shadow:lru+random+brrip@t8d", 1, ways);
        auto& sp = static_cast<ShadowSelectorPolicy&>(*pol);
        std::vector<std::uint64_t> tags(ways, 0);
        std::vector<bool> valid(ways, false);
        for (long i = 0; i < n; ++i) {
            // mix: small hot set + cyclic sweep + random blocks, with phases
            std::uint64_t block;
            const long phase = (i / 4000) % 3;
            if (phase == 0) block = rnd() % 12;
            else if (phase == 1) block = 100 + (i % 11);
            else block = (rnd() % 4 == 0) ? rnd() % 300 : rnd() % 6;
            pol->onAccess(AccessInfo{block, static_cast<std::uint64_t>(i)});
            std::uint64_t h = 0;
            for (std::uint64_t t = block; t != 0; t >>= 8) h ^= t & 0xff;
            std::size_t way = ways;
            for (std::size_t w = 0; w < ways; ++w)
                if (valid[w] && tags[w] == block) { way = w; break; }
            unsigned op = 1, victim = 0;
            if (way < ways) {
                pol->onHit(0, way);
            } else {
                for (std::size_t w = 0; w < ways && way == ways; ++w)
                    if (!valid[w]) way = w;
                if (way < ways) {
                    op = 2;
                } else {
                    op = 3;
                    way = pol->chooseVictim(0);
                    victim = static_cast<unsigned>(way);
                }
                tags[way] = block;
                valid[way] = true;
                pol->onFill(0, way);
            }
            std::printf("%x %zx %llx %x %zx\n", op, op == 3 ? 0 : way,
                        static_cast<unsigned long long>(h), victim, sp.selected());
        }
        return 0;
    }

    auto p = makePolicy(kind, 1, ways);
    for (std::size_t w = 0; w < ways; ++w) {  // cold fills, in order
        p->onFill(0, w);
        std::printf("2 %zx 0\n", w);
    }
    for (long i = 0; i < n; ++i) {
        if (rnd() % 100 < 55) {
            const std::size_t w = rnd() % ways;
            p->onHit(0, w);
            std::printf("1 %zx 0\n", w);
        } else {
            const std::size_t v = p->chooseVictim(0);
            p->onFill(0, v);
            std::printf("3 0 %zx\n", v);
        }
    }
    return 0;
}

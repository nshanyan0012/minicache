#include "Cache.h"
#include "CacheConfig.h"
#include "Policies.h"
#include "Simulator.h"
#include "Trace.h"

#include <cstdlib>
#include <exception>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

// ---------------- Demo (no arguments) ----------------

// A at address 0, B at 32 KB: A[i] and B[i] map to the same set.
void pingPong(Cache& cache) {
    const std::uint64_t arrayB = 32 * 1024;
    for (int round = 0; round < 2; ++round) {
        for (std::uint64_t offset = 0; offset < 4096; offset += 4) {
            cache.access(offset);
            cache.access(arrayB + offset);
        }
    }
}

int runDemo() {
    std::cout << "Ping-pong between two arrays, 32 KB cache, 64-byte lines\n\n";
    std::cout << std::left << std::setw(8) << "ways"
              << std::right << std::setw(8) << "hits"
              << std::setw(10) << "misses"
              << std::setw(12) << "hit rate" << '\n';

    for (std::size_t ways : {1, 2, 4, 8}) {
        Cache c(CacheConfig{32 * 1024, 64, ways});
        pingPong(c);
        std::cout << std::left << std::setw(8) << ways
                  << std::right << std::setw(8) << c.hits()
                  << std::setw(10) << c.misses()
                  << std::setw(11) << std::fixed << std::setprecision(2)
                  << c.hitRate() * 100.0 << "%\n";
    }
    std::cout << "\nRun 'minicache --help' to simulate a trace file.\n";
    return 0;
}

// ---------------- Trace simulation ----------------

void printUsage() {
    std::cout <<
        "Usage: minicache --trace FILE [options]\n"
        "\n"
        "  --trace FILE     trace file (Valgrind lackey or simple hex addresses)\n"
        "  --size N         cache size in bytes, K/M suffix allowed (default 32K)\n"
        "  --line N         line size in bytes (default 64)\n"
        "  --ways N         associativity (default 8)\n"
        "  --policy NAME    one of: lru fifo random plru srrip brrip drrip opt all\n"
        "                   (default all = every policy + opt)\n"
        "  --inst           also simulate instruction fetches (unified cache)\n"
        "  --csv            print CSV instead of a table\n"
        "  --window N       CSV with hits/misses per window of N line accesses (phases)\n"
        "\n"
        "With no arguments, runs the ping-pong demo.\n";
}

std::size_t parseSize(const std::string& s) {
    std::size_t pos = 0;
    const unsigned long long n = std::stoull(s, &pos);
    std::size_t mult = 1;
    if (pos < s.size()) {
        const char c = s[pos];
        if (c == 'K' || c == 'k') mult = 1024;
        else if (c == 'M' || c == 'm') mult = 1024 * 1024;
        else throw std::invalid_argument("bad size: " + s);
        if (pos + 1 != s.size()) throw std::invalid_argument("bad size: " + s);
    }
    return static_cast<std::size_t>(n) * mult;
}

int runTrace(int argc, char** argv) {
    std::string tracePath;
    CacheConfig cfg{32 * 1024, 64, 8};
    std::string policy = "all";
    bool includeInstructions = false;
    bool csv = false;
    std::size_t window = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc) throw std::invalid_argument("missing value after " + arg);
            return argv[++i];
        };
        if (arg == "--help" || arg == "-h") { printUsage(); return 0; }
        else if (arg == "--trace") tracePath = value();
        else if (arg == "--size") cfg.cacheSize = parseSize(value());
        else if (arg == "--line") cfg.lineSize = parseSize(value());
        else if (arg == "--ways") cfg.associativity = parseSize(value());
        else if (arg == "--policy") policy = value();
        else if (arg == "--inst") includeInstructions = true;
        else if (arg == "--csv") csv = true;
        else if (arg == "--window") window = parseSize(value());
        else throw std::invalid_argument("unknown option: " + arg);
    }
    if (tracePath.empty()) throw std::invalid_argument("--trace is required (see --help)");
    if (!cfg.isValid()) throw std::invalid_argument("invalid cache configuration");

    const Trace trace = loadTrace(tracePath, includeInstructions);
    const std::vector<std::uint64_t> lines = lineAddresses(trace, cfg.lineSize);

    std::vector<std::string> policies;
    if (policy == "all") {
        policies = policyNames();
        policies.push_back("opt");
    } else {
        policies.push_back(policy);
    }

    if (window != 0) {
        std::cout << "policy,window,hits,misses\n";
        for (const std::string& name : policies) {
            std::vector<WindowStats> windows;
            const SimResult r = simulateWindows(cfg, name, lines, window, windows);
            for (std::size_t w = 0; w < windows.size(); ++w) {
                std::cout << r.policy << ',' << w << ',' << windows[w].hits << ',' << windows[w].misses << '\n';
            }
        }
        return 0;
    }

    if (csv) {
        std::cout << "policy,hits,misses,hit_rate,mpki,bits_per_set,total_bits,realizable\n";
    } else {
        std::cout << "Trace: " << tracePath << "  (" << lines.size() << " line accesses, "
                  << trace.instructions << " instructions)\n"
                  << "Cache: " << cfg.cacheSize << " B, " << cfg.lineSize << " B lines, "
                  << cfg.associativity << " ways, " << cfg.numSets() << " sets\n\n"
                  << std::left << std::setw(8) << "policy" << std::right
                  << std::setw(12) << "hits" << std::setw(12) << "misses"
                  << std::setw(10) << "hit %" << std::setw(9) << "MPKI"
                  << std::setw(10) << "bits/set" << std::setw(12) << "total bits" << '\n';
    }

    for (const std::string& name : policies) {
        const SimResult r = simulate(cfg, name, lines);
        const double mpki = r.mpki(trace.instructions);
        if (csv) {
            std::cout << r.policy << ',' << r.hits << ',' << r.misses << ','
                      << std::setprecision(6) << r.hitRate() << ',' << mpki << ','
                      << r.bitsPerSet << ',' << r.totalBits << ',' << (r.realizable ? 1 : 0) << '\n';
        } else {
            std::cout << std::left << std::setw(8) << r.policy << std::right
                      << std::setw(12) << r.hits << std::setw(12) << r.misses
                      << std::fixed << std::setprecision(2)
                      << std::setw(9) << r.hitRate() * 100.0 << '%';
            if (mpki < 0) std::cout << std::setw(9) << "-";
            else std::cout << std::setw(9) << mpki;
            if (r.realizable) std::cout << std::setw(10) << r.bitsPerSet << std::setw(12) << r.totalBits;
            else std::cout << std::setw(10) << "n/a" << std::setw(12) << "n/a";
            std::cout << '\n';
        }
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 1) {
        return runDemo();
    }
    try {
        return runTrace(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
}

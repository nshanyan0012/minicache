// sweep: runs one trace through many cache configurations and every policy.
// The trace is read once; results are printed as CSV (one row per config x policy).
//
//   sweep --trace FILE [--name NAME] [--sizes 1K,2K,...] [--ways 2,4,8,16] [--line 64]
//         [--no-header] [--window N] [--policies a,b,duel:c+d,...]
//
// With --window N the output has one row per config x policy x window of N line
// accesses (columns: ...,policy,window,hits,misses); the cache is not reset between windows.
//
// Used by experiments/run_sweep.sh to build results/sweep.csv.

#include "CacheConfig.h"
#include "Policies.h"
#include "Simulator.h"
#include "Trace.h"

#include <exception>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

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

std::vector<std::size_t> parseList(const std::string& s) {
    std::vector<std::size_t> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ',')) {
        out.push_back(parseSize(item));
    }
    return out;
}

std::string baseName(const std::string& path) {
    std::string name = path.substr(path.find_last_of('/') + 1);
    for (const std::string ext : {".gz", ".trace"}) {
        if (name.size() > ext.size() && name.compare(name.size() - ext.size(), ext.size(), ext) == 0) {
            name.erase(name.size() - ext.size());
        }
    }
    return name;
}

int run(int argc, char** argv) {
    std::string tracePath;
    std::string name;
    std::vector<std::size_t> sizes = parseList("1K,2K,4K,8K,16K,32K,64K,128K,256K");
    std::vector<std::size_t> waysList = parseList("2,4,8,16");
    std::size_t line = 64;
    bool header = true;
    std::size_t window = 0;
    std::vector<std::string> policies = policyNames();
    policies.push_back("opt");

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc) throw std::invalid_argument("missing value after " + arg);
            return argv[++i];
        };
        if (arg == "--trace") tracePath = value();
        else if (arg == "--name") name = value();
        else if (arg == "--sizes") sizes = parseList(value());
        else if (arg == "--ways") waysList = parseList(value());
        else if (arg == "--line") line = parseSize(value());
        else if (arg == "--no-header") header = false;
        else if (arg == "--window") window = parseSize(value());
        else if (arg == "--policies") {
            policies.clear();
            std::stringstream ss(value());
            std::string item;
            while (std::getline(ss, item, ',')) policies.push_back(item);
        }
        else throw std::invalid_argument("unknown option: " + arg);
    }
    if (tracePath.empty()) throw std::invalid_argument("--trace is required");
    if (name.empty()) name = baseName(tracePath);

    const Trace trace = loadTrace(tracePath);
    const std::vector<std::uint64_t> lines = lineAddresses(trace, line);

    if (window != 0) {
        if (header) {
            std::cout << "program,cache_size,line_size,ways,sets,policy,window,hits,misses\n";
        }
        for (std::size_t size : sizes) {
            for (std::size_t ways : waysList) {
                const CacheConfig cfg{size, line, ways};
                if (!cfg.isValid()) continue;
                for (const std::string& policy : policies) {
                    std::vector<WindowStats> ws;
                    const SimResult r = simulateWindows(cfg, policy, lines, window, ws);
                    for (std::size_t w = 0; w < ws.size(); ++w) {
                        std::cout << name << ',' << size << ',' << line << ',' << ways << ','
                                  << cfg.numSets() << ',' << r.policy << ',' << w << ','
                                  << ws[w].hits << ',' << ws[w].misses << '\n';
                    }
                }
            }
        }
        return 0;
    }

    if (header) {
        std::cout << "program,cache_size,line_size,ways,sets,policy,accesses,hits,misses,"
                     "instructions,bits_per_set,total_bits,realizable\n";
    }
    for (std::size_t size : sizes) {
        for (std::size_t ways : waysList) {
            const CacheConfig cfg{size, line, ways};
            if (!cfg.isValid()) continue;  // e.g. more ways than lines
            for (const std::string& policy : policies) {
                const SimResult r = simulate(cfg, policy, lines);
                std::cout << name << ',' << size << ',' << line << ',' << ways << ','
                          << cfg.numSets() << ',' << r.policy << ',' << lines.size() << ','
                          << r.hits << ',' << r.misses << ',' << trace.instructions << ','
                          << r.bitsPerSet << ',' << r.totalBits << ',' << (r.realizable ? 1 : 0)
                          << '\n';
            }
        }
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
}

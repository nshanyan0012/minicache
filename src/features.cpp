// features: describes HOW a program uses memory, independent of any cache.
// These numbers are the input of the policy-selection model (experiments/ml_select.py).
//
//   features --trace FILE [--name NAME] [--window N] [--line 64] [--no-header]
//
// One CSV row per window of N line accesses (N = 0: one row for the whole trace).
//
// Columns
//   sd_0 .. sd_17, sd_cold   LRU stack-distance histogram, as fractions of the window:
//                            sd_0 = re-use with no other line in between,
//                            sd_k (k = 1..16) = 2^(k-1) .. 2^k - 1 distinct lines in between,
//                            sd_17 = 65536 or more, sd_cold = first access ever.
//                            A fully associative LRU cache of C = 2^k lines hits exactly
//                            the accesses with distance < C, i.e. sd_0 + ... + sd_k.
//   seq                      next line is the following one (+1 line)
//   same_stride              same non-zero line delta as the previous access
//   same_line                same line as the previous access
//   unique                   distinct lines / accesses in the window
//   singleton                share of distinct lines touched only once in the window
//   top10                    share of accesses going to the 10 % most used lines
//   set_cv_S (S = 2..4096)   unevenness of accesses over S sets: std/mean of per-set counts

#include "Trace.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr int kSdBuckets = 18;   // sd_0 .. sd_17
constexpr int kMaxSetBits = 12;  // set_cv_2 .. set_cv_4096

// Fenwick tree: prefix sums over access times, used to count distinct lines.
class Fenwick {
public:
    explicit Fenwick(std::size_t n) : t_(n + 1, 0) {}
    void add(std::size_t i, int v) {
        for (++i; i < t_.size(); i += i & (~i + 1)) t_[i] += v;
    }
    std::int64_t prefix(std::size_t i) const {  // sum of [0, i]
        std::int64_t s = 0;
        for (++i; i > 0; i -= i & (~i + 1)) s += t_[i];
        return s;
    }

private:
    std::vector<std::int32_t> t_;
};

int bucketOf(std::int64_t sd) {
    if (sd == 0) return 0;
    int b = 0;
    while ((std::int64_t{1} << b) <= sd) ++b;  // sd in [2^(b-1), 2^b - 1]
    return std::min(b, kSdBuckets - 1);
}

struct Window {
    std::size_t accesses = 0;
    std::vector<std::uint64_t> sd = std::vector<std::uint64_t>(kSdBuckets, 0);
    std::uint64_t cold = 0, seq = 0, sameStride = 0, sameLine = 0;
    std::unordered_map<std::uint64_t, std::uint32_t> count;  // line -> uses in window
};

void printHeader() {
    std::cout << "program,window,accesses";
    for (int b = 0; b < kSdBuckets; ++b) std::cout << ",sd_" << b;
    std::cout << ",sd_cold,seq,same_stride,same_line,unique,singleton,top10";
    for (int j = 1; j <= kMaxSetBits; ++j) std::cout << ",set_cv_" << (1u << j);
    std::cout << '\n';
}

void printWindow(const std::string& name, std::size_t index, const Window& w) {
    const double n = static_cast<double>(w.accesses);
    std::cout << name << ',' << index << ',' << w.accesses;
    for (int b = 0; b < kSdBuckets; ++b) std::cout << ',' << w.sd[b] / n;
    std::cout << ',' << w.cold / n << ',' << w.seq / n << ',' << w.sameStride / n << ','
              << w.sameLine / n;

    std::vector<std::uint32_t> uses;
    uses.reserve(w.count.size());
    std::uint64_t singles = 0;
    for (const auto& kv : w.count) {
        uses.push_back(kv.second);
        singles += (kv.second == 1);
    }
    std::sort(uses.begin(), uses.end(), std::greater<>());
    const std::size_t top = std::max<std::size_t>(1, uses.size() / 10);
    std::uint64_t topSum = 0;
    for (std::size_t i = 0; i < top && i < uses.size(); ++i) topSum += uses[i];
    std::cout << ',' << uses.size() / n << ',' << static_cast<double>(singles) / uses.size() << ','
              << topSum / n;

    // Per-set unevenness for 2 .. 4096 sets (line number modulo the number of sets).
    for (int j = 1; j <= kMaxSetBits; ++j) {
        const std::size_t sets = std::size_t{1} << j;
        std::vector<double> perSet(sets, 0.0);
        for (const auto& kv : w.count) perSet[kv.first & (sets - 1)] += kv.second;
        const double mean = n / static_cast<double>(sets);
        double var = 0.0;
        for (double c : perSet) var += (c - mean) * (c - mean);
        var /= static_cast<double>(sets);
        std::cout << ',' << std::sqrt(var) / mean;
    }
    std::cout << '\n';
}

int run(int argc, char** argv) {
    std::string tracePath, name;
    std::size_t window = 0, line = 64;
    bool header = true;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc) throw std::invalid_argument("missing value after " + arg);
            return argv[++i];
        };
        if (arg == "--trace") tracePath = value();
        else if (arg == "--name") name = value();
        else if (arg == "--window") window = std::stoull(value());
        else if (arg == "--line") line = std::stoull(value());
        else if (arg == "--no-header") header = false;
        else throw std::invalid_argument("unknown option: " + arg);
    }
    if (tracePath.empty()) throw std::invalid_argument("--trace is required");
    if (name.empty()) {
        name = tracePath.substr(tracePath.find_last_of('/') + 1);
        for (const std::string ext : {".gz", ".trace"}) {
            if (name.size() > ext.size() && name.compare(name.size() - ext.size(), ext.size(), ext) == 0)
                name.erase(name.size() - ext.size());
        }
    }

    const Trace trace = loadTrace(tracePath);
    const std::vector<std::uint64_t> addrs = lineAddresses(trace, line);
    unsigned shift = 0;
    while ((std::size_t{1} << shift) < line) ++shift;

    Fenwick fw(addrs.size());
    std::unordered_map<std::uint64_t, std::size_t> lastTime;
    lastTime.reserve(addrs.size() / 4 + 16);

    if (header) printHeader();
    Window w;
    std::size_t windowIndex = 0;
    std::int64_t prevLine = -1, prevDelta = 0;

    for (std::size_t t = 0; t < addrs.size(); ++t) {
        const std::uint64_t ln = addrs[t] >> shift;

        auto it = lastTime.find(ln);
        if (it == lastTime.end()) {
            ++w.cold;
            lastTime.emplace(ln, t);
        } else {
            const std::size_t p = it->second;
            const std::int64_t sd = (t == 0 ? 0 : fw.prefix(t - 1)) - fw.prefix(p);
            ++w.sd[bucketOf(sd)];
            fw.add(p, -1);
            it->second = t;
        }
        fw.add(t, +1);  // t is now the most recent access of its line

        const std::int64_t cur = static_cast<std::int64_t>(ln);
        if (prevLine >= 0) {
            const std::int64_t delta = cur - prevLine;
            w.seq += (delta == 1);
            w.sameLine += (delta == 0);
            w.sameStride += (delta != 0 && delta == prevDelta);
            prevDelta = delta;
        }
        prevLine = cur;

        ++w.count[ln];
        ++w.accesses;
        if (window != 0 && w.accesses == window) {
            printWindow(name, windowIndex++, w);
            w = Window{};
        }
    }
    if (w.accesses > 0) printWindow(name, windowIndex, w);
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

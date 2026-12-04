#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// One memory access from a trace file.
struct MemAccess {
    std::uint64_t addr;
    std::uint32_t size;  // bytes (1 if the format has no size)
    char kind;           // 'I' instruction fetch, 'L' load, 'S' store, 'M' modify
};

struct Trace {
    std::vector<MemAccess> accesses;
    std::uint64_t instructions = 0;  // number of 'I' lines seen (0 if unknown)
};

// Reads a trace file, plain text or gzip-compressed (.gz). Supported line formats (detected line by line):
//
//   Valgrind lackey (valgrind --tool=lackey --trace-mem=yes ./prog):
//       I  0400d7d4,8        instruction fetch (counted; kept only if includeInstructions)
//        L 04222cac,4        load
//        S 04222cac,4        store
//        M 0421e9b0,4        modify = load + store of the same bytes, kept as ONE access
//                            (the store would always hit right after the load)
//   Simple:
//       0x7ffd1234           hex address (the 0x is optional)
//       R 7ffd1234 / W 7ffd1234
//
// Empty lines, lines starting with '#' and Valgrind messages ("==123== ...") are skipped.
// Throws std::runtime_error if the file cannot be opened or a line cannot be parsed.
Trace loadTrace(const std::string& path, bool includeInstructions = false);

// Turns a trace into the sequence of cache-line-aligned addresses the cache sees.
// An access that crosses a line boundary touches (and is counted for) every line it covers.
std::vector<std::uint64_t> lineAddresses(const Trace& trace, std::size_t lineSize);

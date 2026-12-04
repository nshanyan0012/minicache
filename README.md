# minicache

A small, readable trace-driven CPU cache simulator in C++17 with **pluggable replacement policies**.

It is the base of a diploma thesis: *Machine-learning-based selection of cache replacement
policies with hardware cost awareness*.

## Features

- Set-associative cache with configurable size, line size and associativity; optional L1 → L2 chaining.
- Replacement policies behind one interface (`ReplacementPolicy`, Strategy pattern):

| Name     | Policy                                   | Metadata (hardware cost)                 |
|----------|------------------------------------------|------------------------------------------|
| `lru`    | Least Recently Used                      | ways × log2(ways) bits per set           |
| `fifo`   | First In, First Out (round robin)        | log2(ways) bits per set                  |
| `random` | Pseudo-random (16-bit LFSR)              | 0 per set, one 16-bit LFSR               |
| `plru`   | Tree pseudo-LRU (power-of-two ways)      | ways − 1 bits per set                    |
| `srrip`  | Static RRIP (Jaleel et al., ISCA 2010)   | 2 bits per line                          |
| `brrip`  | Bimodal RRIP                             | 2 bits per line + 5-bit counter          |
| `drrip`  | Dynamic RRIP (set dueling SRRIP/BRRIP)   | 2 bits per line + 10-bit PSEL + counter  |
| `opt`    | Belady MIN — needs the future, upper bound only | not realizable                   |

- Reads Valgrind *lackey* traces and simple address lists.
- Reports hits, misses, hit rate, MPKI and the metadata cost of each policy.

## Build

```sh
# needs: cmake, g++, zlib (Ubuntu: sudo apt install cmake g++ zlib1g-dev)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/tests        # unit tests (Debug builds also run with ASan/UBSan)
```

## Usage

Record a memory trace of any program with Valgrind:

```sh
valgrind --tool=lackey --trace-mem=yes --log-file=prog.trace ./prog
```

Simulate it with every policy (and OPT):

```sh
./build/minicache --trace prog.trace --size 32K --line 64 --ways 8
./build/minicache --trace prog.trace --policy plru --csv
```

Collect the traces of all 33 thesis workloads (see `workloads/README.md`):

```sh
workloads/collect_traces.sh traces
./build/minicache --trace traces/kernel-zipf_lookup.trace.gz --size 4K --ways 4
```

Gzip-compressed traces (`.gz`) are read directly.

Options: `--size`, `--line`, `--ways` (K/M suffixes allowed), `--policy NAME|all`,
`--inst` (include instruction fetches), `--csv`, `--window N` (hits/misses per phase of N accesses). Without arguments `minicache` runs a small demo.

## Code map

```
include/ReplacementPolicy.h   the policy interface (onAccess / onHit / onFill / chooseVictim)
include/Policies.h            all policies + makePolicy() factory
include/Cache.h               the cache; owns its policy
include/Trace.h               trace file reader
include/Simulator.h           simulate(config, policy, trace) -> SimResult
src/main.cpp                  command-line tool
src/bench.cpp                 real-CPU benchmark (rows vs columns)
tests/test_cache.cpp          unit tests
workloads/                    the 33 benchmark programs and the trace collection script
```

### Adding a policy

1. Derive from `ReplacementPolicy` in `Policies.h` and implement the five methods
   plus `name()` and `bitsPerSet()`.
2. Register its name in `policyNames()` and `makePolicy()` in `Policies.cpp`.
3. Add tests.

## Notes and limitations

- Hit/miss simulation only: no timing, no write-back traffic (like Dinero IV).
- Lackey `M` (modify) is counted as one access; accesses that cross a line boundary touch every line they cover.
- `opt` works for a single cache level: it must be given exactly the stream the cache sees.

# Workloads

33 programs whose memory traces are used in the experiments.

| Suite | Programs | Why |
|-------|----------|-----|
| [Embench-IoT](https://github.com/embench/embench-iot) | 19 real embedded programs (crc32, aes, sha256, jpeg, sort, ...) | realistic embedded code, small working sets |
| `kernels/` | 14 kernels written for this project | each one stresses a typical memory behaviour |

| Kernel | Memory behaviour |
|--------|------------------|
| `matmul_naive` / `matmul_tiled` | strided column reads vs. cache-friendly tiles |
| `stream_scan` | pure streaming, no reuse |
| `hot_plus_scan` | small hot table + long one-time scan (LRU's weak point) |
| `cyclic_thrash` | loop over a working set slightly larger than the cache |
| `hash_random` | uniform random accesses |
| `zipf_lookup` | skewed popularity (few very hot items) |
| `list_chase` | pointer chasing through shuffled nodes |
| `bfs_graph` | irregular graph traversal (CSR) |
| `quicksort` | divide and conquer, shrinking working set |
| `stencil2d` | regular sweeps reusing neighbouring rows |
| `binary_search` | hot top of the search tree, cold leaves |
| `lz_compress` | sequential input + random hash table + back-references |
| `histogram` | streaming input + random updates |

## Collecting the traces

```sh
sudo apt install valgrind zlib1g-dev
workloads/collect_traces.sh traces      # about 7 minutes, about 120 MB
```

Only the Region Of Interest (between `start_trigger()` and `stop_trigger()`) is recorded,
so program start-up and input generation are not part of the traces.
The traces are not stored in git; the script recreates them exactly (all inputs are deterministic).

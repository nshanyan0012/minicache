#!/usr/bin/env bash
# Runs every trace through every cache configuration and policy.
#
#   experiments/run_sweep.sh TRACES_DIR [OUTPUT_CSV]     (default: results/sweep.csv)
#   WINDOW=100000 experiments/run_sweep.sh TRACES_DIR results/sweep_windows.csv
#
# Configurations: 64-byte lines, sizes 1K..256K, 2/4/8/16 ways (see src/sweep.cpp).
# Programs run in parallel on all CPU cores. Needs a Release build in build/.

set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TRACES="${1:?usage: run_sweep.sh TRACES_DIR [OUTPUT_CSV]}"
OUT="${2:-$ROOT/results/sweep.csv}"
SWEEP="${SWEEP:-$ROOT/build/sweep}"
WINDOW="${WINDOW:-0}"
POLICIES="${POLICIES:-}"   # e.g. POLICIES=duel:lru+brrip,drrip (default: all base policies + opt)

[ -x "$SWEEP" ] || { echo "error: $SWEEP not found, build first (cmake --build build)" >&2; exit 1; }
mkdir -p "$(dirname "$OUT")"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

ls "$TRACES"/*.trace.gz | xargs -P "$(nproc)" -I{} sh -c '
    name=$(basename "{}" .trace.gz)
    "'"$SWEEP"'" --trace "{}" --no-header --window "'"$WINDOW"'" ${POLICIES:+--policies "'"$POLICIES"'"} > "'"$TMP"'/$name.csv"
    echo "done: $name"'

if [ "$WINDOW" = "0" ]; then
    echo "program,cache_size,line_size,ways,sets,policy,accesses,hits,misses,instructions,bits_per_set,total_bits,realizable" > "$OUT"
else
    echo "program,cache_size,line_size,ways,sets,policy,window,hits,misses" > "$OUT"
fi
cat "$TMP"/*.csv >> "$OUT"
echo "Wrote $(($(wc -l < "$OUT") - 1)) rows to $OUT"

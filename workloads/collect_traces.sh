#!/usr/bin/env bash
# Builds the workloads and records their memory traces with Valgrind (lackey).
#
#   workloads/collect_traces.sh [OUTPUT_DIR]        (default: traces/)
#
# Workloads:
#   - Embench-IoT (https://github.com/embench/embench-iot): 19 small embedded programs
#   - workloads/kernels/*.c: our kernels with typical memory behaviours
#
# Only the Region Of Interest is kept: accesses from the first execution of
# start_trigger() until the first execution of stop_trigger(). Programs are linked
# statically (no ASLR), so the addresses from `nm` match the trace.
#
# Output: OUTPUT_DIR/<suite>-<name>.trace.gz and OUTPUT_DIR/manifest.csv
# Needs: gcc, valgrind, git, gzip, awk.

set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
OUT="$(mkdir -p "${1:-traces}" && cd "${1:-traces}" && pwd)"
BUILD="$ROOT/build"
EMBENCH="$ROOT/.embench-iot"
EMBENCH_COMMIT="${EMBENCH_COMMIT:-}"   # set to pin a specific Embench commit

for tool in gcc valgrind git gzip awk nm; do
    command -v "$tool" >/dev/null || { echo "error: '$tool' is not installed" >&2; exit 1; }
done

mkdir -p "$BUILD"

# ---------------- build ----------------

if [ ! -d "$EMBENCH" ]; then
    git clone -q https://github.com/embench/embench-iot.git "$EMBENCH"
    [ -n "$EMBENCH_COMMIT" ] && git -C "$EMBENCH" checkout -q "$EMBENCH_COMMIT"
fi

cat > "$BUILD/boardsupport.c" <<'EOF'
/* Native board support for Embench: nothing to initialise, empty triggers. */
#include "support.h"
void initialise_board(void) {}
__attribute__((noinline, used)) void start_trigger(void) { __asm__ volatile(""); }
__attribute__((noinline, used)) void stop_trigger(void) { __asm__ volatile(""); }
EOF

CFLAGS="-O2 -static -fno-pie -no-pie"
programs=()

for dir in "$EMBENCH"/src/*/; do
    name="embench-$(basename "$dir")"
    gcc $CFLAGS -w -DGLOBAL_SCALE_FACTOR=1 -DCPU_MHZ=1 -DWARMUP_HEAT=0 \
        -I"$EMBENCH/support" -I"$dir" "$dir"*.c "$EMBENCH/support/main.c" \
        "$EMBENCH/support/beebsc.c" "$BUILD/boardsupport.c" -lm -o "$BUILD/$name"
    programs+=("$name")
done

for src in "$ROOT"/kernels/*.c; do
    name="kernel-$(basename "$src" .c)"
    gcc $CFLAGS -Wall -Wextra -o "$BUILD/$name" "$src"
    programs+=("$name")
done

# ---------------- trace ----------------

echo "name,suite,data_accesses,instructions" > "$OUT/manifest.csv"

for name in "${programs[@]}"; do
    bin="$BUILD/$name"
    start=$(nm "$bin" | awk '$3 == "start_trigger" { sub(/^0+/, "", $1); print $1 }')
    stop=$(nm "$bin" | awk '$3 == "stop_trigger" { sub(/^0+/, "", $1); print $1 }')
    if [ -z "$start" ] || [ -z "$stop" ]; then
        echo "error: $name has no start_trigger/stop_trigger" >&2; exit 1
    fi

    printf '%-28s ' "$name"
    # lackey writes the trace to fd 9; the program's own output is discarded.
    # awk stops reading at stop_trigger, so valgrind may die of SIGPIPE: ignore that.
    ( valgrind --tool=lackey --trace-mem=yes --log-fd=9 "$bin" 9>&1 >/dev/null 2>/dev/null || true ) \
      | awk -v start="$start" -v stop="$stop" '
            /^I/ {
                split($2, f, ","); a = f[1]; sub(/^0+/, "", a)
                if (!on && a == start) on = 1
                else if (on && a == stop) exit
            }
            on && /^( [LSM]|I )/ { print }' \
      | gzip -6 > "$OUT/$name.trace.gz"

    counts=$(gzip -dc "$OUT/$name.trace.gz" | awk '/^I/ { i++ } /^ [LSM]/ { d++ } END { printf "%d,%d", d, i }')
    if [ "${counts%%,*}" = "0" ]; then
        echo "error: empty trace for $name (ROI markers not reached?)" >&2; exit 1
    fi
    echo "$counts" | awk -F, '{ printf "%10d data accesses, %10d instructions\n", $1, $2 }'
    echo "$name,${name%%-*},$counts" >> "$OUT/manifest.csv"
done

echo "Traces written to $OUT"

#!/usr/bin/env bash
# Hardware part of the thesis: verify the Verilog against the C++ model,
# synthesize with Yosys (iCE40 and Xilinx 7-series) and time with nextpnr-ice40.
#
#   hw/run_hw.sh [OUT_DIR]      (default: results/)
#
# Needs: g++, iverilog, yosys, nextpnr-ice40 (Ubuntu: sudo apt install iverilog yosys nextpnr-ice40)
set -euo pipefail
HW="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HW/.." && pwd)"
OUT="${1:-$ROOT/results}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$OUT/tables"
RTL=("$HW"/rtl/*.v)

echo "== 1. Verification against the C++ model"
g++ -O2 -std=c++17 -I"$ROOT/include" "$HW/tb/gen_vectors.cpp" "$ROOT/src/Policies.cpp" -o "$TMP/gen"
LOG="$OUT/hw_verification.txt"
: > "$LOG"
kinds=(lru plru fifo random srrip brrip)
for k in 0 1 2 3 4 5; do
    for wl in "4 2" "8 3" "16 4"; do
        set -- $wl
        "$TMP/gen" "${kinds[$k]}" "$1" 20000 7 > "$TMP/v.txt"
        iverilog -g2005 -o "$TMP/tb" -P tb_policy.KIND=$k -P tb_policy.WAYS=$1 -P tb_policy.W=$2 \
            -P "tb_policy.VECTORS=\"$TMP/v.txt\"" "$HW/tb/tb_policy.v" "${RTL[@]}"
        vvp -n "$TMP/tb" | grep "operations" | sed "s/^/${kinds[$k]}: /" | tee -a "$LOG"
    done
done
"$TMP/gen" selector 3 6000 11 > "$TMP/v.txt"
iverilog -g2005 -o "$TMP/tb" -P "tb_selector.VECTORS=\"$TMP/v.txt\"" "$HW/tb/tb_selector.v" "${RTL[@]}"
vvp -n "$TMP/tb" | grep "accesses" | tee -a "$LOG"
for d in 0 1; do
    [ "$d" = 0 ] && mode=shadow || mode=shadowd
    "$TMP/gen" "$mode" 8 24000 3 > "$TMP/v.txt"
    iverilog -g2005 -o "$TMP/tb" -P tb_shadow.DELAY=$d -P "tb_shadow.VECTORS=\"$TMP/v.txt\"" "$HW/tb/tb_shadow.v" "${RTL[@]}"
    vvp -n "$TMP/tb" | grep "accesses" | tee -a "$LOG"
done
if grep -qE "[1-9][0-9]* (victim and [0-9]+ selection )?mismatches|[1-9][0-9]* selection mismatches" "$LOG"; then
    echo "VERIFICATION FAILED" >&2; exit 1
fi

echo "== 2. Synthesis (logic only; per-set state is in RAM and counted separately)"
CSV="$OUT/tables/hw_synthesis.csv"
echo "unit,ice40_lut4,ice40_ff,ice40_carry,xc7_lut,xc7_ff,xc7_carry4" > "$CSV"
for spec in unit_lru unit_plru unit_fifo unit_random unit_srrip unit_brrip unit_drrip \
            unit_shadow3:0 unit_shadow3:1; do
    top=${spec%%:*}; ch=""; name=$top
    if [ "$spec" != "$top" ]; then
        ch="chparam -set DELAY ${spec##*:} $top;"
        [ "${spec##*:}" = 1 ] && name=unit_shadow3_pipelined || name=unit_shadow3_same_cycle
    fi
    yosys -q -p "read_verilog ${RTL[*]}; $ch synth_ice40 -top $top; tee -q -o $TMP/i.txt stat" >/dev/null
    yosys -q -p "read_verilog ${RTL[*]}; $ch synth_xilinx -flatten -family xc7 -top $top; tee -q -o $TMP/x.txt stat" >/dev/null
    ice=$(awk '/SB_LUT4/{l=$2} /SB_DFF/{f+=$2} /SB_CARRY/{c=$2} END{printf "%d,%d,%d", l, f, c}' "$TMP/i.txt")
    xc=$(awk '$1 ~ /^LUT[1-6]$/{l+=$2} $1 ~ /^FD/{f+=$2} $1=="CARRY4"{c+=$2} END{printf "%d,%d,%d", l, f, c}' "$TMP/x.txt")
    echo "$name,$ice,$xc" | tee -a "$CSV"
done

echo "== 3. Timing on iCE40 HX8K (nextpnr), state of one set in registers"
TCSV="$OUT/tables/hw_fmax.csv"
echo "design,fmax_mhz" > "$TCSV"
for d in "lru:fmax_core:KIND:0" "plru:fmax_core:KIND:1" "srrip:fmax_core:KIND:2" "brrip:fmax_core:KIND:3" \
         "shadow3_same_cycle:fmax_shadow3:DELAY:0" "shadow3_pipelined:fmax_shadow3:DELAY:1"; do
    IFS=: read -r name top pname pval <<< "$d"
    chparam="chparam -set $pname $pval $top;"
    yosys -q -p "read_verilog ${RTL[*]}; $chparam synth_ice40 -top $top -json $TMP/$name.json" >/dev/null
    nextpnr-ice40 --hx8k --package ct256 --json "$TMP/$name.json" --pcf-allow-unconstrained \
        --freq 50 --seed 1 2> "$TMP/pnr.txt" >/dev/null || true
    f=$(grep "Max frequency for clock" "$TMP/pnr.txt" | tail -1 | sed -E 's/.*: ([0-9.]+) MHz.*/\1/')
    echo "$name,${f:-NA}" | tee -a "$TCSV"
done
echo "Done: $LOG, $CSV, $TCSV"

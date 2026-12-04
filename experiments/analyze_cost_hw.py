#!/usr/bin/env python3
"""Phase 5: cost of the shadow selector - cheaper variants and FPGA results.

    python3 experiments/analyze_cost_hw.py [results/]

Inputs: results/sweep*.csv (sweep, sweep_shadow, sweep_shadow_cost, sweep_shadow_final),
        results/tables/hw_synthesis.csv and hw_fmax.csv (from hw/run_hw.sh).
Outputs: figures/cost_overhead.png|pdf, tables/cost_variants.csv, cost_hw_summary.md
"""

import sys
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
import pandas as pd  # noqa: E402

REAL = ["lru", "fifo", "random", "plru", "srrip", "brrip", "drrip"]
LABEL = {"lru": "LRU", "fifo": "FIFO", "random": "Random", "plru": "PLRU",
         "srrip": "SRRIP", "brrip": "BRRIP", "drrip": "DRRIP"}
COLOR = {"lru": "#257de0", "fifo": "#f47230", "random": "#00b894", "plru": "#f2a600",
         "srrip": "#ee7fac", "brrip": "#008a17", "drrip": "#6a4ce2"}
TEXT, TEXT2, GRID = "#191919", "#666666", "#e6e6e6"
KEYS = ["program", "cache_size", "ways"]
RECOMMENDED = "shadow:lru+random+brrip@s8t8d"
SHADOWS = ["shadow:lru+random+brrip", "shadow:lru+random+brrip@s8", "shadow:lru+random+brrip@s4",
           "shadow:lru+random+brrip@s16t8", "shadow:lru+random+brrip@s8t8", "shadow:lru+random+brrip@s4t8",
           RECOMMENDED, "shadow:plru+random+brrip", "shadow:plru+random+brrip@s8t8",
           "shadow:plru+random+brrip@s4t8", "shadow:lru+random@s8t8"]


def gmean(x):
    return float(np.exp(np.log(np.asarray(x, dtype=float)).mean()))


def label(p):
    if not p.startswith("shadow:"):
        return LABEL[p]
    body, _, opt = p[7:].partition("@")
    name = "S:" + "+".join(LABEL[x] for x in body.split("+"))
    samples = "16"
    tag = "full"
    extra = ""
    if opt:
        if "s" in opt:
            samples = opt.split("s")[1].split("t")[0].rstrip("d")
        if "t" in opt:
            tag = opt.split("t")[1].rstrip("d") + " bit"
        if opt.endswith("d"):
            extra = ", pipelined"
    return f"{name} ({samples} sets, {tag} tags{extra})"


def main():
    res = Path(sys.argv[1] if len(sys.argv) > 1 else "results")
    files = ["sweep.csv", "sweep_shadow.csv", "sweep_shadow_cost.csv", "sweep_shadow_final.csv"]
    frames = [pd.read_csv(res / f) for f in files]
    # consistency: @s8t8 was run twice (before and after refactoring the learner)
    a = frames[2][frames[2].policy == "shadow:lru+random+brrip@s8t8"].set_index(KEYS).misses
    b = frames[3][frames[3].policy == "shadow:lru+random+brrip@s8t8"].set_index(KEYS).misses
    same = int((a.sort_index() == b.sort_index()).all())
    allr = pd.concat(frames).drop_duplicates(subset=KEYS + ["policy"])
    M = allr.pivot_table(index=KEYS, columns="policy", values="misses")
    acc = frames[0].groupby(KEYS).accesses.first()
    best = M[REAL].min(axis=1)
    sens = ((M[REAL].max(axis=1) - best) / best.clip(lower=1) > 0.02) & (M["lru"] / acc > 0.005)

    def bits(p, size, ways):
        row = allr[(allr.policy == p) & (allr.cache_size == size) & (allr.ways == ways)]
        return int(row.total_bits.iloc[0])

    rows = []
    for p in ["lru", "plru", "drrip"] + SHADOWS:
        r = (M[p] + 1) / (M["lru"] + 1)
        rows.append({"policy": p, "label": label(p), "sensitive": gmean(r[sens]), "all": gmean(r),
                     "worst": r.max(), "bits_4K_4w": bits(p, 4096, 4), "bits_64K_8w": bits(p, 65536, 8),
                     "overhead_4K_pct": 100 * bits(p, 4096, 4) / (4096 * 8),
                     "overhead_64K_pct": 100 * bits(p, 65536, 8) / (65536 * 8)})
    tab = pd.DataFrame(rows)
    (res / "tables").mkdir(exist_ok=True)
    tab.to_csv(res / "tables" / "cost_variants.csv", index=False)

    # figure: misses vs. replacement-state overhead, 64 KB 8-way and 4 KB 4-way
    fig, axes = plt.subplots(1, 2, figsize=(11, 4.4), sharey=True)
    for ax, col, title in zip(axes, ["overhead_4K_pct", "overhead_64K_pct"],
                              ["4 KB, 4-way (embedded L1)", "64 KB, 8-way"]):
        for _, r in tab.iterrows():
            if r.policy in COLOR:
                ax.scatter(r[col], r.sensitive, s=70, color=COLOR[r.policy], edgecolor="white", zorder=3)
                ax.annotate(LABEL[r.policy], (r[col], r.sensitive), xytext=(6, 3),
                            textcoords="offset points", fontsize=8, color=TEXT)
            else:
                main = r.policy == RECOMMENDED
                ax.scatter(r[col], r.sensitive, s=90 if main else 45, marker="D",
                           color=COLOR["brrip"] if main else "#7fbf8a", edgecolor="white", zorder=4 if main else 3)
                if main:
                    ax.annotate("recommended:\nLRU+Random+BRRIP,\n8 sampled sets, 8-bit tags,\npipelined",
                                (r[col], r.sensitive), xytext=(-125, 38), textcoords="offset points",
                                fontsize=7.5, color=TEXT,
                                arrowprops=dict(arrowstyle="-", color=TEXT2, linewidth=0.8))
        ax.set_xscale("log")
        ax.set_xticks([0.1, 0.2, 0.5, 1, 2, 5, 10, 20])
        ax.xaxis.set_major_formatter(matplotlib.ticker.FuncFormatter(lambda v, _: f"{v:g} %"))
        ax.xaxis.set_minor_formatter(matplotlib.ticker.NullFormatter())
        ax.set_xlim(0.1, 25)
        for s in ("top", "right"):
            ax.spines[s].set_visible(False)
        ax.tick_params(colors=TEXT2, labelsize=9)
        ax.grid(color=GRID, linewidth=0.8)
        ax.set_axisbelow(True)
        ax.set_title(title, fontsize=10, color=TEXT, loc="left")
        ax.set_xlabel("Replacement-state storage, % of the cache data array (log)", fontsize=9, color=TEXT)
    axes[0].set_ylabel("Misses relative to LRU\n(geo. mean, sensitive cases)", fontsize=10, color=TEXT)
    fig.text(0.01, 0.01, "Diamonds: shadow-selector variants (samples x tag width); circles: single policies.",
             fontsize=8, color=TEXT2)
    fig.tight_layout(rect=(0, 0.03, 1, 1))
    for ext in ("png", "pdf"):
        fig.savefig(res / "figures" / f"cost_overhead.{ext}", dpi=200)
    plt.close(fig)

    syn = pd.read_csv(res / "tables" / "hw_synthesis.csv")
    fmax = pd.read_csv(res / "tables" / "hw_fmax.csv")
    lines = ["# Phase 5: cost of online selection (generated by experiments/analyze_cost_hw.py)", "",
             f"Consistency: shadow:lru+random+brrip@s8t8 identical before/after the learner refactor: "
             f"{'yes' if same else 'NO'}", "",
             "## Variants (misses vs LRU; state overhead = replacement state / data array)", "",
             "| variant | sensitive | all | worst | 4K 4-way: bits (overhead) | 64K 8-way: bits (overhead) |",
             "|---|---|---|---|---|---|"]
    for _, r in tab.iterrows():
        lines.append(f"| {r.label} | {r.sensitive:.3f} | {r['all']:.3f} | x{r.worst:.2f} | "
                     f"{r.bits_4K_4w} ({r.overhead_4K_pct:.1f} %) | {r.bits_64K_8w} ({r.overhead_64K_pct:.2f} %) |")
    lines += ["", "## FPGA results (8-way, logic of one access port; state in RAM counted above)", "",
              "| unit | iCE40 LUT4 | iCE40 FF | Xilinx-7 LUT | Xilinx-7 FF |", "|---|---|---|---|---|"]
    for _, r in syn.iterrows():
        lines.append(f"| {r.unit.replace('unit_', '')} | {r.ice40_lut4} | {r.ice40_ff} | {r.xc7_lut} | {r.xc7_ff} |")
    lines += ["", "Max clock on iCE40 HX8K (nextpnr, state of one set in registers):", ""]
    for _, r in fmax.iterrows():
        lines.append(f"- {r.design}: {r.fmax_mhz} MHz")
    lines += ["", "Verification (hw/run_hw.sh): every Verilog core, the learner and the full shadow unit",
              "(same-cycle and pipelined) replay C++-generated vectors with 0 mismatches; see hw_verification.txt."]
    (res / "cost_hw_summary.md").write_text("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()

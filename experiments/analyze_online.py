#!/usr/bin/env python3
"""Online selection: N-policy set dueling ("duel:a+b+c") and the shadow-tag
selector ("shadow:a+b+c") vs. baselines and oracles.

    python3 experiments/analyze_online.py [results/]

Inputs: results/sweep.csv (base policies + OPT), results/sweep_duel.csv (duel menus),
        results/sweep_shadow.csv (shadow menus, optional).
Outputs: figures/online_*.png|pdf, tables/online_*.csv, online_summary.md

All numbers: misses relative to LRU, geometric mean over cases (program x size x ways);
"sensitive" cases as defined in RQ1 (policies differ by > 2 %, LRU miss rate > 0.5 %).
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
         "srrip": "SRRIP", "brrip": "BRRIP", "drrip": "DRRIP", "opt": "OPT"}
COLOR = {"lru": "#257de0", "fifo": "#f47230", "random": "#00b894", "plru": "#f2a600",
         "srrip": "#ee7fac", "brrip": "#008a17", "drrip": "#6a4ce2", "opt": "#191919"}
TEXT, TEXT2, GRID = "#191919", "#666666", "#e6e6e6"
KEYS = ["program", "cache_size", "ways"]
MAIN_MENU = "shadow:lru+random+brrip"
HYBRID_FROM = "duel:lru+random+brrip"  # leader-set dueling only with >= 32 sets, else LRU


def gmean(x):
    x = np.asarray(x, dtype=float)
    return float(np.exp(np.log(x).mean()))


def menu_parts(name):
    return name.split(":", 1)[1].split("+")


def menu_label(name):
    if ":" not in name:
        return LABEL.get(name, name)
    kind = "Duel" if name.startswith("duel:") else "Shadow"
    parts = menu_parts(name)
    return f"{kind} " + ("+".join(LABEL[p] for p in parts) if len(parts) < 7 else "all 7")


def style(ax, ylabel=None, xlabel=None):
    for s in ("top", "right"):
        ax.spines[s].set_visible(False)
    for s in ("left", "bottom"):
        ax.spines[s].set_color(TEXT2)
    ax.tick_params(colors=TEXT2, labelsize=9)
    ax.grid(axis="y", color=GRID, linewidth=0.8)
    ax.set_axisbelow(True)
    if ylabel:
        ax.set_ylabel(ylabel, color=TEXT, fontsize=10)
    if xlabel:
        ax.set_xlabel(xlabel, color=TEXT, fontsize=10)


def save(fig, out, name):
    fig.tight_layout()
    for ext in ("png", "pdf"):
        fig.savefig(out / "figures" / f"online_{name}.{ext}", dpi=200)
    plt.close(fig)


def main():
    res = Path(sys.argv[1] if len(sys.argv) > 1 else "results")
    (res / "figures").mkdir(parents=True, exist_ok=True)
    (res / "tables").mkdir(parents=True, exist_ok=True)

    base = pd.read_csv(res / "sweep.csv")
    extra = [pd.read_csv(f) for f in (res / "sweep_duel.csv", res / "sweep_shadow.csv") if f.exists()]
    menus = list(dict.fromkeys(pd.concat(extra).policy))
    allrows = pd.concat([base] + extra)
    M = allrows.pivot_table(index=KEYS, columns="policy", values="misses")
    bits = allrows[allrows.ways == 8].groupby("policy").agg(bits=("bits_per_set", "first"),
                                                            global_bits=("total_bits", "first"))
    acc = base.groupby(KEYS).accesses.first()

    best = M[REAL].min(axis=1)
    sens = ((M[REAL].max(axis=1) - best) / best.clip(lower=1) > 0.02) & (M["lru"] / acc > 0.005)

    cols = {}
    for p in ["lru", "plru", "drrip"]:
        cols[LABEL[p]] = M[p]
    # best single policy per config: with hindsight, and leave-one-program-out (fair)
    rel = (M[REAL] + 1).div(M["lru"] + 1, axis=0)
    hind = rel.groupby(level=["cache_size", "ways"]).apply(lambda g: g.apply(gmean).idxmin())
    cols["Best single (hindsight)"] = pd.Series(
        [M.loc[i, hind[(i[1], i[2])]] for i in M.index], index=M.index)
    lopo = []
    for i in M.index:
        others = rel[rel.index.get_level_values("program") != i[0]].xs((i[1], i[2]), level=["cache_size", "ways"])
        lopo.append(M.loc[i, others.apply(gmean).idxmin()])
    cols["Best single (LOPO)"] = pd.Series(lopo, index=M.index)
    for m in menus:
        cols[menu_label(m)] = M[m]
    sets = (M.index.get_level_values("cache_size") // 64) // M.index.get_level_values("ways")
    cols[menu_label(HYBRID_FROM) + " (>= 32 sets, else LRU)"] = pd.Series(
        np.where(sets >= 32, M[HYBRID_FROM], M["lru"]), index=M.index)
    cols["Oracle (best of 7 per program)"] = best
    main_parts = menu_parts(MAIN_MENU)
    cols["Oracle of " + "+".join(LABEL[p] for p in main_parts)] = M[main_parts].min(axis=1)
    cols["OPT"] = M["opt"]
    cases = pd.DataFrame(cols)
    cases.to_csv(res / "tables" / "online_cases.csv")

    relc = (cases + 1).div(cases["LRU"] + 1, axis=0)
    summ = pd.DataFrame({"all": relc.apply(gmean), "sensitive": relc[sens].apply(gmean),
                         "worst_vs_lru": relc.max(),
                         "cases_over_5pct_worse_than_lru": (relc > 1.05).sum()})
    summ.to_csv(res / "tables" / "online_summary.csv")

    # how much of each menu's own oracle does dueling reach?
    eff = []
    for m in menus:
        parts = menu_parts(m)
        orc = M[parts].min(axis=1)
        r_d = gmean(((M[m] + 1) / (M["lru"] + 1))[sens])
        r_o = gmean(((orc + 1) / (M["lru"] + 1))[sens])
        eff.append({"menu": menu_label(m), "duel": r_d, "menu_oracle": r_o,
                    "captured": (1 - r_d) / (1 - r_o) if r_o < 1 else np.nan,
                    "bits_per_set_8way": int(bits.loc[m, "bits"]),
                    "beats_program_oracle_cases": int((M[m] < orc * 0.99).sum())})
    eff = pd.DataFrame(eff)
    eff.to_csv(res / "tables" / "online_menu_efficiency.csv", index=False)

    # ---- figures ---------------------------------------------------------
    order = ["PLRU", "DRRIP", "Best single (LOPO)"] + [menu_label(m) for m in menus] + \
            [menu_label(HYBRID_FROM) + " (>= 32 sets, else LRU)", "Oracle (best of 7 per program)", "OPT"]
    vals = 1 - summ.loc[order, "sensitive"]
    fig, ax = plt.subplots(figsize=(8.2, 6.6))
    colors = []
    for name in order:
        if name == menu_label(MAIN_MENU):
            colors.append(COLOR["brrip"])
        elif name.startswith("Shadow"):
            colors.append("#7fbf8a")
        elif name.startswith("Duel"):
            colors.append("#b9b0ee")
        elif name == "PLRU":
            colors.append(COLOR["plru"])
        elif name == "DRRIP":
            colors.append(COLOR["drrip"])
        elif name == "OPT":
            colors.append(COLOR["opt"])
        else:
            colors.append("#9c9c9c")
    ax.barh(range(len(order)), vals.to_numpy(), color=colors, height=0.62, edgecolor="white")
    for i, v in enumerate(vals.to_numpy()):
        ax.text(max(v, 0) + 0.004, i, f"{100 * v:.1f} %", va="center", fontsize=8.5, color=TEXT)
    ax.set_yticks(range(len(order)), order, fontsize=9)
    ax.invert_yaxis()
    ax.axvline(0, color=TEXT2, linewidth=1)
    ax.xaxis.set_major_formatter(matplotlib.ticker.PercentFormatter(1.0))
    style(ax, None, f"Miss reduction vs. LRU (geo. mean, sensitive cases, n={int(sens.sum())})")
    ax.grid(axis="x", color=GRID)
    ax.grid(axis="y", visible=False)
    save(fig, res, "comparison")

    # cost vs misses (8-way, sensitive)
    s8 = sens & (M.index.get_level_values("ways") == 8)
    pts = []
    for p in REAL + menus:
        pts.append({"name": menu_label(p), "bits": int(bits.loc[p, "bits"]),
                    "ratio": gmean(((M[p] + 1) / (M["lru"] + 1))[s8]), "duel": ":" in p,
                    "total_bits_64K": int(allrows[(allrows.policy == p) & (allrows.cache_size == 65536) &
                                                  (allrows.ways == 8)].total_bits.iloc[0])})
    pts = pd.DataFrame(pts)
    pts.to_csv(res / "tables" / "online_cost_vs_misses_8way.csv", index=False)
    fig, ax = plt.subplots(figsize=(7.5, 4.6))
    srt = pts.sort_values(["bits", "ratio"])
    fx, fy, b = [], [], np.inf
    for _, r in srt.iterrows():
        if r.ratio < b:
            b = r.ratio
            fx.append(r.bits)
            fy.append(r.ratio)
    ax.step(fx, fy, where="post", color=TEXT2, linewidth=1, linestyle=":", label="Pareto front")
    for _, r in pts.iterrows():
        base_name = next((p for p in REAL if LABEL[p] == r["name"]), None)
        if base_name:
            col, mk = COLOR[base_name], "o"
        elif r["name"] == menu_label(MAIN_MENU):
            col, mk = COLOR["brrip"], "D"
        elif r["name"].startswith("Shadow"):
            col, mk = "#7fbf8a", "D"
        else:
            col, mk = "#b9b0ee", "s"
        ax.scatter(r.bits, r.ratio, s=65, marker=mk, color=col, edgecolor="white", linewidth=1.2, zorder=3)
        ax.annotate(r["name"].replace("Duel ", "D:").replace("Shadow ", "S:"), (r.bits, r.ratio),
                    textcoords="offset points", xytext=(6, 3), fontsize=7, color=TEXT)
    style(ax, "Misses relative to LRU (geo. mean)", "Replacement metadata per set (bits), 8-way")
    ax.set_title(f"Sensitive 8-way cases (n={int(s8.sum())}); circles = single policies, squares = "
                 "leader-set duel (D:), diamonds = shadow selector (S:). x = bits in every set only",
                 fontsize=8, color=TEXT2, loc="left")
    ax.legend(fontsize=8, frameon=False, loc="upper right")
    save(fig, res, "cost_vs_misses")

    # by cache size, 8-way, sensitive cases
    by = []
    for size, g in relc[sens].groupby(level="cache_size"):
        g8 = g[g.index.get_level_values("ways") == 8]
        if len(g8) == 0:
            continue
        by.append({"size": size, **{c: gmean(g8[c]) for c in
                                    ["DRRIP", "Duel LRU+Random+BRRIP", "Best single (LOPO)", menu_label(MAIN_MENU),
                                     "Oracle (best of 7 per program)", "OPT"]}, "n": len(g8)})
    by = pd.DataFrame(by)
    by.to_csv(res / "tables" / "online_by_size.csv", index=False)
    fig, ax = plt.subplots(figsize=(7.5, 3.9))
    x = np.arange(len(by))
    ax.axhline(1.0, color=COLOR["lru"], linewidth=2, label="LRU")
    ax.plot(x, by["DRRIP"], color=COLOR["drrip"], marker="o", linewidth=2, label="DRRIP (2-policy duel)")
    ax.plot(x, by["Duel LRU+Random+BRRIP"], color="#b9b0ee", marker="s", linewidth=2,
            label="Duel LRU+Random+BRRIP (leader sets)")
    ax.plot(x, by["Best single (LOPO)"], color="#9c9c9c", marker="s", linewidth=2, label="Best single policy (LOPO)")
    ax.plot(x, by[menu_label(MAIN_MENU)], color=COLOR["brrip"], marker="D", linewidth=2.2,
            label=menu_label(MAIN_MENU) + " (shadow tags)")
    ax.plot(x, by["Oracle (best of 7 per program)"], color=TEXT, linestyle="--", linewidth=1.5,
            label="Oracle per program")
    ax.set_xticks(x, [f"{s // 1024}K\n(n={n})" for s, n in zip(by["size"], by["n"])])
    style(ax, "Misses relative to LRU (geo. mean)", "Cache size, 8-way (sensitive cases)")
    ax.legend(fontsize=8, frameon=False, ncol=2)
    save(fig, res, "by_size")

    lines = ["# Online selection with N-policy set dueling (generated by experiments/analyze_online.py)", "",
             f"Cases: {len(M)}; sensitive: {int(sens.sum())}", "",
             "| method | all | sensitive | worst vs LRU | cases > 5 % worse than LRU |", "|---|---|---|---|---|"]
    for name, r in summ.iterrows():
        lines.append(f"| {name} | {r['all']:.3f} | {r['sensitive']:.3f} | x{r.worst_vs_lru:.2f} | "
                     f"{int(r.cases_over_5pct_worse_than_lru)} |")
    lines += ["", "## Menus: online selector vs. the menu's own oracle (sensitive)", "",
              "| menu | online | menu oracle | share of oracle gain | bits/set (8-way) | cases where online beats the per-program oracle by > 1 % |",
              "|---|---|---|---|---|---|"]
    for _, r in eff.iterrows():
        lines.append(f"| {r.menu} | {r.duel:.3f} | {r.menu_oracle:.3f} | {100 * r.captured:.0f} % | "
                     f"{r.bits_per_set_8way} | {r.beats_program_oracle_cases} |")
    lines += ["", "## Total replacement-state cost, 64 KB 8-way cache (128 sets), bits", ""]
    for _, r in pts.iterrows():
        lines.append(f"- {r['name']}: {r.total_bits_64K} bits ({r.total_bits_64K / 8 / 1024:.2f} KiB)")
    (res / "online_summary.md").write_text("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()

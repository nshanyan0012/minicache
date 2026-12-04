#!/usr/bin/env python3
"""RQ1: how much do replacement policies differ, and how far are they from OPT?

    python3 experiments/analyze_rq1.py [results/sweep.csv] [results/]

Reads the sweep CSV (experiments/run_sweep.sh) and writes:
    figures/rq1_*.png|pdf       figures for the thesis
    tables/rq1_*.csv            the numbers behind them
    rq1_summary.md              key numbers in text form

Conventions
    - A "case" is one (program, cache size, associativity).
    - Policies are compared by misses relative to LRU (lower is better);
      averages over cases are geometric means, as usual in architecture papers.
    - A case is "sensitive" if the realizable policies differ by more than 2 % in
      misses and LRU's miss rate is above 0.5 %; elsewhere the choice hardly matters.
    - Ties: every policy within 0.1 % of the best miss count counts as a winner
      (each gets an equal share of the win).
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
# Fixed colour per policy (categorical palette, fixed order: colour follows the policy).
COLOR = {"lru": "#257de0", "fifo": "#f47230", "random": "#00b894", "plru": "#f2a600",
         "srrip": "#ee7fac", "brrip": "#008a17", "drrip": "#6a4ce2", "opt": "#191919"}
TEXT, TEXT2, GRID = "#191919", "#666666", "#e6e6e6"
KEYS = ["program", "cache_size", "ways"]
SENSITIVE_SPREAD = 0.02
SENSITIVE_MISSRATE = 0.005
TIE = 0.001


def gmean(x):
    x = np.asarray(x, dtype=float)
    return float(np.exp(np.log(x).mean()))


def size_label(b):
    return f"{b // 1024}K"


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
        fig.savefig(out / "figures" / f"rq1_{name}.{ext}", dpi=200)
    plt.close(fig)


def load(csv):
    df = pd.read_csv(csv)
    misses = df.pivot_table(index=KEYS, columns="policy", values="misses")
    info = df.groupby(KEYS).agg(accesses=("accesses", "first"),
                                instructions=("instructions", "first"))
    bits = df[df.ways == 8].groupby("policy").bits_per_set.first()
    return misses[REAL + ["opt"]], info, bits


def analyse(misses, info):
    ratio = misses.div(misses["lru"], axis=0)  # misses relative to LRU
    best = misses[REAL].min(axis=1)
    worst = misses[REAL].max(axis=1)
    sensitive = ((worst - best) / best > SENSITIVE_SPREAD) & \
                (misses["lru"] / info["accesses"] > SENSITIVE_MISSRATE)

    winners = misses[REAL].le(best * (1 + TIE), axis=0)
    share = winners.div(winners.sum(axis=1), axis=0)  # fractional wins
    return ratio, best, sensitive, share


def fig_wins(share, sensitive, out):
    s = share[sensitive].groupby(level="cache_size").sum()
    frac = s.div(s.sum(axis=1), axis=0)
    counts = sensitive.groupby(level="cache_size").sum()
    frac.to_csv(out / "tables" / "rq1_win_share_by_size.csv")

    fig, ax = plt.subplots(figsize=(7.5, 4.0))
    x = np.arange(len(frac))
    bottom = np.zeros(len(frac))
    for p in REAL:
        ax.bar(x, frac[p], bottom=bottom, width=0.62, color=COLOR[p], label=LABEL[p],
               edgecolor="white", linewidth=1.0)
        bottom += frac[p].to_numpy()
    ax.set_xticks(x, [f"{size_label(c)}\n(n={counts[c]})" for c in frac.index])
    ax.set_ylim(0, 1)
    ax.yaxis.set_major_formatter(matplotlib.ticker.PercentFormatter(1.0))
    style(ax, "Share of wins", "Cache size (n = sensitive cases)")
    ax.legend(ncol=7, fontsize=8, frameon=False, loc="upper center", bbox_to_anchor=(0.5, 1.12))
    save(fig, out, "wins_by_size")
    return frac


def fig_gap(misses, sensitive, out):
    m = misses[sensitive]
    gap = m[REAL].div(m["opt"], axis=0) - 1.0
    gap.describe().T.to_csv(out / "tables" / "rq1_gap_to_opt.csv")

    fig, ax = plt.subplots(figsize=(7.5, 3.8))
    data = [100 * gap[p].to_numpy() for p in REAL]
    bp = ax.boxplot(data, widths=0.5, patch_artist=True, showfliers=False,
                    medianprops=dict(color=TEXT, linewidth=1.5))
    for patch, p in zip(bp["boxes"], REAL):
        patch.set_facecolor(COLOR[p])
        patch.set_alpha(0.85)
        patch.set_edgecolor(TEXT2)
    for w in bp["whiskers"] + bp["caps"]:
        w.set_color(TEXT2)
    ax.set_xticks(range(1, len(REAL) + 1), [LABEL[p] for p in REAL])
    style(ax, "Extra misses vs. OPT (%)")
    ax.set_title(f"Sensitive cases only (n={int(sensitive.sum())}); whiskers 1.5 IQR, outliers hidden",
                 fontsize=9, color=TEXT2, loc="left")
    save(fig, out, "gap_to_opt")
    return gap


def headroom(ratio, best, misses, programs):
    rows = []
    sub_r = ratio[ratio.index.get_level_values("program").isin(programs)]
    sub_best = (best / misses["lru"])[sub_r.index]
    for (size, ways), g in sub_r.groupby(level=["cache_size", "ways"]):
        static = {p: gmean(g[p]) for p in REAL}
        best_static = min(static, key=static.get)
        rows.append(dict(cache_size=size, ways=ways, best_static=best_static,
                         best_static_ratio=static[best_static],
                         oracle_ratio=gmean(sub_best[g.index]),
                         opt_ratio=gmean(g["opt"])))
    return pd.DataFrame(rows)


def fig_headroom(ratio, best, misses, out):
    progs = ratio.index.get_level_values("program").unique()
    groups = {"All 33 programs": list(progs),
              "Kernels (14)": [p for p in progs if p.startswith("kernel-")],
              "Embench (19)": [p for p in progs if p.startswith("embench-")]}
    tables = {}
    fig, axes = plt.subplots(1, 3, figsize=(11, 3.8), sharey=True)
    for ax, (title, members) in zip(axes, groups.items()):
        h = headroom(ratio, best, misses, members)
        tables[title] = h
        h8 = h[h.ways == 8].sort_values("cache_size")
        x = np.arange(len(h8))
        ax.axhline(1.0, color=COLOR["lru"], linewidth=2, label="LRU (baseline)")
        ax.plot(x, h8.best_static_ratio, color=COLOR["plru"], marker="o", markersize=5, linewidth=2,
                label="Best single policy for all programs")
        ax.plot(x, h8.oracle_ratio, color=COLOR["drrip"], marker="s", markersize=5, linewidth=2,
                label="Best policy per program (oracle)")
        ax.plot(x, h8.opt_ratio, color=COLOR["opt"], marker="^", markersize=5, linewidth=2,
                linestyle="--", label="OPT (not realizable)")
        ax.set_xticks(x, [size_label(c) for c in h8.cache_size])
        ax.set_title(title, fontsize=10, color=TEXT, loc="left")
        style(ax, "Misses relative to LRU (geo. mean)" if ax is axes[0] else None, "Cache size, 8-way")
    axes[0].legend(fontsize=8, frameon=False, loc="lower left")
    save(fig, out, "selection_headroom")
    pd.concat(tables, names=["group"]).to_csv(out / "tables" / "rq1_selection_headroom.csv")
    return tables


def fig_pareto(ratio, bits, sensitive, out):
    sel = sensitive & (ratio.index.get_level_values("ways") == 8)
    r = ratio[sel]
    pts = pd.DataFrame({"bits": [bits[p] for p in REAL],
                        "ratio": [gmean(r[p]) for p in REAL]}, index=REAL)
    pts.to_csv(out / "tables" / "rq1_cost_vs_misses_8way.csv")

    fig, ax = plt.subplots(figsize=(6.5, 4.0))
    front = pts.sort_values("bits")
    best_so_far, fx, fy = np.inf, [], []
    for p, row in front.iterrows():
        if row.ratio < best_so_far:
            best_so_far = row.ratio
            fx.append(row.bits)
            fy.append(row.ratio)
    ax.step(fx, fy, where="post", color=TEXT2, linewidth=1, linestyle=":", label="Pareto front")
    for p, row in pts.iterrows():
        ax.scatter(row.bits, row.ratio, s=70, color=COLOR[p], edgecolor="white", linewidth=1.5, zorder=3)
        ax.annotate(LABEL[p], (row.bits, row.ratio), textcoords="offset points", xytext=(7, 4),
                    fontsize=9, color=TEXT)
    style(ax, "Misses relative to LRU (geo. mean)", "Replacement metadata per set (bits), 8-way")
    ax.set_title(f"Sensitive 8-way cases (n={int(sel.sum())}); lower-left is better",
                 fontsize=9, color=TEXT2, loc="left")
    ax.legend(fontsize=8, frameon=False)
    save(fig, out, "cost_vs_misses")
    return pts


def fig_heatmap(ratio, size, ways, out):
    r = ratio.xs((size, ways), level=["cache_size", "ways"])
    red = 100 * (1 - r[REAL + ["opt"]])  # miss reduction vs LRU, %
    red = red.sort_index()
    red.to_csv(out / "tables" / f"rq1_reduction_vs_lru_{size_label(size)}_{ways}w.csv")

    fig, ax = plt.subplots(figsize=(7.5, 9.5))
    lim = 30
    im = ax.imshow(red.clip(-lim, lim), cmap="RdBu", vmin=-lim, vmax=lim, aspect="auto")
    ax.set_xticks(range(len(red.columns)), [LABEL[p] for p in red.columns], fontsize=9)
    ax.set_yticks(range(len(red.index)), red.index, fontsize=8)
    for i in range(red.shape[0]):
        for j in range(red.shape[1]):
            v = red.iat[i, j]
            if abs(v) >= 0.5:
                ax.text(j, i, f"{v:.0f}", ha="center", va="center", fontsize=7,
                        color="white" if abs(v) > 18 else TEXT)
    ax.tick_params(colors=TEXT2, length=0)
    for s in ax.spines.values():
        s.set_visible(False)
    cb = fig.colorbar(im, ax=ax, fraction=0.04, pad=0.02)
    cb.set_label("Miss reduction vs. LRU (%), clipped at ±30", fontsize=9, color=TEXT)
    cb.ax.tick_params(labelsize=8, colors=TEXT2)
    ax.set_title(f"{size_label(size)} cache, {ways}-way, 64 B lines (blank = within ±0.5 %)",
                 fontsize=10, color=TEXT, loc="left")
    save(fig, out, f"heatmap_{size_label(size)}_{ways}w")


def main():
    csv = Path(sys.argv[1] if len(sys.argv) > 1 else "results/sweep.csv")
    out = Path(sys.argv[2] if len(sys.argv) > 2 else "results")
    (out / "figures").mkdir(parents=True, exist_ok=True)
    (out / "tables").mkdir(parents=True, exist_ok=True)

    misses, info, bits = load(csv)
    ratio, best, sensitive, share = analyse(misses, info)

    frac = fig_wins(share, sensitive, out)
    gap = fig_gap(misses, sensitive, out)
    heads = fig_headroom(ratio, best, misses, out)
    pts = fig_pareto(ratio, bits, sensitive, out)
    fig_heatmap(ratio, 8 * 1024, 4, out)
    fig_heatmap(ratio, 64 * 1024, 8, out)

    # Best policy per program and cache size (8-way), for the appendix.
    b8 = misses[REAL].xs(8, level="ways").idxmin(axis=1).unstack("cache_size")
    b8.columns = [size_label(c) for c in b8.columns]
    b8.to_csv(out / "tables" / "rq1_best_policy_8way.csv")

    n = len(misses)
    total_share = share[sensitive].sum() / sensitive.sum()
    lines = [
        "# RQ1 summary (generated by experiments/analyze_rq1.py)",
        "",
        f"- Cases (program x size x ways): {n}; sensitive: {int(sensitive.sum())} "
        f"({100 * sensitive.mean():.1f} %)",
        f"- Sensitive cases among Embench: "
        f"{int(sensitive[sensitive.index.get_level_values('program').str.startswith('embench-')].sum())}, "
        f"among kernels: "
        f"{int(sensitive[sensitive.index.get_level_values('program').str.startswith('kernel-')].sum())}",
        "",
        "## Share of wins in sensitive cases (ties split)",
        "",
        *[f"- {LABEL[p]}: {100 * total_share[p]:.1f} %" for p in total_share.sort_values(ascending=False).index],
        "",
        "## Extra misses vs. OPT in sensitive cases (median / geo. mean)",
        "",
        *[f"- {LABEL[p]}: {100 * gap[p].median():.1f} % / {100 * (gmean(1 + gap[p]) - 1):.1f} %" for p in REAL],
        "",
        "## Selection headroom, 8-way (misses relative to LRU, geo. mean)",
        "",
    ]
    for title, h in heads.items():
        lines += [f"### {title}", "", "| size | best single policy | best single | oracle | OPT |",
                  "|---|---|---|---|---|"]
        for _, row in h[h.ways == 8].sort_values("cache_size").iterrows():
            lines.append(f"| {size_label(int(row.cache_size))} | {LABEL[row.best_static]} | "
                         f"{row.best_static_ratio:.3f} | {row.oracle_ratio:.3f} | {row.opt_ratio:.3f} |")
        allw = h.assign(gain=lambda d: 1 - d.oracle_ratio / d.best_static_ratio)
        lines += ["", f"Oracle vs. best single policy, all associativities: mean extra miss "
                      f"reduction {100 * allw.gain.mean():.1f} %, max {100 * allw.gain.max():.1f} %", ""]
    # Per case: how much does the per-program choice beat the best single policy of
    # that configuration? (Averages hide large gains in individual cases.)
    hall = heads["All 33 programs"].set_index(["cache_size", "ways"])
    static_name = hall.best_static.reindex(
        pd.MultiIndex.from_arrays([misses.index.get_level_values("cache_size"),
                                   misses.index.get_level_values("ways")])).to_numpy()
    static_m = np.array([misses.iloc[i][p] for i, p in enumerate(static_name)])
    case = pd.DataFrame({"best_single": static_name, "best_policy": misses[REAL].idxmin(axis=1),
                         "gain_vs_best_single": 1 - best.to_numpy() / static_m,
                         "gain_vs_lru": 1 - best / misses["lru"],
                         "opt_gain_vs_lru": 1 - misses["opt"] / misses["lru"]}, index=misses.index)
    case.sort_values("gain_vs_best_single", ascending=False).to_csv(out / "tables" / "rq1_cases.csv")
    g = case.gain_vs_best_single
    lines += ["## Per case: per-program choice vs. best single policy of the configuration", "",
              f"- cases where it removes > 5 % of misses: {int((g > 0.05).sum())} of {n} ({100 * (g > 0.05).mean():.1f} %)",
              f"- > 10 %: {int((g > 0.10).sum())}; > 20 %: {int((g > 0.20).sum())}; max {100 * g.max():.1f} %",
              "", "Top 10 cases:", "",
              "| program | size | ways | best single | best | gain vs best single | gain vs LRU |",
              "|---|---|---|---|---|---|---|"]
    for (prog, size, ways), row in case.sort_values("gain_vs_best_single", ascending=False).head(10).iterrows():
        lines.append(f"| {prog} | {size_label(size)} | {ways} | {LABEL[row.best_single]} | {LABEL[row.best_policy]} | "
                     f"{100 * row.gain_vs_best_single:.1f} % | {100 * row.gain_vs_lru:.1f} % |")
    lines += [""]

    lines += ["## Metadata cost vs. misses (sensitive 8-way cases)", "",
              *[f"- {LABEL[p]}: {int(pts.loc[p, 'bits'])} bits/set, misses x{pts.loc[p, 'ratio']:.3f} of LRU"
                for p in REAL]]
    (out / "rq1_summary.md").write_text("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()

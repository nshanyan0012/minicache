#!/usr/bin/env python3
"""RQ2/RQ3/RQ5: can a small decision tree choose the replacement policy?

    python3 experiments/ml_select.py [results/]

Inputs (made by experiments/run_sweep.sh and the `features` tool):
    results/sweep.csv              misses per program x config x policy
    results/sweep_windows.csv      the same per window of 100 000 accesses
    results/features_programs.csv  memory-behaviour features per program
    results/features_windows.csv   the same per window

Method
    - A sample is (program, cache config) for per-program selection, or
      (program, window, cache config) for per-phase selection.
    - Features describe the program relative to the cache: e.g. "share of accesses
      a fully associative LRU cache of this size would hit" (from the stack-distance
      histogram), stride regularity, set unevenness for this number of sets, ...
    - Target: log(misses_p / misses_LRU) for all 7 policies at once (multi-output
      regression tree). The tree's leaf stores the expected relative misses of
      every policy; the chosen policy is the one with the smallest value. So the
      tree is directly a "policy selector" with one policy per leaf.
    - Evaluation: leave-one-program-out (LOPO). The tree and the "best single
      policy" baseline are both chosen using the OTHER 32 programs only.
    - Per-phase evaluation sums the misses of the chosen policy over windows, taken
      from continuous runs of each policy (switching costs are ignored: an
      optimistic approximation, stated in the thesis).
Outputs: figures/ml_*.png|pdf, tables/ml_*.csv, ml_tree.txt, ml_tree.json, ml_summary.md
"""

import json
import sys
from itertools import combinations
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
import pandas as pd  # noqa: E402
from sklearn.tree import DecisionTreeRegressor, export_text  # noqa: E402

REAL = ["lru", "fifo", "random", "plru", "srrip", "brrip", "drrip"]
LABEL = {"lru": "LRU", "fifo": "FIFO", "random": "Random", "plru": "PLRU",
         "srrip": "SRRIP", "brrip": "BRRIP", "drrip": "DRRIP", "opt": "OPT"}
COLOR = {"lru": "#257de0", "fifo": "#f47230", "random": "#00b894", "plru": "#f2a600",
         "srrip": "#ee7fac", "brrip": "#008a17", "drrip": "#6a4ce2", "opt": "#191919"}
TEXT, TEXT2, GRID = "#191919", "#666666", "#e6e6e6"
CFG = ["cache_size", "ways"]
MAIN_DEPTH = 4          # fixed in advance: small enough for cheap hardware
MIN_LEAF = 10
LINE = 64


def gmean(x):
    x = np.asarray(x, dtype=float)
    return float(np.exp(np.log(x).mean()))


# ---------------------------------------------------------------- features

FEATURE_NAMES = ["fa_hit_quarter", "fa_hit_half", "fa_hit", "fa_hit_2x", "fa_hit_4x",
                 "near_reuse", "cold", "seq", "same_stride", "same_line", "unique",
                 "singleton", "top10", "set_cv", "log2_size", "log2_ways"]


def make_features(feat, cfg):
    """feat: rows of the features CSV; cfg: DataFrame with cache_size, ways (same index)."""
    lines = (cfg.cache_size // LINE).to_numpy()
    k = np.log2(lines).astype(int)                       # cache holds 2^k lines
    sd = feat[[f"sd_{b}" for b in range(18)]].to_numpy()
    cum = np.cumsum(sd, axis=1)                          # cum[:, j] = hit rate of FA-LRU with 2^j lines

    def hit(shift):
        return cum[np.arange(len(k)), np.clip(k + shift, 0, 17)]

    sets = (lines // cfg.ways.to_numpy()).astype(int)
    set_cv = np.zeros(len(k))
    for s in np.unique(sets):
        if s >= 2:
            m = sets == s
            set_cv[m] = feat[f"set_cv_{s}"].to_numpy()[m]
    X = pd.DataFrame({
        "fa_hit_quarter": hit(-2), "fa_hit_half": hit(-1), "fa_hit": hit(0),
        "fa_hit_2x": hit(1), "fa_hit_4x": hit(2),
        "near_reuse": hit(2) - hit(0),                   # would hit in a 4x larger cache
        "cold": feat.sd_cold.to_numpy(), "seq": feat.seq.to_numpy(),
        "same_stride": feat.same_stride.to_numpy(), "same_line": feat.same_line.to_numpy(),
        "unique": feat.unique.to_numpy(), "singleton": feat.singleton.to_numpy(),
        "top10": feat.top10.to_numpy(), "set_cv": set_cv,
        "log2_size": np.log2(cfg.cache_size.to_numpy()), "log2_ways": np.log2(cfg.ways.to_numpy()),
    }, index=feat.index)
    return X[FEATURE_NAMES]


def build(misses_csv, feat_csv, keys):
    """Wide table: one row per sample with misses of every policy and the features."""
    df = pd.read_csv(misses_csv)
    wide = df.pivot_table(index=keys, columns="policy", values="misses").reset_index()
    feat = pd.read_csv(feat_csv)
    fkeys = [k for k in keys if k in ("program", "window")]
    data = wide.merge(feat, on=fkeys, how="inner")
    if len(data) != len(wide):
        raise SystemExit(f"feature/label mismatch: {len(wide)} label rows, {len(data)} merged")
    X = make_features(data, data[CFG])
    M = data[REAL + ["opt"]].astype(float)
    Y = np.log((M[REAL].to_numpy() + 1) / (M[["lru"]].to_numpy() + 1))
    return data[keys], X, M, Y


# ---------------------------------------------------------------- evaluation

def fit_tree(X, Y, depth):
    return DecisionTreeRegressor(max_depth=depth, min_samples_leaf=MIN_LEAF, random_state=0).fit(X, Y)


def lopo(meta, X, M, Y, depth, candidates=REAL):
    """Leave-one-program-out. Returns the chosen policy per sample for model and best-static."""
    cand = [REAL.index(p) for p in candidates]
    model_choice = np.empty(len(meta), dtype=object)
    static_choice = np.empty(len(meta), dtype=object)
    for prog in meta.program.unique():
        test = (meta.program == prog).to_numpy()
        train = ~test
        tree = fit_tree(X[train], Y[train][:, cand], depth)
        pred = tree.predict(X[test]).reshape(test.sum(), -1)
        model_choice[test] = np.array(candidates)[pred.argmin(axis=1)]
        # best single policy per config, chosen on the training programs only
        tr = meta[train].assign(**{p: M[p][train].to_numpy() for p in candidates})
        tr_ratio = tr.groupby(CFG + ["program"])[candidates].sum()
        tr_ratio = tr_ratio.div(tr_ratio["lru"] if "lru" in candidates else tr_ratio[candidates[0]], axis=0)
        best_static = tr_ratio.groupby(level=CFG).apply(
            lambda g: min(candidates, key=lambda p: gmean(g[p] + 1e-12)))
        te = meta[test]
        static_choice[test] = [best_static[(s, w)] for s, w in zip(te.cache_size, te.ways)]
    return model_choice, static_choice


def per_case(meta, M, choices):
    """Sum misses per (program, config) for each named choice vector (or fixed policy)."""
    out = {}
    for name, ch in choices.items():
        if isinstance(ch, str):
            vals = M[ch].to_numpy()
        else:
            vals = M[REAL].to_numpy()[np.arange(len(M)), [REAL.index(c) for c in ch]]
        out[name] = pd.Series(vals, index=meta.index).groupby(
            [meta.program, meta.cache_size, meta.ways]).sum()
    return pd.DataFrame(out)


def summarize(cases, sensitive):
    rel = (cases + 1).div(cases["LRU"] + 1, axis=0)
    rows = {}
    for col in cases.columns:
        rows[col] = {"all": gmean(rel[col]), "sensitive": gmean(rel[col][sensitive])}
    return pd.DataFrame(rows).T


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
        fig.savefig(out / "figures" / f"ml_{name}.{ext}", dpi=200)
    plt.close(fig)


def tree_to_json(tree, candidates):
    t = tree.tree_
    nodes = []
    for i in range(t.node_count):
        if t.children_left[i] == -1:
            vals = t.value[i][:, 0]
            nodes.append({"id": i, "leaf": True, "policy": candidates[int(np.argmin(vals))],
                          "expected_log_ratio": {p: round(float(v), 4) for p, v in zip(candidates, vals)},
                          "samples": int(t.n_node_samples[i])})
        else:
            nodes.append({"id": i, "leaf": False, "feature": FEATURE_NAMES[t.feature[i]],
                          "threshold": float(t.threshold[i]),
                          "left": int(t.children_left[i]), "right": int(t.children_right[i])})
    return {"features": FEATURE_NAMES, "candidates": candidates,
            "rule": "go left if feature <= threshold", "nodes": nodes}


def tree_rules(tree, candidates):
    """export_text with the leaf value replaced by the chosen policy."""
    text = export_text(tree, feature_names=FEATURE_NAMES, decimals=3, show_weights=False)
    out = []
    for line in text.splitlines():
        if "value:" in line:
            vals = [float(v) for v in line.split("value: [")[1].rstrip("]").split(",")]
            line = line.split("value:")[0] + "policy: " + LABEL[candidates[int(np.argmin(vals))]]
        out.append(line)
    return "\n".join(out)


# ---------------------------------------------------------------- main

def main():
    res = Path(sys.argv[1] if len(sys.argv) > 1 else "results")
    out = res
    (out / "figures").mkdir(parents=True, exist_ok=True)
    (out / "tables").mkdir(parents=True, exist_ok=True)
    lines = ["# ML policy selection (generated by experiments/ml_select.py)", ""]

    # ---- per-program selection ------------------------------------------
    meta, X, M, Y = build(res / "sweep.csv", res / "features_programs.csv", ["program"] + CFG)
    # "sensitive" exactly as in RQ1: policies differ by > 2 % and LRU miss rate > 0.5 %
    idx = pd.MultiIndex.from_frame(meta)
    best = M[REAL].min(axis=1).to_numpy()
    spread = (M[REAL].max(axis=1).to_numpy() - best) / np.maximum(best, 1)
    acc = pd.read_csv(res / "sweep.csv").groupby(["program"] + CFG).accesses.first().reindex(idx).to_numpy()
    sens_case = pd.Series((spread > 0.02) & (M["lru"].to_numpy() / acc > 0.005), index=idx)

    depth_rows = []
    choices_by_depth = {}
    for depth in [1, 2, 3, 4, 5, 6, 8, None]:
        mc, sc = lopo(meta, X, M, Y, depth)
        choices_by_depth[depth] = mc
        cases = per_case(meta, M, {"LRU": "lru", "Model": mc, "Best single": sc})
        cases = cases.reindex(sens_case.index)
        s = summarize(cases, sens_case.to_numpy())
        depth_rows.append({"depth": "none" if depth is None else depth,
                           "model_all": s.loc["Model", "all"], "model_sensitive": s.loc["Model", "sensitive"],
                           "static_all": s.loc["Best single", "all"],
                           "static_sensitive": s.loc["Best single", "sensitive"]})
    depth_df = pd.DataFrame(depth_rows)
    depth_df.to_csv(out / "tables" / "ml_depth.csv", index=False)

    oracle = M[REAL].idxmin(axis=1).to_numpy()
    main_choice = choices_by_depth[MAIN_DEPTH]
    _, static_choice = lopo(meta, X, M, Y, MAIN_DEPTH)
    cases = per_case(meta, M, {"LRU": "lru", "Best single (LOPO)": static_choice, "DRRIP": "drrip",
                               "PLRU": "plru", f"Tree depth {MAIN_DEPTH}": main_choice,
                               "Oracle": oracle, "OPT": "opt"}).reindex(sens_case.index)
    s_prog = summarize(cases, sens_case.to_numpy())
    cases.to_csv(out / "tables" / "ml_cases_program.csv")

    model_col = f"Tree depth {MAIN_DEPTH}"
    rel = (cases + 1).div(cases["LRU"] + 1, axis=0)
    regret = (cases[model_col] + 1) / (cases["Oracle"] + 1) - 1  # extra misses vs. perfect choice
    near = (regret <= 0.01).mean()
    worse_static = ((cases[model_col] + 1) / (cases["Best single (LOPO)"] + 1) - 1)
    oracle_gain = 1 - s_prog.loc["Oracle"] / s_prog.loc["Best single (LOPO)"]
    model_gain = 1 - s_prog.loc[model_col] / s_prog.loc["Best single (LOPO)"]

    lines += ["## Per-program selection (leave-one-program-out)", "",
              f"Samples: {len(meta)} (33 programs x 36 configs); sensitive: {int(sens_case.sum())}", "",
              "| method | misses vs LRU, all | sensitive |", "|---|---|---|"]
    for name, row in s_prog.iterrows():
        lines.append(f"| {name} | {row['all']:.3f} | {row['sensitive']:.3f} |")
    lines += ["",
              f"- Model captures {100 * model_gain['sensitive'] / oracle_gain['sensitive']:.0f} % of the "
              f"oracle's gain over the best single policy (sensitive cases); all cases: "
              f"{100 * model_gain['all'] / oracle_gain['all']:.0f} %",
              f"- Model within 1 % of the oracle in {100 * near:.1f} % of cases",
              f"- Model > 5 % worse than best single policy in {int((worse_static > 0.05).sum())} cases; "
              f"> 5 % better in {int((worse_static < -0.05).sum())} cases",
              f"- Worst case vs. LRU: x{rel[model_col].max():.2f} misses; best case: x{rel[model_col].min():.2f}",
              ""]

    # final tree on all programs (for the thesis and the hardware phase)
    tree = fit_tree(X, Y, MAIN_DEPTH)
    (out / "ml_tree.txt").write_text(tree_rules(tree, REAL) + "\n")
    (out / "ml_tree.json").write_text(json.dumps(tree_to_json(tree, REAL), indent=2) + "\n")
    imp = pd.Series(tree.feature_importances_, index=FEATURE_NAMES).sort_values(ascending=False)
    imp.to_csv(out / "tables" / "ml_feature_importance.csv")
    used = sorted(set(tree_to_json(tree, REAL)["nodes"][i]["policy"]
                      for i in range(tree.tree_.node_count) if tree.tree_.children_left[i] == -1))
    lines += [f"Final depth-{MAIN_DEPTH} tree (all programs): {tree.get_n_leaves()} leaves, "
              f"policies used: {', '.join(LABEL[p] for p in used)}", "",
              "Feature importance: " + ", ".join(f"{k} {v:.2f}" for k, v in imp.head(6).items()), ""]

    # ---- small menus: a cache that supports only 2 or 3 policies --------
    menu_rows = []
    for r in (2, 3):
        for menu in combinations(REAL, r):
            orc = M[list(menu)].idxmin(axis=1).to_numpy()
            c = per_case(meta, M, {"LRU": "lru", "Oracle": orc}).reindex(sens_case.index)
            s = summarize(c, sens_case.to_numpy())
            menu_rows.append({"menu": "+".join(LABEL[p] for p in menu), "size": r,
                              "oracle_sensitive": s.loc["Oracle", "sensitive"], "oracle_all": s.loc["Oracle", "all"]})
    menus = pd.DataFrame(menu_rows).sort_values("oracle_sensitive")
    menus.to_csv(out / "tables" / "ml_menus.csv", index=False)
    best_pair = menus[menus["size"] == 2].iloc[0]
    pair = [p for p in REAL if LABEL[p] in best_pair.menu.split("+")]
    mc_pair, _ = lopo(meta, X, M, Y, MAIN_DEPTH, candidates=pair)
    c_pair = per_case(meta, M, {"LRU": "lru", "Model": mc_pair}).reindex(sens_case.index)
    s_pair = summarize(c_pair, sens_case.to_numpy())
    lines += ["## Small menus (cache supports only a few policies)", "",
              "Best menus by oracle (sensitive cases, misses vs LRU):", ""]
    for _, row in menus.head(5).iterrows():
        lines.append(f"- {row.menu}: {row.oracle_sensitive:.3f}")
    lines += ["", f"Best pair {best_pair.menu}: oracle {best_pair.oracle_sensitive:.3f}, "
                  f"depth-{MAIN_DEPTH} tree {s_pair.loc['Model', 'sensitive']:.3f} (sensitive), "
                  f"{s_pair.loc['Model', 'all']:.3f} (all)", ""]

    # ---- per-phase selection --------------------------------------------
    wmeta, WX, WM, WY = build(res / "sweep_windows.csv", res / "features_windows.csv",
                              ["program", "window"] + CFG)
    w_oracle = WM[REAL].idxmin(axis=1).to_numpy()
    w_model, w_static = lopo(wmeta, WX, WM, WY, MAIN_DEPTH)
    wcases = per_case(wmeta, WM, {"LRU": "lru", "Best single (LOPO)": w_static,
                                  f"Tree depth {MAIN_DEPTH}, per phase": w_model,
                                  "Oracle per phase": w_oracle}).reindex(sens_case.index)
    # program-level oracle from the same window data (must equal the per-program oracle)
    tot = WM[REAL].groupby([wmeta.program, wmeta.cache_size, wmeta.ways]).sum()
    wcases["Oracle per program"] = tot.min(axis=1).reindex(sens_case.index)
    s_win = summarize(wcases, sens_case.to_numpy())
    wcases.to_csv(out / "tables" / "ml_cases_phase.csv")
    check = (tot["lru"].reindex(sens_case.index) - cases["LRU"]).abs().max()
    lines += ["## Per-phase selection (windows of 100 000 accesses, switching cost ignored)", "",
              f"Window samples: {len(wmeta)}; consistency check, LRU misses per-window sum vs. whole run: "
              f"max difference {int(check)}", "",
              "| method | misses vs LRU, all | sensitive |", "|---|---|---|"]
    for name, row in s_win.iterrows():
        lines.append(f"| {name} | {row['all']:.3f} | {row['sensitive']:.3f} |")
    lines.append("")

    # ---- figures ---------------------------------------------------------
    fig, ax = plt.subplots(figsize=(6.8, 3.8))
    xs = np.arange(len(depth_df))
    ax.plot(xs, depth_df.model_sensitive, color=COLOR["drrip"], marker="o", linewidth=2, label="Decision tree (LOPO)")
    ax.plot(xs, depth_df.static_sensitive, color=COLOR["plru"], marker="s", linewidth=2,
            label="Best single policy (LOPO)")
    ax.axhline(s_prog.loc["Oracle", "sensitive"], color=TEXT, linestyle="--", linewidth=1.5,
               label="Oracle (best per program)")
    ax.axhline(1.0, color=COLOR["lru"], linewidth=2, label="LRU")
    ax.set_xticks(xs, [str(d) for d in depth_df.depth])
    style(ax, "Misses relative to LRU (geo. mean)", "Maximum tree depth")
    ax.set_title(f"Sensitive cases (n={int(sens_case.sum())}), programs never seen in training",
                 fontsize=9, color=TEXT2, loc="left")
    ax.legend(fontsize=8, frameon=False)
    save(fig, out, "depth")

    comp = pd.concat([s_prog["sensitive"].rename({"Oracle": "Oracle per program"}),
                      s_win["sensitive"][[f"Tree depth {MAIN_DEPTH}, per phase", "Oracle per phase"]]])
    order = ["PLRU", "DRRIP", "Best single (LOPO)", f"Tree depth {MAIN_DEPTH}",
             f"Tree depth {MAIN_DEPTH}, per phase", "Oracle per program", "Oracle per phase", "OPT"]
    comp = comp[order]
    comp.to_csv(out / "tables" / "ml_comparison_sensitive.csv")
    fig, ax = plt.subplots(figsize=(7.5, 3.9))
    colors = [COLOR["plru"], COLOR["drrip"], "#9c9c9c", COLOR["brrip"], COLOR["brrip"], "#4d4d4d", "#4d4d4d", COLOR["opt"]]
    hatches = ["", "", "", "", "//", "", "//", ""]
    bars = ax.barh(range(len(comp)), 1 - comp.to_numpy(), color=colors, height=0.6, edgecolor="white")
    for b, h in zip(bars, hatches):
        b.set_hatch(h)
    for i, v in enumerate(1 - comp.to_numpy()):
        ax.text(v + 0.003 if v >= 0 else 0.003, i, f"{100 * v:.1f} %", va="center", fontsize=9, color=TEXT)
    ax.set_yticks(range(len(comp)), comp.index, fontsize=9)
    ax.invert_yaxis()
    ax.axvline(0, color=TEXT2, linewidth=1)
    ax.xaxis.set_major_formatter(matplotlib.ticker.PercentFormatter(1.0))
    style(ax, None, "Miss reduction vs. LRU (geo. mean, sensitive cases)")
    ax.grid(axis="x", color=GRID)
    ax.grid(axis="y", visible=False)
    save(fig, out, "comparison")

    fig, ax = plt.subplots(figsize=(6.5, 3.6))
    top = imp[imp > 0]
    ax.barh(range(len(top)), top.to_numpy(), color=COLOR["lru"], height=0.6)
    ax.set_yticks(range(len(top)), top.index, fontsize=9)
    ax.invert_yaxis()
    style(ax, None, f"Importance in the final depth-{MAIN_DEPTH} tree")
    ax.grid(axis="x", color=GRID)
    ax.grid(axis="y", visible=False)
    save(fig, out, "feature_importance")

    lines += ["## Depth sweep (sensitive cases, misses vs LRU)", "",
              "| depth | tree | best single |", "|---|---|---|"]
    for _, r in depth_df.iterrows():
        lines.append(f"| {r.depth} | {r.model_sensitive:.3f} | {r.static_sensitive:.3f} |")
    (out / "ml_summary.md").write_text("\n".join(lines) + "\n")
    print("\n".join(lines))
    print("\n" + (out / "ml_tree.txt").read_text())


if __name__ == "__main__":
    main()

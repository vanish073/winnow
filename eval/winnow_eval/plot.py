"""The headline chart: recall vs bytes uploaded.

Colours follow the entity, never the rank: slot 1 (blue) is reserved for Winnow, so the baselines keep
their colours when Winnow is added. Palette validated with the dataviz validator in both modes; the
light-mode orange/aqua sit below 3:1 on white, so every line is direct-labelled and a table ships
alongside (results/*.md).
"""

from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

THEMES = {
    "light": {"surface": "#ffffff", "ink": "#191919", "ink2": "#666666", "grid": "#e7e7e7", "axis": "#c2c2c2",
              "winnow": "#257de0", "random": "#f47230", "frame_diff": "#00b894"},
    "dark": {"surface": "#191919", "ink": "#efefef", "ink2": "#9c9c9c", "grid": "#303030", "axis": "#474747",
             "winnow": "#338ced", "random": "#e76624", "frame_diff": "#00a888"},
}
LABELS = {"winnow": "Winnow", "random": "Random windows", "frame_diff": "Frame differencing",
          "upload_all": "Upload everything"}


LABEL_GAP = 0.04   # recall units, about one line of 9 pt text at this figure height


def _style(ax, th):
    ax.set_facecolor(th["surface"])
    ax.grid(True, color=th["grid"], linewidth=0.6)
    ax.set_axisbelow(True)
    for side in ("top", "right"):
        ax.spines[side].set_visible(False)
    for side in ("left", "bottom"):
        ax.spines[side].set_color(th["axis"])
    ax.tick_params(colors=th["ink2"], labelsize=9)
    ax.set_ylim(0, 1.02)


def _series(results, name):
    pts = sorted(results[name]["points"], key=lambda p: p["bytes_fraction"])
    return [p["bytes_fraction"] for p in pts], [p["recall"] for p in pts], pts


def plot_curve(meta: dict, results: dict, path: Path, mode: str = "light") -> None:
    th = THEMES[mode]
    path.parent.mkdir(parents=True, exist_ok=True)
    fig, (full, zoom) = plt.subplots(1, 2, figsize=(11, 4.6), sharey=True,
                                     gridspec_kw={"width_ratios": [1.15, 1]}, facecolor=th["surface"])
    for ax in (full, zoom):
        _style(ax, th)
        for name in ("random", "frame_diff", "winnow"):
            if name not in results:
                continue
            x, y, pts = _series(results, name)
            colour = th[name]
            if name == "random":
                ax.fill_between(x, [p["recall_low"] for p in pts], [p["recall_high"] for p in pts],
                                color=colour, alpha=0.18, linewidth=0)
            ax.plot(x, y, color=colour, linewidth=2, marker="o", markersize=5,
                    markeredgecolor=th["surface"], markeredgewidth=1.2, label=LABELS[name],
                    drawstyle="steps-post" if name != "random" else "default")
        ua = results["upload_all"]["points"][0]
        ax.plot([ua["bytes_fraction"]], [ua["recall"]], marker="D", markersize=7, color=th["ink2"],
                linestyle="none", label=LABELS["upload_all"])

    full.set_xlim(0, 1.02)
    full.set_xlabel("Share of video bytes uploaded", color=th["ink2"], fontsize=10)
    full.set_ylabel("Share of safety events captured", color=th["ink2"], fontsize=10)
    full.xaxis.set_major_formatter(matplotlib.ticker.PercentFormatter(1.0))
    full.yaxis.set_major_formatter(matplotlib.ticker.PercentFormatter(1.0))
    # Left of the diamond, on its row: curves stay below 100% recall until they reach it.
    full.annotate(LABELS["upload_all"], (1, 1), xytext=(-10, 0), textcoords="offset points",
                  ha="right", va="center", color=th["ink2"], fontsize=9)

    zoom.set_xscale("log")
    zoom.set_xlim(0.002, 0.10)
    zoom.set_xticks([0.002, 0.005, 0.01, 0.02, 0.05, 0.10])
    zoom.xaxis.set_major_formatter(matplotlib.ticker.PercentFormatter(1.0, decimals=1))
    zoom.xaxis.set_minor_formatter(matplotlib.ticker.NullFormatter())
    zoom.set_xlabel("Detail: 0.2% to 10% of bytes (log scale)", color=th["ink2"], fontsize=10)

    # Direct labels just outside the right edge of the detail panel, at each curve's value there
    # (relief for sub-3:1 light-mode colours). Outside the axes they can't sit on a line or marker.
    ends = []
    for name in ("random", "frame_diff", "winnow"):
        if name not in results:
            continue
        x, y, _ = _series(results, name)
        inside = [yi for xi, yi in zip(x, y) if xi <= 0.10]
        if inside:
            ends.append([inside[-1], name])
    ends.sort()
    for i in range(1, len(ends)):   # keep labels at least LABEL_GAP apart vertically
        ends[i][0] = max(ends[i][0], ends[i - 1][0] + LABEL_GAP)
    for yi, name in ends:
        zoom.annotate(LABELS[name], (0.10, yi), xytext=(6, 0), textcoords="offset points",
                      va="center", color=th["ink"], fontsize=9, annotation_clip=False)

    handles, labels = full.get_legend_handles_labels()
    leg = fig.legend(handles, labels, loc="upper left", bbox_to_anchor=(0.06, 0.995), ncol=4, frameon=False,
                     fontsize=9, labelcolor=th["ink"])
    leg.set_in_layout(True)
    partial = f"  PARTIAL ({meta['videos']} of {meta['videos_in_split']} videos)" if meta["partial"] else ""
    fig.suptitle(f"Recall vs bytes: {meta['dataset']} {meta['split']} split, {meta['videos']} videos, "
                 f"{meta['events']} events (spec {meta['spec_version']}){partial}",
                 x=0.06, y=1.07, ha="left", color=th["ink"], fontsize=12)
    fig.tight_layout()
    fig.savefig(path, dpi=160, facecolor=th["surface"], bbox_inches="tight")
    plt.close(fig)

#!/usr/bin/env python3
"""Figures for the Xphasor preprint, generated from the package's raw results (data/)."""
import json, re
from pathlib import Path
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

D = Path(__file__).with_name("data")
plt.rcParams.update({"font.family": "serif", "font.size": 8, "axes.linewidth": 0.6,
                     "xtick.major.width": 0.6, "ytick.major.width": 0.6, "pdf.fonttype": 42})
W = 3.45  # IEEE column width (in)
GREEN = "#0B6E4F"

# ---- Fig. margins: share of each P-class limit used --------------------------------------
R = json.loads((D / "quality_results.json").read_text())
L = R["limits_P_class"]
mx = lambda items, k: max(x[k] for x in items if x[k] is not None)
rows = [
    ("Freq. 58–62 Hz: TVE", mx(R["freq_range"], "tve") / L["steady"]["tve"]),
    ("Freq. 58–62 Hz: FE", mx(R["freq_range"], "fe") / L["steady"]["fe"]),
    ("Freq. 58–62 Hz: RFE", mx(R["freq_range"], "rfe") / L["steady"]["rfe"]),
    ("Harmonics 1 %: TVE", mx(R["harmonics"], "tve") / L["harm"]["tve"]),
    ("Modulation: TVE", mx(R["modulation"], "tve") / L["mod"]["tve"]),
    ("Modulation: FE", mx(R["modulation"], "fe") / L["mod"]["fe"]),
    ("Modulation: RFE", mx(R["modulation"], "rfe") / L["mod"]["rfe"]),
    ("Ramp: TVE", mx(R["ramp"], "tve") / L["ramp"]["tve"]),
    ("Ramp: FE", mx(R["ramp"], "fe") / L["ramp"]["fe"]),
    ("Ramp: RFE", mx(R["ramp"], "rfe") / L["ramp"]["rfe"]),
    ("Step: phasor resp. time", max(R["step"][k]["response_cycles"] for k in ("mag", "ph")) / L["step"]["resp_cycles"]),
    ("Step: freq. resp. time", max(R["step"][k]["f_response_cycles"] for k in ("mag", "ph")) / L["step"]["f_resp_cycles"]),
    ("Step: ROCOF resp. time", max(R["step"][k]["rocof_response_cycles"] for k in ("mag", "ph")) / L["step"]["rocof_resp_cycles"]),
    ("Step: delay time", max(R["step"][k]["delay_s"] for k in ("mag", "ph")) / L["step"]["delay_s"]),
][::-1]
fig, ax = plt.subplots(figsize=(W, 2.7))
vals = [100 * v for _, v in rows]
ax.barh(range(len(rows)), vals, height=0.6, color=GREEN)
for i, v in enumerate(vals):
    lab = f"{v:.2g}%" if v < 10 else f"{v:.0f}%"
    if v >= 40:
        ax.text(v / 1.12, i, lab, va="center", ha="right", fontsize=6.3, color="white")
    else:
        ax.text(v * 1.12, i, lab, va="center", fontsize=6.3)
ax.set_yticks(range(len(rows)), [r for r, _ in rows], fontsize=6.8)
ax.set_xscale("log"); ax.set_xlim(0.05, 150)
ax.axvline(100, color="#333333", lw=0.8, ls="--")
ax.set_xlabel("share of the limit used (%, log scale)")
for s in ("top", "right"):
    ax.spines[s].set_visible(False)
ax.grid(axis="x", alpha=0.25, lw=0.5)
fig.tight_layout(pad=0.3)
fig.savefig("fig_margins.pdf")

# ---- Fig. load: CPU cycles per second for an 8-channel PMU --------------------------------
txt = (D / "neorv32_run.txt").read_text()
sw = float(re.search(r"BENCH sw\s+\d+ cycles\s+([\d.]+)", txt).group(1))
hw = float(re.search(r"BENCH xphs\s+\d+ cycles\s+([\d.]+)", txt).group(1))
rep = float(re.search(r"BENCH report \(8 channels\) (\d+)", txt).group(1))
cs = 8 * 80 * 60
fig, ax = plt.subplots(figsize=(W, 1.25))
for y, (name, per) in enumerate([("Xphasor", hw), ("software", sw)]):
    a, b = per * cs / 1e6, rep * 60 / 1e6
    ax.barh(y, a, color=GREEN if name == "Xphasor" else "#BDBDBD", edgecolor="#333333", lw=0.4, height=0.55)
    ax.barh(y, b, left=a, color="white", edgecolor="#333333", lw=0.4, height=0.55, hatch="////")
    ax.text(a + b + 0.2, y, f"{a + b:.1f} M/s = {(a + b):.1f}% load", va="center", fontsize=6.8)
ax.set_yticks([0, 1], ["Xphasor", "64-bit C"])
ax.set_xlim(0, 21)
ax.set_xlabel("million cycles per second (hatched: reports)")
for s in ("top", "right"):
    ax.spines[s].set_visible(False)
fig.tight_layout(pad=0.3)
fig.savefig("fig_load.pdf")
print(dict(sw=sw, hw=hw, rep=rep))

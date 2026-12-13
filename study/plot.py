#!/usr/bin/env python3
"""study/margins.png: share of each P-class limit used by Xphasor (from study/results.json)."""
import json
from pathlib import Path
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

HERE = Path(__file__).resolve().parent
R = json.loads((HERE / "results.json").read_text())
L = R["limits_P_class"]

def mx(items, k):
    return max(x[k] for x in items if x[k] is not None)

mod = R["modulation"]
rows = [
    ("Frequency 58–62 Hz: TVE", mx(R["freq_range"], "tve") / L["steady"]["tve"]),
    ("Frequency 58–62 Hz: FE", mx(R["freq_range"], "fe") / L["steady"]["fe"]),
    ("Frequency 58–62 Hz: RFE", mx(R["freq_range"], "rfe") / L["steady"]["rfe"]),
    ("Harmonics 1 %: TVE", mx(R["harmonics"], "tve") / L["harm"]["tve"]),
    ("Modulation: TVE", mx(mod, "tve") / L["mod"]["tve"]),
    ("Modulation: FE", mx(mod, "fe") / L["mod"]["fe"]),
    ("Modulation: RFE", mx(mod, "rfe") / L["mod"]["rfe"]),
    ("Ramp ±1 Hz/s: TVE", mx(R["ramp"], "tve") / L["ramp"]["tve"]),
    ("Ramp ±1 Hz/s: FE", mx(R["ramp"], "fe") / L["ramp"]["fe"]),
    ("Ramp ±1 Hz/s: RFE", mx(R["ramp"], "rfe") / L["ramp"]["rfe"]),
    ("Step: phasor response time", max(R["step"][k]["response_cycles"] for k in ("mag", "ph")) / L["step"]["resp_cycles"]),
    ("Step: frequency response time", max(R["step"][k]["f_response_cycles"] for k in ("mag", "ph")) / L["step"]["f_resp_cycles"]),
    ("Step: ROCOF response time", max(R["step"][k]["rocof_response_cycles"] for k in ("mag", "ph")) / L["step"]["rocof_resp_cycles"]),
    ("Step: delay time", max(R["step"][k]["delay_s"] for k in ("mag", "ph")) / L["step"]["delay_s"]),
]
rows = rows[::-1]
fig, ax = plt.subplots(figsize=(7.2, 4.6), dpi=150)
vals = [100 * v for _, v in rows]
ax.barh(range(len(rows)), vals, height=0.55, color="#2a6f97")
for i, v in enumerate(vals):
    lab = f"{v:.2g} %" if v < 10 else f"{v:.0f} %"
    if v >= 40:   # near the limit line: label inside the bar
        ax.text(v / 1.15, i, lab, va="center", ha="right", fontsize=7.5, color="white")
    else:
        ax.text(v * 1.15, i, lab, va="center", fontsize=7.5, color="#333333")
ax.set_yticks(range(len(rows)))
ax.set_yticklabels([r for r, _ in rows], fontsize=8)
ax.set_xscale("log")
ax.set_xlim(0.05, 300)
ax.axvline(100, color="#555555", lw=1, ls="--")
ax.text(100, len(rows) - 0.4, " limit", fontsize=7.5, color="#555555", va="bottom")
ax.set_xlabel("Share of the P-class limit used (%, log scale)", fontsize=8.5)
ax.tick_params(axis="x", labelsize=8)
for s in ("top", "right"):
    ax.spines[s].set_visible(False)
ax.grid(axis="x", which="major", color="#dddddd", lw=0.6)
ax.set_axisbelow(True)
ax.set_title("Xphasor, 60 Hz, NS = 80, 16-bit samples, 60 reports/s (bit-exact simulation)", fontsize=8.5, loc="left")
fig.tight_layout()
fig.savefig(HERE / "margins.png")
print("wrote study/margins.png")

#!/usr/bin/env python3
"""Generate publication-grade benchmark charts from benchmarks/BENCHMARK_RESULTS.md."""

import pathlib
import re
import sys
from typing import Dict, List

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np


def parse_markdown_table(md_path: pathlib.Path) -> List[Dict]:
    rows: List[Dict] = []
    for line in md_path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line.startswith("|") or line.startswith("| Format") or line.startswith("| :---"):
            continue
        parts = [p.strip() for p in line.strip("|").split("|")]
        if len(parts) < 11:
            continue
        rows.append({
            "name": parts[0],
            "write_ms": float(parts[1]),
            "w_mbps": float(parts[2]),
            "size_mb": float(parts[3]),
            "ratio": float(re.sub(r"x$", "", parts[4])),
            "read_ms": float(parts[5]),
            "slice_2d_ms": float(parts[6]),
            "ts_1d_ms": float(parts[7]),
            "max_err": float(parts[8]),
            "rmse": float(parts[9]),
            "validation": parts[10],
        })
    return rows


def color_for(name: str) -> str:
    if name.startswith("Raw Binary"):
        return "#64748b"
    if name.startswith("NetCDF4"):
        return "#2563eb"
    if name.startswith("Zarr v3"):
        return "#059669"
    if "CCSDS" in name:
        return "#d97706"
    if "JPEG2000" in name:
        return "#dc2626"
    if "PNG" in name:
        return "#9333ea"
    return "#ea580c"  # GRIB2 Simple


def make_dashboard(rows: List[Dict], out_path: pathlib.Path) -> None:
    plt.rcParams.update({
        "font.family": "DejaVu Sans",
        "axes.edgecolor": "#cbd5e1",
        "axes.linewidth": 0.9,
        "grid.color": "#e2e8f0",
        "grid.linestyle": "--",
        "grid.linewidth": 0.7,
    })

    # Select key representative entries (skip Raw Binary from write throughput scale distortion in scatter/bars where noted)
    key_names = [
        "NetCDF4 (uncompressed)",
        "NetCDF4 (zlib-5)",
        "Zarr v3 — C++ (raw, OpenMP)",
        "Zarr v3 — C++ (gzip-5, OpenMP)",
        "Zarr v3 — Fortran (raw, 1T)",
        "GRIB2 Simple 16b — C++ (5.0)",
        "GRIB2 CCSDS/AEC 16b — Fortran (5.42)",
        "GRIB2 PNG 16b — C++ (5.41)",
        "GRIB2 JPEG2000 16b — C++ (5.40)",
    ]
    by_name = {r["name"]: r for r in rows}
    sel = [by_name[n] for n in key_names if n in by_name]

    short_labels = [
        "NetCDF4 (raw)",
        "NetCDF4 (zlib-5)",
        "Zarr v3 C++ (raw, OMP)",
        "Zarr v3 C++ (gzip-5, OMP)",
        "Zarr v3 Fortran (raw)",
        "GRIB2 Simple 16b (5.0)",
        "GRIB2 CCSDS/AEC (5.42)",
        "GRIB2 PNG 16b (5.41)",
        "GRIB2 JPEG2000 (5.40)",
    ]
    colors = [color_for(r["name"]) for r in sel]

    fig, axes = plt.subplots(2, 2, figsize=(15, 10.5), dpi=180)
    fig.patch.set_facecolor("#ffffff")
    fig.suptitle(
        "sci-format-io: Scientific I/O Performance & Storage Comparison\n"
        "Global Grid 24 × 181 × 360 (17.90 MB Raw Payload) | C++17 & Fortran 2008 | Verified via zarr-python v3 & ECMWF ecCodes",
        fontsize=13.5,
        fontweight="bold",
        y=0.98,
        color="#0f172a",
    )

    y = np.arange(len(sel))

    # Panel A: Write Throughput (MB/s)
    ax = axes[0, 0]
    w_vals = [r["w_mbps"] for r in sel]
    bars = ax.barh(y, w_vals, color=colors, height=0.65, edgecolor="none")
    ax.set_yticks(y)
    ax.set_yticklabels(short_labels, fontsize=9.5)
    ax.invert_yaxis()
    ax.set_xlabel("Write Throughput (MB/s) — higher is better", fontsize=9.5, fontweight="bold")
    ax.set_title("A. Write Throughput", fontsize=11, fontweight="bold", loc="left", pad=8)
    ax.grid(axis="x", alpha=0.8)
    ax.set_axisbelow(True)
    ax.set_xlim(0, max(w_vals) * 1.22)
    for bar, v in zip(bars, w_vals):
        ax.text(v + 3.5, bar.get_y() + bar.get_height() / 2, f"{v:.1f} MB/s", va="center", fontsize=8.5, color="#1e293b")

    # Panel B: Storage Size (MB) & Compression Ratio
    ax = axes[0, 1]
    s_vals = [r["size_mb"] for r in sel]
    ratios = [r["ratio"] for r in sel]
    bars = ax.barh(y, s_vals, color=colors, height=0.65)
    ax.axvline(17.90, color="#64748b", linestyle=":", linewidth=1.3, label="Raw Binary (17.90 MB)")
    ax.set_yticks(y)
    ax.set_yticklabels(short_labels, fontsize=9.5)
    ax.invert_yaxis()
    ax.set_xlabel("Disk Size (MB) — lower is better", fontsize=9.5, fontweight="bold")
    ax.set_title("B. Storage Footprint & Compression Ratio", fontsize=11, fontweight="bold", loc="left", pad=8)
    ax.grid(axis="x", alpha=0.8)
    ax.set_axisbelow(True)
    ax.set_xlim(0, max(s_vals) * 1.32)
    ax.legend(loc="lower right", fontsize=8.5, frameon=True)
    for bar, s, rat in zip(bars, s_vals, ratios):
        ax.text(s + 0.35, bar.get_y() + bar.get_height() / 2, f"{s:.2f} MB ({rat:.2f}×)", va="center", fontsize=8.5, color="#1e293b")

    # Panel C: Random Access — 1-D Time-Series vs 2-D Horizontal Slice (log scale)
    ax = axes[1, 0]
    h = 0.35
    ts_vals = [r["ts_1d_ms"] for r in sel]
    s2d_vals = [r["slice_2d_ms"] for r in sel]
    ax.barh(y - h / 2, ts_vals, height=h, color="#0ea5e9", label="1-D Time-Series (:, lat, lon)")
    ax.barh(y + h / 2, s2d_vals, height=h, color="#6366f1", label="2-D Slice (t, :, :)")
    ax.set_xscale("log")
    ax.set_yticks(y)
    ax.set_yticklabels(short_labels, fontsize=9.5)
    ax.invert_yaxis()
    ax.set_xlabel("Read Latency (ms, log scale) — lower is better", fontsize=9.5, fontweight="bold")
    ax.set_title("C. Random Slice & Time-Series Read Latency", fontsize=11, fontweight="bold", loc="left", pad=8)
    ax.grid(axis="x", which="both", alpha=0.6)
    ax.set_axisbelow(True)
    ax.set_xlim(1.0, max(ts_vals) * 2.5)
    ax.legend(loc="upper right", fontsize=8.5, frameon=True)
    for yi, tv in zip(y, ts_vals):
        ax.text(tv * 1.12, yi - h / 2, f"{tv:.1f} ms", va="center", fontsize=7.8, color="#0369a1")

    # Panel D: Efficiency Frontier (Storage Size vs Write Throughput)
    ax = axes[1, 1]
    for r, lbl, c in zip(sel, short_labels, colors):
        ax.scatter(r["size_mb"], r["w_mbps"], s=130, color=c, edgecolor="#0f172a", linewidth=0.9, zorder=4)
        dx, dy = 0.45, 5.0
        if "CCSDS" in lbl:
            dx, dy = 0.5, -10.0
        elif "JPEG2000" in lbl:
            dx, dy = 0.5, -11.0
        elif "Simple" in lbl:
            dx, dy = 0.5, -10.0
        elif "Zarr v3 C++ (raw" in lbl:
            dx, dy = -6.2, -13.0
        elif "Fortran" in lbl:
            dx, dy = -6.0, -12.0
        ax.annotate(lbl, (r["size_mb"], r["w_mbps"]), xytext=(r["size_mb"] + dx, r["w_mbps"] + dy),
                    fontsize=8.3, color="#1e293b", fontweight="medium")
    ax.set_xlabel("Storage Size (MB) — smaller is better ←", fontsize=9.5, fontweight="bold")
    ax.set_ylabel("Write Throughput (MB/s) — faster is better ↑", fontsize=9.5, fontweight="bold")
    ax.set_title("D. Storage vs. Write Speed Frontier", fontsize=11, fontweight="bold", loc="left", pad=8)
    ax.grid(True, alpha=0.8)
    ax.set_axisbelow(True)
    ax.set_xlim(1.5, 23.0)
    ax.set_ylim(0, 250)
    ax.annotate(
        "Optimal zone\n(compact + fast)",
        xy=(3.88, 213.7),
        xytext=(7.8, 224),
        fontsize=8.5,
        fontweight="bold",
        color="#b45309",
        arrowprops=dict(arrowstyle="->", color="#d97706", lw=1.4),
    )

    plt.tight_layout(rect=[0, 0, 1, 0.93])
    out_path.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(out_path, dpi=180)
    plt.close(fig)
    print(f"Saved: {out_path}")


def make_linkedin_hero(rows: List[Dict], out_path: pathlib.Path) -> None:
    by_name = {r["name"]: r for r in rows}

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(14, 5.6), dpi=180)
    fig.patch.set_facecolor("#ffffff")
    fig.suptitle(
        "GRIB2 Compression Tradeoffs & OpenMP Parallel Zarr v3 Scaling (C++17 & Fortran 2008)",
        fontsize=13,
        fontweight="bold",
        y=0.98,
        color="#0f172a",
    )

    # Left: GRIB2 Codecs Comparison (Size vs Write+Read Time)
    grib_keys = [
        ("Simple\n(5.0)", "GRIB2 Simple 16b — C++ (5.0)", "#ea580c"),
        ("CCSDS/AEC\n(5.42)", "GRIB2 CCSDS/AEC 16b — Fortran (5.42)", "#d97706"),
        ("PNG\n(5.41)", "GRIB2 PNG 16b — C++ (5.41)", "#9333ea"),
        ("JPEG 2000\n(5.40)", "GRIB2 JPEG2000 16b — C++ (5.40)", "#dc2626"),
    ]
    x = np.arange(len(grib_keys))
    w_ms = [by_name[k]["write_ms"] for _, k, _ in grib_keys]
    r_ms = [by_name[k]["read_ms"] for _, k, _ in grib_keys]
    sz = [by_name[k]["size_mb"] for _, k, _ in grib_keys]

    w = 0.34
    b1 = ax1.bar(x - w / 2, w_ms, width=w, color="#0284c7", label="Write Time (ms)")
    b2 = ax1.bar(x + w / 2, r_ms, width=w, color="#38bdf8", label="Full Read Time (ms, ecCodes)")
    ax1.set_xticks(x)
    ax1.set_xticklabels([lbl for lbl, _, _ in grib_keys], fontsize=9.5, fontweight="bold")
    ax1.set_ylabel("Time (ms) — lower is better", fontsize=9.5, fontweight="bold", color="#0369a1")
    ax1.set_title("GRIB2 Compression Codecs (16-bit)", fontsize=11, fontweight="bold", loc="left", pad=8)
    ax1.grid(axis="y", alpha=0.7)
    ax1.set_axisbelow(True)
    ax1.set_ylim(0, max(w_ms) * 1.32)

    ax1_r = ax1.twinx()
    ax1_r.plot(x, sz, color="#b91c1c", marker="o", linewidth=2.4, markersize=8, label="File Size (MB)")
    ax1_r.set_ylabel("File Size (MB) — lower is better", fontsize=9.5, fontweight="bold", color="#b91c1c")
    ax1_r.set_ylim(0, 8.6)
    for xi, s in zip(x, sz):
        ax1_r.annotate(f"{s:.2f} MB\n({17.90 / s:.2f}×)", (xi, s), xytext=(xi, s + 0.48),
                       ha="center", fontsize=8.5, fontweight="bold", color="#991b1b")

    lines1, labels1 = ax1.get_legend_handles_labels()
    lines2, labels2 = ax1_r.get_legend_handles_labels()
    ax1.legend(lines1 + lines2, labels1 + labels2, loc="upper center", ncol=3,
               fontsize=8.0, frameon=True, bbox_to_anchor=(0.5, 1.0))

    # Right: OpenMP Parallel Zarr v3 vs NetCDF4
    z_labels = ["NetCDF4\n(zlib-5)", "Zarr v3 C++\n(gzip-5, 1T)", "Zarr v3 C++\n(gzip-5, OpenMP)", "Zarr v3 C++\n(raw, 1T)", "Zarr v3 C++\n(raw, OpenMP)"]
    z_keys = [
        "NetCDF4 (zlib-5)",
        "Zarr v3 — C++ (gzip-5, 1T)",
        "Zarr v3 — C++ (gzip-5, OpenMP)",
        "Zarr v3 — C++ (raw, 1T)",
        "Zarr v3 — C++ (raw, OpenMP)",
    ]
    z_colors = ["#2563eb", "#6ee7b7", "#059669", "#93c5fd", "#047857"]
    z_vals = [by_name[k]["write_ms"] for k in z_keys]
    xz = np.arange(len(z_labels))
    bars = ax2.bar(xz, z_vals, width=0.58, color=z_colors)
    ax2.set_xticks(xz)
    ax2.set_xticklabels(z_labels, fontsize=8.8, fontweight="bold")
    ax2.set_ylabel("Write Time (ms) — lower is better", fontsize=9.5, fontweight="bold")
    ax2.set_title("OpenMP Parallel Zarr v3 Speedup vs. NetCDF-4", fontsize=11, fontweight="bold", loc="left", pad=8)
    ax2.grid(axis="y", alpha=0.7)
    ax2.set_axisbelow(True)
    ax2.set_ylim(0, max(z_vals) * 1.22)
    for bar, v in zip(bars, z_vals):
        ax2.text(bar.get_x() + bar.get_width() / 2, v + 22, f"{v:.1f} ms", ha="center", fontsize=8.8, fontweight="bold", color="#1e293b")

    # Speedup annotation arrow
    ax2.annotate(
        "3.03× faster\nwith OpenMP!",
        xy=(2, z_vals[2] + 90),
        xytext=(1.55, 860),
        ha="center",
        fontsize=9.5,
        fontweight="bold",
        color="#047857",
        arrowprops=dict(arrowstyle="->", color="#059669", lw=1.8),
    )

    plt.tight_layout(rect=[0, 0, 1, 0.92])
    out_path.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(out_path, dpi=180)
    plt.close(fig)
    print(f"Saved: {out_path}")


def main() -> None:
    repo = pathlib.Path(__file__).resolve().parent.parent
    md_path = repo / "benchmarks" / "BENCHMARK_RESULTS.md"
    fig_dir = repo / "benchmarks" / "figures"

    rows = parse_markdown_table(md_path)
    if not rows:
        print(f"Error: no rows parsed from {md_path}", file=sys.stderr)
        sys.exit(1)

    make_dashboard(rows, fig_dir / "format_comparison.png")
    make_linkedin_hero(rows, fig_dir / "openmp_and_codecs.png")


if __name__ == "__main__":
    main()

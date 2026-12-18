"""Compare interspersion and patch size with landscapemetrics."""

from __future__ import annotations

import argparse
import csv
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np
import rasterio

# Pronto configures PROJ at import; R needs the original environment.
R_ENVIRONMENT = os.environ.copy()

import pronto_raster as pr
from benchmark_moving_window import (
    WORLD_COVER_ATTRIBUTION,
    WORLD_COVER_URL,
    median_seconds,
    prepare_sample,
    shannon_reference,
)
from compare_landscapemetrics import circular_shannon_reference


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--crop-size", type=int, default=128)
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--window-widths", type=int, nargs="+", default=[3, 51, 101])
    parser.add_argument("--shape", choices=["square", "circle"], default="square")
    parser.add_argument(
        "--work-dir", type=Path, default=Path(__file__).parent / ".worldcover-benchmark"
    )
    parser.add_argument("--output-dir", type=Path, default=Path(__file__).parent / "results")
    parser.add_argument("--rscript", help="Rscript executable path; defaults to PATH lookup")
    args = parser.parse_args()
    if args.crop_size < max(args.window_widths) or args.crop_size <= 0:
        parser.error("crop-size must be positive and at least the largest window width")
    if args.repeats <= 0 or any(width < 3 or width % 2 == 0 for width in args.window_widths):
        parser.error("repeats must be positive and window widths must be odd and at least 3")
    rscript = args.rscript or shutil.which("Rscript")
    if not rscript:
        parser.error("Rscript was not found; install R and pass --rscript or add it to PATH")

    args.work_dir.mkdir(parents=True, exist_ok=True)
    tile = args.work_dir / Path(WORLD_COVER_URL).name
    sample_path = args.work_dir / f"esa_worldcover_sample_{args.crop_size}.tif"
    values = prepare_sample(tile, sample_path, args.crop_size)
    with rasterio.open(sample_path) as source:
        nodata = None if source.nodata is None else int(source.nodata)

    r_script = Path(__file__).with_name("landscapemetrics_benchmark.R")
    results = []
    with tempfile.TemporaryDirectory(prefix="landscapemetrics-metrics-") as temp_dir:
        r_output = Path(temp_dir)
        for metric, r_metric in (("intersp", "iji"), ("area_mn", "area_mn")):
            subprocess.run(
                [
                    rscript, str(r_script), str(sample_path.resolve()), str(r_output),
                    str(args.repeats), args.shape, f"lsm_l_{r_metric}",
                    *(str(width) for width in args.window_widths),
                ],
                check=True,
                env=R_ENVIRONMENT,
            )
            with (r_output / "landscapemetrics_timings.csv").open(
                newline="", encoding="utf-8"
            ) as f:
                timings = {int(row["window_width_pixels"]): row for row in csv.DictReader(f)}

            for width in args.window_widths:
                reference = (
                    circular_shannon_reference(values, nodata, width)
                    if args.shape == "circle"
                    else shannon_reference(values, nodata, width)
                )
                valid = reference != -9999.0
                if not np.any(valid):
                    raise ValueError(f"No complete valid windows for width {width}")
                radius = width // 2
                window = pr.Circle(radius) if args.shape == "circle" else pr.Square(width)
                pronto_call = lambda: np.asarray(
                    pr.moving_window(sample_path, window, metric, edge_mode="strict")
                )
                pronto_output = pronto_call()
                with rasterio.open(r_output / f"landscapemetrics_{r_metric}_{width}.tif") as r:
                    reference = r.read(1, masked=True).filled(np.nan).astype(np.float64)
                if metric == "intersp":
                    reference /= 100.0
                pronto_valid = valid & (pronto_output != -9999.0)
                r_valid = valid & np.isfinite(reference)
                both = pronto_valid & r_valid
                differences = np.abs(pronto_output[both] - reference[both])
                row = {
                    "metric": metric,
                    "crop_size_pixels": args.crop_size,
                    "window_shape": args.shape,
                    "window_width_pixels": width,
                    "window_cells": (
                        sum(
                            2 * int(np.sqrt(radius * radius - offset * offset)) + 1
                            for offset in range(-radius, radius + 1)
                        )
                        if args.shape == "circle" else width * width
                    ),
                    "raster_cells": int(values.size),
                    "repeats": args.repeats,
                    "complete_windows": int(np.count_nonzero(valid)),
                    "pronto_defined": int(np.count_nonzero(pronto_valid)),
                    "landscapemetrics_defined": int(np.count_nonzero(r_valid)),
                    "both_defined": int(np.count_nonzero(both)),
                    "defined_mask_disagreements": int(np.count_nonzero(pronto_valid ^ r_valid)),
                    "different_cells_1e_6": int(np.count_nonzero(differences > 1e-6)),
                    "mean_abs_difference": float(np.mean(differences)) if differences.size else "",
                    "max_abs_difference": float(np.max(differences)) if differences.size else "",
                    "landscapemetrics_seconds": float(timings[width]["landscapemetrics_seconds"]),
                    "pronto_geotiff_seconds": median_seconds(pronto_call, args.repeats),
                    "landscapemetrics_version": timings[width]["landscapemetrics_version"],
                    "terra_version": timings[width]["terra_version"],
                }
                results.append(row)
                print(row, flush=True)

    args.output_dir.mkdir(parents=True, exist_ok=True)
    suffix = "_circle" if args.shape == "circle" else ""
    csv_path = args.output_dir / f"landscapemetrics_metrics_comparison{suffix}.csv"
    plot_path = args.output_dir / f"landscapemetrics_metrics_comparison{suffix}.png"
    with csv_path.open("w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=list(results[0]))
        writer.writeheader()
        writer.writerows(results)
    figure, axes = plt.subplots(1, 2, figsize=(11, 5))
    for axis, (metric, title) in zip(axes, (("intersp", "Interspersion"), ("area_mn", "Mean patch size"))):
        rows = [row for row in results if row["metric"] == metric]
        widths = [row["window_width_pixels"] for row in rows]
        axis.plot(widths, [row["landscapemetrics_seconds"] for row in rows], marker="o", label="landscapemetrics")
        axis.plot(widths, [row["pronto_geotiff_seconds"] for row in rows], marker="o", label="Pronto")
        axis.set_title(title)
        axis.set_yscale("log")
        axis.set_xlabel(f"{args.shape.capitalize()} window width (pixels)")
        axis.grid(True, which="both", alpha=0.25)
        axis.legend()
    axes[0].set_ylabel("Median elapsed time (seconds, log scale)")
    figure.suptitle(
        f"ESA WorldCover ({args.crop_size} × {args.crop_size}); "
        "patch definitions differ; see CSV"
    )
    figure.text(0.01, 0.01, WORLD_COVER_ATTRIBUTION, fontsize=7)
    figure.tight_layout(rect=(0, 0.04, 1, 0.95))
    figure.savefig(plot_path, dpi=160)
    plt.close(figure)
    print(f"CSV: {csv_path}\nPlot: {plot_path}")


if __name__ == "__main__":
    main()

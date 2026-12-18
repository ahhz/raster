"""Compare Pronto Raster with landscapemetrics on an ESA WorldCover crop."""

from __future__ import annotations

import argparse
import csv
import shutil
import subprocess
import tempfile
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np
import rasterio

import pronto_raster as pr
from benchmark_moving_window import (
    WORLD_COVER_URL,
    median_seconds,
    prepare_sample,
    shannon_reference,
)


def circular_shannon_reference(values: np.ndarray, nodata: int | None, width: int) -> np.ndarray:
    radius = width // 2
    rows, cols = values.shape
    height, length = rows - 2 * radius, cols - 2 * radius
    valid = np.ones(values.shape, dtype=bool) if nodata is None else values != nodata

    def circle_sums(mask: np.ndarray) -> np.ndarray:
        prefix = np.pad(mask, ((0, 0), (1, 0))).cumsum(axis=1, dtype=np.int64)
        sums = np.zeros((height, length), dtype=np.int64)
        for offset in range(-radius, radius + 1):
            half_width = int(np.sqrt(radius * radius - offset * offset))
            section = prefix[radius + offset : radius + offset + height]
            start = radius - half_width
            end = radius + half_width + 1
            sums += section[:, end : end + length] - section[:, start : start + length]
        return sums

    counts = circle_sums(valid)
    window_cells = sum(
        2 * int(np.sqrt(radius * radius - offset * offset)) + 1
        for offset in range(-radius, radius + 1)
    )
    entropy = np.zeros(counts.shape, dtype=np.float64)
    for category in np.unique(values[valid]):
        proportion = circle_sums(valid & (values == category)) / window_cells
        nonzero = proportion > 0
        entropy[nonzero] -= proportion[nonzero] * np.log(proportion[nonzero])
    output = np.full(values.shape, -9999.0, dtype=np.float64)
    output[radius : radius + height, radius : radius + length] = np.where(
        counts == window_cells, entropy, -9999.0
    )
    return output


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--crop-size", type=int, default=128)
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--window-widths", type=int, nargs="+", default=[3, 51, 101])
    parser.add_argument("--shape", choices=["square", "circle"], default="square")
    parser.add_argument(
        "--work-dir", type=Path, default=Path(__file__).parent / ".worldcover-benchmark"
    )
    parser.add_argument(
        "--output-dir", type=Path, default=Path(__file__).parent / "results"
    )
    parser.add_argument("--rscript", help="Rscript executable path; defaults to PATH lookup")
    args = parser.parse_args()
    if args.crop_size < max(args.window_widths) or args.crop_size <= 0:
        parser.error("crop-size must be positive and at least the largest window width")
    if args.repeats <= 0 or any(width <= 0 or width % 2 == 0 for width in args.window_widths):
        parser.error("repeats must be positive and window widths must be positive odd numbers")

    rscript = args.rscript or shutil.which("Rscript")
    if not rscript:
        parser.error("Rscript was not found; install R and pass --rscript or add it to PATH")

    args.work_dir.mkdir(parents=True, exist_ok=True)
    tile_path = args.work_dir / Path(WORLD_COVER_URL).name
    sample_path = args.work_dir / f"esa_worldcover_sample_{args.crop_size}.tif"
    values = prepare_sample(tile_path, sample_path, args.crop_size)
    with rasterio.open(sample_path) as sample:
        nodata = sample.nodata
    nodata_value = None if nodata is None else int(nodata)

    args.output_dir.mkdir(parents=True, exist_ok=True)
    suffix = "_circle" if args.shape == "circle" else ""
    csv_path = args.output_dir / f"landscapemetrics_shannon_comparison{suffix}.csv"
    plot_path = args.output_dir / f"landscapemetrics_shannon_comparison{suffix}.png"
    r_script = Path(__file__).with_name("landscapemetrics_benchmark.R")

    with tempfile.TemporaryDirectory(prefix="landscapemetrics-") as temp_dir:
        r_output_dir = Path(temp_dir)
        subprocess.run(
            [
                rscript,
                str(r_script),
                str(sample_path.resolve()),
                str(r_output_dir),
                str(args.repeats),
                args.shape,
                *(str(width) for width in args.window_widths),
            ],
            check=True,
        )
        with (r_output_dir / "landscapemetrics_timings.csv").open(
            newline="", encoding="utf-8"
        ) as timing_file:
            r_timings = {
                int(row["window_width_pixels"]): row
                for row in csv.DictReader(timing_file)
            }

        results = []
        for width in args.window_widths:
            reference = (
                circular_shannon_reference(values, nodata_value, width)
                if args.shape == "circle"
                else shannon_reference(values, nodata_value, width)
            )
            window = pr.Circle(width // 2) if args.shape == "circle" else pr.Square(width)
            pronto_call = lambda: np.asarray(
                pr.moving_window(
                    sample_path,
                    window,
                    pr.ShannonDiversity(),
                    edge_mode="strict",
                )
            )
            pronto_output = pronto_call()
            r_output_path = r_output_dir / f"landscapemetrics_shdi_{width}.tif"
            with rasterio.open(r_output_path) as r_raster:
                landscapemetrics_output = r_raster.read(1, masked=True).filled(-9999.0)

            valid = reference != -9999.0
            if not np.any(valid):
                raise ValueError(f"No complete valid windows for width {width}")
            np.testing.assert_allclose(
                landscapemetrics_output[valid], reference[valid], rtol=1e-7, atol=1e-7
            )
            np.testing.assert_allclose(
                pronto_output[valid], reference[valid], rtol=1e-10, atol=1e-10
            )

            results.append(
                {
                    "crop_size_pixels": args.crop_size,
                    "window_shape": args.shape,
                    "window_width_pixels": width,
                    "window_cells": (
                        sum(
                            2 * int(np.sqrt((width // 2) ** 2 - offset**2)) + 1
                            for offset in range(-(width // 2), width // 2 + 1)
                        )
                        if args.shape == "circle"
                        else width * width
                    ),
                    "raster_cells": int(values.size),
                    "repeats": args.repeats,
                    "valid_output_cells": int(np.count_nonzero(valid)),
                    "comparison_domain": "complete strict-valid windows; edges excluded",
                    "landscapemetrics_seconds": float(
                        r_timings[width]["landscapemetrics_seconds"]
                    ),
                    "pronto_geotiff_seconds": median_seconds(pronto_call, args.repeats),
                    "max_abs_error": float(
                        np.max(np.abs(landscapemetrics_output[valid] - reference[valid]))
                    ),
                    "landscapemetrics_version": r_timings[width][
                        "landscapemetrics_version"
                    ],
                    "terra_version": r_timings[width]["terra_version"],
                }
            )

    with csv_path.open("w", newline="", encoding="utf-8") as csv_file:
        writer = csv.DictWriter(csv_file, fieldnames=list(results[0]))
        writer.writeheader()
        writer.writerows(results)

    figure, axis = plt.subplots(figsize=(8, 5))
    widths = [int(row["window_width_pixels"]) for row in results]
    for key, label in (
        ("landscapemetrics_seconds", "landscapemetrics::window_lsm"),
        ("pronto_geotiff_seconds", "Pronto Raster (GeoTIFF input)"),
    ):
        axis.plot(widths, [float(row[key]) for row in results], marker="o", label=label)
    axis.set_yscale("log")
    axis.set_xlabel(f"{args.shape.capitalize()} window diameter (pixels)")
    axis.set_ylabel("Median elapsed time (seconds, log scale)")
    axis.set_title(
        f"Shannon diversity: {args.shape} windows on ESA WorldCover "
        f"({args.crop_size} × {args.crop_size})"
    )
    axis.grid(True, which="both", alpha=0.25)
    axis.legend()
    figure.tight_layout()
    figure.savefig(plot_path, dpi=160)
    plt.close(figure)

    print(f"CSV: {csv_path}")
    print(f"Plot: {plot_path}")
    for result in results:
        print(result)


if __name__ == "__main__":
    main()

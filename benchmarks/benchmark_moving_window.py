"""Benchmark moving-window Shannon diversity on an ESA WorldCover crop."""

from __future__ import annotations

import argparse
import csv
from pathlib import Path
from statistics import median
from time import perf_counter
from urllib.request import urlretrieve

import matplotlib.pyplot as plt
import numpy as np
import rasterio
from rasterio.windows import Window, transform as window_transform

import pronto_raster as pr


WORLD_COVER_URL = (
    "https://esa-worldcover.s3.eu-central-1.amazonaws.com/v200/2021/map/"
    "ESA_WorldCover_10m_2021_v200_N03E009_Map.tif"
)
WORLD_COVER_ATTRIBUTION = (
    "© ESA WorldCover project 2021 / Contains modified Copernicus Sentinel "
    "data (2021) processed by ESA WorldCover consortium"
)


def prepare_sample(tile_path: Path, sample_path: Path, crop_size: int) -> np.ndarray:
    if not tile_path.exists():
        tile_path.parent.mkdir(parents=True, exist_ok=True)
        print(f"Downloading ESA WorldCover tile: {WORLD_COVER_URL}")
        urlretrieve(WORLD_COVER_URL, tile_path)

    sample_window = Window(20000, 10000, crop_size, crop_size)
    with rasterio.open(tile_path) as source:
        values = source.read(1, window=sample_window)
        profile = source.profile.copy()
        profile.update(
            width=crop_size,
            height=crop_size,
            transform=window_transform(sample_window, source.transform),
            compress="deflate",
            tiled=False,
        )
        with rasterio.open(sample_path, "w", **profile) as output:
            output.write(values, 1)
    return values


def shannon_reference(
    values: np.ndarray,
    nodata: int | None,
    window_width: int,
) -> np.ndarray:
    rows, cols = values.shape
    valid = np.ones(values.shape, dtype=bool) if nodata is None else values != nodata

    def window_sums(mask: np.ndarray) -> np.ndarray:
        integral = np.pad(mask, ((1, 0), (1, 0))).cumsum(
            axis=0, dtype=np.int64
        ).cumsum(axis=1, dtype=np.int64)
        return (
            integral[window_width:, window_width:]
            - integral[:-window_width, window_width:]
            - integral[window_width:, :-window_width]
            + integral[:-window_width, :-window_width]
        )

    valid_counts = window_sums(valid)
    window_cells = window_width * window_width
    entropy = np.zeros(valid_counts.shape, dtype=np.float64)
    for category in np.unique(values[valid]):
        counts = window_sums(valid & (values == category))
        proportions = counts / window_cells
        nonzero = counts > 0
        entropy[nonzero] -= proportions[nonzero] * np.log(proportions[nonzero])

    result = np.full((rows, cols), -9999.0, dtype=np.float64)
    radius = window_width // 2
    result[
        radius : rows - radius,
        radius : cols - radius,
    ] = np.where(valid_counts == window_cells, entropy, -9999.0)
    return result


def median_seconds(callable_, repeats: int) -> float:
    samples = []
    for _ in range(repeats):
        start = perf_counter()
        result = np.asarray(callable_())
        samples.append(perf_counter() - start)
        if result.ndim != 2:
            raise AssertionError("benchmark output was not materialized as a 2D array")
    return median(samples)


def run_benchmark(
    sample_path: Path,
    values: np.ndarray,
    nodata: int | None,
    window_widths: list[int],
    repeats: int,
) -> list[dict[str, float | int]]:
    array_values = values.astype(np.float64)
    if nodata is not None:
        array_values[values == nodata] = np.nan

    rows = []
    for width in window_widths:
        window = pr.Square(width, unit="pixels")
        metric = pr.ShannonDiversity()
        native_array_call = lambda: np.asarray(
            pr.moving_window(array_values, window, metric, edge_mode="strict")
        )
        native_file_call = lambda: np.asarray(
            pr.moving_window(sample_path, window, metric, edge_mode="strict")
        )
        reference_call = lambda: shannon_reference(values, nodata, width)

        native_array = native_array_call()
        native_file = native_file_call()
        reference = reference_call()
        np.testing.assert_allclose(native_array, reference, rtol=1e-10, atol=1e-10)
        np.testing.assert_allclose(native_file, reference, rtol=1e-10, atol=1e-10)

        rows.append(
            {
                "window_width_pixels": width,
                "window_cells": width * width,
                "raster_cells": int(values.size),
                "valid_output_cells": int(np.count_nonzero(reference != -9999.0)),
                "pronto_array_seconds": median_seconds(native_array_call, repeats),
                "pronto_file_seconds": median_seconds(native_file_call, repeats),
                "numpy_reference_seconds": median_seconds(reference_call, repeats),
            }
        )
    return rows


def write_results(
    results: list[dict[str, float | int]],
    output_dir: Path,
    crop_size: int,
) -> tuple[Path, Path]:
    output_dir.mkdir(parents=True, exist_ok=True)
    csv_path = output_dir / "esa_worldcover_shannon_benchmark.csv"
    plot_path = output_dir / "esa_worldcover_shannon_benchmark.png"

    with csv_path.open("w", newline="", encoding="utf-8") as csv_file:
        writer = csv.DictWriter(csv_file, fieldnames=list(results[0]))
        writer.writeheader()
        writer.writerows(results)

    widths = [int(row["window_width_pixels"]) for row in results]
    figure, axis = plt.subplots(figsize=(8, 5))
    for key, label in (
        ("pronto_array_seconds", "Pronto Raster (NumPy → GDAL MEM)"),
        ("pronto_file_seconds", "Pronto Raster (GeoTIFF input)"),
        ("numpy_reference_seconds", "NumPy reference"),
    ):
        axis.plot(widths, [float(row[key]) for row in results], marker="o", label=label)
    axis.set_yscale("log")
    axis.set_xlabel("Square window width (pixels)")
    axis.set_ylabel("Median elapsed time (seconds, log scale)")
    axis.set_title(f"Shannon diversity on ESA WorldCover ({crop_size} × {crop_size})")
    axis.grid(True, which="both", alpha=0.25)
    axis.legend()
    figure.text(0.01, 0.01, WORLD_COVER_ATTRIBUTION, fontsize=7)
    figure.tight_layout(rect=(0, 0.04, 1, 1))
    figure.savefig(plot_path, dpi=160)
    plt.close(figure)
    return csv_path, plot_path


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--crop-size", type=int, default=1024)
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--window-widths", type=int, nargs="+", default=[3, 51, 101])
    parser.add_argument(
        "--work-dir", type=Path, default=Path(__file__).parent / ".worldcover-benchmark"
    )
    parser.add_argument(
        "--output-dir", type=Path, default=Path(__file__).parent / "results"
    )
    args = parser.parse_args()
    if args.crop_size < max(args.window_widths) or args.crop_size <= 0:
        parser.error("crop-size must be positive and at least the largest window width")
    if args.repeats <= 0 or any(width <= 0 or width % 2 == 0 for width in args.window_widths):
        parser.error("repeats must be positive and window widths must be positive odd numbers")

    args.work_dir.mkdir(parents=True, exist_ok=True)
    tile_path = args.work_dir / Path(WORLD_COVER_URL).name
    sample_path = args.work_dir / f"esa_worldcover_sample_{args.crop_size}.tif"
    values = prepare_sample(tile_path, sample_path, args.crop_size)
    with rasterio.open(sample_path) as sample:
        nodata = sample.nodata
    results = run_benchmark(
        sample_path,
        values,
        None if nodata is None else int(nodata),
        args.window_widths,
        args.repeats,
    )
    csv_path, plot_path = write_results(results, args.output_dir, args.crop_size)
    print(f"CSV: {csv_path}")
    print(f"Plot: {plot_path}")
    for result in results:
        print(result)


if __name__ == "__main__":
    main()

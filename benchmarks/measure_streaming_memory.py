"""Measure file-backed moving-window memory use on synthetic rasters.

Requires the optional benchmarking packages rasterio and psutil.
Each measurement runs in a fresh process with a 16 MiB GDAL cache by default.
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time


def write_source(path: Path, size: int, pattern: str) -> None:
    import numpy as np
    import rasterio
    from rasterio.transform import from_origin
    from rasterio.windows import Window

    cols = np.arange(size, dtype=np.int32)
    with rasterio.open(
        path, "w", driver="GTiff", width=size, height=size, count=1,
        dtype="int32", crs="EPSG:3857", transform=from_origin(0, size, 1, 1),
        tiled=True, blockxsize=256, blockysize=256,
    ) as dataset:
        for row in range(size):
            if pattern == "uniform":
                values = np.ones(size, dtype=np.int32)
            elif pattern == "checkerboard":
                values = (cols + row) % 2
            else:
                values = cols + row * size
            dataset.write(values[np.newaxis, :], 1, window=Window(0, row, size, 1))


def run_worker(source: Path, output: Path, metric: str, shape: str) -> None:
    import psutil
    import pronto_raster as pr

    process = psutil.Process()
    baseline = process.memory_info().rss
    peak_sampled = [baseline]
    stop = threading.Event()

    def sample() -> None:
        while not stop.wait(0.005):
            peak_sampled[0] = max(peak_sampled[0], process.memory_info().rss)

    sampler = threading.Thread(target=sample)
    sampler.start()
    start = time.perf_counter()
    try:
        window = pr.Square(3) if shape == "square" else pr.Circle(1)
        result = pr.moving_window(
            source, window, metric, output="geotiff", out_path=output
        )
    finally:
        elapsed = time.perf_counter() - start
        stop.set()
        sampler.join()
    if result != output:
        raise RuntimeError("moving_window did not return the output path")
    memory = process.memory_info()
    peak_sampled[0] = max(peak_sampled[0], memory.rss)
    if sys.platform == "win32":
        peak = memory.peak_wset
        peak_source = "peak_wset"
    else:
        import resource
        peak = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
        if sys.platform != "darwin":
            peak *= 1024
        peak_source = "ru_maxrss"
    print(json.dumps({
        "baseline_rss_bytes": baseline,
        "peak_rss_bytes": max(peak, peak_sampled[0]),
        "sampled_peak_rss_bytes": peak_sampled[0],
        "peak_source": peak_source,
        "elapsed_seconds": elapsed,
    }))


def check_output(path: Path, size: int, pattern: str, metric: str) -> None:
    import rasterio
    from rasterio.transform import from_origin
    from rasterio.windows import Window

    with rasterio.open(path) as dataset:
        if (dataset.height, dataset.width, dataset.count) != (size, size, 1):
            raise RuntimeError("output dimensions do not match the source")
        if (dataset.crs is None or dataset.crs.to_epsg() != 3857 or
                dataset.transform != from_origin(0, size, 1, 1) or
                dataset.nodata != -9999):
            raise RuntimeError("output spatial reference or NoData is missing")
        for row, col in ((0, 0), (0, 1), (1, 1), (size // 2, size // 2)):
            if metric == "shdi":
                expected = math.log((2 if row == 0 else 3) * (2 if col == 0 else 3))
            else:
                expected = float(size * size) if pattern == "uniform" else 1.0
            value = float(dataset.read(1, window=Window(col, row, 1, 1))[0, 0])
            if not math.isclose(value, expected, rel_tol=1e-10, abs_tol=1e-10):
                raise RuntimeError(f"unexpected {metric} output at {(row, col)}: {value}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--patch-sizes", type=int, nargs="+", default=[256, 512, 1000])
    parser.add_argument("--stream-sizes", type=int, nargs="+", default=[1024, 2048])
    parser.add_argument("--cache-mb", type=int, default=16)
    parser.add_argument("--timeout", type=int, default=600)
    parser.add_argument("--csv", type=Path)
    parser.add_argument("--worker", nargs=4, metavar=("SOURCE", "OUTPUT", "METRIC", "SHAPE"),
                        help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.worker:
        run_worker(Path(args.worker[0]), Path(args.worker[1]), args.worker[2], args.worker[3])
        return
    if any(size < 3 or size * size > 2**31 - 1
           for size in args.patch_sizes + args.stream_sizes):
        parser.error("sizes must be at least 3 and contain at most INT_MAX cells")
    if args.cache_mb <= 0 or args.timeout <= 0:
        parser.error("cache size and timeout must be positive")

    results = []
    with tempfile.TemporaryDirectory(prefix="pronto-memory-") as directory:
        temp = Path(directory)
        cases = [
            (size, pattern, "area_mn", "square")
            for size in args.patch_sizes
            for pattern in ("uniform", "checkerboard")
        ] + [
            (max(args.patch_sizes), pattern, "area_am", "circle")
            for pattern in ("uniform", "checkerboard")
        ] + [(size, "unique", "shdi", "square") for size in args.stream_sizes]
        for size, pattern, metric, shape in cases:
            source, output = temp / "input.tif", temp / "output.tif"
            print(f"Measuring {metric}, {shape}, {pattern}, {size} x {size}...", flush=True)
            write_source(source, size, pattern)
            environment = os.environ.copy()
            environment.update({
                "GDAL_CACHEMAX": str(args.cache_mb),
                "TEMP": str(temp), "TMP": str(temp), "TMPDIR": str(temp),
            })
            completed = subprocess.run(
                [sys.executable, __file__, "--worker", str(source), str(output), metric, shape],
                env=environment, capture_output=True, text=True,
                timeout=args.timeout,
            )
            if completed.returncode:
                raise RuntimeError(
                    f"{metric} {pattern} {size} x {size} failed:\n{completed.stderr}"
                )
            result = json.loads(completed.stdout)
            check_output(output, size, pattern, metric)
            result.update({
                "size": size, "pattern": pattern, "metric": metric, "shape": shape,
                "cache_mb": args.cache_mb,
                "peak_increase_bytes": max(
                    0, result["peak_rss_bytes"] - result["baseline_rss_bytes"]
                ),
                "float64_output_bytes": size * size * 8,
            })
            results.append(result)
            print(json.dumps(result), flush=True)
            source.unlink()
            output.unlink()

    if args.csv:
        with args.csv.open("w", newline="", encoding="utf-8") as file:
            writer = csv.DictWriter(file, fieldnames=list(results[0]))
            writer.writeheader()
            writer.writerows(results)


if __name__ == "__main__":
    main()

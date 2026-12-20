# Pronto Raster library
 <table style="width:100%">
  <tr>
    <td><img src="./docs/assets/logo.svg" width="350"> </td>
    <td>The Pronto Raster Library is a C++ library to work with raster data. The core idea of the library is to make raster data accessible following the Range concept, making it possible to work with them using standard and modern C++ idioms. The library makes it straightforward to implement Map Algebra operations, including Moving Window analysis.</td>
  </tr>
</table> 

The library requires the following:
- C++20 (especially for the Range and Iterator libraries)
- GDAL (for accessing GIS raster data)

See the [full documentation](./docs/raster.md) for details. Or try the new [website](http://ahhz.github.io/raster/) (still maturing)

## Python package development

The Python package is built with CMake, vcpkg, nanobind, and scikit-build-core.
The Python package provides frozen `Square` / `Circle` window objects,
`ShannonDiversity`, `Interspersion`, `Contagion`, and `MeanPatchSize`
configuration objects, plus `pr.moving_window()` for NumPy, xarray, and
GDAL raster inputs. Release 0.4 accepts pixel units only; map-unit windows and
map-area patch-size units are planned for Release 0.5. Square widths must be
positive odd integers; circle radii must be finite and positive.
The wheel build tests an installed wheel by writing and reading a compressed
GeoTIFF and looking up an EPSG coordinate system using the bundled PROJ database.
If `PROJ_DATA` is already set, the package uses its search paths instead of
overriding them with the bundled database.

### Moving-window outputs

`moving_window` computes eagerly. By default it returns a NumPy array, or an
xarray DataArray for an xarray input. Choose an output explicitly when needed:

```python
import pronto_raster as pr

array = pr.moving_window("landcover.tif", pr.Circle(5), "shdi", output="numpy")
data_array = pr.moving_window("landcover.tif", pr.Square(11), "intersp", output="xarray")
path = pr.moving_window(
    "landcover.tif", pr.Circle(5), "area_mn",
    output="geotiff", out_path="mean_patch.tif",
)
```

GeoTIFF output is single-band, uses `-9999` as NoData, and returns a `Path`.
It inherits the input's geotransform and CRS. For an input without both, supply
`model="reference.tif"`: the model must have both spatial properties and the
same dimensions as the input. Its georeferencing also determines how bounds
are interpreted. For xarray inputs, spatial metadata is read from the
`geo_transform` (or `transform`) attribute as six GDAL-order coefficients
and the `crs` attribute as a GDAL-recognized CRS string. Bounds are
`(xmin, ymin, xmax, ymax)` in map coordinates when a geotransform is present,
or pixel coordinates otherwise. Only north-up, non-rotated rasters are supported.

Explicit GeoTIFF output streams results instead of allocating a full output
array. Array inputs are wrapped without a full input copy where possible;
converting other inputs to NumPy, including Dask-backed xarray values, may
materialize them. Broadcast arrays with zero-stride dimensions are not yet
supported; make a copy before passing them. Do not mutate an input array while
it is being processed.
Mean-patch metrics still label patches across the selected source domain.
They reject domains larger than `INT_MAX` cells and raise an error if labeling
would exceed 1,000,000 patches or 1,000,000 queued flood-fill cells. The queue
limit applies to the pending patch frontier, not the patch's total area.
Restrict `source_bounds` where appropriate. These limits do not bound total
memory. A failed GeoTIFF operation may leave an incomplete output file; discard it.
The legacy file-input `out_path` form continues to write and return an array;
in-memory inputs require explicit `output="geotiff"` to write a file.

### Streaming and patch memory benchmark

The optional synthetic benchmark requires `rasterio` and `psutil` in addition
to the package. It generates file-backed rasters, runs each case in a fresh
process, checks sample output values and metadata, and records peak resident
memory:

```powershell
python -m pip install rasterio psutil
python benchmarks\measure_streaming_memory.py --patch-sizes 256 512 1000 --stream-sizes 1024 2048 3072 --csv benchmarks\results\streaming_memory_new.csv
```

The [recorded Windows results](benchmarks/results/streaming_memory_windows.csv)
were obtained before the patch-count limit, with a 16 MiB GDAL cache and
3-cell windows; the 2048 × 2048 checkerboard now exceeds the limit. For
2048 × 2048 square mean-patch output, peak working set increased by about
29 MiB for one uniform patch and
191 MiB for a 4-connected checkerboard. A 3072 × 3072 unique-class Shannon
output increased it by about 31 MiB, compared with 72 MiB for a full Float64
result. These are measurements, not guaranteed limits: the baseline is taken
after imports, and the process high-water mark may include earlier allocations.
Peak usage depends on fragmentation, cache size, allocator, and platform.
A subsequent 1000 × 1000 checkerboard (exactly one million patches) completed
both patch metrics, with about 58 MiB peak working-set increase.

### Notebook demonstration

The [moving-window notebook](examples/moving_window_demo.ipynb) maps a small
ESA WorldCover crop, illustrates bounds and window footprints, and compares
three metrics across window sizes and shapes. It includes a recorded
`landscapemetrics` benchmark and instructions for an optional live rerun.
Setup instructions cover local Jupyter and Google Colab; a compatible Pronto
wheel is required because the package is not yet published on PyPI.

### Moving-window benchmark

The optional benchmark compares Pronto Raster's array-backed and GeoTIFF-backed
Shannon-diversity paths with a straightforward NumPy reference. It downloads
and reads a crop from the public [ESA WorldCover 2021 v200](https://esa-worldcover.org/en/data-access)
COG for the benchmark rather than using generated random classes:

```powershell
python -m pip install rasterio matplotlib
python benchmarks\benchmark_moving_window.py
```

The default run crops 1024 × 1024 pixels from the ESA WorldCover
`N03E009` tile and tests 3-, 51-, and 101-pixel square windows. It writes
timing data and a plot under `benchmarks\results\`. Before timing, it checks
both Pronto paths against a vectorized NumPy reference; each timed call
materializes the result with `np.asarray`.
The downloaded tile and crop are cached under `benchmarks\.worldcover-benchmark\`.
Dataset attribution: © ESA WorldCover project 2021 / Contains modified
Copernicus Sentinel data (2021) processed by ESA WorldCover consortium.

![ESA WorldCover moving-window benchmark](benchmarks/results/esa_worldcover_shannon_benchmark.png)

### landscapemetrics comparison

The optional cross-tool comparison requires R and the `terra` and
`landscapemetrics` packages:

```powershell
Rscript -e "install.packages(c('terra', 'landscapemetrics'))"
python benchmarks\compare_landscapemetrics.py
```

The commands assume `Rscript` is on `PATH`; otherwise use its full executable
path for package installation and pass it with `--rscript`.
The default comparison uses a 128 × 128 crop and 3-, 51-, and 101-pixel
square windows, with three timing repeats. `window_lsm()` is substantially
slower on larger rasters, so this comparison uses a smaller crop than the
1024 × 1024 Pronto benchmark.
It checks numerical agreement only where the complete window is inside the
raster; `landscapemetrics` computes partial windows at raster edges, unlike
Pronto's strict-edge mode. Each timed result is materialized before the timer
stops. The CSV and plot are in `benchmarks\results\`.
The comparison used `landscapemetrics` 2.2.1 and `terra` 1.9.62; maximum
absolute deviation on compared cells was below 6e-8. See the [comparison
CSV](benchmarks/results/landscapemetrics_shannon_comparison.csv) and
[plot](benchmarks/results/landscapemetrics_shannon_comparison.png).

For circular Shannon windows, or square and circular interspersion and mean
patch size:

```powershell
python benchmarks\compare_landscapemetrics.py --shape circle
python benchmarks\compare_landscapemetrics_metrics.py
python benchmarks\compare_landscapemetrics_metrics.py --shape circle
```

The circular comparison uses radii 1, 25, and 50 pixels (bounding widths
3, 51, and 101); results are in the [CSV](benchmarks/results/landscapemetrics_shannon_comparison_circle.csv)
and [plot](benchmarks/results/landscapemetrics_shannon_comparison_circle.png).
The [metric comparison CSV](benchmarks/results/landscapemetrics_metrics_comparison.csv)
and [plot](benchmarks/results/landscapemetrics_metrics_comparison.png) contain
square-window timings and numerical differences. IJI is divided by 100 to
match Pronto's 0–1 scale; on this crop, its defined values agree within
4e-8. Both patch comparisons use 4-connectivity, and the R calculation uses
an artificial 100 × 100-unit cell resolution to express one cell as one hectare.
However, patch sizes are **not equivalent**: Pronto uses whole-source patch
areas, whereas `landscapemetrics` relabels patches within each window.
Consequently their patch-size timings are not like-for-like.

The [circular metric CSV](benchmarks/results/landscapemetrics_metrics_comparison_circle.csv)
and [plot](benchmarks/results/landscapemetrics_metrics_comparison_circle.png)
use the same crop and window diameters, with three timed repetitions.
Circular interspersion agrees within 4e-8 on cells defined by both tools;
their defined-cell masks also agree on complete windows. The patch-size
semantic and timing caveat above applies to circular windows as well.

Install CMake 3.26 or newer, a C++20 compiler, Python 3.12+, and vcpkg.
Bootstrap vcpkg once with `bootstrap-vcpkg.bat` if `vcpkg.exe` is not already
present. Set
`VCPKG_ROOT` to the vcpkg checkout directory (the directory containing
`vcpkg.exe` and `scripts\buildsystems\vcpkg.cmake`); bootstrapping does not set
this environment variable automatically.

The project uses vcpkg manifest mode: `vcpkg.json` at the repository root
declares the dependencies, and CMake invokes vcpkg through its toolchain file.
You do not need to run `vcpkg install` separately. For example, in PowerShell:

```powershell
$env:VCPKG_ROOT = "C:\path\to\vcpkg"
$env:VCPKG_DEFAULT_TRIPLET = "x64-windows-static-md"
$env:CMAKE_GENERATOR_PLATFORM = "x64"
python -m pip install -e .
```

For a non-isolated editable install in VS Code, first install the build
requirements into the selected Python environment, then run:

```powershell
python -m pip install scikit-build-core nanobind
python -m pip install --no-build-isolation -ve .
```

Prefer a PowerPoint introduction? Check  out the FOSS4G UK 2018 presentation on [Slideshare](https://www.slideshare.net/AlexHagenZanker/pronto-raster-v3)

This library was previously called Blink Raster, but it is now renamed to avoid any confusion with the Chromium Blink library. 
   

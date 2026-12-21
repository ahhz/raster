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

### Experimental buffered C++ views

Buffered views default to read-only, multi-pass iteration. Constructor tags
select access and iteration while deducing the pixel type:

```cpp
namespace pr = pronto::raster;
auto buffered = pr::buffered_raster_view{source, pr::read_write, pr::single_pass};
{ *buffered.begin() = 42; }
if (buffered.flush() != CE_None) throw std::runtime_error("GDAL band flush failed");
```

The tags are independent: omit both for the defaults, or use `pr::read_only`
or `pr::read_write`, and `pr::single_pass` or `pr::multi_pass`. For example,
`pr::buffered_raster_view{source, pr::single_pass}` is read-only. The tags
select the class and iterator types at compile time. Single-pass writable
proxy references must not be used after their iterator advances or is destroyed.
The existing `buffer_raster<T>(source)` factory remains available.

The C++ I/O helpers in `io.h` now return buffered views by default, including
`open`, `create`, `create_temp`, the model-based creation functions, and
`make_gdalrasterdata_view`. Matching native GDAL bands are reused directly;
read-only mismatched types are converted into buffered blocks. Writable
buffered I/O requires the requested C++ pixel type to match the GDAL band
type and rejects mismatches before creating a file. Explicit `open_casting`,
`create_casting`, `create_temp_casting`, `create_from_model_casting`,
`create_compressed_from_model_casting`, `create_temp_from_model_casting`, and
`make_casting_gdalrasterdata_view` retain the original converting GDAL views.
`open_variant` and the band overload of `open_variant_typed` return variants
of buffered views, with NoData transformed to optional values as before.
Buffered pixel types are byte, signed/unsigned 16- and 32-bit integers,
`float`, and `double`.

For a read-only GDAL band, casting views can read native blocks directly into
temporary memory and cache only the converted blocks. This path requires
supported numeric types and blocks smaller than the full source raster, with
both native and converted blocks at most 16 MiB. Other sources, including
updateable bands, retain the cache-aware conversion path so unflushed writes
remain visible. GDAL drivers may maintain additional internal caches.

The writable view reuses the source band and requires its GDAL data type to
match `T` and its access to be updateable. Casting views and computed rasters
remain read-only. Release all iterators and proxy references for the band,
including those from the source and copied views, before flushing. Check the
result, including after any GDAL errors during cache eviction.
`flush()` flushes the band, not necessarily the dataset or filesystem; flush
or close the dataset as required by its driver. It resets the calling thread's
GDAL error state before the flush. See the [roadmap](./roadmap.md) for the
prototype's source-stability and lifetime restrictions.

## Python package development

The Python package is built with CMake, vcpkg, nanobind, and scikit-build-core.
The Python package provides frozen `Square` / `Circle` window objects,
`ShannonDiversity`, `Interspersion`, and `MeanPatchSize` metrics, plus
`pr.moving_window()` for NumPy, xarray, and GDAL raster inputs. `Contagion`
is not implemented and raises `NotImplementedError`.
Release 0.4 accepts pixel units only; map-unit windows and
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

### C++ raster benchmarks

The optional `pronto_benchmark` target uses the vcpkg `benchmarks` feature
and does not require Python. Configure with
`CREATE_PRONTO_RASTER_BENCHMARK=ON` and build that target, for example:

```powershell
cmake -S . -B build\benchmarks -DCREATE_PRONTO_RASTER_BENCHMARK=ON -DCREATE_PRONTO_RASTER_TEST=OFF -DCREATE_PRONTO_RASTER_EXAMPLE=OFF -DCREATE_PRONTO_RASTER_PYTHON=OFF
cmake --build build\benchmarks --config Release --target pronto_benchmark
build\benchmarks\Release\pronto_benchmark.exe --benchmark_min_time=0.1s
```

Configure vcpkg as described in the build setup. Each case creates temporary
GeoTIFF inputs, validates its output before timing, and removes its temporary
files on exit. The three-raster assignment cases include output-cache flushing;
GDAL `ReadBlock` bypasses the normal cached read path, unlike `RasterIO` and
Pronto iterators. The C++ VRT case clears computed blocks between iterations
and reports an error if the VRT driver is unavailable. Reported rates use
wall-clock time. `BM_BufferedAssign` compares uncasted inputs, buffered
uncasted inputs that reuse GDAL bands, buffered casting inputs, and a buffered
ABC expression, each with uncasted, multi-pass buffered, or single-pass
buffered output. Views are
created on every iteration, so computed buffers are initially empty.
`BM_BufferedAssignSinglePass` compares uncasted and buffered single-pass
outputs with read-only, single-pass inputs and buffers for each input mode.
`BM_BufferedAssignWarm` instead reuses either three pre-populated casting-input
buffers or a pre-populated ABC expression buffer, with a writable buffered
output across iterations; it includes both multi-pass and single-pass cases.
All assignment cases check
the ABC result and flush the output band; a small GDAL cache may evict even
pre-populated blocks. GDAL-view scan cases compare casting and uncasted sources with
buffered wrappers constructed on each iteration. Uncasted sources reuse their
band; casting sources use a newly populated buffer, even for matching data
types. Both buffered paths use uncasted iteration, with multi-pass and
single-pass cases.
`BM_GdalConversionScan` compares an Int16-to-Float32 scan using direct GDAL
iteration, a buffered updateable band with cached native blocks, and a buffered
read-only band with direct native-block reads. Each buffered iteration starts
with a new converted buffer; the input bands can have warm driver or file caches.
Square and circular Shannon cases compare one unbuffered scan
with a newly constructed buffered scan, and three unbuffered scans with three
scans of a pre-populated buffer. Source file caches may be warm in all cases;
the "cold" label applies only to the newly constructed computed buffer.
Buffered Shannon scans include both iterator modes; their moving-window
sources retain the traversal required for neighborhood calculations.
GDAL's cache limit is reported with the scan results and can be set before
launching with `GDAL_CACHEMAX` (in MiB). A small cache can evict blocks even
in the pre-populated case. These synthetic timings do not establish compile-time
improvements or peak memory use.

The older fixed-filename, Python VRT, duplicate and unregistered cases were
retired; results from them are not directly comparable to this suite.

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
Setup instructions cover local Jupyter and Google Colab and require a compatible
Pronto wheel.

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
   

# Pronto Raster — Development Roadmap

## Vision
Bring Pronto Raster's C++20 moving-window engine and existing incremental square and circular window views to the modern Python spatial ecosystem via `pip install pronto-raster` wheels, with out-of-core processing for large file-backed rasters.

---

## Release 0.4 — Core Moving-Window Engine & Python Package
**Goal:** Deliver a rock-solid, pip-installable Python package capable of computing patch, composition, and edge metrics over large rasters using unweighted `Square` and `Circle` windows, with explicit `source_bounds` and `target_bounds` control.

**Versioning:** The latest existing GitHub release is [0.3](https://github.com/ahhz/raster/releases/tag/0.3), so this release targets 0.4.0.

**Release 0.4 unit scope:** Accept pixel units only. Map-unit windows and map/area-based patch-size units are deferred to Release 0.5.

### 1. Build System & Packaging Infrastructure
- [x] **Modernize CMake & `vcpkg` manifest (`vcpkg.json`)**
  - Pin a lean `gdal` configuration (`"default-features": false`) for reproducible builds; GeoTIFF I/O is exercised in the wheel smoke test.
  - Configure static triplets (`x64-windows-static-md`, `x64-linux`, `arm64-osx`).
- [x] **Set up `scikit-build-core` & `nanobind` (`pyproject.toml`)**
  - Build a `STABLE_ABI` (`abi3`) C++20 extension module (`_pronto_core`).
  - Bundle `proj.db` into `pronto_raster/share/proj` and initialize `PROJ_DATA` / `PROJ_LIB` in `__init__.py` prior to loading the C++ extension.
- [x] **Automate Cross-Platform Wheel Builds (`.github/workflows/wheels.yml`)**
  - [x] Configure `cibuildwheel` + `lukka/run-vcpkg` on GitHub Actions to build wheels for Windows, Linux (`manylinux`), and macOS (`arm64`), using static vcpkg linkage where supported.
  - [x] Verify local editable installs (`pip install --no-build-isolation -ve .`) in VS Code.
  - [x] Run the wheel matrix in GitHub Actions and verify each platform wheel installs and imports.
  - [x] Verify the wheel matrix exercises compressed GeoTIFF I/O and the bundled PROJ database on all three platforms ([CI run](https://github.com/ahhz/raster/actions/runs/49397556148)).
  - [x] Recheck the wheel matrix after the GCC/Clang portability fixes; all three wheels built, installed, and passed their configured tests on CPython 3.12 ([CI run](https://github.com/ahhz/raster/actions/runs/50396913413)).
  - [x] Recheck the wheel matrix after the output and float16 changes; all three platform jobs passed ([CI run](https://github.com/ahhz/raster/actions/runs/50487189419)).
  - [ ] Test the same `cp312-abi3` wheels on newer supported CPython versions without rebuilding them.

### 2. Python API & Spatial Windowing Semantics
- [x] **Define Window & Metric Configuration Objects**
  - Windows: `Square(width, unit="pixels")` and `Circle(radius, unit="pixels")`.
  - Metrics (corresponding to those implemented in the indicator folder):
    - `ShannonDiversity(name="shdi")`
    - `Interspersion(name="intersp")`
    - `MeanPatchSize(weighted="patch"|"area", connectivity=4|8, unit="pixels", name=None)`.
  - Support string shorthands `"shdi"`, `"intersp"`, `"area_mn"`, and `"area_am"`. `Contagion` / `"contag"` is recognized but raises `NotImplementedError`.
- [x] **Implement `pr.moving_window()` Entry Point**
  - [x] Basic file-path and in-memory NumPy/xarray dispatch exists.
  - [x] Route file-backed inputs through GDAL raster views and NumPy/xarray inputs through a GDAL `MEM` raster, then dispatch to `moving_window_indicator`.
  - [x] Reject non-pixel window and metric units until Release 0.5.
  - [ ] Continue verifying box handling consistently:
    - `source_bounds`: Defines the valid input domain (cells outside are treated as off-map/NoData).
    - `target_bounds`: Selects output cells (plus convenience option `target_bounds="valid"` to auto-erode `source_bounds` by window radius). Currently the returned array and output GeoTIFF retain the full input dimensions, with cells outside the target masked.
    - Asymmetric array bounds and file bounds with non-unit pixel sizes have regression tests.
  - [x] Support explicit NumPy, xarray, and streamed single-band GeoTIFF outputs. GeoTIFF georeferencing comes from the input or a same-sized georeferenced model.
  - Single-metric, single-band output is sufficient for v0.4; multiband output is not required.

### 3. C++20 Algorithmic Implementation & Optimization
- [x] **Composition: `ShannonDiversity` via existing window views**
  - Use `square_window_view` for square windows and `circular_window_view` for circular windows.
  - Apply `shannon_diversity_generator` through `moving_window_indicator`; the indicator histogram is maintained by the existing window views and the result is calculated in `shannon_diversity::extract()`.
  - Preserve the existing incremental square/circular integration methods rather than introducing new integral-image or window abstractions.
- [x] **Edge / Configuration: `Interspersion` via existing edge window views**
  - Use `rectangle_edge_window_view` for square windows and `circular_edge_window_view` for circular windows.
  - Existing edge raster views provide horizontal and vertical adjacency pairs as the window moves.
  - Apply `interspersion_generator<T>` through `moving_window_indicator`; edge counts and category tracking remain in `interspersion`, and the IJI-style metric is calculated in `interspersion::extract()`.
  - Keep boundary-exact edge handling in the existing edge window implementations, including exclusion of transitions outside the active window boundary.
- [x] **Patch Topology: `MeanPatchSize` (`AREA_MN` & `AREA_AM`) via existing patch/window views**
  - Continue using `patch_raster_transform` plus `patch_square` / `patch_circle`.
  - Label patches over the selected source domain rather than relabelling within each window; use the existing `sub_raster()` views where a restricted domain is needed.
  - Apply the existing patch indicator and 4-/8-connectivity settings to `AREA_MN` and `AREA_AM`.
- [x] **Concurrency & GIL Management**
  - Release the Python GIL (`nb::gil_scoped_release`) during C++ execution.
  - [x] Bring the existing `square_window_view`, `circular_window_view`, edge window views, and patch window views together behind the Python binding without changing those view interfaces.

**Current integration status:** `_moving_window_array()` wraps strided array inputs in a GDAL `MEM` raster and `_moving_window_file()` creates a GDAL raster view over the source band. Both dispatch through `moving_window_indicator()` and the existing square, circular, edge, or patch views. Explicit GeoTIFF output writes rows without a full-extent output buffer; NumPy and xarray outputs materialize the result. Array conversion may materialize Dask-backed inputs, broadcast dimensions with zero strides are rejected, and patch metrics retain whole-source patch labeling. Release 0.4 supports pixel units only.

- [ ] Continue verifying memory use and correctness on large rasters while retaining the existing window views. A 3072 × 3072 Shannon GeoTIFF test with a 16 MiB GDAL cache peaked 18,345,984 bytes above the starting working set, versus 75,497,472 bytes for a full Float64 result; this uniform input does not cover the high-cardinality and patch-labeling risks below.

### Pre-PyPI Review Findings
- [x] **Prevent crashes on unsupported GDAL band types.** [Block access](./include/pronto/raster/gdal_block.h) now supports Int64 and throws for unsupported types instead of leaving accessor pointers unset. File-backed moving windows reject unsupported band types before iteration; native tests cover Int64 and complex data.
- [x] **Validate file-backed class values and NoData consistently with arrays.** [File inputs](./src/pronto_raster/_pronto_core.cpp) now stream values through a double-typed GDAL view and validate Int32 class values before conversion. Fractional and out-of-range values are rejected, and fractional NoData and NaN behavior are covered by file/array parity tests.
- [x] **Correct default xarray NoData metadata.** [Default and explicit xarray outputs](./src/pronto_raster/__init__.py) now both set `nodata` and `_FillValue` to the output sentinel `-9999`; regression coverage confirms valid zero-valued output is not masked by input NoData metadata.
- [x] **Validate file bounds and window sizes.** Pixel and file bounds now require four finite, ordered values. `Square.width` must be a positive odd integer, `Circle.radius` must be finite and positive, and native window-cell counts are checked before conversion or iteration.
- [x] **Bound Shannon histogram state.** [The Shannon counter](./include/pronto/raster/indicator/shannon_diversity.h) now uses an unordered map and active-contribution reference counts to erase inactive classes, including weighted contributions. Native regression tests cover high-cardinality and weighted updates.
- [ ] **Validate patch-labeling resource limits.** Whole-source labeling is intentional. A source-size guard now rejects more than `INT_MAX` cells to protect 32-bit patch indices, and patch perimeter counts use 64-bit integers. Still measure fragmented and large-patch memory use and establish a practical resource limit and failure behavior.

### 4. Validation, Testing & Launch
- [x] **Python Binding Integration Tests (`pytest`)**
  - Combine pixel windows, metric objects/shorthands, source/target bounds, and strict/partial edge modes.
  - Cover NumPy and xarray inputs, NoData, patch connectivity, supported input integer types, result names/dimensions, and Contagion's explicit unsupported error.
  - The last Linux run before the dependency-free GeoTIFF fixtures passed 55 tests and skipped two file-backed circular metric cases because `rasterio` was not installed.
- [ ] **Expand wheel and bounds coverage**
  - [x] Replace the `rasterio`-dependent circular file fixtures with a dependency-free GeoTIFF fixture so both cases run in wheel CI.
  - Extend asymmetric source/target bounds and `target_bounds="valid"` coverage beyond the existing array and georeferenced GeoTIFF cases.
  - [ ] Test each built `cp312-abi3` wheel on CPython 3.13 and 3.14 and check streamed file-backed memory use. Windows passed both interpreter tests in [CI](https://github.com/ahhz/raster/actions/runs/50550009443); Linux and macOS must be rerun.
  - [x] Add focused native C++ indicator regression tests to the wheel workflow. Windows passed; Linux and macOS failed to compile the native tests before wheel building. Portability fixes require a new CI run.
- [x] **GeoTIFF Output Verification (single metric)**
  - Test file-backed GeoTIFF input/output, dimensions, geotransform/projection preservation, band description, and NoData metadata/round-tripping.
  - Multi-metric/multiband output is not required for v0.4.
- [x] **Numerical Verification Suite (`pytest`)**
  - Check Shannon diversity, interspersion, AREA_MN, and AREA_AM against exact synthetic-grid calculations.
  - Cover NoData holes, source/target clipping, and Int8/UInt16/Int32 inputs.
- [x] **Benchmark & Documentation**
  - [x] Add a reproducible benchmark of NumPy-backed and GeoTIFF-backed Pronto Raster against a NumPy reference using a crop from the public [ESA WorldCover 2021 v200](https://esa-worldcover.org/en/data-access) map.
  - [x] Generate a timing CSV and plot for a 1024 × 1024 ESA WorldCover crop with 3-, 51-, and 101-pixel square windows; verify both Pronto paths against the NumPy reference before timing. See [benchmark script](./benchmarks/benchmark_moving_window.py), [CSV results](./benchmarks/results/esa_worldcover_shannon_benchmark.csv), and [plot](./benchmarks/results/esa_worldcover_shannon_benchmark.png).
  - [x] Add a [Jupyter/Colab demonstration notebook](./examples/moving_window_demo.ipynb) with the input map, bounds and window footprints, three metrics across sizes and shapes, and recorded or optional live mean-patch benchmarks. Local execution was checked; Colab execution remains unverified.
- [x] **Cross-tool Benchmarks**
  - [x] Compare landscape-level Shannon diversity with `landscapemetrics::window_lsm()` on a 128 × 128 WorldCover crop; outputs agree within 6e-8 on complete strict-valid windows. See [comparison script](./benchmarks/compare_landscapemetrics.py), [CSV results](./benchmarks/results/landscapemetrics_shannon_comparison.csv), and [plot](./benchmarks/results/landscapemetrics_shannon_comparison.png).
  - [x] Compare circular Shannon windows and square interspersion against `landscapemetrics`; see [circular Shannon results](./benchmarks/results/landscapemetrics_shannon_comparison_circle.csv) and [metric results](./benchmarks/results/landscapemetrics_metrics_comparison.csv).
  - [x] Benchmark square mean patch size, documenting that Pronto uses whole-source patches while `landscapemetrics` relabels patches per window, so the results and timings are not equivalent.
  - [x] Fix padded-iterator crashes in circular interspersion and circular mean patch size; add native and Python regression tests.
  - [x] Benchmark circular interspersion and mean patch size against `landscapemetrics`, accounting for their metric semantics. See [CSV results](./benchmarks/results/landscapemetrics_metrics_comparison_circle.csv) and [plot](./benchmarks/results/landscapemetrics_metrics_comparison_circle.png).
- [ ] **Release**
  - Rebuild and retest the 0.4.0 distribution artifacts after aligning Python, CMake, vcpkg and documentation version references.
  - Publish v0.4.0 to PyPI only after the pre-publication findings are addressed and release readiness and timing are agreed; benchmark publication is not a prerequisite at this stage.

### Immediate Next Steps
1. **Finish patch-labeling resource validation**
   - Measure fragmented and large-patch inputs; determine whether the current whole-source metadata and traversal memory needs a practical cap or a bounded-memory implementation.
2. **Validate out-of-core file output**
   - Check memory use on representative large rasters and patch metrics.
3. **Strengthen wheel validation**
   - Dependency-free GeoTIFF fixtures now include the previously skipped file-backed cases; rerun Linux and macOS native C++ and Python 3.13/3.14 wheel tests after the portability fixes.
4. **Prepare the release**
   - Verify the 0.4.0 distribution artifacts and defer publication until release readiness and timing are agreed.

---

## Release 0.5 — Multi-Scale Analysis, Distance-Weighted Kernels & Expanded Metrics
**Goal:** Unlock distance-weighted moving windows and multi-scale landscape gradients alongside broader landscape metric coverage.

### Broad Pointers for v0.5
1. **Map-Unit Windows & Metric Areas**
   - Add map-unit support for `Square` and `Circle`, including conversion using raster geotransforms and non-square pixel sizes.
   - Add map/map-area output units for patch-size metrics and verify pixel-to-map area conversion.
2. **Multi-Scale Execution & Composite Distance-Weighted Metrics**
   - Allow passing a sequence of windows (`windows=[pr.Circle(100), pr.Circle(500), pr.Circle(1000)]`) in a single streaming pass (amortizing I/O and integral-image construction across scales).
   - Use multi-scale ring/disk decompositions to efficiently approximate distance-weighted kernels (`ExponentialDecay`, `Gaussian`) for composition and adjacency metrics.
3. **Additional Incremental Metrics**
   - **Composition:** `ClassProportion` (`PLAND`), `SimpsonDiversity` (`SIDI`), `PatchRichness` (`PR`), `ShannonEvenness` (`SHEI`).
   - **Edge & Texture:** `EdgeDensity` (`ED`), `TotalEdge` (`TE`), `AggregationIndex` (`AI`), `LandscapeShapeIndex` (`LSI`), and Rao's Q / GLCM texture indicators. The existing `Interspersion` indicator provides an IJI-style metric in v0.4.
4. **Class-Level & Parameterized Focal Metrics**
   - Support class-specific metrics (e.g., `ClassProportion(target_class=3)`, `ClassEdgeDensity(target_class=3)`), custom class-pair edge weights (contrast/similarity matrices), and custom 2D weight kernels (`CustomKernel`).
5. **Cloud-Native & Chunked Ecosystem Polish**
   - Optimize GDAL `/vsicurl/` configuration defaults for streaming directly from Cloud-Optimized GeoTIFFs (COGs) using `target_bounds` HTTP range requests.
   - Explore Dask / `xarray` blockwise integration for cluster-scale workflows.

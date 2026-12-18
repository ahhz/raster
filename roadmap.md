# Pronto Raster — Development Roadmap

## Vision
Bring Pronto Raster’s high-performance, out-of-core C++20 moving-window engine (`O(1)` 2D integral images + `O(W)` incremental boundary updates over GDAL streams) to the modern Python spatial ecosystem via zero-friction `pip install pronto-raster` wheels.

---

## Release 0.1 — Core Moving-Window Engine & Python Package
**Goal:** Deliver a rock-solid, pip-installable Python package capable of computing patch, composition, and edge metrics over large rasters using unweighted `Square` and `Circle` windows, with explicit `source_bounds` and `target_bounds` control.

**Release 0.1 unit scope:** Accept pixel units only. Map-unit windows and map/area-based patch-size units are deferred to Release 0.2.

### 1. Build System & Packaging Infrastructure
- [x] **Modernize CMake & `vcpkg` manifest (`vcpkg.json`)**
  - Pin a lean `gdal` configuration (`"default-features": false`, enabling GeoTIFF/BigTIFF/COG essentials) for fast, reproducible builds.
  - Configure static triplets (`x64-windows-static-md`, `x64-linux`, `arm64-osx`).
- [x] **Set up `scikit-build-core` & `nanobind` (`pyproject.toml`)**
  - Build a `STABLE_ABI` (`abi3`) C++20 extension module (`_pronto_core`).
  - Bundle `proj.db` into `pronto_raster/share/proj` and initialize `PROJ_DATA` / `PROJ_LIB` in `__init__.py` prior to loading the C++ extension.
- [x] **Automate Cross-Platform Wheel Builds (`.github/workflows/wheels.yml`)**
  - [x] Configure `cibuildwheel` + `lukka/run-vcpkg` on GitHub Actions to build wheels for Windows, Linux (`manylinux`), and macOS (`arm64`), using static vcpkg linkage where supported.
  - [x] Verify local editable installs (`pip install --no-build-isolation -ve .`) in VS Code.
  - [x] Run the wheel matrix in GitHub Actions and verify each platform wheel installs and imports.
  - [x] Verify the wheel matrix exercises compressed GeoTIFF I/O and the bundled PROJ database on all three platforms ([CI run](https://github.com/ahhz/raster/actions/runs/49397556148)).

### 2. Python API & Spatial Windowing Semantics
- [x] **Define Window & Metric Configuration Objects**
  - Windows: `Square(width, unit="pixels")` and `Circle(radius, unit="pixels")`.
  - Metrics (corresponding to those implemented in the indicator folder):
    - `ShannonDiversity(name="shdi")`
    - `Interspersion(name="intersp")`
    - `MeanPatchSize(weighted="patch"|"area", connectivity=4|8, unit="pixels", name=None)`.
  - Support string shorthands (e.g., `"shdi"`, `"contag"`, `"area_mn"`, `"area_am"`) coerced to default objects.
- [x] **Implement `pr.moving_window()` Entry Point**
  - [x] Basic file-path and in-memory NumPy/xarray dispatch exists.
  - [x] Route file-backed inputs through GDAL raster views and NumPy/xarray inputs through a GDAL `MEM` raster, then dispatch to `moving_window_indicator`.
  - [x] Reject non-pixel window and metric units until Release 0.2.
  - [x] Implement box handling consistently:
    - `source_bounds`: Defines the valid input domain (cells outside are treated as off-map/NoData).
    - `target_bounds`: Defines the output raster extent (plus convenience option `target_bounds="valid"` to auto-erode `source_bounds` by window radius).
  - [ ] Complete and verify streamed multi-band GeoTIFF output; the current file-backed path writes one metric band and array `out_path` is not implemented.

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
  - Label patches once in the full input raster, then use `sub_raster()` to restrict window-local indicator work to the active window area.
  - Apply the existing patch indicator and 4-/8-connectivity settings to `AREA_MN` and `AREA_AM`.
- [x] **Concurrency & GIL Management**
  - Release the Python GIL (`nb::gil_scoped_release`) during C++ execution.
  - [x] Bring the existing `square_window_view`, `circular_window_view`, edge window views, and patch window views together behind the Python binding without changing those view interfaces.

**Current integration status:** `_moving_window_array()` copies array inputs to a GDAL `MEM` raster and `_moving_window_file()` creates a GDAL raster view over the source band. Both dispatch through `moving_window_indicator()` and the existing square, circular, edge, or patch views. Release 0.1 supports pixel units only. Remaining gaps are array-backed `out_path` and multi-metric/multiband output.

### 4. Validation, Testing & Launch
- [x] **Python Binding Integration Tests (`pytest`)**
  - Combine pixel windows, metric objects/shorthands, source/target bounds, and strict/partial edge modes.
  - Cover NumPy and xarray inputs, NoData, patch connectivity, supported input integer types, result names/dimensions, and Contagion's explicit unsupported error.
- [x] **GeoTIFF Output Verification (single metric)**
  - Test file-backed GeoTIFF input/output, dimensions, geotransform/projection preservation, band description, and NoData metadata/round-tripping.
  - Multi-metric/multiband output is not currently supported; see the API output gap above.
- [x] **Numerical Verification Suite (`pytest`)**
  - Check Shannon diversity, interspersion, AREA_MN, and AREA_AM against exact synthetic-grid calculations.
  - Cover NoData holes, source/target clipping, and Int8/UInt16/Int32 inputs.
- [x] **Benchmark & Documentation**
  - [x] Add a reproducible benchmark of NumPy-backed and GeoTIFF-backed Pronto Raster against a NumPy reference using a crop from the public [ESA WorldCover 2021 v200](https://esa-worldcover.org/en/data-access) map.
  - [x] Generate a timing CSV and plot for a 1024 × 1024 ESA WorldCover crop with 3-, 51-, and 101-pixel square windows; verify both Pronto paths against the NumPy reference before timing. See [benchmark script](./benchmarks/benchmark_moving_window.py), [CSV results](./benchmarks/results/esa_worldcover_shannon_benchmark.csv), and [plot](./benchmarks/results/esa_worldcover_shannon_benchmark.png).
- [ ] **Cross-tool Benchmark & Publication**
  - [x] Compare landscape-level Shannon diversity with `landscapemetrics::window_lsm()` on a 128 × 128 WorldCover crop; outputs agree within 6e-8 on complete strict-valid windows. See [comparison script](./benchmarks/compare_landscapemetrics.py), [CSV results](./benchmarks/results/landscapemetrics_shannon_comparison.csv), and [plot](./benchmarks/results/landscapemetrics_shannon_comparison.png).
  - [x] Compare circular Shannon windows and square interspersion against `landscapemetrics`; see [circular Shannon results](./benchmarks/results/landscapemetrics_shannon_comparison_circle.csv) and [metric results](./benchmarks/results/landscapemetrics_metrics_comparison.csv).
  - [x] Benchmark square mean patch size, documenting that Pronto uses whole-source patches while `landscapemetrics` relabels patches per window, so the results and timings are not equivalent.
  - [x] Fix padded-iterator crashes in circular interspersion and circular mean patch size; add native and Python regression tests.
  - [x] Benchmark circular interspersion and mean patch size against `landscapemetrics`, accounting for their metric semantics. See [CSV results](./benchmarks/results/landscapemetrics_metrics_comparison_circle.csv) and [plot](./benchmarks/results/landscapemetrics_metrics_comparison_circle.png).
  - Publish v0.1.0 to PyPI with README examples and benchmark plots.

### Immediate Next Steps
1. **Complete external comparisons and release**
   - Consider further cross-tool comparisons of equivalent metrics and edge semantics.
   - Publish v0.1.0 to PyPI after release approval and credentials are available.
2. **Decide on array and multiband file output**
   - Add array-backed `out_path` and multi-metric/multiband output if required for v0.1.

---

## Release 0.2 — Multi-Scale Analysis, Distance-Weighted Kernels & Expanded Metrics
**Goal:** Unlock distance-weighted moving windows and multi-scale landscape gradients alongside broader landscape metric coverage.

### Broad Pointers for v0.2
1. **Map-Unit Windows & Metric Areas**
   - Add map-unit support for `Square` and `Circle`, including conversion using raster geotransforms and non-square pixel sizes.
   - Add map/map-area output units for patch-size metrics and verify pixel-to-map area conversion.
2. **Multi-Scale Execution & Composite Distance-Weighted Metrics**
   - Allow passing a sequence of windows (`windows=[pr.Circle(100), pr.Circle(500), pr.Circle(1000)]`) in a single streaming pass (amortizing I/O and integral-image construction across scales).
   - Use multi-scale ring/disk decompositions to efficiently approximate distance-weighted kernels (`ExponentialDecay`, `Gaussian`) for composition and adjacency metrics.
3. **Additional Incremental Metrics**
   - **Composition:** `ClassProportion` (`PLAND`), `SimpsonDiversity` (`SIDI`), `PatchRichness` (`PR`), `ShannonEvenness` (`SHEI`).
   - **Edge & Texture:** `EdgeDensity` (`ED`), `TotalEdge` (`TE`), `AggregationIndex` (`AI`), `InterspersionJuxtaposition` (`IJI`), `LandscapeShapeIndex` (`LSI`), and Rao's Q / GLCM texture indicators.
4. **Class-Level & Parameterized Focal Metrics**
   - Support class-specific metrics (e.g., `ClassProportion(target_class=3)`, `ClassEdgeDensity(target_class=3)`), custom class-pair edge weights (contrast/similarity matrices), and custom 2D weight kernels (`CustomKernel`).
5. **Cloud-Native & Chunked Ecosystem Polish**
   - Optimize GDAL `/vsicurl/` configuration defaults for streaming directly from Cloud-Optimized GeoTIFFs (COGs) using `target_bounds` HTTP range requests.
   - Explore Dask / `xarray` blockwise integration for cluster-scale workflows.

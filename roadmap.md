# Pronto Raster — Development Roadmap

## Vision
Bring Pronto Raster's C++20 moving-window engine and existing incremental square and circular window views to the modern Python spatial ecosystem via `pip install pronto-raster` wheels, with out-of-core processing for large file-backed rasters.

---

## Release 0.4 — Core Moving-Window Engine & Python Package
**Goal:** Deliver a rock-solid, pip-installable Python package capable of computing patch, composition, and edge metrics over large rasters using unweighted `Square` and `Circle` windows, with explicit `source_bounds` and `target_bounds` control.

**Versioning:** The first PyPI release, [0.4.1](https://pypi.org/project/pronto-raster/0.4.1/), is published. The existing [v0.4.1 GitHub release](https://github.com/ahhz/raster/releases/tag/v0.4.1) still points to a commit with 0.4.0 package metadata rather than the tested 0.4.1 commit; reconcile the release reference.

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
  - [x] Test the same `cp312-abi3` wheels on CPython 3.13 and 3.14 without rebuilding them; all three platforms passed ([CI run](https://github.com/ahhz/raster/actions/runs/50607136323)).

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

- [ ] Continue verifying memory use and correctness on large rasters while retaining the existing window views. A 3072 × 3072 Shannon GeoTIFF test with a 16 MiB GDAL cache peaked 18,345,984 bytes above the starting working set, versus 75,497,472 bytes for a full Float64 result. Further high-cardinality Shannon resource checks are deferred to 0.5.

### Pre-PyPI Review Findings
- [x] **Prevent crashes on unsupported GDAL band types.** [Block access](./include/pronto/raster/gdal_block.h) now supports Int64 and throws for unsupported types instead of leaving accessor pointers unset. File-backed moving windows reject unsupported band types before iteration; native tests cover Int64 and complex data.
- [x] **Validate file-backed class values and NoData consistently with arrays.** [File inputs](./src/pronto_raster/_pronto_core.cpp) now stream values through a double-typed GDAL view and validate Int32 class values before conversion. Fractional and out-of-range values are rejected, and fractional NoData and NaN behavior are covered by file/array parity tests.
- [x] **Correct default xarray NoData metadata.** [Default and explicit xarray outputs](./src/pronto_raster/__init__.py) now both set `nodata` and `_FillValue` to the output sentinel `-9999`; regression coverage confirms valid zero-valued output is not masked by input NoData metadata.
- [x] **Validate file bounds and window sizes.** Pixel and file bounds now require four finite, ordered values. `Square.width` must be a positive odd integer, `Circle.radius` must be finite and positive, and native window-cell counts are checked before conversion or iteration.
- [x] **Release inactive Shannon histogram state.** [The Shannon counter](./include/pronto/raster/indicator/shannon_diversity.h) now uses an unordered map and active-contribution reference counts to erase inactive classes, including weighted contributions. Native regression tests cover high-cardinality and weighted updates. Further checks on the number of simultaneously active classes are deferred to 0.5.
- [x] **Limit patch-labeling metadata and queue.** Whole-source labeling is intentional. The source-size guard rejects more than `INT_MAX` cells; labeling errors before exceeding 1,000,000 patches or 1,000,000 queued flood-fill cells. The latter limits the pending frontier, not total patch area. On Windows with a 16 MiB GDAL cache, prior to the patch-count cap, 2048 × 2048 file-backed `area_mn` increased peak working set by 30,273,536 bytes for a single patch versus 199,831,552 bytes for a 4-connected checkerboard. Circular `area_am` showed a similar contrast. These caps do not bound total memory. More robust resource checks and solutions are deferred to 0.5. See the [benchmark](./benchmarks/measure_streaming_memory.py) and [historical results](./benchmarks/results/streaming_memory_windows.csv).
  - Local native tests cover exactly 1,000,000 patches, an additional patch, NoData at the boundary, and a larger single patch. A reduced-limit queue test covers its boundary, error, and repeated failure; an actual 1,000,000-cell frontier has not been tested.
  - Python tests cover patch-count errors for array and file inputs and temporary-file cleanup. Queue-limit error propagation through Python has not been tested end to end. Failed GeoTIFF operations can leave an incomplete output file.
- [x] **Fix GDAL iterator decrement across rows.** [`gdal_raster_iterator::decrement()`](./include/pronto/raster/gdal_raster_iterator.h) now tracks the beginning of each contiguous row/block segment rather than assuming it spans the full block width. Native regressions cover transformed iterators, narrow and offset subrasters, row and tile boundaries, and decrementing from the end; they passed on all platforms in [CI](https://github.com/ahhz/raster/actions/runs/50660865634).

### 4. Validation, Testing & Launch
- [x] **Python Binding Integration Tests (`pytest`)**
  - Combine pixel windows, metric objects/shorthands, source/target bounds, and strict/partial edge modes.
  - Cover NumPy and xarray inputs, NoData, patch connectivity, supported input integer types, result names/dimensions, and Contagion's explicit unsupported error.
  - The dependency-free GeoTIFF fixtures allow the previously skipped file-backed circular metric cases to run in wheel CI. The patch-limit and queue changes passed cross-platform wheel CI in [run 50660865634](https://github.com/ahhz/raster/actions/runs/50660865634).
- [ ] **Expand wheel and bounds coverage**
  - [x] Replace the `rasterio`-dependent circular file fixtures with a dependency-free GeoTIFF fixture so both cases run in wheel CI.
  - Extend asymmetric source/target bounds and `target_bounds="valid"` coverage beyond the existing array and georeferenced GeoTIFF cases.
  - [x] Test each built `cp312-abi3` wheel on CPython 3.13 and 3.14; the 0.4.1 Windows, Linux, and macOS wheels passed in [CI](https://github.com/ahhz/raster/actions/runs/50668276748).
  - [x] Measure streamed file-backed output on synthetic Windows workloads. With a 16 MiB GDAL cache, 3072 × 3072 unique-class Shannon output increased peak working set by 32,882,688 bytes versus 75,497,472 bytes for a full Float64 output. A 1000 × 1000 checkerboard completed at the one-million-patch limit for both patch metrics, increasing peak working set by approximately 61 MB. Checks include output metadata and sample cells; larger windows and other platforms remain to be characterized.
  - [x] Add focused native C++ indicator regression tests to the wheel workflow; all three platforms passed including the iterator and resource-limit tests in [CI](https://github.com/ahhz/raster/actions/runs/50660865634).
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
- [x] **Publish 0.4.1**
  - [x] Rebuild and test 0.4.1 platform wheels on Windows, Linux, and macOS in [CI](https://github.com/ahhz/raster/actions/runs/50668276748).
  - [x] Publish the three wheels to [PyPI](https://pypi.org/project/pronto-raster/0.4.1/); their SHA-256 checksums match the CI build.
  - [x] Install the Windows wheel from PyPI in a fresh environment using existing dependencies; the GeoTIFF/PROJ smoke test and all 63 Python API tests passed.
- [ ] **Reconcile the GitHub release**
  - Resolve the existing `v0.4.1` tag and GitHub release pointing to the older 0.4.0-metadata commit instead of the commit used for the published wheels.

### Immediate Next Steps
1. **Reconcile release references**
   - Resolve the GitHub tag and release mismatch with the tested PyPI build.
2. **Continue validation**
   - Extend streamed-output checks to larger windows and other platforms. Further high-cardinality Shannon checks are deferred to 0.5.
3. **Review post-release refactoring**
   - Triage the C++ interfaces, repository layout, and iterator contracts below without changing the existing Python API or window algorithms.

---
## Post-release — Minor refactoring (version to be determined)
**Goal:** Simplify the existing code and repository layout without changing the 0.4 Python API, metric definitions, or incremental window algorithms. Triage correctness issues as they are found; fix release blockers before publication.

- [ ] **Review the C++ public surface and repository layout**
  - Inventory the C++ headers, examples, and documentation against the 0.3 release and current supported API before moving or removing anything. Preserve public include paths or provide a deliberate migration path.
  - Review [`reinterpret_raster_view.h`](./include/pronto/raster/reinterpret_raster_view.h), which includes the removed `index_sequence.h`; determine whether to restore, update, or retire it rather than assuming it is unused. Preserve the incomplete buffered raster initiative for 0.4.2 below.
  - Update older documentation and examples that still refer to removed `any_raster` / `any_blind_raster` APIs; decide and document the intended replacement or compatibility policy.
  - Consider separate C++ and Python test directories while retaining a clear location for cross-language integration tests. Update CMake, wheel CI, documentation, and test discovery together if files move.
- [ ] **Make large binding files easier to maintain**
  - Review [`_pronto_core.cpp`](./src/pronto_raster/_pronto_core.cpp): metric/shape/connectivity dispatch repeats window and count construction, and metadata, bounds, buffers, I/O, and nanobind entry points share one file. Extract cohesive helpers only where this reduces duplication without multiplying template instantiations or obscuring the existing window views.
  - Review [`__init__.py`](./src/pronto_raster/__init__.py) for separable configuration, bounds, and output handling. Array and file paths currently resolve bounds and output metadata differently; identify shared rules and retain their existing observable behavior.
  - Check whether the apparently unreferenced `read_buffer_values` helper in the native binding is needed before removing it. Preserve zero-copy array wrapping, streaming file output, source/target bounds, NoData handling, and GIL release during any refactor.
- [ ] **Review iterator contracts and earlier workarounds**
  - Investigate [`pair_raster_view.h`](./include/pronto/raster/pair_raster_view.h) and [`weighted_raster_view.h`](./include/pronto/raster/weighted_raster_view.h): their `distance_to` methods return `bool`, which cannot represent general iterator distances. Determine affected call paths and prioritize any correctness fix accordingly.
  - Check single-pass and iterator-category declarations in [`transform_raster_view.h`](./include/pronto/raster/transform_raster_view.h) and [`iterator_facade.h`](./include/pronto/raster/iterator_facade.h), including the differing `is_single_pass` and `single_pass_iterator` names. Test input-only and random-access views and their distance, increment, and range-concept behavior across compilers.
  - Audit platform and compatibility workarounds, including the Windows editable-build DLL search in [`__init__.py`](./src/pronto_raster/__init__.py) and legacy `out_path` behavior. Keep necessary compatibility behavior unless a change is explicitly agreed.
- [ ] **Apply C++20 selectively**
  - The build already requires C++20; modernize older idioms only where it improves clarity, safety, or measured performance. Avoid broad rewrites and preserve existing raster concepts, public interfaces, and window complexity.
- [ ] **Validate refactoring**
  - Compile representative public headers independently, build and run the full C++ suite as resources permit, and retain the focused native tests in wheel CI. The current wheel workflow runs the indicator target, not the entire native suite.
  - Run Python integration and installed-wheel tests on supported platforms, including GeoTIFF, NumPy/xarray, bounds, NoData, and strict/partial edges. Check existing performance and memory characteristics for representative file-backed and patch workloads.

## Release 0.4.2 — Buffered Lazy Raster Views
**Goal:** Develop the experimental [`buffered_raster_view.h`](./include/pronto/raster/buffered_raster_view.h) initiative. Pronto raster maps evaluate values lazily as they are iterated; buffering computed blocks may avoid repeated evaluation. A common buffered raster interface can hide the concrete source or expression type at block boundaries, potentially simplifying operation interfaces and reducing template instantiations. Measure whether GDAL's LRU-managed block cache improves performance.

**Prototype:** Buffered views default to read-only, multi-pass iteration; constructor tags select access and iteration, for example `buffered_raster_view{source, read_write, single_pass}`. The existing `buffer_raster<T>(source)` factory remains available. An `uncasted_gdal_raster_view<T>` source reuses its existing band and cache, preserving subraster offsets; its native GDAL type must exactly match `T`. Writable views are supported only for a writable uncasted view backed by an updateable band; they write directly to that band, without a second write-back cache. Casting GDAL views and computed sources use a new read-only GDAL dataset. Eligible read-only casting bands read native blocks directly into temporary memory and convert them into GDAL-cached output blocks, without adding native blocks to the normal GDAL block cache. Updateable sources and unsupported or oversized native blocks use the existing cached source iterators. Drivers can maintain additional internal caches. Computed sources evaluate source subrasters in `IReadBlock`. The public view forwards iteration and subrasters to the existing `uncasted_gdal_raster_view`, avoiding per-pixel casting dispatch on buffered reads. Source type erasure occurs at the block boundary, while `T` remains the pixel value type. Supported pixels are byte, signed/unsigned 16- and 32-bit integers, `float`, and `double`; optional values require an explicit conversion and NoData policy. Available GDAL geotransform, spatial reference and NoData metadata are retained for GDAL sources and copied from computed sources exposing them; generic expressions may not carry this metadata.

For a reused uncasted GDAL band, `get_band()` exposes the original band, including its full extent and access mode, which can differ from the view's extent and iterator access. The original shared ownership is retained, but a GDAL view built from a borrowed raw band does not acquire dataset ownership. Single-pass writable proxy references must not outlive their iterator or be used after it advances. For writable views, release all iterators and proxy references for the band (including those from the source and copied views) before calling `flush()` and check its result; flush or close the source dataset as needed for the driver. `flush()` resets the thread's GDAL error state and flushes the band, not the entire dataset.

Except for writes through a writable buffered view, the source and its underlying data must remain stable while cached, and its subrasters must be independently repeatable, including any neighborhood context. Externally owned input data must outlive all buffered views. Keep an individual view alive while using its iterators; copied views and subrasters share dataset ownership. The prototype is not thread-safe, and does not invalidate cached blocks if inputs change externally. Its `size()` throws when the cell count exceeds the existing GDAL view interface's `int` limit, although smaller subrasters can still be read. It does not establish that every raster, particularly whole-matrix patch-labeling sources, is safe to re-evaluate per block. Source allocations and pinned GDAL blocks also contribute to memory use.

- [ ] **Establish the design**
  - [x] Replace the obsolete prototype and its removed `complex_numbers.h` dependency with a typed, read-only GDAL-backed prototype; erase the source type at the block producer rather than per source pixel.
  - Design operations that accept buffered rasters and return lazily computed buffered rasters, so operation implementations can be localized and need not be instantiated for every combination of upstream expression types. Keep existing generic raster interfaces available; compare the design with the current per-iterator erasure in [`type_erased_raster.h`](./include/pronto/raster/type_erased_raster.h).
  - Evaluate GDAL cache ownership, locking, eviction, recomputation and memory-limit behavior beyond the initial tests before committing to the approach.
  - Define when buffering is useful and how it is selected; preserve unbuffered lazy iteration, existing window algorithms, and bounded, out-of-core memory use. Do not materialize full rasters.
  - Further validate neighborhood handling for local operations without changing the existing incremental square/circular window algorithms or whole-source patch-labeling semantics.
  - Refine semantics for changing inputs, view and iterator lifetimes, NoData, errors, and concurrent access beyond the prototype's restrictions.
  - Address the existing GDAL view interface's `int` size limit for large raster cell counts.
- [ ] **Implement and verify the chosen approach**
  - [x] Test cache hits, eviction and recomputation, partial blocks, subrasters, source failures, metadata, ownership, and square/circular plain and edge windows against unbuffered results.
  - [x] Add native pointwise and square/circular Shannon benchmarks for unbuffered and buffered rasters, including first-pass and repeated-access cases with configurable GDAL cache limits.
  - [x] Compare buffered and unbuffered ABC inputs and outputs, including newly constructed and reused input buffers.
  - [x] Reuse uncasted GDAL source bands directly and benchmark both uncasted and casting views against their buffered wrappers.
  - [x] Support explicit writable views over updateable uncasted GDAL bands, preserving subraster offsets and reporting band flush errors.
  - [x] Convert eligible read-only GDAL bands directly from native blocks without adding native blocks to the GDAL block cache; retain cache-aware reads for updateable bands and benchmark both paths.
  - [x] Make buffered views the default C++ I/O return types, retaining explicit casting I/O for writable type conversion and buffered NoData variants.
  - Expand testing to more source types, cross-platform builds, interleaved iterators, and explicit NoData conversions; investigate safe integration with patch-labeling sources.
  - Benchmark single-pass and repeated-access workloads, including moving windows, across cache sizes. Measure runtime, recomputation, I/O, and peak memory, and document cases where buffering helps or adds overhead.
  - Compare template instantiation counts, compile time, and binary size for representative operation chains, alongside per-block dispatch and buffer overhead. Confirm the proposed interface simplifies call sites without sacrificing correctness or streaming behavior.

## Release 0.5 — Multi-Scale Analysis, Distance-Weighted Kernels & Expanded Metrics
**Goal:** Unlock distance-weighted moving windows and multi-scale landscape gradients alongside broader landscape metric coverage.

### Broad Pointers for v0.5
- **Patch-labeling resources:** Allow callers to adjust the fixed 1,000,000-patch limit. Investigate robust resource checks and solutions for patch metadata and the flood-fill queue, including configurable limits, failure behavior, memory costs, and full-scale frontier validation.
- **High-cardinality Shannon:** Investigate and test resource checks and solutions for large numbers of simultaneously active classes; inactive classes are already removed.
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

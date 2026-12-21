# Pronto Raster — Development Roadmap

## Vision

Bring Pronto Raster’s C++20 moving-window engine and incremental square and circular window views to the modern Python spatial ecosystem through `pip install pronto-raster`, portable wheels, and out-of-core processing for large file-backed rasters.

## Roadmap status

- **Released:** 0.4.1 is published on PyPI.
- **Immediate priority:** prepare and publish the current buffered-raster work as 0.4.2.
- **Next engineering priorities:** continue post-release review and the outstanding correctness and resource investigations.
- **Scope principle:** preserve the existing incremental window algorithms and the 0.4 Python API unless a change is explicitly agreed.

### Status markers

- `[x]` Complete
- `[ ]` Planned or outstanding
- **Deferred to 0.5** Explicitly outside the 0.4 scope

---

## Release 0.4 — Core moving-window engine and Python package

### Objective

Deliver a robust, pip-installable Python package for patch, composition, and edge metrics over large rasters. Release 0.4 supports unweighted `Square` and `Circle` windows, explicit `source_bounds` and `target_bounds`, and pixel units only.

Map-unit windows and map-/area-based patch-size units are deferred to Release 0.5.

### Release status

The first PyPI release, [0.4.1](https://pypi.org/project/pronto-raster/0.4.1/), has been published. The existing [GitHub `v0.4.1` release](https://github.com/ahhz/raster/releases/tag/v0.4.1) appears to point to a commit containing 0.4.0 package metadata rather than the tested 0.4.1 commit. This reference mismatch remains open.

### 1. Build system and packaging

- [x] Modernise CMake and the `vcpkg` manifest (`vcpkg.json`).
  - Pin a lean GDAL configuration with `"default-features": false`.
  - Exercise GeoTIFF I/O in the wheel smoke test.
  - Configure static triplets for `x64-windows-static-md`, `x64-linux`, and `arm64-osx`.
- [x] Set up `scikit-build-core` and `nanobind` in `pyproject.toml`.
  - Build a C++20 `STABLE_ABI` (`abi3`) extension, `_pronto_core`.
  - Bundle `proj.db` under `pronto_raster/share/proj`.
  - Initialise `PROJ_DATA` / `PROJ_LIB` in `__init__.py` before loading the extension.
- [x] Automate cross-platform wheel builds in `.github/workflows/wheels.yml`.
  - Use `cibuildwheel` and `lukka/run-vcpkg`.
  - Build Windows, Linux (`manylinux`), and macOS arm64 wheels.
  - Verify local editable installs with `pip install --no-build-isolation -ve .`.
  - Verify installation and import for every platform wheel.
  - Exercise compressed GeoTIFF I/O and the bundled PROJ database on all platforms ([CI run](https://github.com/ahhz/raster/actions/runs/49397556148)).
  - Recheck GCC/Clang portability fixes; all three wheels passed on CPython 3.12 ([CI run](https://github.com/ahhz/raster/actions/runs/50396913413)).
  - Recheck output and float16 changes; all three platform jobs passed ([CI run](https://github.com/ahhz/raster/actions/runs/50487189419)).
  - Test the same `cp312-abi3` wheels on CPython 3.13 and 3.14 without rebuilding; all platforms passed ([CI run](https://github.com/ahhz/raster/actions/runs/50607136323)).

### 2. Python API and spatial-window semantics

#### Window and metric configuration

- [x] Define window objects:
  - `Square(width, unit="pixels")`
  - `Circle(radius, unit="pixels")`
- [x] Define metric objects:
  - `ShannonDiversity(name="shdi")`
  - `Interspersion(name="intersp")`
  - `MeanPatchSize(weighted="patch"|"area", connectivity=4|8, unit="pixels", name=None)`
- [x] Support string shorthands: `"shdi"`, `"intersp"`, `"area_mn"`, and `"area_am"`.
- [x] Recognise `Contagion` / `"contag"` and raise `NotImplementedError` explicitly.

#### `pr.moving_window()`

- [x] Support file paths and in-memory NumPy/xarray inputs.
- [x] Route file-backed inputs through GDAL raster views.
- [x] Route NumPy/xarray inputs through a GDAL `MEM` raster.
- [x] Dispatch both paths through `moving_window_indicator`.
- [x] Reject non-pixel window and metric units until Release 0.5.
- [x] Support NumPy, xarray, and streamed single-band GeoTIFF outputs.
- [x] Preserve GeoTIFF georeferencing from the input or a same-sized georeferenced model.
- [x] Keep single-metric, single-band output as the 0.4 scope; multiband output is deferred.
- [ ] Complete and consolidate bounds verification:
  - `source_bounds` defines the valid input domain. Cells outside it are treated as off-map/NoData.
  - `target_bounds` selects output cells.
  - `target_bounds="valid"` automatically erodes `source_bounds` by the window radius.
  - Returned arrays and output GeoTIFFs retain the full input dimensions; cells outside the target are masked.
  - Retain regression coverage for asymmetric array/file bounds and non-unit pixel sizes.
  - Extend `target_bounds="valid"` and asymmetric-bound coverage beyond the current array and georeferenced-GeoTIFF cases.

#### Current integration status

`_moving_window_array()` wraps strided arrays in a GDAL `MEM` raster. `_moving_window_file()` creates a GDAL raster view over the source band. Both dispatch through `moving_window_indicator()` and the existing square, circular, edge, or patch views.

Explicit GeoTIFF output is streamed row by row without a full-extent output buffer. NumPy and xarray outputs materialise the result. Array conversion may materialise Dask-backed inputs; broadcast dimensions with zero strides are rejected. Patch metrics retain whole-source patch labelling.

### 3. C++20 algorithms and optimisation

- [x] Implement `ShannonDiversity` through the existing incremental views.
  - Use `square_window_view` and `circular_window_view`.
  - Apply `shannon_diversity_generator` through `moving_window_indicator`.
  - Retain histogram maintenance in the existing window views and calculate the result in `shannon_diversity::extract()`.
  - Do not introduce a separate integral-image or window abstraction.
- [x] Implement `Interspersion` through the existing edge views.
  - Use `rectangle_edge_window_view` for square windows.
  - Use `circular_edge_window_view` for circular windows.
  - Retain horizontal and vertical adjacency-pair handling in the existing edge raster views.
  - Preserve boundary-exact handling, including exclusion of transitions outside the active window boundary.
- [x] Implement `MeanPatchSize` (`AREA_MN` and `AREA_AM`) through the existing patch views.
  - Continue using `patch_raster_transform` with `patch_square` / `patch_circle`.
  - Label patches over the selected source domain rather than relabelling each window.
  - Use `sub_raster()` where a restricted domain is required.
  - Preserve 4- and 8-connectivity settings.
- [x] Release the Python GIL during C++ execution with `nb::gil_scoped_release`.
- [x] Bring square, circular, edge, and patch views behind the Python binding without changing their interfaces.

### 4. Validation, testing, and launch

#### Integration and numerical tests

- [x] Add Python binding integration tests with `pytest` covering:
  - Pixel windows and metric objects/shorthands.
  - Source and target bounds.
  - Strict and partial edge modes.
  - NumPy and xarray inputs.
  - NoData handling.
  - Patch connectivity.
  - Supported integer input types.
  - Result names and dimensions.
  - Explicit unsupported handling for Contagion.
- [x] Replace `rasterio`-dependent circular fixtures with a dependency-free GeoTIFF fixture so file-backed circular cases run in wheel CI.
- [x] Verify Shannon diversity, interspersion, `AREA_MN`, and `AREA_AM` against exact synthetic-grid calculations.
- [x] Cover NoData holes, source/target clipping, and Int8/UInt16/Int32 inputs.
- [x] Add native indicator regression tests to the wheel workflow; all platforms passed, including iterator and resource-limit tests ([CI run](https://github.com/ahhz/raster/actions/runs/50660865634)).

#### GeoTIFF and wheel verification

- [x] Verify file-backed GeoTIFF input/output, dimensions, geotransform/projection preservation, band description, and NoData metadata round-tripping.
- [x] Verify the three 0.4.1 platform wheels and publish them to [PyPI](https://pypi.org/project/pronto-raster/0.4.1/).
- [x] Confirm published-wheel SHA-256 checksums match the CI builds.
- [x] Install the Windows PyPI wheel in a fresh environment; the GeoTIFF/PROJ smoke test and all 63 Python API tests passed.
- [x] Test the `cp312-abi3` wheels on CPython 3.13 and 3.14 ([CI run](https://github.com/ahhz/raster/actions/runs/50668276748)).

#### Benchmarks and documentation

- [x] Add a reproducible benchmark comparing NumPy-backed and GeoTIFF-backed Pronto Raster with a NumPy reference, using a crop from [ESA WorldCover 2021 v200](https://esa-worldcover.org/en/data-access).
- [x] Generate timing CSV and plot results for a 1024 × 1024 crop with 3-, 51-, and 101-pixel square windows. See:
  - [Benchmark script](./benchmarks/benchmark_moving_window.py)
  - [CSV results](./benchmarks/results/esa_worldcover_shannon_benchmark.csv)
  - [Plot](./benchmarks/results/esa_worldcover_shannon_benchmark.png)
- [x] Add a [Jupyter/Colab demonstration notebook](./examples/moving_window_demo.ipynb) covering the input map, bounds, window footprints, three metrics, and recorded or optional live mean-patch benchmarks.
  - Local execution is verified; Colab execution remains unverified.
- [x] Compare landscape-level Shannon diversity with `landscapemetrics::window_lsm()` on a 128 × 128 WorldCover crop. Outputs agree within `6e-8` on complete strict-valid windows. See [comparison results](./benchmarks/results/landscapemetrics_shannon_comparison.csv).
- [x] Compare circular Shannon windows and square interspersion with `landscapemetrics`.
- [x] Benchmark square mean patch size, documenting that Pronto uses whole-source patches while `landscapemetrics` relabels patches per window; the results and timings are therefore not equivalent.
- [x] Fix padded-iterator crashes in circular interspersion and circular mean patch size, with native and Python regression tests.
- [x] Benchmark circular interspersion and mean patch size against `landscapemetrics`, accounting for metric semantics. See:
  - [Circular metric results](./benchmarks/results/landscapemetrics_metrics_comparison_circle.csv)
  - [Circular metric plot](./benchmarks/results/landscapemetrics_metrics_comparison_circle.png)

### 5. Pre-PyPI review findings resolved in 0.4.1

- [x] Prevent crashes for unsupported GDAL band types. `gdal_block.h` supports Int64 and throws for unsupported types instead of leaving accessor pointers unset. File-backed moving windows reject unsupported types before iteration.
- [x] Validate file-backed class values and NoData consistently with arrays. Int32 values are streamed through a double-typed GDAL view and checked before conversion. Fractional and out-of-range values are rejected; fractional NoData and NaN behaviour have file/array parity tests.
- [x] Correct default xarray NoData metadata. Default and explicit outputs set `nodata` and `_FillValue` to `-9999`; valid zero-valued output is not masked by input NoData metadata.
- [x] Validate file bounds and window sizes. Bounds require four finite, ordered values. `Square.width` must be a positive odd integer; `Circle.radius` must be finite and positive. Native window-cell counts are checked before conversion or iteration.
- [x] Release inactive Shannon histogram state. The Shannon counter uses an unordered map and active-contribution reference counts to erase inactive classes, including weighted contributions.
- [x] Limit patch-labelling metadata and queue growth.
  - Whole-source labelling is intentional.
  - The source-size guard rejects more than `INT_MAX` cells.
  - Errors are raised above 1,000,000 patches or 1,000,000 queued flood-fill cells.
  - The queue limit bounds the pending frontier, not total patch area, and these limits do not provide a complete total-memory bound.
  - Native and Python tests cover the patch-count boundary, NoData at boundaries, larger single patches, reduced queue limits, repeated failure, and temporary-file cleanup.
  - End-to-end Python coverage for queue-limit error propagation and testing of an actual one-million-cell frontier remain outstanding.
- [x] Fix GDAL iterator decrement across rows. `gdal_raster_iterator::decrement()` now tracks the beginning of each contiguous row/block segment. Native regressions cover transformed iterators, narrow and offset subrasters, row/tile boundaries, and decrementing from the end ([CI run](https://github.com/ahhz/raster/actions/runs/50660865634)).

### 6. Remaining 0.4.1 actions

- [x] **Document the historical GitHub release mismatch.** The `v0.4.1` tag remains unchanged; the published wheels were built from the later 0.4.1 commit.
- [ ] **Complete bounds coverage.** Extend asymmetric source/target bounds and `target_bounds="valid"` testing beyond the current cases.
- [ ] **Complete queue-limit propagation testing.** Test queue-limit failures end to end through the Python API and define cleanup behaviour for incomplete GeoTIFF outputs.
- [ ] **Characterise resource use further.** Extend streamed-output tests to larger windows and additional platforms. Defer high-cardinality Shannon resource checks and more robust patch-resource solutions to 0.5.
- [ ] **Review post-release refactoring.** Triage the C++ interfaces, repository layout, and iterator contracts below without changing the existing Python API or window algorithms.

#### Recorded resource observations

- A 3072 × 3072 Shannon GeoTIFF test with a 16 MiB GDAL cache peaked 18,345,984 bytes above the starting working set, compared with 75,497,472 bytes for a full Float64 result.
- A streamed 3072 × 3072 unique-class Shannon output increased peak working set by 32,882,688 bytes versus 75,497,472 bytes for a full Float64 output.
- A 1000 × 1000 checkerboard completed at the one-million-patch limit for both patch metrics, increasing peak working set by approximately 61 MB.
- On Windows with a 16 MiB GDAL cache, prior to the patch-count cap, a 2048 × 2048 file-backed `AREA_MN` workload increased peak working set by 30,273,536 bytes for a single patch and 199,831,552 bytes for a 4-connected checkerboard. Circular `AREA_AM` showed a similar contrast.
- These measurements are indicative rather than universal; larger windows and other platforms remain to be characterised.

---

## Post-release refactoring — version to be determined

### Objective

Simplify the C++ implementation and repository layout without changing the 0.4 Python API, metric definitions, or incremental window algorithms. Fix correctness issues when discovered, and publish only after release-blocking risks have been assessed.

### Work packages

- [ ] **Review the C++ public surface and repository layout.**
  - Inventory headers, examples, and documentation against the 0.3 release and current supported API.
  - Preserve public include paths or provide a deliberate migration path.
  - Review `reinterpret_raster_view.h`, which includes the removed `index_sequence.h`; restore, update, or retire it deliberately.
  - Preserve the incomplete buffered-raster initiative for 0.4.2.
  - Update documentation and examples referring to removed `any_raster` / `any_blind_raster` APIs and document the replacement or compatibility policy.
  - Consider separate C++ and Python test directories while retaining a clear location for cross-language integration tests.
  - Update CMake, wheel CI, documentation, and test discovery together if files move.
- [ ] **Make the binding easier to maintain.**
  - Review `_pronto_core.cpp`, where metric/shape/connectivity dispatch, metadata, bounds, buffers, I/O, and nanobind entry points share one file.
  - Extract cohesive helpers only where this reduces duplication without multiplying template instantiations or obscuring existing window views.
  - Review `__init__.py` for separable configuration, bounds, and output handling.
  - Identify shared rules while preserving current array/file behaviour.
  - Check whether the apparently unreferenced `read_buffer_values` helper is needed before removing it.
  - Preserve zero-copy array wrapping, streamed file output, source/target bounds, NoData handling, and GIL release.
- [ ] **Review iterator contracts and compatibility workarounds.**
  - Investigate `pair_raster_view.h` and `weighted_raster_view.h`: their `distance_to` methods return `bool`, which cannot represent general iterator distances.
  - Check affected call paths and prioritise any correctness fix.
  - Review single-pass and iterator-category declarations in `transform_raster_view.h` and `iterator_facade.h`, including the differing `is_single_pass` and `single_pass_iterator` names.
  - Test input-only and random-access views across compilers, including distance, increment, and range-concept behaviour.
  - Audit the Windows editable-build DLL search in `__init__.py` and legacy `out_path` behaviour. Retain necessary compatibility behaviour unless a change is agreed.
- [ ] **Apply C++20 selectively.** Modernise older idioms only where this improves clarity, safety, or measured performance. Avoid broad rewrites.
- [ ] **Validate the refactoring.**
  - Compile representative public headers independently.
  - Build and run the full C++ suite as resources permit.
  - Retain focused native tests in wheel CI; note that the current workflow runs the indicator target rather than the entire native suite.
  - Run installed-wheel tests on supported platforms, including GeoTIFF, NumPy/xarray, bounds, NoData, strict/partial edges, and representative performance and memory workloads.

---

## Release 0.4.2 — Buffered lazy raster views

### Objective

Release the current `buffered_raster_view.h` design. Pronto Raster maps evaluate values lazily during iteration; buffering computed blocks may avoid repeated evaluation and may reduce template instantiation by erasing source types at block boundaries.

The release must preserve bounded-memory streaming and the existing window algorithms. Further measurements and refinements remain planned after 0.4.2.

### Prototype status

The current prototype has already demonstrated or implemented the following:

- [x] Replace the obsolete prototype and removed `complex_numbers.h` dependency with a typed, read-only GDAL-backed prototype.
- [x] Erase source types at the block producer rather than once per source pixel.
- [x] Test cache hits, eviction, recomputation, partial blocks, subrasters, source failures, metadata, ownership, and square/circular plain and edge windows against unbuffered results.
- [x] Add native pointwise and square/circular Shannon benchmarks for buffered and unbuffered rasters, including first-pass and repeated-access cases with configurable GDAL cache limits.
- [x] Compare buffered and unbuffered ABC inputs and outputs, including newly constructed and reused input buffers.
- [x] Reuse uncasted GDAL source bands directly and benchmark uncasted and casting views against buffered wrappers.
- [x] Support explicit writable views over updateable uncasted GDAL bands, preserving subraster offsets and reporting band flush errors.
- [x] Convert eligible read-only GDAL bands directly from native blocks without adding native blocks to the GDAL block cache; retain cache-aware reads for updateable bands.
- [x] Make buffered views the default C++ I/O return types, retaining explicit casting I/O for writable type conversion and buffered NoData variants.

### Design constraints

- Buffered views default to read-only, multipass iteration; constructor tags select access and iteration, for example `buffered_raster_view{source, read_write, single_pass}`.
- `buffer_raster<T>(source)` remains available.
- An `uncasted_gdal_raster_view<T>` reuses its existing band and cache, preserving subraster offsets; its native GDAL type must exactly match `T`.
- Writable views are restricted to writable uncasted views backed by updateable bands and write directly to the band without a second write-back cache.
- Casting GDAL views and computed sources use a new read-only GDAL dataset.
- Eligible read-only casting bands read native blocks into temporary memory and convert them into GDAL-cached output blocks without adding native blocks to the normal GDAL block cache.
- Updateable sources and unsupported or oversized native blocks use existing cached source iterators.
- Computed sources evaluate source subrasters in `IReadBlock`.
- The public view forwards iteration and subrasters to `uncasted_gdal_raster_view`, avoiding per-pixel casting dispatch on buffered reads.
- Supported pixel types are byte, signed/unsigned 16- and 32-bit integers, `float`, and `double`.
- Optional values require an explicit conversion and NoData policy.
- GDAL geotransform, spatial reference, and NoData metadata are retained where available; generic expressions may not carry metadata.
- A reused uncasted GDAL band exposes the original band through `get_band()`, including its full extent and access mode, which may differ from the view.
- A view built from a borrowed raw band does not acquire dataset ownership; shared ownership is retained where supplied.
- Single-pass writable proxy references must not outlive their iterator or be used after it advances.
- Writable views require all iterators and proxy references for the band to be released before `flush()`; callers must check the flush result and flush or close the source dataset as required by the driver.
- `flush()` resets GDAL’s thread-local error state and flushes the band, not the whole dataset.
- Except for writes through a writable buffered view, sources must remain stable while cached. Subrasters must be independently repeatable, including neighbourhood context.
- The prototype is not thread-safe and does not invalidate cached blocks after external changes.
- `size()` throws when the cell count exceeds the existing GDAL view interface’s `int` limit, although smaller subrasters may still be readable.
- Buffering does not establish that every raster, particularly whole-matrix patch-labelling sources, is safe to reevaluate per block.
- Source allocations and pinned GDAL blocks contribute to memory use.

### Further work

- [ ] Design operations that accept buffered rasters and return lazily computed buffered rasters. Compare this with the current per-iterator erasure in `type_erased_raster.h`.
- [ ] Evaluate cache ownership, locking, eviction, recomputation, and memory-limit behaviour beyond the initial tests.
- [ ] Define when buffering is useful and how it is selected.
- [ ] Preserve unbuffered iteration, existing window algorithms, bounded memory use, and whole-source patch-labelling semantics.
- [ ] Validate neighbourhood handling for local operations.
- [ ] Refine semantics for changing inputs, lifetimes, NoData, errors, and concurrent access.
- [ ] Address the GDAL view interface’s `int` size limit for large rasters.
- [ ] Expand testing to additional source types, cross-platform builds, interleaved iterators, explicit NoData conversions, and safe integration with patch-labelling sources.
- [ ] Benchmark single-pass and repeated-access workloads, including moving windows, across cache sizes. Measure runtime, recomputation, I/O, and peak memory.
- [ ] Document cases where buffering helps, has no material effect, or adds overhead.
- [ ] Compare template instantiation counts, compile time, binary size, per-block dispatch, and buffer overhead for representative operation chains.
- [ ] Confirm that the interface simplifies call sites without sacrificing correctness or streaming behaviour.

---

## Release 0.5 — Multi-scale analysis, distance-weighted kernels, and expanded metrics

### Objective

Add distance-weighted moving windows, map-unit support, multi-scale landscape gradients, broader landscape metrics, and improved cloud-native/chunked workflows.

### 1. Resource controls and high-cardinality inputs

- [ ] Make the one-million-patch limit configurable.
- [ ] Investigate robust resource checks and alternatives for patch metadata and the flood-fill queue.
- [ ] Define configurable limits, failure behaviour, memory accounting, and full-scale frontier tests.
- [ ] Investigate resource checks and alternative representations for large numbers of simultaneously active Shannon classes; inactive classes are already removed.

### 2. Map units and metric areas

- [ ] Add map-unit support for `Square` and `Circle`, including conversion through raster geotransforms and non-square pixel sizes.
- [ ] Add map-unit and map-area output units for patch-size metrics.
- [ ] Verify pixel-to-map-area conversion and edge cases.

### 3. Multi-scale and distance-weighted execution

- [ ] Accept a sequence of windows in one streaming pass, for example:

  ```python
  windows = [pr.Circle(100), pr.Circle(500), pr.Circle(1000)]
  ```

  Amortise I/O and reusable window-state construction across scales where practical.
- [ ] Use multi-scale ring/disk decompositions to efficiently approximate distance-weighted kernels such as `ExponentialDecay` and `Gaussian` for composition and adjacency metrics.

### 4. Additional incremental metrics

- [ ] Composition: `ClassProportion` (`PLAND`), `SimpsonDiversity` (`SIDI`), `PatchRichness` (`PR`), and `ShannonEvenness` (`SHEI`).
- [ ] Edge and texture: `EdgeDensity` (`ED`), `TotalEdge` (`TE`), `AggregationIndex` (`AI`), `LandscapeShapeIndex` (`LSI`), Rao’s Q, and GLCM texture indicators.
- [ ] Retain the v0.4 `Interspersion` implementation as an IJI-style metric and document its semantics clearly.

### 5. Class-level and parameterised focal metrics

- [ ] Support class-specific metrics, such as `ClassProportion(target_class=3)` and `ClassEdgeDensity(target_class=3)`.
- [ ] Support custom class-pair edge weights, including contrast/similarity matrices.
- [ ] Support custom two-dimensional kernels through `CustomKernel`.

### 6. Cloud-native and chunked workflows

- [ ] Optimise GDAL `/vsicurl/` defaults for streaming from Cloud-Optimized GeoTIFFs, including `target_bounds` HTTP range requests.
- [ ] Explore Dask/xarray blockwise integration for cluster-scale workflows.

---

## Release decision gates

Before declaring a release complete:

1. **API and semantics:** document observable behaviour, especially bounds, NoData, strict/partial windows, and whole-source versus per-window patch labelling.
2. **Correctness:** pass native, Python, file-backed, array-backed, and cross-platform regression suites.
3. **Resource behaviour:** record representative runtime and peak-memory results, including known limits and failure modes.
4. **Packaging:** build, install, and smoke-test every supported wheel on clean environments.
5. **Documentation:** update examples, notebooks, release notes, and compatibility guidance.
6. **Release references:** ensure tags, GitHub releases, package metadata, checksums, and published artifacts all identify the same tested commit.

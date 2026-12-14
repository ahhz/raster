# Pronto Raster — Development Roadmap

## Vision
Bring Pronto Raster’s high-performance, out-of-core C++20 moving-window engine (`O(1)` 2D integral images + `O(W)` incremental boundary updates over GDAL streams) to the modern Python spatial ecosystem via zero-friction `pip install pronto-raster` wheels.

---

## Release 0.1 — Core Moving-Window Engine & Python Package
**Goal:** Deliver a rock-solid, pip-installable Python package capable of computing patch, composition, and edge metrics over large rasters using unweighted `Square` and `Circle` windows, with explicit `source_bounds` and `target_bounds` control.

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
- [ ] **Define Window & Metric Configuration Objects**
  - Windows: `Square(width, unit="map"|"pixels")` and `Circle(radius, unit="map"|"pixels")`.
  - Metrics:
    - `ShannonDiversity(base="e"|"2"|"10", name="shdi")`
    - `Contagion(connectivity=4|8, name="contag")`
    - `MeanPatchSize(weighted="patch"|"area", connectivity=4|8, unit="hectares"|"map"|"pixels", name=None)` (defaulting to `"area_mn"` or `"area_am"`).
  - Support string shorthands (e.g., `"shdi"`, `"contag"`, `"area_mn"`, `"area_am"`) coerced to default objects.
- [ ] **Implement `pr.moving_window()` Entry Point**
  - Accept file paths (`str` / `pathlib.Path`) and in-memory `xarray.DataArray` / NumPy arrays (via GDAL `MEM` datasets so C++ streaming iterators remain unified).
  - Implement FRAGSTATS-consistent bounding box handling:
    - `source_bounds`: Defines the valid input domain (cells outside are treated as off-map/NoData).
    - `target_bounds`: Defines the output raster extent (plus convenience option `target_bounds="valid"` to auto-erode `source_bounds` by window radius).
    - `edge_mode`: `"strict"` (output `NoData` if window overhangs `source_bounds`) vs. `"partial"` (normalize over valid interior cells).
  - Stream outputs directly to multi-band GeoTIFF (`out_path`) with band descriptions set to metric names, or return an `xarray.DataArray` when `out_path=None`.

### 3. C++20 Algorithmic Implementation & Optimization
- [ ] **Composition: `ShannonDiversity`**
  - `Square`: `O(1)` per pixel via streaming 2D integral images of per-class indicator masks.
  - `Circle`: `O(W)` per pixel via incremental leading/trailing boundary histogram updates.
- [ ] **Edge / Configuration: `Contagion`**
  - `Square`: `O(1)` per pixel via boundary-exact 2D integral images for horizontal and vertical pixel transitions (excluding transitions crossing out of the `[x0, x1] × [y0, y1]` window box).
  - `Circle`: `O(W)` per pixel via incremental boundary edge-pair updates.
- [ ] **Patch Topology: `MeanPatchSize` (`AREA_MN` & `AREA_AM`)**
  - Window-local connected-component labeling (4- and 8-connectivity) over active window views, normalizing strictly over valid non-`NoData` cells.
- [ ] **Concurrency & GIL Management**
  - Release the Python GIL (`nb::gil_scoped_release`) during C++ execution.
  - Parallelize independent horizontal raster strips across worker threads while preserving bounded out-of-core memory usage.

### 4. Validation, Testing & Launch
- [ ] **Numerical Verification Suite (`pytest`)**
  - Cross-validate `ShannonDiversity`, `Contagion`, `AREA_MN`, and `AREA_AM` outputs against reference values from R's `landscapemetrics::window_lsm()` on synthetic and real land-cover rasters.
  - Test edge cases: `NoData` holes, `source_bounds` vs. `target_bounds` clipping, non-square pixels, and `Int8`/`UInt16`/`Int32` input types.
- [ ] **Benchmark & Documentation**
  - Run a reproducible benchmark comparing `pronto-raster` against `landscapemetrics::window_lsm()` and `PyLandStats` across window radii (e.g., 100 m to 2 km on a 10,000 × 10,000 raster).
  - Publish v0.1.0 to PyPI with clear README examples and benchmark plots.

---

## Release 0.2 — Multi-Scale Analysis, Distance-Weighted Kernels & Expanded Metrics
**Goal:** Unlock distance-weighted moving windows and multi-scale landscape gradients alongside broader landscape metric coverage.

### Broad Pointers for v0.2
1. **Multi-Scale Execution & Composite Distance-Weighted Metrics**
   - Allow passing a sequence of windows (`windows=[pr.Circle(100), pr.Circle(500), pr.Circle(1000)]`) in a single streaming pass (amortizing I/O and integral-image construction across scales).
   - Use multi-scale ring/disk decompositions to efficiently approximate distance-weighted kernels (`ExponentialDecay`, `Gaussian`) for composition and adjacency metrics.
2. **Additional Incremental Metrics**
   - **Composition:** `ClassProportion` (`PLAND`), `SimpsonDiversity` (`SIDI`), `PatchRichness` (`PR`), `ShannonEvenness` (`SHEI`).
   - **Edge & Texture:** `EdgeDensity` (`ED`), `TotalEdge` (`TE`), `AggregationIndex` (`AI`), `InterspersionJuxtaposition` (`IJI`), `LandscapeShapeIndex` (`LSI`), and Rao's Q / GLCM texture indicators.
3. **Class-Level & Parameterized Focal Metrics**
   - Support class-specific metrics (e.g., `ClassProportion(target_class=3)`, `ClassEdgeDensity(target_class=3)`), custom class-pair edge weights (contrast/similarity matrices), and custom 2D weight kernels (`CustomKernel`).
4. **Cloud-Native & Chunked Ecosystem Polish**
   - Optimize GDAL `/vsicurl/` configuration defaults for streaming directly from Cloud-Optimized GeoTIFFs (COGs) using `target_bounds` HTTP range requests.
   - Explore Dask / `xarray` blockwise integration for cluster-scale workflows.
